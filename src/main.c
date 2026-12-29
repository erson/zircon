#include <stdio.h>
#include <limits.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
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
#include "version.h"
#include "connection.h"
#include "inspector.h"
#include "control.h"
#include "agent.h"
#include <poll.h>
#include "listener.h"
#include "live.h"
#include "metrics.h"
#include "rules.h"
#ifdef ZIRCON_TLS
#include "tls.h"
#endif
#include <fcntl.h>
#include <strings.h>
#include "platform/detect.h"
#include "platform/sendfile.h"
#include "platform/thread_pool.h"

static volatile sig_atomic_t g_reload;
static volatile sig_atomic_t g_shutdown = 0;
static void get_timestamp_str(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

static void print_platform_info(void) {
    platform_print_info();
    printf("sendfile:     %s (%s)\n", 
           platform_has_sendfile_support() ? "yes" : "no",
           platform_sendfile_method());
    printf("\n");
}

static void print_usage(const char *prog) {
    printf("Zircon " ZIRCON_VERSION " — Preview, inspect and package websites from your terminal.\n\n");
    printf("Usage: %s [serve|check] [DIR] [OPTIONS]\n", prog);
    puts("Commands:");
    puts("  --about            Show the Zircon crystal and project story");
    puts("  --version          Print the installed version");
    puts("  preview [PROJECT]  Open the built site with live reload");
    puts("  setup CLIENT       Add project MCP configuration (see setup --help)");
    puts("  worktrees          Preview built Git branches side by side");
    puts("  record, replay     Record or replay static requests by file number");
    puts("  share              Share a site temporarily over HTTPS on a private LAN");
    printf("  snapshot create|list|info|diff|prune [--root DIR]\n  rollback VERSION [--root DIR] [--dry-run]\n");
    printf("  mcp DIR            Start the MCP server on standard input and output\n");
    printf("  agent DIR          Start a loopback preview and report the URL as JSON\n");
    printf("  agent --check DIR  Check the agent options and site without starting a server\n");
    printf("  agent --describe   Show the agent protocol and defaults as JSON\n");
    printf("  reload [PID]       Reload the server for this directory or specify its PID\n");
    printf("  bench DIR          Measure local performance and check each response\n");
    printf("  doctor DIR         Check site quality. Use --report for HTML and JSON\n");
    puts("  optimize DIR       Precompress site files with gzip and optional Brotli");
    printf("  pack DIR -o FILE   Build a standalone site (see pack --help for targets)\n");
    printf("  init               Create zircon.conf in the current directory\n");
    printf("  check              Check the options and site without starting a server\n");
    printf("  serve              Start the server (default)\n");
    printf("Server options:\n");
    printf("  --config FILE      Load config from FILE\n");
    printf("  --platform-info    Show platform capabilities\n");
    printf("  --workers N        Run with N worker threads (0=auto, default=single-threaded)\n");
    printf("  --min-workers N --max-workers N   Scale with active connections\n");
    printf("  --port PORT        Listen on PORT or auto (default: 8000)\n");
    printf("  --bind ADDR        Bind to ADDR (default: 127.0.0.1)\n");
    printf("  --root DIR         Serve files from DIR (default: www)\n");
    printf("  --timeout SEC      Connection timeout in seconds (default: 30)\n");
    printf("  --spa              Fall back to index.html for extensionless routes\n");
    printf("  --clean-urls       Resolve /page as /page.html\n");
    printf("  --immutable        Cache fingerprinted JS and CSS for one year\n");
    printf("  --network PROFILE  Simulate 3g, 4g or off (default)\n");
    printf("  --domain NAME      Display a .localhost URL on loopback\n");
    printf("  --latency Nms      Initial response delay\n");
    printf("  --bandwidth Nkbps  File transfer limit (multiples of 8)\n");
    printf("  --open             Launch the default browser\n");
    printf("  --browser PROGRAM  Open using this executable\n");
    printf("  --open-path PATH   Open a local URL path\n");
    printf("  --qr               Print QR using qrencode\n");
    printf("  --live             Reload HTML and replace stylesheets\n");
    printf("  --inspect          Show requests without queries or credentials\n");
    printf("  --mock DIR         Serve JSON under /api/\n");
#ifdef ZIRCON_TLS
    printf("  --cert FILE --key FILE   Enable HTTPS with HTTP/2 and HTTP/1.1\n");
#endif
    printf("  --metrics          Expose loopback /metrics\n");
    printf("  --health           Expose /healthz and /readyz\n");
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
    if (!strcmp(key, "root") || !strcmp(key, "spa") || !strcmp(key, "clean_urls") ||
        !strcmp(key, "immutable") || !strncmp(key, "cors_", 5)) cfg->single_options = true;
    if (!strcmp(key, "port")) {
        if (!strcmp(value, "auto")) n = 0;
        else if (!parse_number(value, 1, 65535, &n)) return false;
        cfg->port = n;
        cfg->automatic_port = n == 0;
    } else if (!strcmp(key, "min-workers") || !strcmp(key, "max-workers")) {
        if (!parse_number(value, 1, 64, &n)) return false;
        if (!strcmp(key, "min-workers")) cfg->minimum = n;
        else cfg->maximum = n;
    } else if (!strcmp(key, "latency") || !strcmp(key, "bandwidth")) {
        bool delay = !strcmp(key, "latency");
        size_t len = strspn(value, "0123456789");
        char digits[10];
        if (!len || len >= sizeof(digits) || strcmp(value + len, delay ? "ms" : "kbps")) return false;
        memcpy(digits, value, len);
        digits[len] = 0;
        if (!parse_number(digits, 0, delay ? 60000 : 10000000, &n)) return false;
        if (delay) cfg->latency_ms = n;
        else if (n % 8) return false;
        else cfg->bytes_per_ms = n / 8;
    } else if (!strcmp(key, "browser") || !strcmp(key, "open-path")) {
        if (strlen(value) >= sizeof(cfg->browser)) return false;
        if (!strcmp(key, "browser")) strcpy(cfg->browser, value);
        else {
            if (*value != '/' || value[1] == '/' || strpbrk(value, "\\\n\r ")) return false;
            strcpy(cfg->open_path, value);
        }
        cfg->open_browser = true;
    } else if (!strcmp(key, "domain")) {
        size_t len = strlen(value);
        if (len <= 10 || len >= sizeof(cfg->domain) || strcmp(value + len - 10, ".localhost") ||
            value[0] == '.' || strstr(value, "..") ||
            strspn(value, "abcdefghijklmnopqrstuvwxyz0123456789.-") != len) return false;
        strcpy(cfg->domain, value);
    } else if (!strcmp(key, "network")) {
        if (!strcmp(value, "3g")) {
            cfg->latency_ms = 300;
            cfg->bytes_per_ms = 100;
        } else if (!strcmp(value, "4g")) {
            cfg->latency_ms = 60;
            cfg->bytes_per_ms = 1000;
        } else if (!strcmp(value, "off")) {
            cfg->latency_ms = cfg->bytes_per_ms = 0;
        } else return false;
    } else if (!strcmp(key, "timeout")) {
        if (!parse_number(value, 1, 86400, &n)) return false;
        cfg->connection_timeout = n;
    } else if (!strcmp(key, "max_request_size")) {
        if (!parse_number(value, 256, 1048576, &n)) return false;
        cfg->max_request_size = n;
    } else if (!strcmp(key, "max_client_connections")) {
        if (!parse_number(value, 0, 10000, &n)) return false;
        cfg->max_client_connections = n;
    } else if (!strcmp(key, "bind")) {
        struct in6_addr addr;
        int family = strchr(value, ':') ? AF_INET6 : AF_INET;
        if (inet_pton(family, value, &addr) != 1 ||
            !inet_ntop(family, &addr, cfg->bind_addr, sizeof(cfg->bind_addr))) return false;
#ifdef ZIRCON_TLS
    } else if (!strcmp(key, "cert") || !strcmp(key, "key")) {
        if (strlen(value) >= sizeof(cfg->cert)) return false;
        strcpy(!strcmp(key, "cert") ? cfg->cert : cfg->key, value);
#endif
    } else if (!strcmp(key, "mock")) {
        if (strlen(value) >= sizeof(cfg->mock)) return false;
        strcpy(cfg->mock, value);
    } else if (!strcmp(key, "default_site")) {
        if (strlen(value) >= sizeof(cfg->default_site)) return false;
        strcpy(cfg->default_site, value);
    } else if (!strncmp(key, "cors_", 5) && strcmp(key, "cors_credentials")) {
        return cors_option(&cfg->cors, key, value);
    } else if (!strcmp(key, "root")) {
        if (strlen(value) >= sizeof(cfg->root_dir)) return false;
        strcpy(cfg->root_dir, value);
    } else {
        bool enabled;
        if (!strcmp(value, "true") || !strcmp(value, "1")) enabled = true;
        else if (!strcmp(value, "false") || !strcmp(value, "0")) enabled = false;
        else return false;
        if (!strcmp(key, "keep_alive")) cfg->keep_alive = enabled;
        else if (!strcmp(key, "json_log")) cfg->json_log = enabled;
        else if (!strcmp(key, "metrics")) cfg->metrics = enabled;
        else if (!strcmp(key, "health")) cfg->health = enabled;
        else if (!strcmp(key, "cors_credentials")) cfg->cors.credentials = enabled;
        else if (!strcmp(key, "spa")) cfg->spa = enabled;
        else if (!strcmp(key, "clean_urls")) cfg->clean_urls = enabled;
        else if (!strcmp(key, "immutable")) cfg->immutable = enabled;
        else return false;
    }
    return true;
}

static bool load_config_file(const char *path, server_config_t *cfg) {
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { perror(path); return false; }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "%s: expected a regular configuration file\n", path);
        close(fd);
        return false;
    }
    FILE *f = fdopen(fd, "r");
    if (!f) { perror(path); close(fd); return false; }
    char line[512];
    int number = 0;
    bool ok = true;
    site_config_t *site = NULL;
    server_config_t local = {0};
    while (fgets(line, sizeof(line), f)) {
        number++;
        if (!strchr(line, '\n') && !feof(f)) { ok = false; break; }
        char *key = line + strspn(line, " \t");
        if (*key == '#' || *key == '\n' || *key == '\r' || !*key) continue;
        if (!strncmp(key, "[site:", 6)) {
            char *host = key + 6;
            size_t n = strcspn(host, "]");
            if (!n || n >= sizeof(site->host) || host[n] != ']' ||
                host[n+1 + strspn(host+n+1, " \t\r\n")] || cfg->site_count >= MAX_SITES ||
                strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != n) {
                ok = false; break;
            }
            host[n] = 0;
            for (unsigned i = 0; i < cfg->site_count; i++)
                if (!strcasecmp(host, cfg->sites[i].host)) ok = false;
            if (!ok) break;
            site = &cfg->sites[cfg->site_count++];
            strcpy(site->host, host);
            memset(&local, 0, sizeof(local));
            continue;
        }
        char *eq = strchr(key, '=');
        if (!eq) { ok = false; break; }
        *eq++ = 0;
        char *value = eq + strspn(eq, " \t");
        size_t len = strlen(key);
        while (len && strchr(" \t", key[len-1])) key[--len] = 0;
        len = strlen(value);
        while (len && strchr(" \t\r\n", value[len-1])) value[--len] = 0;
        if (!site) {
            if (!set_option(cfg, key, value)) { ok = false; break; }
        } else {
            if ((strcmp(key, "root") && strcmp(key, "spa") && strcmp(key, "immutable") &&
                 strcmp(key, "clean_urls") && strcmp(key, "json_log") && strcmp(key, "bandwidth") &&
                 strncmp(key, "cors_", 5)) ||
                !set_option(&local, key, value)) { ok = false; break; }
            strcpy(site->root_dir, local.root_dir);
            site->cors = local.cors;
            site->spa = local.spa;
            site->immutable = local.immutable;
            site->json_log = local.json_log;
            site->clean_urls = local.clean_urls;
            site->bytes_per_ms = local.bytes_per_ms;
        }
    }
    if (ferror(f)) ok = false;
    fclose(f);
    if (!ok) fprintf(stderr, "%s:%d: invalid configuration\n", path, number);
    return ok;
}

