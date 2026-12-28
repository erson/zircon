#ifndef SERVER_H
#define SERVER_H

#include "cors.h"
#include <stdint.h>
#include <stdbool.h>

/* Server context */
typedef struct server server_t;

#define MAX_SITES 16
typedef struct {
    char host[254], root_dir[256];
    cors_t cors;
    bool spa, clean_urls, immutable, json_log;
    unsigned bytes_per_ms;
} site_config_t;

/* Server configuration */
typedef struct server_config {
    bool (*refresh)(struct server_config *next);
    site_config_t sites[MAX_SITES];
    unsigned site_count;
    char default_site[254], mock[256];
    cors_t cors;
    uint16_t port;              /* Server port */
    char cert[512], key[512];
    bool single_options, automatic_port;
    char browser[256], open_path[256];
    char domain[254];
    char bind_addr[46];         /* Bind address */
    char root_dir[256];         /* Web root directory */
    uint32_t max_requests;      /* Rate limit: max requests per minute */
    uint32_t connection_timeout;/* Idle connection timeout in seconds (0=disabled) */
    uint32_t max_request_size;  /* Max request size in bytes (default 8KB) */
    uint32_t max_client_connections; /* For each worker and remote client (0=no limit) */
    bool agent, stdin_pipe;
    bool inspect, metrics, health, live, open_browser, qr;
    bool json_log;
    bool keep_alive;            /* Enable HTTP Keep-Alive */
    bool spa;
    bool clean_urls;
    bool immutable;
    unsigned minimum, maximum;
    unsigned latency_ms;
    unsigned bytes_per_ms;
} server_config_t;

/* Function prototypes */
bool refresh_config(const server_config_t *cfg, server_config_t *next);
server_t *server_create(const server_config_t *config);
void server_destroy(server_t *server);
bool server_run(server_t *server);

#endif /* SERVER_H */
