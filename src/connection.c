#include "connection.h"
#include "inspector.h"
#include "http.h"
#include "asset.h"
#include "live.h"
#include "metrics.h"
#include "rules.h"
#ifdef ZIRCON_TLS
#include "tls.h"
#include <openssl/err.h>
#endif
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
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <errno.h>
#include <ctype.h>

#define MAX_CONNECTIONS 10000
#define DEFAULT_READ_BUFFER_SIZE 8192
#define DEFAULT_CONNECTION_TIMEOUT 30

static uint64_t monotonic_ms(void);

/* ── Connection State Machine ─────────────────────────────────── */

typedef enum {
    CONN_STATE_READING,
    CONN_STATE_SENDING_HEADERS,
    CONN_STATE_SENDING_BODY,
} conn_state_t;

typedef struct {
#ifdef ZIRCON_TLS
    SSL *ssl;
    h2_t *h2;
    bool handshake;
    char *block;
    int pending;
#endif
    socket_t fd;
    conn_state_t state;
    char *read_buf;
    size_t read_buf_size;
    size_t read_len, needed;
    char *write_buf;
    size_t write_len;
    size_t write_offset;
    int file_fd;
    off_t file_offset;
    size_t file_end;
    char client_ip[INET6_ADDRSTRLEN], client_key[INET6_ADDRSTRLEN];
    time_t last_activity;
    uint64_t deadline_start;
    bool receiving;
    bool keep_alive;
    bool head;
    const site_config_t *site;
    int root_fd;
    unsigned delay;
    int status;
    unsigned served;
    size_t body_bytes;
    const char *mime, *coding, *cache;
    char path[256];
    http_method_t method;
    struct timespec started;
    uint64_t resume_ms;
    connection_handler_t *handler;
    connection_close_cb close_cb;
    void *close_cb_userdata;
} connection_t;

struct connection_handler {
    asset_cache_t cache;
#ifdef ZIRCON_TLS
    SSL_CTX *tls;
#endif
    server_config_t config;
    int root_fd, roots[MAX_SITES], mock;
    rules_t *rules[MAX_SITES];
    unsigned active;
    uint64_t earliest;
    rate_limiter_t *rate_limiter;
    int top;
    connection_t *connections[MAX_CONNECTIONS];
    time_t last_timeout_check;
};

/* ── Connection Lifecycle ─────────────────────────────────────── */

static connection_t *connection_create(socket_t fd, connection_handler_t *handler,
                                        const char *client_ip,
                                        connection_close_cb close_cb,
                                        void *close_cb_userdata) {
    size_t buf_size = handler->config.max_request_size > 0
                      ? handler->config.max_request_size
                      : DEFAULT_READ_BUFFER_SIZE;

    connection_t *conn = malloc(sizeof(*conn) + buf_size + 1);
    if (!conn) return NULL;
    memset(conn, 0, sizeof(*conn));
    conn->read_buf = (char *)(conn + 1);
    conn->read_buf_size = buf_size;
    conn->fd = fd;
    conn->state = CONN_STATE_READING;
    conn->file_fd = -1;
    conn->handler = handler;
    conn->root_fd = handler->config.site_count ? -1 : handler->root_fd;
    conn->last_activity = time(NULL);
    conn->deadline_start = monotonic_ms();
    conn->keep_alive = handler->config.keep_alive;
    conn->close_cb = close_cb;
    conn->close_cb_userdata = close_cb_userdata;
    strncpy(conn->client_ip, client_ip, sizeof(conn->client_ip) - 1);
    rate_limit_key(conn->client_ip, conn->client_key);

    return conn;
}

static void connection_destroy(connection_t *conn) {
    if (!conn) return;

    if (conn->file_fd >= 0) close(conn->file_fd);
    if (conn->write_buf != conn->read_buf) free(conn->write_buf);
#ifdef ZIRCON_TLS
    h2_free(conn->h2);
    if (conn->ssl) {
        if (conn->handshake) SSL_shutdown(conn->ssl);
        SSL_free(conn->ssl);
    }
    free(conn->block);
#endif
    free(conn);
}

