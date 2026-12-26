#include "connection.h"
#include "http.h"
#include "security_headers.h"
#include "platform/sendfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <limits.h>
#include <errno.h>

#define MAX_CONNECTIONS 10000
#define DEFAULT_READ_BUFFER_SIZE 8192
#define DEFAULT_CONNECTION_TIMEOUT 30

/* ── Connection State Machine ─────────────────────────────────── */

typedef enum {
    CONN_STATE_READING,
    CONN_STATE_SENDING_HEADERS,
    CONN_STATE_SENDING_BODY,
} conn_state_t;

typedef struct {
    socket_t fd;
    conn_state_t state;
    char *read_buf;
    size_t read_buf_size;
    size_t read_len;
    char *write_buf;
    size_t write_len;
    size_t write_offset;
    int file_fd;
    off_t file_offset;
    size_t file_end;
    char client_ip[INET_ADDRSTRLEN];
    time_t last_activity;
    bool keep_alive;
    bool head;
    int status;
    struct timespec started;
    connection_handler_t *handler;
    connection_close_cb close_cb;
    void *close_cb_userdata;
} connection_t;

struct connection_handler {
    server_config_t config;
    int root_fd;
    rate_limiter_t *rate_limiter;
    connection_t *connections[MAX_CONNECTIONS];
    time_t last_timeout_check;
};

/* ── Helpers ──────────────────────────────────────────────────── */

