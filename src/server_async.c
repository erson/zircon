#include "server.h"
#include "listener.h"
#include "connection.h"
#include "inspector.h"
#include "control.h"
#include "agent.h"
#include "platform/compat.h"
#include "platform/event_loop.h"
#include "platform/sendfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

struct server {
    socket_t sock_fd;
    server_config_t config;
    volatile bool running;
    rate_limiter_t *rate_limiter;
    event_loop_t *event_loop;
    connection_handler_t *conn_handler;
};

static volatile sig_atomic_t stopping, reloading;

static void get_timestamp(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

static void signal_handler(int sig) {
    if (sig == SIGHUP) reloading = 1;
    else stopping = 1;
}

/* ── Callbacks for connection_handler ─────────────────────────── */

static void on_conn_closed(socket_t fd, void *userdata) {
    (void)fd;
    (void)userdata;
    /* Single-threaded mode: connections are tracked by conn_handler already */
}

/* ── Server Lifecycle ─────────────────────────────────────────── */

server_t *server_create(const server_config_t *config) {
    if (!config) return NULL;

    server_t *server = calloc(1, sizeof(*server));
    if (!server) return NULL;

    server->config = *config;

    rate_limit_config_t rate_config = {
        .requests_per_second = config->max_requests,
        .burst_size = config->max_requests,
        .window_seconds = 60
    };

    server->rate_limiter = rate_limiter_create(&rate_config);
    if (!server->rate_limiter) {
        free(server);
        return NULL;
    }

    /* Adjust config defaults before passing to connection handler */
    server_config_t adjusted = *config;
    if (adjusted.max_request_size == 0) adjusted.max_request_size = 8192;
    if (adjusted.connection_timeout == 0) adjusted.connection_timeout = 30;

    server->conn_handler = connection_handler_create(&adjusted, server->rate_limiter);
    if (!server->conn_handler) {
        rate_limiter_destroy(server->rate_limiter);
        free(server);
        return NULL;
    }

    event_loop_config_t ev_config = event_loop_default_config();
    server->event_loop = event_loop_create(&ev_config);
    if (!server->event_loop) {
        connection_handler_destroy(server->conn_handler);
        rate_limiter_destroy(server->rate_limiter);
        free(server);
        return NULL;
    }

    server->sock_fd = listen_tcp(&server->config);
    if (server->sock_fd < 0) {
        server_destroy(server);
        return NULL;
    }

    return server;
}

void server_destroy(server_t *server) {
    if (!server) return;

    server->running = false;

    if (server->conn_handler) {
        connection_handler_close_all(server->conn_handler, server->event_loop);
        connection_handler_destroy(server->conn_handler);
    }
    if (server->sock_fd >= 0) close(server->sock_fd);
    if (server->event_loop) event_loop_destroy(server->event_loop);
    if (server->rate_limiter) rate_limiter_destroy(server->rate_limiter);


    free(server);
}

void server_stop(server_t *server) {
    if (server) {
        server->running = false;
    }
}

/* ── Accept Handler ───────────────────────────────────────────── */

static void on_accept(event_loop_t *loop, socket_t fd,
                      event_flags_t events, void *userdata) {
    server_t *server = userdata;
    char ts[32];
    get_timestamp(ts, sizeof(ts));
    (void)events;
    (void)fd;

    struct sockaddr_storage client_addr;
    socklen_t client_len = sizeof(client_addr);

    socket_t client_fd = accept(server->sock_fd, (struct sockaddr*)&client_addr, &client_len);
    if (client_fd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            fprintf(stderr, "[%s] Accept failed: %s\n", ts, strerror(errno));
        }
        return;
    }

    char client_ip[INET6_ADDRSTRLEN];
    if (!peer_address(&client_addr, client_ip)) { close(client_fd); return; }

    connection_handler_accept(server->conn_handler, loop, client_fd,
                              client_ip, on_conn_closed, NULL);
}

/* ── Event Loop ───────────────────────────────────────────────── */

bool refresh_config(const server_config_t *cfg, server_config_t *next) {
    if (!cfg->refresh || !cfg->refresh(next) || cfg->automatic_port != next->automatic_port ||
        (next->port && next->port != cfg->port) ||
        strcmp(next->bind_addr, cfg->bind_addr) || next->minimum != cfg->minimum ||
        next->maximum != cfg->maximum || (!*next->cert != !*cfg->cert) ||
        (next->live && strcmp(next->root_dir, cfg->root_dir))) return false;
    next->port = cfg->port;
    return true;
}