static void connection_reset(connection_t *conn) {
    conn->state = CONN_STATE_READING;
    conn->receiving = false;
    conn->head = false;
    conn->site = NULL;
    conn->delay = 0;
    conn->root_fd = conn->handler->config.site_count ? -1 : conn->handler->root_fd;
    conn->path[0] = 0;
    conn->method = HTTP_UNSUPPORTED;
    conn->body_bytes = 0;
    conn->coding = conn->mime = conn->cache = NULL;
    conn->read_len = conn->needed = 0;
    if (conn->write_buf != conn->read_buf) free(conn->write_buf);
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

    size_t length = strlen(message);
    const char *type = "text/plain";
    if (status == 403 || status == 404 || status == 500) {
        char page[32];
        struct stat st;
        snprintf(page, sizeof(page), "/%d.html", status);
        conn->file_fd = open_asset(conn->root_fd, page, "", &st);
        if (conn->file_fd >= 0) {
            length = st.st_size;
            conn->file_end = conn->head ? 0 : length;
            type = "text/html";
            message = "";
        }
    }
    conn->mime = type;
    conn->cache = "no-store";
    conn->body_bytes = conn->head ? 0 : length;
    int header_len = snprintf(headers, sizeof(headers),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\nCache-Control: no-store\r\n"
        "Content-Length: %zu\r\n"
        "Connection: %s\r\n",
        status, *message ? message : "Error", type, length, connection_header);

    if (status == 405) strcat(headers, "Allow: GET, HEAD\r\n");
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

static void response(connection_t *conn, int status, const char *extra, const char *mime,
                            const char *body, size_t length) {
    char header[3072];
    int n = snprintf(header, sizeof(header),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: %s\r\n",
        status, status == 200 ? "OK" : "Response", mime, length,
        conn->keep_alive ? "keep-alive" : "close");
    if (strlen(extra) + n + 512 >= sizeof(header)) return;
    strcat(header, extra);
    add_security_headers(header + n, sizeof(header) - n);
    strcat(header, "\r\n");
    size_t h = strlen(header);
    conn->body_bytes = conn->head ? 0 : length;
    conn->write_len = h + (body ? conn->body_bytes : 0);
    conn->write_buf = malloc(conn->write_len);
    if (!conn->write_buf) return;
    memcpy(conn->write_buf, header, h);
    if (body && conn->body_bytes) memcpy(conn->write_buf + h, body, length);
    conn->status = status;
    conn->mime = mime;
    conn->cache = "no-store";
    conn->state = CONN_STATE_SENDING_HEADERS;
}

static void memory_response(connection_t *conn, int status, const char *mime,
                            const char *body, size_t length) {
    response(conn, status, "", mime, body, length);
}

static void mock_response(connection_t *conn, const char *path, http_method_t method) {
    struct stat st;
    int root = conn->handler->mock;
    char options[1024] = "", extra[1100] = "";
    struct stat body;
    int fixture = open_asset(root, path, ".json", &body);
    char parameter[272];
    if (fixture < 0 && errno == ENOENT) {
        const char *leaf = strrchr(path, '/');
        if (leaf && leaf[1]) {
            snprintf(parameter, sizeof(parameter), "%.*s/[id]", (int)(leaf-path), path);
            path = parameter;
            fixture = open_asset(root, path, ".json", &body);
        }
    }
    if (fixture < 0) { send_error_response(conn, 404, "Not Found"); return; }
    int fd = open_asset(root, path, ".conf", &st);
    int status = 200;
    static const char *const methods[] = {
        [HTTP_GET] = "GET", [HTTP_POST] = "POST", [HTTP_PUT] = "PUT",
        [HTTP_PATCH] = "PATCH", [HTTP_DELETE] = "DELETE"
    };
    http_method_t expected = HTTP_GET;
    bool valid = true, method_seen = false;
    if (fd >= 0) {
        ssize_t n = read(fd, options, sizeof(options)-1);
        close(fd);
        if (n < 0 || n != st.st_size || memchr(options, 0, (size_t)n)) valid = false;
        char *line, *p = options;
        while ((line = strsep(&p, "\n"))) {
            if (!*line) continue;
            char junk;
            unsigned delay;
            int consumed = 0;
            if (!strncmp(line, "method=", 7) && !method_seen) {
                method_seen = true;
                expected = HTTP_UNSUPPORTED;
                for (unsigned i = 0; i < sizeof(methods)/sizeof(methods[0]); i++)
                    if (methods[i] && !strcmp(line + 7, methods[i])) expected = (http_method_t)i;
                if (expected == HTTP_UNSUPPORTED) valid = false;
            } else if (sscanf(line, "status=%3d%c", &status, &junk) == 1) {
                if (status < 200 || status > 599 || (status >= 204 && status <= 206) || status == 304)
                    valid = false;
            } else if (sscanf(line, "delay=%5ums%n", &delay, &consumed) == 1 &&
                       consumed && !line[consumed] && delay <= 60000) conn->delay = delay;
            else if (!strncasecmp(line, "X-", 2) && valid_header(line) &&
                     strlen(extra) + strlen(line) + 2 < sizeof(extra)) {
                strcat(extra, line);
                strcat(extra, "\r\n");
            } else valid = false;
        }
    } else if (errno != ENOENT) valid = false;
    if (!valid) {
        close(fixture);
        send_error_response(conn, 500, "Invalid Mock Configuration");
        return;
    }
    if (method != expected && !(method == HTTP_HEAD && expected == HTTP_GET)) {
        close(fixture);
        char allow[40];
        snprintf(allow, sizeof(allow), "Allow: %s\r\n", expected == HTTP_GET ? "GET, HEAD" : methods[expected]);
        response(conn, 405, allow,
                 "text/plain", "Method Not Allowed", 18);
        return;
    }
    conn->file_fd = fixture;
    conn->file_end = conn->head ? 0 : body.st_size;
    response(conn, status, extra, "application/json", NULL, body.st_size);
}

static void live_html(connection_t *conn, size_t size) {
    char version[64], tag[160];
    live_version(version);
    int n = snprintf(tag, sizeof(tag),
        "<script src=\"/__zircon/live.js\" data-version=\"%s\"></script>", version);
    char *data = malloc(size + n);
    if (!data) return;
    size_t offset = 0;
    while (!conn->head && offset < size) {
        ssize_t count = pread(conn->file_fd, data + offset, size - offset, offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { free(data); return; }
        offset += count;
    }
    memcpy(data + size, tag, n);
    memory_response(conn, 200, "text/html", data, size + n);
    free(data);
}

/* ── HTTP Request Processing ──────────────────────────────────── */

// Unlike http_header, this also finds a field with a value of any length.
static bool has_field(const char *request, const char *name) {
    size_t n = strlen(name);
    const char *line = strstr(request, "\r\n");
    while (line) {
        line += 2;
        const char *end = strstr(line, "\r\n");
        if (!end || end == line) break;
        if ((size_t)(end - line) > n && line[n] == ':' && !strncasecmp(line, name, n)) return true;
        line = end;
    }
    return false;
}

static void process_request(connection_t *conn, size_t header_size) {
    http_request_t req;

    if (!http_parse_request(conn->read_buf, conn->read_len, &req)) {
        conn->keep_alive = false;
        send_error_response(conn, 400, "Bad Request");
        return;
    }

    conn->head = req.method == HTTP_HEAD;
    char value[1024], host[320];
    bool http11 = !strcmp(req.version, "HTTP/1.1");
    size_t request_length;
    if (!http_validate_fields(conn->read_buf, http11, &conn->keep_alive, host, &request_length)) {
        conn->keep_alive = false;
        send_error_response(conn, 400, "Bad Request");
        return;
    }
    if (request_length) {
        bool writable = req.method == HTTP_POST || req.method == HTTP_PUT ||
                        req.method == HTTP_PATCH || req.method == HTTP_DELETE;
        if (!writable || !*conn->handler->config.mock || strncmp(req.path, "/api/", 5)) {
            conn->keep_alive = false;
            send_error_response(conn, 400, "Bad Request");
            return;
        }
        if (request_length > conn->read_buf_size - header_size) {
            conn->keep_alive = false;
            send_error_response(conn, 413, "Request Entity Too Large");
            return;
        }
        if (http_header(conn->read_buf, "Expect", value, sizeof(value))) {
            conn->keep_alive = false;
            send_error_response(conn, 417, "Expectation Failed");
            return;
        }
        // Mock bodies are consumed without interpretation or persistence.
        conn->needed = header_size + request_length;
        if (conn->read_len < conn->needed) return;
        conn->read_buf[header_size] = 0;
    }
    if (!http11 || conn->read_len != header_size + request_length) conn->keep_alive = false;

    char query[256] = "";
    const char *question = strchr(req.path, '?');
    if (question) strcpy(query, question);
    req.path[strcspn(req.path, "?")] = 0;
    const char *path = !strcmp(req.path, "/") ? "/index.html" : req.path;
    const server_config_t *cfg = &conn->handler->config;
    if (cfg->site_count) {
        for (unsigned i = 0; i < cfg->site_count; i++) {
            const site_config_t *site = &cfg->sites[i];
            bool match = !strcasecmp(host, site->host);
            if (match || !strcasecmp(cfg->default_site, site->host)) {
                conn->site = site;
                conn->root_fd = conn->handler->roots[i];
                if (match) break;
            }
        }
        if (!conn->site) {
            send_error_response(conn, 421, "Misdirected Request");
            return;
        }
    }
    const site_config_t *site = conn->site;
    bool spa = site ? site->spa : cfg->spa;
    bool clean_urls = site ? site->clean_urls : cfg->clean_urls;
    bool immutable = site ? site->immutable : cfg->immutable;
    if (cfg->inspect || (cfg->agent && cfg->json_log)) {
        strcpy(conn->path, req.path);
        conn->method = req.method;
    }
    if (*path != '/' || strstr(path, "..") || strstr(path, "//") ||
        strchr(path, '\\') || strstr(path, "/.")) {
        send_error_response(conn, 403, "Forbidden");
        return;
    }
    if (!rate_limiter_check(conn->handler->rate_limiter, conn->client_ip)) {
        conn->keep_alive = false;
        send_error_response(conn, 429, "Too Many Requests");
        return;
    }
    char cors[1024];
    bool allowed = cors_response(site ? &site->cors : &cfg->cors, conn->read_buf,
                                 req.method == HTTP_OPTIONS ? NULL : conn->head ? "HEAD" : "GET", cors);
    if (req.method == HTTP_OPTIONS) {
        if (allowed)
            response(conn, 200, cors, "text/plain", "", 0);
        else send_error_response(conn, 403, "Forbidden");
        return;
    }
    if (*cfg->mock && !strncmp(path, "/api/", 5)) {
        mock_response(conn, path + 4, req.method);
        return;
    }
    if (req.method != HTTP_GET && !conn->head) {
        conn->keep_alive = false;
        send_error_response(conn, 405, "Method Not Allowed");
        return;
    }
    const rules_t *rules = conn->handler->rules[site ? site - cfg->sites : 0];
    bool health_path = cfg->health && (!strcmp(path, "/healthz") || !strcmp(path, "/readyz"));
    if (rules && !(cfg->agent && health_path)) {
        char location[1024], extra[1050];
        int code = rules_redirect(rules, req.path, query, location);
        if (code < 0) { send_error_response(conn, 400, "Bad Request"); return; }
        if (code) {
            snprintf(extra, sizeof(extra), "Location: %s\r\n", location);
            response(conn, code, extra, "text/plain", "", 0);
            return;
        }
    }
    if (health_path) {
        struct stat root;
        bool ready = !strcmp(path, "/healthz") ||
            (!fstat(conn->root_fd, &root) && root.st_nlink && !faccessat(conn->root_fd, ".", R_OK | X_OK, 0));
        memory_response(conn, ready ? 200 : 503, "text/plain", ready ? "ok\n" : "unavailable\n", ready ? 3 : 12);
        return;
    }
    if (cfg->metrics && !strcmp(path, "/metrics")) {
        // A local reverse proxy makes each remote client look like loopback.
        if ((strcmp(conn->client_ip, "::1") && strcmp(conn->client_ip, "127.0.0.1")) ||
            has_field(conn->read_buf, "X-Forwarded-For") || has_field(conn->read_buf, "Forwarded") ||
            has_field(conn->read_buf, "Via") || has_field(conn->read_buf, "X-Real-IP") ||
            has_field(conn->read_buf, "X-Forwarded-Host") || has_field(conn->read_buf, "X-Forwarded-Proto")) {
            send_error_response(conn, 403, "Forbidden");
            return;
        }
        char out[4096];
        metrics_render(out);
        memory_response(conn, 200, "text/plain; version=0.0.4", out, strlen(out));
        return;
    }
    if (cfg->live && !strcmp(path, "/__zircon/live.js")) {
        memory_response(conn, 200, "application/javascript", live_script, strlen(live_script));
        return;
    }
    if (cfg->live && !strcmp(path, "/__zircon/version")) {
        char version[64];
        live_version(version);
        memory_response(conn, 200, "text/plain", version, strlen(version));
        return;
    }
    const char *leaf = strrchr(path, '/');
    bool directory = leaf && !leaf[1];
    bool route = directory || (leaf && !strchr(leaf, '.') && (clean_urls || spa));
    if (!route && !is_allowed_file_type(path)) {
        send_error_response(conn, 403, "Forbidden");
        return;
    }
    int root = conn->root_fd;
    struct stat st;
    char html[sizeof(req.path) + sizeof("index.html")];
    bool clean = route && clean_urls && leaf[1];
    if (directory || clean) {
        snprintf(html, sizeof(html), "%s%s", path, directory ? "index.html" : ".html");
        path = html;
    } else if (route && spa) {
        path = "/index.html";
    } else if (route) {
        send_error_response(conn, 404, "Not Found");
        return;
    }
    conn->file_fd = open_static(&conn->handler->cache, root, path, &st);
    if (conn->file_fd < 0 && errno == ENOENT && clean) {
        // Canonicalize directory URLs so browsers resolve relative assets correctly.
        int index_fd = open_asset(root, req.path, "/index.html", &st);
        if (index_fd >= 0) {
            close(index_fd);
            char extra[sizeof(req.path) + sizeof(query) + 16];
            snprintf(extra, sizeof(extra), "Location: %s/%s\r\n", req.path, query);
            response(conn, 307, extra, "text/plain", "", 0);
            return;
        }
    }
    if (conn->file_fd < 0 && errno == ENOENT && (directory || clean) && spa) {
        path = "/index.html";
        conn->file_fd = open_static(&conn->handler->cache, root, path, &st);
    }
    if (conn->file_fd < 0) {
        if (errno == EMFILE || errno == ENFILE || errno == EIO)
            send_error_response(conn, 500, "Internal Server Error");
        else
            send_error_response(conn, 404, "Not Found");
        return;
    }
    if (cfg->live && st.st_size <= 2 * 1024 * 1024 &&
        !strcmp(http_get_mime_type(path), "text/html")) {
        live_html(conn, st.st_size);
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
            if (fd >= 0 && asset_fresh(&variant, &st)) {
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
    const char *cache = status == 416 ? "no-store" : "no-cache";
    if (status != 416 && immutable && fingerprinted(path))
        cache = "public, max-age=31536000, immutable";
    char headers[6144], custom[2048];
    if (!rules_headers(rules, req.path, custom, &cache)) return;
    if (status == 416) cache = "no-store";
    int n = snprintf(headers, sizeof(headers),
        "HTTP/1.1 %d %s\r\n%s%s%sAccept-Ranges: bytes\r\nVary: Accept-Encoding\r\n"
        "ETag: %s\r\nLast-Modified: %s\r\nCache-Control: %s\r\nConnection: %s\r\n",
        status, reason, content, encoding, range, etag, date,
        cache, conn->keep_alive ? "keep-alive" : "close");
    if (n < 0 || (size_t)n + strlen(cors) + strlen(custom) + 512 >= sizeof(headers)) return;
    strcat(headers, cors);
    strcat(headers, custom);
    add_security_headers(headers + n, sizeof(headers) - n);
    strcat(headers, "\r\n");
    conn->write_len = strlen(headers);
    if (conn->write_len <= conn->read_buf_size && !cfg->inspect) {
        // Request fields are consumed. Keep the input intact only for the inspector.
        conn->write_buf = conn->read_buf;
        memcpy(conn->write_buf, headers, conn->write_len + 1);
    } else {
        conn->write_buf = strdup(headers);
        if (!conn->write_buf) return;
    }
    conn->status = status;
    conn->mime = http_get_mime_type(path);
    conn->cache = cache;
    conn->coding = !*encoding ? "identity" : strstr(encoding, "gzip") ? "gzip" : "br";
    conn->body_bytes = conn->head || status == 304 ? 0 : end - start;
    conn->file_offset = start;
    conn->file_end = conn->head || status == 304 ? 0 : end;
    conn->state = CONN_STATE_SENDING_HEADERS;
}

/* ── Connection I/O Handlers ──────────────────────────────────── */

static void close_connection(connection_handler_t *handler,
                             event_loop_t *loop, connection_t *conn) {
    socket_t fd = conn->fd;

    event_loop_remove(loop, fd);

    if (conn->close_cb) {
        conn->close_cb(fd, conn->close_cb_userdata);
    }

    if (handler->config.metrics) metrics_connection(false, handler->active == 1);
    connection_destroy(conn);
    close(fd);
    handler->active--;
    handler->connections[fd] = NULL;
    while (handler->top > 0 && !handler->connections[handler->top - 1]) handler->top--;
}

static const char *request_method(const connection_t *conn) {
    static const char *const methods[] = {
        [HTTP_GET] = "GET", [HTTP_HEAD] = "HEAD", [HTTP_POST] = "POST",
        [HTTP_PUT] = "PUT", [HTTP_PATCH] = "PATCH", [HTTP_DELETE] = "DELETE",
        [HTTP_OPTIONS] = "OPTIONS", [HTTP_UNSUPPORTED] = "?"
    };
    return *conn->path ? methods[conn->method] : "?";
}

static void agent_log(const connection_t *conn, double ms) {
    // The parser limits request targets to printable ASCII. The query
    // has already been removed. Never emit arbitrary header values.
    char escaped[2 * sizeof(conn->path)], *out = escaped;
    for (const char *p = conn->path; *p; p++) {
        if (*p == '"' || *p == '\\') *out++ = '\\';
        *out++ = *p;
    }
    *out = 0;
    fprintf(stderr, "{\"method\":\"%s\",\"path\":\"%s\",\"status\":%d,\"bytes\":%zu,"
                    "\"mime\":\"%s\",\"encoding\":\"%s\",\"reused\":%s,\"duration_ms\":%.3f}\n",
            request_method(conn), escaped, conn->status, conn->body_bytes,
            conn->mime ? conn->mime : "", conn->coding ? conn->coding : "identity",
            conn->served ? "true" : "false", ms);
}

static void observe(connection_t *conn) {
    bool log = conn->handler->config.json_log || (conn->site && conn->site->json_log);
    if (log || conn->handler->config.inspect || conn->handler->config.metrics) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        double ms = (now.tv_sec - conn->started.tv_sec) * 1000.0 +
                    (now.tv_nsec - conn->started.tv_nsec) / 1000000.0;
        if (conn->handler->config.inspect) {
            char line[1280], range[128] = "";
            const char *method = request_method(conn);
            char raw[128];
            if (http_header(conn->read_buf, "Range", raw, sizeof(raw)) &&
                strspn(raw, "bytes=0123456789,- ") == strlen(raw))
                strcpy(range, raw);
            snprintf(line, sizeof(line), "%s %s  %d  %.2fms  %zuB  %s  %s  %s  "
                     "Content-Type=%s Content-Encoding=%s Cache-Control=%s%s%s",
                     method, conn->path, conn->status, ms, conn->body_bytes, conn->client_ip,
                     conn->served ? "reused" : "new", conn->status == 304 ? "validated" : "response",
                     conn->mime, conn->coding ? conn->coding : "identity", conn->cache,
                     *range ? " Range=" : "", range);
            inspector_log(line);
        }
        if (conn->handler->config.metrics)
            metrics_record(conn->status, conn->body_bytes, ms, conn->coding);
        if (log && conn->handler->config.agent) agent_log(conn, ms);
        else if (log)
            fprintf(stderr, "{\"site\":\"%s\",\"time\":%lld,\"status\":%d,\"duration_ms\":%.3f}\n",
                conn->site ? conn->site->host : "", (long long)time(NULL), conn->status, ms);
    }
}

#ifdef ZIRCON_TLS
bool stream_prepare(connection_handler_t *handler, const char *ip, const char *request,
                    stream_response_t *result) {
    size_t n = strlen(request);
    if (n > handler->config.max_request_size) return false;
    connection_t *conn = connection_create(-1, handler, ip, NULL, NULL);
    if (!conn) return false;
    clock_gettime(CLOCK_MONOTONIC, &conn->started);
    memcpy(conn->read_buf, request, n + 1);
    conn->read_len = n;
    process_request(conn, n);
    if (!conn->write_buf) { connection_destroy(conn); return false; }
    *result = (stream_response_t){conn->write_buf, conn->write_len, conn->file_fd,
                                  conn->file_offset, conn->file_end, conn};
    return true;
}

void stream_release(stream_response_t *result, bool complete) {
    if (!result->request) return;
    if (complete) observe(result->request);
    connection_destroy(result->request);
}
#endif

static void finish_response(connection_t *conn, event_loop_t *loop) {
    observe(conn);
    conn->served++;
    if (conn->keep_alive && event_loop_modify(loop, conn->fd, EVENT_READ) == ZIRCON_OK)
        connection_reset(conn);
    else
        close_connection(conn->handler, loop, conn);
}

static uint64_t monotonic_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void delay_write(connection_t *conn, event_loop_t *loop, unsigned ms) {
    conn->resume_ms = monotonic_ms() + ms;
    if (!conn->handler->earliest || conn->resume_ms < conn->handler->earliest)
        conn->handler->earliest = conn->resume_ms;
    if (event_loop_modify(loop, conn->fd, EVENT_NONE) < 0)
        close_connection(conn->handler, loop, conn);
}

static void on_connection_event(event_loop_t *loop, socket_t fd,
                                 event_flags_t events, void *userdata) {
    connection_handler_t *handler = userdata;
    connection_t *conn = handler->connections[fd];

    if (!conn) return;

    conn->last_activity = time(NULL);

    if ((events & EVENT_ERROR) || ((events & EVENT_HANGUP) && !(events & (EVENT_READ | EVENT_WRITE)))) {
        close_connection(handler, loop, conn);
        return;
    }

#ifdef ZIRCON_TLS
    int tls_rc = 0;
    bool fresh = false;
    if (conn->ssl) {
        ERR_clear_error();
        if (!conn->handshake) {
            int rc = SSL_accept(conn->ssl);
            if (rc != 1) {
                int error = SSL_get_error(conn->ssl, rc);
                if ((error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE) ||
                    event_loop_modify(loop, fd, error == SSL_ERROR_WANT_READ ? EVENT_READ : EVENT_WRITE) < 0)
                    close_connection(handler, loop, conn);
                return;
            }
            conn->handshake = true;
            fresh = true;
            const unsigned char *selected;
            unsigned int len;
            SSL_get0_alpn_selected(conn->ssl, &selected, &len);
            if (len == 2 && !memcmp(selected, "h2", 2)) {
                conn->h2 = h2_create(conn->ssl, handler, conn->client_ip,
                                     (uint64_t)handler->config.connection_timeout * 1000);
                if (!conn->h2) { close_connection(handler, loop, conn); return; }
            }
            events = EVENT_READ;
        }
        if (conn->h2) {
            event_flags_t interest = h2_step(conn->h2, events);
            if (interest == EVENT_ERROR || event_loop_modify(loop, fd, interest) < 0)
                close_connection(handler, loop, conn);
            return;
        }
        events = conn->state == CONN_STATE_READING ? EVENT_READ : EVENT_WRITE;
    }
#endif
    if ((events & EVENT_READ) && conn->state == CONN_STATE_READING) {
        if (!conn->read_len && (handler->config.json_log || handler->config.inspect || handler->config.metrics || handler->config.site_count)) clock_gettime(CLOCK_MONOTONIC, &conn->started);
        size_t remaining = conn->read_buf_size - conn->read_len;

        ssize_t n;
#ifdef ZIRCON_TLS
        if (conn->ssl) {
            n = SSL_read(conn->ssl, conn->read_buf + conn->read_len, (int)remaining);
            if (n <= 0) {
                // A partial TLS record starts the request deadline. The read that
                // follows the handshake can find no data at all.
                if (!conn->receiving && !fresh) {
                    conn->receiving = true;
                    conn->deadline_start = monotonic_ms();
                }
                tls_rc = (int)n;
                goto tls_retry;
            }
        } else
#endif
        n = read(fd, conn->read_buf + conn->read_len, remaining);

        if (n <= 0) {
            if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) return;
            close_connection(handler, loop, conn);
            return;
        }

        // Slow senders refresh last_activity. Measure the whole request from its first byte.
        uint64_t arrived = monotonic_ms();
        if (!conn->receiving) {
            conn->receiving = true;
            conn->deadline_start = arrived;
        }
        // The periodic check can run after the last bytes arrive.
        if (arrived - conn->deadline_start > (uint64_t)handler->config.connection_timeout * 1000) {
            close_connection(handler, loop, conn);
            return;
        }
        conn->read_len += n;
        conn->read_buf[conn->read_len] = '\0';

        if (conn->read_len < conn->needed) return;
        char *end = strstr(conn->read_buf, "\r\n\r\n");
        if (end || conn->read_len == conn->read_buf_size) {
            if (!end) {
                conn->keep_alive = false;
                send_error_response(conn, 413, "Request Entity Too Large");
            } else {
                process_request(conn, (size_t)(end + 4 - conn->read_buf));
                if (conn->read_len < conn->needed) return;
            }

            if ((handler->config.latency_ms || conn->delay) && conn->state == CONN_STATE_SENDING_HEADERS) {
                delay_write(conn, loop, handler->config.latency_ms + conn->delay);
                return;
            }
            if (conn->state != CONN_STATE_SENDING_HEADERS || event_loop_modify(loop, fd, EVENT_WRITE) < 0) {
                close_connection(handler, loop, conn);
                return;
            }
        }
    }

    if ((events & EVENT_WRITE) && conn->state == CONN_STATE_SENDING_HEADERS) {
        size_t remaining = conn->write_len - conn->write_offset;
        ssize_t n;
#ifdef ZIRCON_TLS
        if (conn->ssl) {
            n = SSL_write(conn->ssl, conn->write_buf + conn->write_offset, (int)remaining);
            if (n <= 0) { tls_rc = (int)n; goto tls_retry; }
        } else
#endif
        n = write(fd, conn->write_buf + conn->write_offset, remaining);

        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) return;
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
        unsigned rate = conn->site && conn->site->bytes_per_ms ? conn->site->bytes_per_ms : handler->config.bytes_per_ms;
        size_t chunk = rate ? rate * 20 : 65536;
        size_t to_send = remaining > chunk ? chunk : remaining;
        size_t sent = 0;

        sendfile_result_t result;
#ifdef ZIRCON_TLS
        if (conn->ssl) {
            if (!conn->block) conn->block = malloc(16384);
            if (!conn->block) { close_connection(handler, loop, conn); return; }
            if (!conn->pending) {
                conn->pending = (int)pread(conn->file_fd, conn->block, to_send > 16384 ? 16384 : to_send, conn->file_offset);
                if (conn->pending <= 0) { close_connection(handler, loop, conn); return; }
            }
            tls_rc = SSL_write(conn->ssl, conn->block, conn->pending);
            if (tls_rc <= 0) goto tls_retry;
            conn->pending = 0;
            sent = (size_t)tls_rc;
            conn->file_offset += tls_rc;
            result = SENDFILE_OK;
        } else
#endif
        result = platform_sendfile(fd, conn->file_fd,
                                                      &conn->file_offset, to_send, &sent);

        if (result == SENDFILE_ERROR || (result == SENDFILE_OK && !sent)) {
            close_connection(handler, loop, conn);
            return;
        }

        if ((size_t)conn->file_offset >= conn->file_end)
            finish_response(conn, loop);
        else if (rate && sent)
            delay_write(conn, loop, (sent + rate - 1) / rate);
    }
#ifdef ZIRCON_TLS
    return;
tls_retry: {
        int error = SSL_get_error(conn->ssl, tls_rc);
        if ((error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE) ||
            event_loop_modify(loop, fd, error == SSL_ERROR_WANT_READ ? EVENT_READ : EVENT_WRITE) < 0)
            close_connection(handler, loop, conn);
    }
#endif
}

/* ── Public API ───────────────────────────────────────────────── */

connection_handler_t *connection_handler_create(const server_config_t *config,
                                                 rate_limiter_t *rate_limiter) {
    if (!config || !rate_limiter) return NULL;

    connection_handler_t *handler = calloc(1, sizeof(*handler));
    if (!handler) return NULL;

    handler->root_fd = open(config->root_dir[0] ? config->root_dir : "www", O_RDONLY | O_DIRECTORY);
    if (handler->root_fd < 0) { free(handler); return NULL; }
    handler->mock = -1;
    handler->config = *config;
    handler->cache.metrics = config->metrics;
    for (unsigned i = 0; i < MAX_SITES; i++) handler->roots[i] = -1;
    for (unsigned i = 0; i < config->site_count; i++) {
        handler->roots[i] = open(config->sites[i].root_dir, O_RDONLY | O_DIRECTORY);
        if (handler->roots[i] < 0) { connection_handler_destroy(handler); return NULL; }
    }
    for (unsigned i = 0; i < (config->site_count ? config->site_count : 1); i++) {
        if (!rules_load(config->site_count ? handler->roots[i] : handler->root_fd, &handler->rules[i])) {
            connection_handler_destroy(handler);
            return NULL;
        }
    }
    if (*config->mock) {
        handler->mock = open(config->mock, O_RDONLY | O_DIRECTORY);
        if (handler->mock < 0) { connection_handler_destroy(handler); return NULL; }
    }

    if (handler->config.max_request_size == 0) {
        handler->config.max_request_size = DEFAULT_READ_BUFFER_SIZE;
    }
    if (handler->config.connection_timeout == 0) {
        handler->config.connection_timeout = DEFAULT_CONNECTION_TIMEOUT;
    }

#ifdef ZIRCON_TLS
    if (*config->cert && !(handler->tls = tls_context(config))) {
        connection_handler_destroy(handler);
        return NULL;
    }
#endif
    if (config->metrics) metrics_worker(true);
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
            connection_destroy(handler->connections[fd]);
            close(fd);
        }
    }
    for (unsigned i = 0; i < MAX_SITES; i++) free(handler->rules[i]);
    asset_cache_close(&handler->cache);
    if (handler->mock >= 0) close(handler->mock);
    for (unsigned i = 0; i < handler->config.site_count; i++)
        if (handler->roots[i] >= 0) close(handler->roots[i]);