static void get_timestamp(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm local;
    struct tm *tm_info = localtime_r(&now, &local);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

static bool is_allowed_file_type(const char *path) {
    if (strcmp(path, "/") == 0) return true;

    const char *ext = strrchr(path, '.');
    if (!ext) return false;

    const char *allowed[] = {
        ".html", ".htm", ".css", ".js", ".txt", ".ico",
        ".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg",
        ".woff", ".woff2", ".ttf", ".eot", ".json", ".xml",
        ".pdf", ".zip", NULL
    };

    for (const char **a = allowed; *a; a++) {
        if (strcasecmp(ext, *a) == 0) return true;
    }
    return false;
}

// Resolve every component relative to the already-open directory.
static int open_asset(int root, const char *path, const char *suffix, struct stat *st) {
    char name[272];
    snprintf(name, sizeof(name), "%s%s", path + 1, suffix);
    char *part = name, *slash;
    int dir = root;
    while ((slash = strchr(part, '/'))) {
        *slash = 0;
        int next = openat(dir, part, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        if (dir != root) close(dir);
        if (next < 0) return -1;
        dir = next;
        part = slash + 1;
    }
    int fd = openat(dir, part, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (dir != root) close(dir);
    if (fd >= 0 && (fstat(fd, st) || !S_ISREG(st->st_mode))) {
        close(fd);
        return -1;
    }
    return fd;
}

/* ── Connection Lifecycle ─────────────────────────────────────── */

static connection_t *connection_create(socket_t fd, connection_handler_t *handler,
                                        const char *client_ip,
                                        connection_close_cb close_cb,
                                        void *close_cb_userdata) {
    connection_t *conn = calloc(1, sizeof(*conn));
    if (!conn) return NULL;

    size_t buf_size = handler->config.max_request_size > 0
                      ? handler->config.max_request_size
                      : DEFAULT_READ_BUFFER_SIZE;

    conn->read_buf = malloc(buf_size + 1);
    if (!conn->read_buf) {
        free(conn);
        return NULL;
    }

    conn->read_buf_size = buf_size;
    conn->fd = fd;
    conn->state = CONN_STATE_READING;
    conn->file_fd = -1;
    conn->handler = handler;
    conn->last_activity = time(NULL);
    conn->keep_alive = handler->config.keep_alive;
    conn->close_cb = close_cb;
    conn->close_cb_userdata = close_cb_userdata;
    strncpy(conn->client_ip, client_ip, sizeof(conn->client_ip) - 1);

    return conn;
}

static void connection_destroy(connection_t *conn) {
    if (!conn) return;

    if (conn->file_fd >= 0) close(conn->file_fd);
    free(conn->write_buf);
    free(conn->read_buf);
    free(conn);
}

static void connection_reset(connection_t *conn) {
    conn->state = CONN_STATE_READING;
    conn->head = false;
    conn->read_len = 0;
    free(conn->write_buf);
    conn->write_buf = NULL;
    conn->write_len = 0;
    conn->write_offset = 0;
    if (conn->file_fd >= 0) {
        close(conn->file_fd);
        conn->file_fd = -1;
    }
    conn->file_offset = 0;
    conn->file_end = 0;
    conn->last_activity = time(NULL);
}

/* ── Response Generation ──────────────────────────────────────── */

static void send_error_response(connection_t *conn, int status, const char *message) {
    conn->status = status;
    char headers[1024];
    const char *connection_header = conn->keep_alive ? "keep-alive" : "close";

    int header_len = snprintf(headers, sizeof(headers),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: %zu\r\n"
        "Connection: %s\r\n",
        status, message, strlen(message), connection_header);

    add_security_headers(headers + header_len, sizeof(headers) - header_len);
    strncat(headers, "\r\n", sizeof(headers) - strlen(headers) - 1);

    if (conn->head) message = "";
    size_t total_len = strlen(headers) + strlen(message);
    conn->write_buf = malloc(total_len + 1);
    if (conn->write_buf) {
        strcpy(conn->write_buf, headers);
        strcat(conn->write_buf, message);
        conn->write_len = total_len;
        conn->write_offset = 0;
        conn->state = CONN_STATE_SENDING_HEADERS;
    }
}

/* ── HTTP Request Processing ──────────────────────────────────── */

static void process_request(connection_t *conn) {
    char ts[32];
    get_timestamp(ts, sizeof(ts));

    http_request_t req;

    if (!http_parse_request(conn->read_buf, conn->read_len, &req)) {
        printf("[%s] Bad request from %s\n", ts, conn->client_ip);
        conn->keep_alive = false;
        send_error_response(conn, 400, "Bad Request");
        return;
    }

    conn->head = req.method == HTTP_HEAD;
    char value[1024];
    if (http_header(conn->read_buf, "Transfer-Encoding", value, sizeof(value)) ||
        (http_header(conn->read_buf, "Content-Length", value, sizeof(value)) && strcmp(value, "0"))) {
        conn->keep_alive = false;
        send_error_response(conn, 400, "Bad Request");
        return;
    }
    if (strcmp(req.version, "HTTP/1.1") ||
        (http_header(conn->read_buf, "Connection", value, sizeof(value)) && !strcasecmp(value, "close")))
        conn->keep_alive = false;

    if (req.method != HTTP_GET && !conn->head) {
        conn->keep_alive = false;
        send_error_response(conn, 405, "Method Not Allowed");
        return;
    }
    req.path[strcspn(req.path, "?")] = 0;
    const char *path = !strcmp(req.path, "/") ? "/index.html" : req.path;
    if (*path != '/' || strstr(path, "..") || strstr(path, "//") ||
        strchr(path, '\\') || !is_allowed_file_type(path)) {
        send_error_response(conn, 403, "Forbidden");
        return;
    }
    if (!rate_limiter_check(conn->handler->rate_limiter, conn->client_ip)) {
        conn->keep_alive = false;
        send_error_response(conn, 429, "Too Many Requests");
        return;
    }

    int root = conn->handler->root_fd;
    struct stat st;
    conn->file_fd = open_asset(root, path, "", &st);
    if (conn->file_fd < 0) {
        send_error_response(conn, 404, "Not Found");
        return;
    }
    const char *encoding = "";
    if (http_header(conn->read_buf, "Accept-Encoding", value, sizeof(value))) {
        int br = http_quality(value, "br"), gz = http_quality(value, "gzip");
        int identity = http_quality(value, "identity");
        for (int i = 0; i < 2 && (br || gz); i++) {
            bool brotli = br >= gz;
            if ((brotli ? br : gz) < identity) break;
            struct stat variant;
            int fd = open_asset(root, path, brotli ? ".br" : ".gz", &variant);
            if (fd >= 0 && variant.st_mtime >= st.st_mtime) {
                close(conn->file_fd);
                conn->file_fd = fd;
                st = variant;
                encoding = brotli ? "Content-Encoding: br\r\n" : "Content-Encoding: gzip\r\n";
                break;
            }
            if (fd >= 0) close(fd);
            if (brotli) br = 0;
            else gz = 0;
        }
        if (!*encoding && !identity) {
            close(conn->file_fd);
            conn->file_fd = -1;
            send_error_response(conn, 406, "Not Acceptable");
            return;
        }
    }

    struct tm utc;
    char date[64], etag[128], range[128] = "", content[192] = "";
    gmtime_r(&st.st_mtime, &utc);
    strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S GMT", &utc);
#ifdef __APPLE__
    long ns = st.st_mtimespec.tv_nsec;
#else
    long ns = st.st_mtim.tv_nsec;
#endif
    size_t length = st.st_size, start = 0, end = length;
    snprintf(etag, sizeof(etag), "W/\"%llx-%lx-%zx-%llx\"", (unsigned long long)st.st_mtime,
             ns, length, (unsigned long long)st.st_ino);
    int status = 200;
    if (http_check_etag_match(conn->read_buf, etag) ||
        (!http_header(conn->read_buf, "If-None-Match", value, sizeof(value)) &&
         http_header(conn->read_buf, "If-Modified-Since", value, sizeof(value)) && !strcmp(date, value))) {
        status = 304;
    } else if (!conn->head && !http_header(conn->read_buf, "If-Range", value, sizeof(value)) &&
               http_header(conn->read_buf, "Range", value, sizeof(value))) {
        status = http_range(value, length, &start, &end);
    }
    if (status == 206)
        snprintf(range, sizeof(range), "Content-Range: bytes %zu-%zu/%zu\r\n", start, end - 1, length);
    if (status == 416) {
        snprintf(range, sizeof(range), "Content-Range: bytes */%zu\r\n", length);
        encoding = "";
        end = 0;
    }
    if (status != 304)
        snprintf(content, sizeof(content), "Content-Type: %s\r\nContent-Length: %zu\r\n",
                 http_get_mime_type(path), end - start);
    const char *reason = status == 206 ? "Partial Content" : status == 304 ? "Not Modified" :
                         status == 416 ? "Range Not Satisfiable" : "OK";
    char headers[1536];
    int n = snprintf(headers, sizeof(headers),
        "HTTP/1.1 %d %s\r\n%s%s%sAccept-Ranges: bytes\r\nVary: Accept-Encoding\r\n"
        "ETag: %s\r\nLast-Modified: %s\r\nCache-Control: %s\r\nConnection: %s\r\n",
        status, reason, content, encoding, range, etag, date,
        status == 416 ? "no-store" : "no-cache", conn->keep_alive ? "keep-alive" : "close");
    add_security_headers(headers + n, sizeof(headers) - n);
    strcat(headers, "\r\n");
    conn->write_buf = strdup(headers);
    if (!conn->write_buf) return;
    conn->write_len = strlen(headers);
    conn->status = status;
    conn->file_offset = start;
    conn->file_end = conn->head || status == 304 ? 0 : end;
    conn->state = CONN_STATE_SENDING_HEADERS;
    printf("[%s] %s %d %zu bytes\n", ts, conn->client_ip, status,
           conn->file_end ? end - start : 0);
}

/* ── Connection I/O Handlers ──────────────────────────────────── */

static void close_connection(connection_handler_t *handler,
                             event_loop_t *loop, connection_t *conn) {
    char ts[32];
    get_timestamp(ts, sizeof(ts));
    socket_t fd = conn->fd;

    event_loop_remove(loop, fd);
    close(fd);

    printf("[%s] Connection closed: %s\n", ts, conn->client_ip);

    if (conn->close_cb) {
        conn->close_cb(fd, conn->close_cb_userdata);
    }

    connection_destroy(conn);
    handler->connections[fd] = NULL;
}

static void finish_response(connection_t *conn, event_loop_t *loop) {
    if (conn->handler->config.json_log) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        double ms = (now.tv_sec - conn->started.tv_sec) * 1000.0 +
                    (now.tv_nsec - conn->started.tv_nsec) / 1000000.0;
        fprintf(stderr, "{\"time\":%lld,\"status\":%d,\"duration_ms\":%.3f}\n",
                (long long)time(NULL), conn->status, ms);
    }
    if (conn->keep_alive && event_loop_modify(loop, conn->fd, EVENT_READ) == ZIRCON_OK)
        connection_reset(conn);
    else
        close_connection(conn->handler, loop, conn);
}

static void on_connection_event(event_loop_t *loop, socket_t fd,
                                 event_flags_t events, void *userdata) {
    connection_handler_t *handler = userdata;
    connection_t *conn = handler->connections[fd];

    if (!conn) return;

    conn->last_activity = time(NULL);

    if (events & (EVENT_ERROR | EVENT_HANGUP)) {
        close_connection(handler, loop, conn);
        return;
    }

    if ((events & EVENT_READ) && conn->state == CONN_STATE_READING) {
        if (!conn->read_len && handler->config.json_log) clock_gettime(CLOCK_MONOTONIC, &conn->started);
        size_t remaining = conn->read_buf_size - conn->read_len;

        ssize_t n = read(fd, conn->read_buf + conn->read_len, remaining);

        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
            close_connection(handler, loop, conn);
            return;
        }

        conn->read_len += n;
        conn->read_buf[conn->read_len] = '\0';

        char *end = strstr(conn->read_buf, "\r\n\r\n");
        if (end || conn->read_len == conn->read_buf_size) {
            if (!end) {
                conn->keep_alive = false;
                send_error_response(conn, 413, "Request Entity Too Large");
            } else {
                if (end + 4 != conn->read_buf + conn->read_len) conn->keep_alive = false;
                process_request(conn);
            }

            if (conn->state != CONN_STATE_SENDING_HEADERS || event_loop_modify(loop, fd, EVENT_WRITE) < 0) {
                close_connection(handler, loop, conn);
                return;
            }
        }
    }

    if ((events & EVENT_WRITE) && conn->state == CONN_STATE_SENDING_HEADERS) {
        size_t remaining = conn->write_len - conn->write_offset;
        ssize_t n = write(fd, conn->write_buf + conn->write_offset, remaining);

        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            close_connection(handler, loop, conn);
            return;
        }

        conn->write_offset += n;

        if (conn->write_offset >= conn->write_len) {
            if (conn->file_fd >= 0 && conn->file_end > 0) {
                conn->state = CONN_STATE_SENDING_BODY;
            } else {
                finish_response(conn, loop);
                return;
            }
        }
    }

    if ((events & EVENT_WRITE) && conn->state == CONN_STATE_SENDING_BODY) {
        size_t remaining = conn->file_end - conn->file_offset;
        size_t to_send = remaining > 65536 ? 65536 : remaining;
        size_t sent = 0;

        sendfile_result_t result = platform_sendfile(fd, conn->file_fd,
                                                      &conn->file_offset, to_send, &sent);

        if (result == SENDFILE_ERROR || (result == SENDFILE_OK && !sent)) {
            close_connection(handler, loop, conn);
            return;
        }

        if ((size_t)conn->file_offset >= conn->file_end)
            finish_response(conn, loop);
    }
}

