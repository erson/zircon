#include <stdio.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "server.h"
#include "connection.h"
#include "platform/detect.h"
#include "platform/thread_pool.h"

void platform_detect_init(void);
void platform_print_info(void);
int platform_has_sendfile_support(void);
const char *platform_sendfile_method(void);
const char *platform_get_event_backend_name(void);
unsigned int platform_cpu_count(void);

static volatile sig_atomic_t g_shutdown = 0;
static thread_pool_t *g_pool = NULL;

/* Shared rate limiter across all workers (thread-safe) */
static rate_limiter_t *g_shared_rate_limiter = NULL;

static void get_timestamp_str(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

static void print_platform_info(void) {
    platform_detect_init();
    platform_print_info();
    printf("sendfile:     %s (%s)\n", 
           platform_has_sendfile_support() ? "yes" : "no",
           platform_sendfile_method());
    printf("\n");
}

static void print_usage(const char *prog) {
    printf("Usage: %s [OPTIONS]\n", prog);
    printf("Options:\n");
    printf("  init               Create zircon.conf in the current directory\n");
    printf("  check              Validate options and web root without listening\n");
    printf("  serve              Start the server (default)\n");
    printf("  --config FILE      Load config from FILE\n");
    printf("  --platform-info    Show platform capabilities\n");
    printf("  --workers N        Run with N worker threads (0=auto, default=single-threaded)\n");
    printf("  --port PORT        Listen on PORT (default: 8000)\n");
    printf("  --bind ADDR        Bind to ADDR (default: 127.0.0.1)\n");
    printf("  --root DIR         Serve files from DIR (default: www)\n");
    printf("  --timeout SEC      Connection timeout in seconds (default: 30)\n");
    printf("  --json-log         Write completed requests as JSON to stderr\n");
    printf("  --keep-alive       Enable HTTP Keep-Alive\n");
    printf("  --help             Show this help\n");
}

static bool parse_number(const char *value, int min, int max, int *out) {
    char *end;
    errno = 0;
    long number = strtol(value, &end, 10);
    if (errno || end == value || *end || number < min || number > max) return false;
    *out = (int)number;
    return true;
}

static bool set_option(server_config_t *cfg, const char *key, const char *value) {
    int n;
    if (!*value) return false;
    if (!strcmp(key, "port")) {
        if (!parse_number(value, 1, 65535, &n)) return false;
        cfg->port = n;
    } else if (!strcmp(key, "timeout")) {
        if (!parse_number(value, 1, 86400, &n)) return false;
        cfg->connection_timeout = n;
    } else if (!strcmp(key, "max_request_size")) {
        if (!parse_number(value, 256, 1048576, &n)) return false;
        cfg->max_request_size = n;
    } else if (!strcmp(key, "bind")) {
        struct in_addr addr;
        if (strlen(value) >= sizeof(cfg->bind_addr) || inet_pton(AF_INET, value, &addr) != 1) return false;
        strcpy(cfg->bind_addr, value);
    } else if (!strcmp(key, "root")) {
        if (strlen(value) >= sizeof(cfg->root_dir)) return false;
        strcpy(cfg->root_dir, value);
    } else if (!strcmp(key, "keep_alive")) {
        if (!strcmp(value, "true") || !strcmp(value, "1")) cfg->keep_alive = true;
        else if (!strcmp(value, "false") || !strcmp(value, "0")) cfg->keep_alive = false;
        else return false;
    } else return false;
    return true;
}

static bool load_config_file(const char *path, server_config_t *cfg) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return false; }
    char line[512];
    int number = 0;
    bool ok = true;
    while (fgets(line, sizeof(line), f)) {
        number++;
        if (!strchr(line, '\n') && !feof(f)) { ok = false; break; }
        char *key = line + strspn(line, " \t");
        if (*key == '#' || *key == '\n' || *key == '\r' || !*key) continue;
        char *eq = strchr(key, '=');
        if (!eq) { ok = false; break; }
        *eq++ = 0;
        char *value = eq + strspn(eq, " \t");
        size_t len = strlen(key);
        while (len && strchr(" \t", key[len-1])) key[--len] = 0;
        len = strlen(value);
        while (len && strchr(" \t\r\n", value[len-1])) value[--len] = 0;
        if (!set_option(cfg, key, value)) { ok = false; break; }
    }
    if (ferror(f)) ok = false;
    fclose(f);
    if (!ok) fprintf(stderr, "%s:%d: invalid configuration\n", path, number);
    return ok;
}

static void signal_handler(int sig) {
    (void)sig;
    g_shutdown = 1;
}

/* ── Multi-Threaded Worker Data ───────────────────────────────── */

typedef struct {
    server_config_t config;
    rate_limiter_t *rate_limiter;
} worker_context_t;

#define MAX_WORKERS 64
static connection_handler_t *g_worker_handlers[MAX_WORKERS];

static void on_worker_conn_closed(socket_t fd, void *userdata) {
    worker_t *worker = (worker_t *)userdata;
    (void)fd;
    worker_stat_connection_closed(worker);
}