#ifdef ZIRCON_TLS
    SSL_CTX_free(handler->tls);
#endif
    if (handler->rate_limiter && handler->config.metrics) metrics_worker(false);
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

    if (zircon_set_nonblocking(client_fd) < 0) { close(client_fd); return; }

    // One remote client must not hold every descriptor. A local proxy is exempt.
    unsigned limit = handler->config.max_client_connections;
    if (limit && handler->active >= limit &&
        strcmp(client_ip, "127.0.0.1") && strcmp(client_ip, "::1")) {
        char key[INET6_ADDRSTRLEN];
        unsigned held = 0;
        if (strlen(client_ip) >= sizeof(key)) { close(client_fd); return; }
        rate_limit_key(client_ip, key);
        for (int i = 0; i < handler->top && held < limit; i++)
            if (handler->connections[i] && !strcmp(handler->connections[i]->client_key, key)) held++;
        if (held >= limit) { close(client_fd); return; }
    }

    // Separate header and sendfile writes can stall on delayed ACKs.
    if (handler->config.keep_alive) {
        int yes = 1;
        if (setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes)) < 0)
            perror("TCP_NODELAY");
    }

    connection_t *conn = connection_create(client_fd, handler, client_ip,
                                            close_cb, close_cb_userdata);
    if (!conn) {
        close(client_fd);
        return;
    }