static void signal_handler(int sig) {
    if (sig == SIGHUP) {
        g_reload = 1;
        return;
    }
    g_shutdown = 1;
}

#define MAX_WORKERS 64

typedef struct {
    server_config_t config;
    rate_limiter_t *limiter;
    connection_handler_t *handlers[MAX_WORKERS];
    thread_pool_t *pool;
} generation_t;

static bool prepare_worker(worker_t *worker, void *userdata) {
    generation_t *g = userdata;
    unsigned id = worker_get_id(worker);
    g->handlers[id] = connection_handler_create(&g->config, g->limiter);
    return g->handlers[id] != NULL;
}

static void on_worker_drain(worker_t *worker, void *userdata) {
    generation_t *g = userdata;
    unsigned id = worker_get_id(worker);
    connection_handler_t *handler = g->handlers[id];
    event_loop_t *loop = worker_get_event_loop(worker);
    if (!handler) return;
    connection_handler_drain(handler, loop);
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    while (connection_handler_busy(handler)) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec - start.tv_sec >= 6 || event_loop_run_once(loop, 10) < 0) break;
        connection_handler_check_timeouts(handler, loop);
    }
    connection_handler_close_all(handler, loop);
    connection_handler_destroy(handler);
    g->handlers[id] = NULL;
}

