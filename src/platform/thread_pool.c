#include "platform/thread_pool.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

unsigned int platform_cpu_count(void);
int platform_thread_set_affinity(pthread_t thread, unsigned int cpu);
int platform_thread_set_name(const char *name);

struct worker {
    unsigned int id;
    pthread_t thread;
    event_loop_t *event_loop;
    socket_t listen_fd;
    thread_pool_t *pool;
    
    atomic_uint active;
    atomic_bool retiring;
    
    worker_accept_cb on_accept;
    worker_periodic_cb on_periodic;
    void *userdata;
    int max_connections;
};

struct thread_pool {
    worker_t *workers;
    unsigned int num_workers, started, cooldown;
    bool pin_to_cpu;
    atomic_bool running;
    
    worker_config_t config;
};

// Only the fully initialized generation accepts new clients.
static _Atomic(thread_pool_t *) serving;

static void on_accept_event(event_loop_t *loop, socket_t fd, 
                            event_flags_t events, void *userdata) {
    (void)loop;
    worker_t *worker = (worker_t *)userdata;
    
    if (events & (EVENT_ERROR | EVENT_HANGUP)) {
        return;
    }
    
    if (!(events & EVENT_READ)) {
        return;
    }
    
    for (int i = 0; i < 16; i++) {
        if (serving != worker->pool || worker->retiring) return;
        struct sockaddr_storage client_addr;
        socklen_t addr_len = sizeof(client_addr);
        
        socket_t client_fd = accept(fd, (struct sockaddr *)&client_addr, &addr_len);
        if (client_fd < 0) {
            if (zircon_would_block()) {
                break;
            }
            continue;
        }
        
        if (worker->on_accept) {
            worker->on_accept(worker, client_fd, &client_addr, worker->userdata);
        } else {
            close(client_fd);
        }
    }
}

static void *worker_thread_main(void *arg) {
    worker_t *worker = (worker_t *)arg;
    thread_pool_t *pool = worker->pool;
    
    char name[16];
    snprintf(name, sizeof(name), "zircon-w%u", worker->id);
    platform_thread_set_name(name);
    
    if (pool->pin_to_cpu) {
        platform_thread_set_affinity(pthread_self(), worker->id);
    }
    
    int wait = 1000;
    while (pool->running && !worker->retiring) {
        int result = event_loop_run_once(worker->event_loop, wait);
        if (result < 0 && result != ZIRCON_TIMEOUT) {
            break;
        }
        if (worker->on_periodic) {
            wait = worker->on_periodic(worker, worker->userdata);
        }
    }
    
    event_loop_remove(worker->event_loop, worker->listen_fd);
    if (pool->config.drain) pool->config.drain(worker, worker->userdata);
    event_loop_destroy(worker->event_loop);
    close(worker->listen_fd);
    worker->event_loop = NULL;
    worker->listen_fd = -1;
    
    return NULL;
}

event_loop_t *worker_get_event_loop(worker_t *worker) {
    return worker ? worker->event_loop : NULL;
}

unsigned int worker_get_id(worker_t *worker) {
    return worker ? worker->id : 0;
}

void worker_set_active(worker_t *worker, unsigned count) {
    worker->active = count;
}

thread_pool_t *thread_pool_create(const thread_pool_config_t *config) {
    if (!config) return NULL;
    
    thread_pool_t *pool = calloc(1, sizeof(*pool));
    if (!pool) return NULL;
    
    pool->num_workers = config->num_workers;
    if (pool->num_workers == 0) {
        pool->num_workers = platform_cpu_count();
    }
    
    if (pool->num_workers < 1) pool->num_workers = 1;
    if (pool->num_workers > 64) pool->num_workers = 64;
    
    pool->pin_to_cpu = config->pin_to_cpu;
    pool->config = config->worker;
    pool->running = false;
    
    pool->workers = calloc(pool->num_workers, sizeof(worker_t));
    if (!pool->workers) {
        free(pool);
        return NULL;
    }
    
    for (unsigned int i = 0; i < pool->num_workers; i++) {
        worker_t *w = &pool->workers[i];
        w->id = i;
        w->pool = pool;
        w->listen_fd = -1;
        w->event_loop = NULL;
        w->on_accept = config->worker.on_accept;
        w->on_periodic = config->worker.on_periodic;
        w->userdata = config->worker.userdata;
        w->max_connections = config->worker.max_connections;
        atomic_init(&w->active, 0);
        atomic_init(&w->retiring, false);
    }
    
    return pool;
}

static bool start_worker(thread_pool_t *pool) {
    worker_t *w = &pool->workers[pool->started];
    w->retiring = false;
    w->active = 0;
    event_loop_config_t config = event_loop_default_config();
    config.max_events = w->max_connections;
    w->listen_fd = fcntl(pool->config.listener, F_DUPFD_CLOEXEC, 0);
    w->event_loop = event_loop_create(&config);
    if (w->listen_fd < 0 || !w->event_loop ||
        event_loop_add(w->event_loop, w->listen_fd, EVENT_READ, on_accept_event, w) != ZIRCON_OK ||
        (pool->config.prepare && !pool->config.prepare(w, w->userdata)) ||
        pthread_create(&w->thread, NULL, worker_thread_main, w) != 0) {
        if (pool->config.drain) pool->config.drain(w, w->userdata);
        if (w->listen_fd >= 0) close(w->listen_fd);
        if (w->event_loop) event_loop_destroy(w->event_loop);
        fprintf(stderr, "Failed to start worker %u\n", w->id);
        return false;
    }
    pool->started++;
    return true;
}

int thread_pool_start(thread_pool_t *pool) {
    if (!pool || pool->running) return -1;
    pool->running = true;
    unsigned n = pool->config.minimum ? pool->config.minimum : pool->num_workers;
    while (pool->started < n) {
        if (!start_worker(pool)) {
            thread_pool_stop(pool);
            return -1;
        }
    }
    serving = pool;
    return 0;
}

void thread_pool_adjust(thread_pool_t *pool) {
    if (!pool->config.minimum) return;
    if (pool->cooldown) { pool->cooldown--; return; }
    unsigned active = 0;
    for (unsigned i = 0; i < pool->started; i++) active += pool->workers[i].active;
    if (active >= 32 * pool->started && pool->started < pool->num_workers) {
        if (!start_worker(pool)) return;
    } else if (active < 8 * (pool->started - 1) && pool->started > pool->config.minimum) {
        worker_t *last = &pool->workers[--pool->started];
        last->retiring = true;
        pthread_join(last->thread, NULL);
    } else return;
    pool->cooldown = 4;
    fprintf(stderr, "Workers now active: %u\n", pool->started);
}

void thread_pool_stop(thread_pool_t *pool) {
    if (!pool || !pool->running) return;
    
    if (serving == pool) serving = NULL;
    pool->running = false;
    
    while (pool->started) pthread_join(pool->workers[--pool->started].thread, NULL);
}

void thread_pool_destroy(thread_pool_t *pool) {
    if (!pool) return;
    
    if (pool->running) {
        thread_pool_stop(pool);
    }
    
    free(pool->workers);
    free(pool);
}

unsigned int thread_pool_num_workers(thread_pool_t *pool) {
    return pool ? pool->started : 0;
}
