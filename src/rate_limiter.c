#include "rate_limiter.h"
#include "logger.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#define MAX_CLIENTS 10000

/* Client tracking structure */
typedef struct {
    char ip[46];
    size_t count;
    time_t window_start;
    unsigned long long order;
} client_track_t;

/* Rate limiter context */
struct rate_limiter {
    rate_limit_config_t config;
    client_track_t *clients;
    size_t client_count;
    time_t last_sweep;
    unsigned long long next_order;
    pthread_mutex_t lock;
};

/* Create rate limiter */
rate_limiter_t *rate_limiter_create(const rate_limit_config_t *config) {
    if (!config) return NULL;

    rate_limiter_t *limiter = calloc(1, sizeof(*limiter));
    if (!limiter) return NULL;

    /* Copy configuration */
    limiter->config = *config;
    /* Allocate client tracking array */
    limiter->clients = calloc(MAX_CLIENTS, sizeof(client_track_t));
    if (!limiter->clients) {
        free(limiter);
        return NULL;
    }

    /* Initialize mutex */
    if (pthread_mutex_init(&limiter->lock, NULL) != 0) {
        free(limiter->clients);
        free(limiter);
        return NULL;
    }

    return limiter;
}

// One subscriber usually controls a whole IPv6 /64. Count it as one client.
void rate_limit_key(const char *ip, char out[46]) {
    struct in6_addr addr;
    if (strchr(ip, ':') && inet_pton(AF_INET6, ip, &addr) == 1 && !IN6_IS_ADDR_V4MAPPED(&addr)) {
        memset(addr.s6_addr + 8, 0, 8);
        if (inet_ntop(AF_INET6, &addr, out, 46)) return;
    }
    snprintf(out, 46, "%s", ip);
}

/* Caller holds the lock. Keep entries sorted and only move the suffix. */
static client_track_t *get_client(rate_limiter_t *limiter, const char *ip, time_t now) {
    client_track_t *entries = limiter->clients;
    size_t count = limiter->client_count;
    if (count == MAX_CLIENTS && now != limiter->last_sweep) {
        size_t kept = 0;
        for (size_t i = 0; i < count; i++) {
            if (now - entries[i].window_start < limiter->config.window_seconds)
                entries[kept++] = entries[i];
        }
        limiter->last_sweep = now;
        limiter->client_count = count = kept;
    }

    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int order = strcmp(ip, entries[mid].ip);
        if (!order) return &entries[mid];
        if (order < 0) hi = mid;
        else lo = mid + 1;
    }
    if (strlen(ip) >= sizeof(entries[0].ip)) return NULL;
    if (count == MAX_CLIENTS) {
        // A full table must not lock out new clients. Replace the oldest window.
        size_t oldest = 0;
        for (size_t i = 1; i < count; i++)
            if (entries[i].window_start < entries[oldest].window_start ||
                (entries[i].window_start == entries[oldest].window_start &&
                 entries[i].order < entries[oldest].order)) oldest = i;
        memmove(entries + oldest, entries + oldest + 1, (count - oldest - 1) * sizeof(*entries));
        if (oldest < lo) lo--;
        limiter->client_count = --count;
    }
    memmove(entries + lo + 1, entries + lo, (count - lo) * sizeof(*entries));
    entries[lo] = (client_track_t){.window_start = now, .order = limiter->next_order++};
    strcpy(entries[lo].ip, ip);
    limiter->client_count++;
    return &entries[lo];
}

/* Check if request should be allowed */
bool rate_limiter_check(rate_limiter_t *limiter, const char *ip) {
    bool allowed = true;
    time_t now = time(NULL);

    if (!limiter || !ip || ip[0] == '\0') return false;

    if (!strcmp(ip, "127.0.0.1") || !strcmp(ip, "::1")) return true;
    char key[46];
    if (strlen(ip) >= sizeof(key)) return false;
    rate_limit_key(ip, key);
    pthread_mutex_lock(&limiter->lock);
    client_track_t *client = get_client(limiter, key, now);
    if (!client) {
        pthread_mutex_unlock(&limiter->lock);
        return false;
    }

    /* Reset window if needed */
    if (now - client->window_start >= limiter->config.window_seconds) {
        client->count = 0;
        client->window_start = now;
        client->order = limiter->next_order++;
    }

    if (client->count >= limiter->config.requests_per_second) {
        allowed = false;
        log_write(LOG_WARN, "Rate limit exceeded for IP: %s", ip);
    } else {
        client->count++;
    }

    pthread_mutex_unlock(&limiter->lock);
    return allowed;
}

/* Clean up rate limiter */
void rate_limiter_destroy(rate_limiter_t *limiter) {
    if (!limiter) return;

    pthread_mutex_lock(&limiter->lock);

    free(limiter->clients);

    pthread_mutex_unlock(&limiter->lock);
    pthread_mutex_destroy(&limiter->lock);

    free(limiter);
}
