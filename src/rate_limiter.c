#include "rate_limiter.h"
#include "logger.h"
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#define MAX_CLIENTS 10000

/* Client tracking structure */
typedef struct {
    char ip[46];
    size_t count;
    time_t window_start;
} client_track_t;

/* Rate limiter context */
struct rate_limiter {
    rate_limit_config_t config;
    client_track_t *clients;
    size_t client_count;
    time_t last_sweep;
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
    if (count == MAX_CLIENTS || strlen(ip) >= sizeof(entries[0].ip)) return NULL;
    memmove(entries + lo + 1, entries + lo, (count - lo) * sizeof(*entries));
    entries[lo] = (client_track_t){.window_start = now};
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
    pthread_mutex_lock(&limiter->lock);
    client_track_t *client = get_client(limiter, ip, now);
    if (!client) {
        pthread_mutex_unlock(&limiter->lock);
        return false;
    }

    /* Reset window if needed */
    if (now - client->window_start >= limiter->config.window_seconds) {
        client->count = 0;
        client->window_start = now;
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