static int on_worker_periodic(worker_t *worker, void *userdata) {
    generation_t *g = userdata;
    connection_handler_t *handler = g->handlers[worker_get_id(worker)];
    connection_handler_check_timeouts(handler, worker_get_event_loop(worker));
    worker_set_active(worker, connection_handler_busy(handler));
    return connection_handler_wait(handler, 1000);
}

static void on_worker_accept(worker_t *worker, socket_t fd,
                             struct sockaddr_storage *addr, void *userdata) {
    generation_t *g = userdata;
    char ip[INET6_ADDRSTRLEN];
    if (!peer_address(addr, ip)) { close(fd); return; }
    connection_handler_accept(g->handlers[worker_get_id(worker)], worker_get_event_loop(worker),
                              fd, ip, NULL, NULL);
}

static generation_t *start_generation(const server_config_t *cfg, int listener,
                                      unsigned workers, rate_limiter_t *limiter) {
    generation_t *g = calloc(1, sizeof(*g));
    if (!g) return NULL;
    g->config = *cfg;
    g->limiter = limiter;
    thread_pool_config_t pool = thread_pool_default_config();
    pool.num_workers = workers;
    pool.worker.listener = listener;
    pool.worker.minimum = cfg->minimum;
    pool.worker.prepare = prepare_worker;
    pool.worker.drain = on_worker_drain;
    pool.worker.on_accept = on_worker_accept;
    pool.worker.on_periodic = on_worker_periodic;
    pool.worker.userdata = g;
    g->pool = thread_pool_create(&pool);
    if (!g->pool || thread_pool_start(g->pool) < 0) {
        thread_pool_destroy(g->pool);
        free(g);
        return NULL;
    }
    return g;
}