/* ── Public API ───────────────────────────────────────────────── */

connection_handler_t *connection_handler_create(const server_config_t *config,
                                                 rate_limiter_t *rate_limiter) {
    if (!config || !rate_limiter) return NULL;

    connection_handler_t *handler = calloc(1, sizeof(*handler));
    if (!handler) return NULL;

    handler->root_fd = open(config->root_dir[0] ? config->root_dir : "www", O_RDONLY | O_DIRECTORY);
    if (handler->root_fd < 0) { free(handler); return NULL; }
    handler->config = *config;

    if (handler->config.max_request_size == 0) {
        handler->config.max_request_size = DEFAULT_READ_BUFFER_SIZE;
    }
    if (handler->config.connection_timeout == 0) {
        handler->config.connection_timeout = DEFAULT_CONNECTION_TIMEOUT;
    }

    handler->rate_limiter = rate_limiter;
    handler->last_timeout_check = time(NULL);

    return handler;
}

void connection_handler_destroy(connection_handler_t *handler) {
    if (!handler) return;
    /* Note: rate_limiter is shared — do NOT destroy it here.
       The owner (server_t or main) is responsible for its lifecycle. */
    for (int fd = 0; fd < MAX_CONNECTIONS; fd++) {
        if (handler->connections[fd]) {
            close(fd);
            connection_destroy(handler->connections[fd]);
        }
    }
    close(handler->root_fd);
    free(handler);
}