static void on_worker_periodic(worker_t *worker, void *userdata) {
    (void)userdata;
    unsigned int wid = worker_get_id(worker);
    if (wid >= MAX_WORKERS) return;
    connection_handler_t *handler = g_worker_handlers[wid];
    if (handler) {
        event_loop_t *loop = worker_get_event_loop(worker);
        connection_handler_check_timeouts(handler, loop);
    }
}

static void on_worker_accept(worker_t *worker, socket_t client_fd,
                              struct sockaddr_in *client_addr, void *userdata) {
    worker_context_t *ctx = (worker_context_t *)userdata;

    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &client_addr->sin_addr, client_ip, sizeof(client_ip));

    event_loop_t *loop = worker_get_event_loop(worker);
    if (!loop) {
        close(client_fd);
        return;
    }

    /* Lazily create per-worker connection handler on first accept */
    unsigned int wid = worker_get_id(worker);
    if (wid >= MAX_WORKERS) {
        close(client_fd);
        return;
    }
    if (!g_worker_handlers[wid]) {
        g_worker_handlers[wid] = connection_handler_create(&ctx->config, ctx->rate_limiter);
        if (!g_worker_handlers[wid]) {
            close(client_fd);
            return;
        }
    }

    worker_stat_connection_accepted(worker);

    connection_handler_accept(g_worker_handlers[wid], loop, client_fd,
                              client_ip, on_worker_conn_closed, worker);

    worker_stat_request_processed(worker);
}

static int run_multi_threaded(server_config_t config, unsigned int num_workers) {
    char ts[32];
    get_timestamp_str(ts, sizeof(ts));
    printf("[%s] Multi-threaded mode: %u workers\n", ts, 
           num_workers == 0 ? platform_cpu_count() : num_workers);
    
    /* Create shared rate limiter (thread-safe, mutex-protected) */
    unsigned int per_sec = (config.max_requests + 59) / 60;
    if (per_sec == 0) per_sec = 1;

    rate_limit_config_t rate_config = {
        .requests_per_second = per_sec,
        .burst_size = config.max_requests,
        .window_seconds = 60
    };
    g_shared_rate_limiter = rate_limiter_create(&rate_config);
    if (!g_shared_rate_limiter) {
        get_timestamp_str(ts, sizeof(ts));
        fprintf(stderr, "[%s] Error: Failed to create rate limiter\n", ts);
        return 1;
    }

    /* Each worker lazily creates its own connection_handler via on_worker_accept */
    memset(g_worker_handlers, 0, sizeof(g_worker_handlers));

    /* Per-worker context (config + shared rate_limiter) */
    worker_context_t worker_ctx = {
        .config = config,
        .rate_limiter = g_shared_rate_limiter
    };

    /* Create thread pool */
    thread_pool_config_t pool_config = thread_pool_default_config();
    pool_config.num_workers = num_workers;
    pool_config.pin_to_cpu = true;
    pool_config.worker.port = config.port;
    pool_config.worker.bind_addr = config.bind_addr;
    pool_config.worker.backlog = 1024;
    pool_config.worker.max_connections = 10000;
    pool_config.worker.on_accept = on_worker_accept;
    pool_config.worker.on_periodic = on_worker_periodic;
    pool_config.worker.userdata = &worker_ctx;
    
    g_pool = thread_pool_create(&pool_config);
    if (!g_pool) {
        get_timestamp_str(ts, sizeof(ts));
        fprintf(stderr, "[%s] Error: Failed to create thread pool\n", ts);
        rate_limiter_destroy(g_shared_rate_limiter);
        g_shared_rate_limiter = NULL;
        return 1;
    }
    
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    if (thread_pool_start(g_pool) < 0) {
        get_timestamp_str(ts, sizeof(ts));
        fprintf(stderr, "[%s] Error: Failed to start thread pool\n", ts);
        thread_pool_destroy(g_pool);
        g_pool = NULL;
        rate_limiter_destroy(g_shared_rate_limiter);
        g_shared_rate_limiter = NULL;
        return 1;
    }
    
    printf("[%s] Server Configuration:\n", ts);
    printf("  Listening: http://%s:%d\n", config.bind_addr, config.port);
    printf("  Root:      %s\n", config.root_dir);
    printf("  Timeout:   %u seconds\n", config.connection_timeout);
    printf("  KeepAlive: %s\n", config.keep_alive ? "enabled" : "disabled");
    printf("  Workers:   %u (SO_REUSEPORT, per-worker connection pools)\n",
           thread_pool_num_workers(g_pool));
    printf("\n");
    printf("[%s] Server running on http://%s:%d (multi-threaded)\n",
           ts, config.bind_addr, config.port);
    
    /* Main thread: monitor stats */
    while (!g_shutdown) {
        sleep(1);
        
        worker_stats_t stats;
        thread_pool_get_stats(g_pool, &stats);
        
        static uint64_t last_requests = 0;
        uint64_t rps = stats.requests_processed - last_requests;
        last_requests = stats.requests_processed;
        
        if (rps > 0) {
            get_timestamp_str(ts, sizeof(ts));
            printf("[%s] Stats: %llu active, %llu total, %llu req/s\n",
                   ts,
                   (unsigned long long)stats.connections_active,
                   (unsigned long long)stats.connections_accepted,
                   (unsigned long long)rps);
        }
    }
    
    get_timestamp_str(ts, sizeof(ts));
    printf("\n[%s] Shutting down...\n", ts);
    
    thread_pool_destroy(g_pool);
    g_pool = NULL;
    
    /* Destroy per-worker connection handlers (workers joined, safe to access) */
    for (unsigned int i = 0; i < MAX_WORKERS; i++) {
        if (g_worker_handlers[i]) {
            connection_handler_destroy(g_worker_handlers[i]);
            g_worker_handlers[i] = NULL;
        }
    }
    
    rate_limiter_destroy(g_shared_rate_limiter);
    g_shared_rate_limiter = NULL;
    
    return 0;
}