static void on_control(event_loop_t *loop, socket_t fd, event_flags_t events, void *data) {
    (void)loop;
    (void)fd;
    (void)events;
    control_t *c = data;
    if (c->reply.sun_path[0]) {
        control_t other = {.fd = c->fd};
        if (control_receive(&other)) control_result(&other, false);
    } else if (control_receive(c)) reloading = 1;
}

/* The owner pipe carries no requests. Data or EOF ends the preview. */
static void on_owner_event(event_loop_t *loop, socket_t fd, event_flags_t events, void *data) {
    (void)events;
    (void)data;
    event_loop_remove(loop, fd);
    stopping = 1;
}

bool server_run(server_t *server) {
    char ts[32];
    get_timestamp(ts, sizeof(ts));

    if (!server || server->sock_fd < 0) return false;

    server->running = true;
    stopping = reloading = 0;
    signal(SIGHUP, signal_handler);

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);

    if (event_loop_add(server->event_loop, server->sock_fd, EVENT_READ, on_accept, server) < 0)
        return false;

    if (server->config.stdin_pipe &&
        event_loop_add(server->event_loop, STDIN_FILENO, EVENT_READ, on_owner_event, NULL) < 0)
        return false;

    control_t control;
    control_open(&control);
    if (control.fd >= 0 && event_loop_add(server->event_loop, control.fd, EVENT_READ,
                                           on_control, &control) < 0) {
        fprintf(stderr, "Cannot watch local reload socket, use SIGHUP\n");
        control_close(&control);
    }
    if (server->config.agent) agent_ready(&server->config, 1, control.fd >= 0);
    else announce(&server->config, 1);
    connection_handler_t *old = NULL;
    struct timespec retired = {0};
    bool success = true;
    while (server->running && !stopping) {
        if (server->config.inspect && inspector_input()) break;
        if (reloading && !old) {
            reloading = 0;
            server_config_t next;
            connection_handler_t *fresh = NULL;
            if (refresh_config(&server->config, &next))
                fresh = connection_handler_create(&next, server->rate_limiter);
            if (fresh) {
                clock_gettime(CLOCK_MONOTONIC, &retired);
                old = server->conn_handler;
                connection_handler_drain(old, server->event_loop);
                server->conn_handler = fresh;
                next.port = server->config.port;
                server->config = next;
                fprintf(stderr, "Configuration reloaded\n");
            } else fprintf(stderr, "Reload rejected, keeping previous configuration\n");
            control_result(&control, fresh != NULL);
        }
        int wait = connection_handler_wait(server->conn_handler, server->config.inspect ? 100 : 1000);
        if (event_loop_run_once(server->event_loop, connection_handler_wait(old, wait)) < 0) {
            fprintf(stderr, "Event loop failed\n");
            success = false;
            break;
        }
        connection_handler_check_timeouts(server->conn_handler, server->event_loop);
        if (old) {
            connection_handler_check_timeouts(old, server->event_loop);
            struct timespec current;
            clock_gettime(CLOCK_MONOTONIC, &current);
            if (current.tv_sec - retired.tv_sec >= 6) connection_handler_close_all(old, server->event_loop);
            if (!connection_handler_busy(old)) {
                connection_handler_destroy(old);
                old = NULL;
            }
        }
    }
    if (control.fd >= 0) event_loop_remove(server->event_loop, control.fd);
    control_close(&control);
    event_loop_remove(server->event_loop, server->sock_fd);
    connection_handler_drain(server->conn_handler, server->event_loop);
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    while (connection_handler_busy(server->conn_handler) || connection_handler_busy(old)) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec - start.tv_sec >= 6 || event_loop_run_once(server->event_loop, 10) < 0) break;
        connection_handler_check_timeouts(server->conn_handler, server->event_loop);
        connection_handler_check_timeouts(old, server->event_loop);
    }
    if (old) {
        connection_handler_close_all(old, server->event_loop);
        connection_handler_destroy(old);
    }
    get_timestamp(ts, sizeof(ts));
    if (!server->config.agent) printf("\n[%s] Graceful shutdown initiated...\n", ts);

    connection_handler_close_all(server->conn_handler, server->event_loop);

    if (!server->config.agent) printf("[%s] All connections closed\n", ts);

    return success;
}