void connection_handler_accept(connection_handler_t *handler,
                               event_loop_t *loop,
                               socket_t client_fd,
                               const char *client_ip,
                               connection_close_cb close_cb,
                               void *close_cb_userdata) {
    if (!handler || !loop || client_fd < 0 || client_fd >= MAX_CONNECTIONS) {
        if (client_fd >= 0) close(client_fd);
        return;
    }

    zircon_set_nonblocking(client_fd);

    connection_t *conn = connection_create(client_fd, handler, client_ip,
                                            close_cb, close_cb_userdata);
    if (!conn) {
        close(client_fd);
        return;
    }

    handler->connections[client_fd] = conn;

    char ts[32];
    get_timestamp(ts, sizeof(ts));
    printf("[%s] New connection from %s (fd=%d)\n", ts, conn->client_ip, client_fd);

    if (event_loop_add(loop, client_fd, EVENT_READ, on_connection_event, handler) < 0)
        close_connection(handler, loop, conn);
}

void connection_handler_check_timeouts(connection_handler_t *handler,
                                       event_loop_t *loop) {
    if (!handler || handler->config.connection_timeout == 0) return;

    time_t now = time(NULL);
    if (now - handler->last_timeout_check < 5) return;
    handler->last_timeout_check = now;

    for (int i = 0; i < MAX_CONNECTIONS; i++) {
        connection_t *conn = handler->connections[i];
        if (!conn) continue;

        if (now - conn->last_activity > handler->config.connection_timeout) {
            char ts[32];
            get_timestamp(ts, sizeof(ts));
            printf("[%s] Connection timeout: %s\n", ts, conn->client_ip);
            close_connection(handler, loop, conn);
        }
    }
}

void connection_handler_close_all(connection_handler_t *handler,
                                  event_loop_t *loop) {
    if (!handler) return;

    for (int i = 0; i < MAX_CONNECTIONS; i++) {
        if (handler->connections[i]) {
            close_connection(handler, loop, handler->connections[i]);
        }
    }
}

rate_limiter_t *connection_handler_get_rate_limiter(connection_handler_t *handler) {
    return handler ? handler->rate_limiter : NULL;
}