static int run_multi_threaded(server_config_t config, unsigned num_workers) {
    int listener = listen_tcp(&config);
    if (listener < 0) return 1;
    rate_limit_config_t rate = {config.max_requests, config.max_requests, 60};
    rate_limiter_t *limiter = rate_limiter_create(&rate);
    if (!limiter) { close(listener); return 1; }
    signal(SIGHUP, signal_handler);
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    generation_t *g = start_generation(&config, listener, num_workers, limiter);
    if (!g) {
        fprintf(stderr, "Failed to initialize workers\n");
        close(listener);
        rate_limiter_destroy(limiter);
        return 1;
    }
    control_t control;
    control_open(&control);
    unsigned active = thread_pool_num_workers(g->pool);
    if (config.agent) agent_ready(&config, active, control.fd >= 0);
    else announce(&config, active);
    while (!g_shutdown) {
        if (config.stdin_pipe) {
            struct pollfd owner = {STDIN_FILENO, POLLIN, 0};
            int n = poll(&owner, 1, 1000);
            if (n > 0 || (n < 0 && errno != EINTR)) break;
        } else sleep(1);
        if (g_shutdown || (config.inspect && inspector_input())) break;
        thread_pool_adjust(g->pool);
        if (!control_receive(&control) && !g_reload) continue;
        g_reload = 0;
        server_config_t next;
        generation_t *fresh = NULL;
        if (refresh_config(&config, &next))
            fresh = start_generation(&next, listener, num_workers, limiter);
        if (!fresh) {
            control_result(&control, false);
            fprintf(stderr, "Reload rejected, keeping previous configuration\n");
            continue;
        }
        config = next;
        fprintf(stderr, "Configuration reloaded\n");
        thread_pool_destroy(g->pool);
        free(g);
        g = fresh;
        // An old worker may already have entered accept before the switch.
        // Joining the retired threads makes the acknowledgement a barrier.
        control_result(&control, true);
    }
    control_close(&control);
    thread_pool_destroy(g->pool);
    free(g);
    close(listener);
    rate_limiter_destroy(limiter);
    return 0;
}