#ifdef ZIRCON_TLS
    if (handler->tls && (!(conn->ssl = SSL_new(handler->tls)) || !SSL_set_fd(conn->ssl, client_fd))) {
        connection_destroy(conn);
        close(client_fd);
        return;
    }
#endif
    handler->active++;
    handler->connections[client_fd] = conn;
    if (client_fd >= handler->top) handler->top = client_fd + 1;
    if (handler->config.metrics) metrics_connection(true, handler->active == 1);

    if (event_loop_add(loop, client_fd, EVENT_READ, on_connection_event, handler) < 0)
        close_connection(handler, loop, conn);
}

int connection_handler_wait(connection_handler_t *handler, int limit) {
    if (!handler || !handler->earliest) return limit;
    uint64_t now = monotonic_ms();
    if (now >= handler->earliest) return 0;
    uint64_t wait = handler->earliest - now;
    return wait < (unsigned)limit ? (int)wait : limit;
}

void connection_handler_check_timeouts(connection_handler_t *handler,
                                       event_loop_t *loop) {
    if (!handler || handler->config.connection_timeout == 0) return;

    time_t now = time(NULL);
    bool check_idle = now != handler->last_timeout_check;
    uint64_t ms = handler->earliest ? monotonic_ms() : 0;
    if (!check_idle && (!handler->earliest || ms < handler->earliest)) return;
    handler->last_timeout_check = now;
    handler->earliest = 0;
    uint64_t clock = monotonic_ms(), allowed = (uint64_t)handler->config.connection_timeout * 1000;

    for (int i = 0; i < MAX_CONNECTIONS; i++) {
        connection_t *conn = handler->connections[i];
        if (!conn) continue;

        if (conn->resume_ms && ms >= conn->resume_ms) {
            conn->resume_ms = 0;
            conn->last_activity = now;
            if (event_loop_modify(loop, conn->fd, EVENT_WRITE) < 0)
                close_connection(handler, loop, conn);
            continue;
        }
        if (conn->resume_ms && (!handler->earliest || conn->resume_ms < handler->earliest))
            handler->earliest = conn->resume_ms;
        bool overdue = conn->state == CONN_STATE_READING && conn->receiving &&
                       clock - conn->deadline_start > allowed;
#ifdef ZIRCON_TLS
        if (conn->ssl && !conn->handshake && clock - conn->deadline_start > allowed) overdue = true;
        if (conn->h2 && h2_overdue(conn->h2)) overdue = true;
#endif
        if (check_idle && !conn->resume_ms &&
            (now - conn->last_activity > handler->config.connection_timeout || overdue)) {
            close_connection(handler, loop, conn);
        }
    }
}

unsigned connection_handler_busy(connection_handler_t *handler) {
    return handler ? handler->active : 0;
}

bool connection_handler_drain(connection_handler_t *handler, event_loop_t *loop) {
    if (!handler) return false;
    for (int i = 0; i < MAX_CONNECTIONS; i++) {
        connection_t *conn = handler->connections[i];
        if (!conn) continue;
        conn->keep_alive = false;
#ifdef ZIRCON_TLS
        if (conn->h2) {
            h2_drain(conn->h2);
            event_loop_modify(loop, conn->fd, EVENT_WRITE);
            continue;
        }
#endif
        if (conn->state == CONN_STATE_READING && !conn->read_len)
            close_connection(handler, loop, conn);
    }
    return handler->active != 0;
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
