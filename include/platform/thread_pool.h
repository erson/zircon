#ifndef PLATFORM_THREAD_POOL_H
#define PLATFORM_THREAD_POOL_H

#include "platform/detect.h"
#include "platform/compat.h"
#include "platform/event_loop.h"

/* Workers share a bound listener and own independent event loops. */
typedef struct worker worker_t;
typedef struct thread_pool thread_pool_t;

/**
 * Worker callback - called for each new connection
 * The callback owns the connection lifecycle
 */
typedef void (*worker_accept_cb)(worker_t *worker, socket_t client_fd,
                                  struct sockaddr_storage *client_addr, void *userdata);

/**
 * Worker periodic callback - called after each event_loop_run_once
 * in the worker thread. Use for periodic tasks like timeout checks.
 */
typedef int (*worker_periodic_cb)(worker_t *worker, void *userdata);

/**
 * Worker configuration
 */
typedef struct {
    socket_t listener;
    unsigned minimum;
    bool (*prepare)(worker_t *, void *);
    void (*drain)(worker_t *, void *);
    int max_connections;        /* Max connections per worker */
    worker_accept_cb on_accept;     /* Connection accept callback */
    worker_periodic_cb on_periodic; /* Periodic callback (after each run_once) */
    void *userdata;                 /* User data passed to callbacks */
} worker_config_t;

/**
 * Thread pool configuration
 */
typedef struct {
    unsigned int num_workers;   /* Number of worker threads (0 = auto-detect) */
    bool pin_to_cpu;            /* Pin each worker to a CPU core */
    worker_config_t worker;     /* Per-worker configuration */
} thread_pool_config_t;

/**
 * Get worker's event loop (for adding client sockets)
 */
ZIRCON_API event_loop_t *worker_get_event_loop(worker_t *worker);

/**
 * Get worker's ID (0 to num_workers-1)
 */
ZIRCON_API unsigned int worker_get_id(worker_t *worker);

ZIRCON_API void worker_set_active(worker_t *worker, unsigned count);
ZIRCON_API void thread_pool_adjust(thread_pool_t *pool);

/**
 * Create thread pool with given configuration
 * Returns NULL on failure
 */
ZIRCON_API thread_pool_t *thread_pool_create(const thread_pool_config_t *config);

/**
 * Start all worker threads
 * Returns 0 on success, -1 on failure
 */
ZIRCON_API int thread_pool_start(thread_pool_t *pool);

/**
 * Stop all worker threads gracefully
 * Waits for in-flight requests to complete
 */
ZIRCON_API void thread_pool_stop(thread_pool_t *pool);

/**
 * Destroy thread pool and free resources
 * Calls thread_pool_stop() if still running
 */
ZIRCON_API void thread_pool_destroy(thread_pool_t *pool);

/**
 * Get number of workers in the pool
 */
ZIRCON_API unsigned int thread_pool_num_workers(thread_pool_t *pool);

/**
 * Default configuration helper
 */
static inline thread_pool_config_t thread_pool_default_config(void) {
    thread_pool_config_t config = {
        .num_workers = 0,           /* Auto-detect CPU count */
        .pin_to_cpu = true,
        .worker = {
            .max_connections = 10000,
            .on_accept = NULL,
            .on_periodic = NULL,
            .userdata = NULL
        }
    };
    return config;
}

#endif /* PLATFORM_THREAD_POOL_H */