static int run_single_threaded(server_config_t config) {
    char ts[32];
    get_timestamp_str(ts, sizeof(ts));
    
    printf("[%s] Server Configuration:\n", ts);
    printf("  Listening: http://%s:%d\n", config.bind_addr, config.port);
    printf("  Root:      %s\n", config.root_dir);
    printf("  Timeout:   %u seconds\n", config.connection_timeout);
    printf("  KeepAlive: %s\n", config.keep_alive ? "enabled" : "disabled");
    printf("\n");

    server_t *server = server_create(&config);
    if (!server) {
        get_timestamp_str(ts, sizeof(ts));
        fprintf(stderr, "[%s] Error: Failed to create server\n", ts);
        return 1;
    }

    if (!server_run(server)) {
        get_timestamp_str(ts, sizeof(ts));
        fprintf(stderr, "[%s] Error: Failed to run server\n", ts);
        server_destroy(server);
        return 1;
    }

    server_destroy(server);
    get_timestamp_str(ts, sizeof(ts));
    printf("[%s] Server stopped\n", ts);
    return 0;
}

int main(int argc, char *argv[]) {
    server_config_t cfg = {
        .port = 8000, .bind_addr = "127.0.0.1", .root_dir = "www",
        .connection_timeout = 30, .max_requests = 100, .max_request_size = 8192
    };
    int workers = -1;
    if (argc == 2 && !strcmp(argv[1], "init")) {
        FILE *out = fopen("zircon.conf", "wx");
        if (!out) { perror("zircon.conf"); return 1; }
        int rc = fputs("bind = 127.0.0.1\nport = 8000\nroot = www\ntimeout = 30\n"
                       "max_request_size = 8192\nkeep_alive = false\n", out);
        if (fclose(out) || rc < 0) { perror("zircon.conf"); return 1; }
        puts("Created zircon.conf. Use serve --config zircon.conf");
        return 0;
    }
    bool check = argc > 1 && !strcmp(argv[1], "check");
    int start = check || (argc > 1 && !strcmp(argv[1], "serve")) ? 2 : 1;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = start; i < argc; i++) {
            const char *arg = argv[i];
            if (!strcmp(arg, "--help")) { print_usage(argv[0]); return 0; }
            if (!strcmp(arg, "--platform-info")) { print_platform_info(); return 0; }
            if (!strcmp(arg, "--json-log")) { cfg.json_log = true; continue; }
            if (!strcmp(arg, "--keep-alive")) {
                if (pass) cfg.keep_alive = true;
                continue;
            }
            if (strncmp(arg, "--", 2) || ++i == argc) goto invalid;
            if (!strcmp(arg, "--config")) {
                if (!pass && !load_config_file(argv[i], &cfg)) return 1;
            } else if (pass) {
                if (!strcmp(arg, "--workers")) {
                    if (!parse_number(argv[i], 0, MAX_WORKERS, &workers)) goto invalid;
                } else if (!set_option(&cfg, arg + 2, argv[i])) goto invalid;
            }
        }
    }
    struct stat st;
    if (stat(cfg.root_dir, &st) || !S_ISDIR(st.st_mode) || access(cfg.root_dir, R_OK | X_OK)) {
        fprintf(stderr, "Invalid web root: %s\n", cfg.root_dir);
        return 1;
    }
    if (check) {
        printf("OK http://%s:%u root=%s timeout=%u max_request_size=%u keep_alive=%d\n",
               cfg.bind_addr, cfg.port, cfg.root_dir, cfg.connection_timeout,
               cfg.max_request_size, cfg.keep_alive);
        return 0;
    }
    signal(SIGPIPE, SIG_IGN);
    return workers < 0 ? run_single_threaded(cfg) : run_multi_threaded(cfg, workers);
invalid:
    fprintf(stderr, "Invalid option or value. See --help\n");
    return 1;
}