static int run_single_threaded(server_config_t config) {
    char ts[32];
    get_timestamp_str(ts, sizeof(ts));
    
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
    if (!config.agent) printf("[%s] Server stopped\n", ts);
    return 0;
}

static int saved_argc;
static char **saved_argv;
static bool refresh(server_config_t *next);
static const char *agent_error = "invalid_config";

static int run_cli(int argc, char *argv[], server_config_t *next) {
    if (argc > 1 && !strcmp(argv[1], "reload")) {
        int pid = 0;
        if (argc > 3 || (argc == 3 && !parse_number(argv[2], 2, INT_MAX, &pid))) goto invalid;
        return control_reload(pid);
    }
    if (argc > 1 && (!strcmp(argv[1], "share") || !strcmp(argv[1], "record") || !strcmp(argv[1], "replay") ||
                     !strcmp(argv[1], "setup") || !strcmp(argv[1], "preview") || !strcmp(argv[1], "worktrees") ||
                     !strcmp(argv[1], "mcp") || !strcmp(argv[1], "bench") || !strcmp(argv[1], "snapshot") || !strcmp(argv[1], "rollback") ||
                     !strcmp(argv[1], "doctor") || !strcmp(argv[1], "optimize") || !strcmp(argv[1], "pack"))) {
        char exe[PATH_MAX], script[PATH_MAX];
#ifdef __APPLE__
        uint32_t n = sizeof(exe);
        if (_NSGetExecutablePath(exe, &n)) return 1;
#elif defined(__linux__)
        strcpy(exe, "/proc/self/exe");
#else
        if (strlen(argv[0]) >= sizeof(exe)) return 1;
        strcpy(exe, argv[0]);
#endif
        if (!realpath(exe, script)) { perror("zircon"); return 1; }
        *strrchr(script, '/') = 0;
        if (strlen(script) + sizeof("/zircon-tools/site.py") > sizeof(script)) return 1;
        strcat(script, "/zircon-tools/site.py");
        char **args = calloc(argc + 3, sizeof(*args));
        if (!args) return 1;
        char *python = (!strcmp(argv[1], "mcp") || !strcmp(argv[1], "setup")) ? getenv("ZIRCON_MCP_PYTHON") : NULL;
        args[0] = python && *python ? python : "python3";
        args[1] = "-IB";
        args[2] = script;
        for (int i = 1; i < argc; i++) args[i + 2] = argv[i];
        execvp(args[0], args);
        fprintf(stderr, "Cannot launch %s. Install Python 3.10+ for site tools.\n", args[0]);
        free(args);
        return 1;
    }
    server_config_t cfg = {
        .port = 8000, .bind_addr = "127.0.0.1", .root_dir = "www",
        .connection_timeout = 30, .max_requests = 100, .max_request_size = 8192,
        .max_client_connections = 64
    };
    int workers = -1;
    if (argc == 2 && !strcmp(argv[1], "init")) {
        FILE *out = fopen("zircon.conf", "wx");
        if (!out) { perror("zircon.conf"); return 1; }
        int rc = fputs("bind = 127.0.0.1\nport = 8000\nroot = www\ntimeout = 30\n"
                       "max_request_size = 8192\nkeep_alive = false\nspa = false\nclean_urls = false\nimmutable = false\n", out);
        if (fclose(out) || rc < 0) { perror("zircon.conf"); return 1; }
        puts("Created zircon.conf. Use serve --config zircon.conf");
        return 0;
    }
    bool check = argc > 1 && !strcmp(argv[1], "check");
    cfg.agent = argc > 1 && !strcmp(argv[1], "agent");
    if (cfg.agent) {
        cfg.port = 0;
        cfg.automatic_port = cfg.health = true;
        cfg.root_dir[0] = 0;
        struct stat input;
        cfg.stdin_pipe = !fstat(STDIN_FILENO, &input) && S_ISFIFO(input.st_mode);
    }
    bool validate_agent = cfg.agent && argc > 2 && !strcmp(argv[2], "--check");
    int start = cfg.agent || check || (argc > 1 && !strcmp(argv[1], "serve")) ? 2 : 1;
    if (validate_agent) start++;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = start; i < argc; i++) {
            const char *arg = argv[i];
            if (cfg.agent && (!strcmp(arg, "--help") || !strcmp(arg, "--platform-info"))) goto invalid;
            if (!strcmp(arg, "--help")) { print_usage(argv[0]); return 0; }
            if (!strcmp(arg, "--platform-info")) { print_platform_info(); return 0; }
            if (!strcmp(arg, "--open")) { cfg.open_browser = true; continue; }
            if (!strcmp(arg, "--qr")) { cfg.qr = true; continue; }
            if (!strcmp(arg, "--live")) { cfg.live = true; continue; }
            if (!strcmp(arg, "--inspect")) { cfg.inspect = true; continue; }
            if (!strcmp(arg, "--metrics")) { cfg.metrics = true; continue; }
            if (!strcmp(arg, "--health")) { cfg.health = true; continue; }
            if (!strcmp(arg, "--json-log")) { cfg.json_log = true; continue; }
            if (!strcmp(arg, "--spa")) { if (pass) cfg.spa = true; continue; }
            if (!strcmp(arg, "--clean-urls")) { if (pass) cfg.clean_urls = true; continue; }
            if (!strcmp(arg, "--immutable")) { if (pass) cfg.immutable = true; continue; }
            if (!strcmp(arg, "--keep-alive")) {
                if (pass) cfg.keep_alive = true;
                continue;
            }
            if (i == start && arg[0] != '-' && *arg) {
                if (pass && !set_option(&cfg, "root", arg)) goto invalid;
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
    if (cfg.agent && (cfg.open_browser || cfg.inspect || cfg.qr || *cfg.domain || cfg.site_count ||
                      (strcmp(cfg.bind_addr, "127.0.0.1") && strcmp(cfg.bind_addr, "::1")))) {
        fprintf(stderr, "Agent mode requires one loopback site without interactive options or a custom domain\n");
        return 1;
    }
    if (cfg.minimum || cfg.maximum) {
        if (!cfg.minimum || cfg.minimum > cfg.maximum || workers >= 0) goto invalid;
        workers = (int)cfg.maximum;
    }
    if (cfg.site_count) {
        if (cfg.live || *cfg.mock || cfg.single_options || cfg.spa || cfg.clean_urls || cfg.immutable) {
            fprintf(stderr, "Configure root, routing and CORS inside each site. Live and mock require single-site mode.\n");
            return 1;
        }
        bool found = !*cfg.default_site;
        for (unsigned i = 0; i < cfg.site_count; i++) {
            site_config_t *site = &cfg.sites[i];
            if (!strcasecmp(site->host, cfg.default_site)) found = true;
            if (stat(site->root_dir, &st) || !S_ISDIR(st.st_mode) || access(site->root_dir, R_OK | X_OK)) {
                fprintf(stderr, "Invalid site root for %s\n", site->host);
                return 1;
            }
        }
        if (!found) goto invalid;
        strcpy(cfg.root_dir, cfg.sites[0].root_dir);
    } else if (*cfg.default_site) goto invalid;
    if (*cfg.mock && (stat(cfg.mock, &st) || !S_ISDIR(st.st_mode))) goto invalid;
    if (stat(cfg.root_dir, &st) || !S_ISDIR(st.st_mode) || access(cfg.root_dir, R_OK | X_OK)) {
        fprintf(stderr, "Invalid web root: %s\n", cfg.root_dir);
        return 1;
    }
    if (*cfg.domain && strcmp(cfg.bind_addr, "127.0.0.1") && strcmp(cfg.bind_addr, "::1")) goto invalid;
    for (unsigned i = 0; i < (cfg.site_count ? cfg.site_count : 1); i++) {
        int fd = open(cfg.site_count ? cfg.sites[i].root_dir : cfg.root_dir, O_RDONLY | O_DIRECTORY);
        rules_t *rules = NULL;
        bool valid = fd >= 0 && rules_load(fd, &rules);
        if (fd >= 0) close(fd);
        free(rules);
        if (!valid) return 1;
    }
#ifdef ZIRCON_TLS
    if (*cfg.cert || *cfg.key) {
        if (!*cfg.cert || !*cfg.key || cfg.bytes_per_ms || cfg.latency_ms || *cfg.mock ||
            cfg.max_request_size != 8192) goto invalid;
        for (unsigned i = 0; i < cfg.site_count; i++)
            if (cfg.sites[i].bytes_per_ms) goto invalid;
        SSL_CTX *ctx = tls_context(&cfg);
        if (!ctx) return 1;
        SSL_CTX_free(ctx);
    }
#endif
    if (validate_agent) return 0;
    if (check) {
        for (unsigned i = 0; i < cfg.site_count; i++) {
            const site_config_t *site = &cfg.sites[i];
            printf("site=%s root=%s spa=%d clean_urls=%d immutable=%d\n", site->host,
                   site->root_dir, site->spa, site->clean_urls, site->immutable);
        }
        bool ipv6 = strchr(cfg.bind_addr, ':') != NULL;
        printf("OK %s://%s%s%s:%u root=%s timeout=%u max_request_size=%u keep_alive=%d spa=%d clean_urls=%d immutable=%d latency_ms=%u bytes_per_ms=%u\n",
               *cfg.cert ? "https" : "http", ipv6 ? "[" : "", cfg.bind_addr, ipv6 ? "]" : "",
               cfg.port, cfg.root_dir, cfg.connection_timeout,
               cfg.max_request_size, cfg.keep_alive, cfg.spa, cfg.clean_urls, cfg.immutable,
               cfg.latency_ms, cfg.bytes_per_ms);
        return 0;
    }
    cfg.refresh = refresh;
    if (next) {
        *next = cfg;
        return 0;
    }
    if (cfg.agent) agent_error = "server_failed";
    if (cfg.inspect) inspector_begin();
    metrics_begin();
    signal(SIGPIPE, SIG_IGN);
    if (cfg.live && !live_start(cfg.root_dir)) {
        fprintf(stderr, "Cannot start live watcher\n");
        return 1;
    }
    int result = workers < 0 ? run_single_threaded(cfg) : run_multi_threaded(cfg, workers);
    if (cfg.live) live_stop();
    return result;
invalid:
    fprintf(stderr, "Invalid option or value. See --help\n");
    return 1;
}

static bool refresh(server_config_t *next) {
    return run_cli(saved_argc, saved_argv, next) == 0;
}

int main(int argc, char *argv[]) {
    if (argc == 2 && !strcmp(argv[1], "--about")) {
        puts("     /\\     Zircon " ZIRCON_VERSION);
        puts("   /____\\   Built to outlast the stack.");
        puts("   | == |");
        puts("   |  / |   A tiny crystal from Jack Hills survived");
        puts("   | == |   for 4.4 billion years. The web changes");
        puts("   \\____/   a little faster.");
        puts("     \\/");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        puts("zircon " ZIRCON_VERSION);
        return 0;
    }
    saved_argc = argc;
    saved_argv = argv;
    bool agent = argc > 1 && !strcmp(argv[1], "agent");
    if (agent && argc == 3 && !strcmp(argv[2], "--describe")) {
        agent_describe();
        return 0;
    }
    if (argc == 3 && !strcmp(argv[2], "--help") &&
        (agent || !strcmp(argv[1], "init") || !strcmp(argv[1], "reload"))) {
        print_usage(argv[0]);
        return 0;
    }
    int rc = run_cli(argc, argv, NULL);
    if (agent) {
        bool check = argc > 2 && !strcmp(argv[2], "--check");
        if (rc) agent_result("error", agent_error);
        else agent_result(check ? "valid" : "stopped", "ok");
    }
    return rc;
}
