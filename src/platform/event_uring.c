#include "platform/event_loop.h"

#if defined(ZIRCON_LINUX) && defined(ZIRCON_URING)
#include <liburing.h>
#include <poll.h>
#include <stdlib.h>
#include <errno.h>

#define MAX_FD_SLOTS 65536

typedef struct {
    event_callback_t callback;
    void *userdata;
    event_flags_t events;
    uint64_t token;
} watch_t;

struct event_loop {
    struct io_uring ring;
    uint64_t generation;
    bool running;
    int timeout_ms;
    watch_t watches[MAX_FD_SLOTS];
};

event_loop_t *event_loop_create(const event_loop_config_t *config) {
    event_loop_t *loop = calloc(1, sizeof(*loop));
    if (!loop) return NULL;
    if (io_uring_queue_init(1024, &loop->ring, 0) < 0) {
        free(loop);
        return NULL;
    }
    loop->timeout_ms = config ? config->timeout_ms : -1;
    return loop;
}

void event_loop_destroy(event_loop_t *loop) {
    if (!loop) return;
    io_uring_queue_exit(&loop->ring);
    free(loop);
}

static int submit(event_loop_t *loop) {
    int rc;
    do { rc = io_uring_submit(&loop->ring); } while (rc == -EINTR);
    return rc < 0 ? ZIRCON_ERROR : ZIRCON_OK;
}

static int arm(event_loop_t *loop, int fd) {
    watch_t *watch = &loop->watches[fd];
    struct io_uring_sqe *sqe = io_uring_get_sqe(&loop->ring);
    if (!sqe) return ZIRCON_ERROR;
    unsigned mask = (watch->events & EVENT_READ ? POLLIN : 0) |
                    (watch->events & EVENT_WRITE ? POLLOUT : 0);
    io_uring_prep_poll_add(sqe, fd, mask);
    // Ignore stale completions after a descriptor is reused.
    watch->token = (++loop->generation << 16) | (unsigned)fd;
    io_uring_sqe_set_data64(sqe, watch->token);
    return submit(loop);
}

int event_loop_remove(event_loop_t *loop, socket_t fd) {
    if (!loop || fd < 0 || fd >= MAX_FD_SLOTS) return ZIRCON_INVALID;
    uint64_t token = loop->watches[fd].token;
    loop->watches[fd] = (watch_t){0};
    if (!token) return ZIRCON_OK;
    struct io_uring_sqe *sqe = io_uring_get_sqe(&loop->ring);
    if (!sqe) return ZIRCON_ERROR;
    io_uring_prep_poll_remove(sqe, token);
    io_uring_sqe_set_data64(sqe, 0);
    return submit(loop);
}

int event_loop_add(event_loop_t *loop, socket_t fd, event_flags_t events,
                   event_callback_t callback, void *userdata) {
    if (!loop || fd < 0 || fd >= MAX_FD_SLOTS || !callback || (events & EVENT_EDGE))
        return ZIRCON_INVALID;
    if (loop->watches[fd].token && event_loop_remove(loop, fd) < 0) return ZIRCON_ERROR;
    loop->watches[fd] = (watch_t){callback, userdata, events, 0};
    return arm(loop, fd);
}

int event_loop_modify(event_loop_t *loop, socket_t fd, event_flags_t events) {
    if (!loop || fd < 0 || fd >= MAX_FD_SLOTS) return ZIRCON_INVALID;
    watch_t *watch = &loop->watches[fd];
    return event_loop_add(loop, fd, events, watch->callback, watch->userdata);
}

int event_loop_run_once(event_loop_t *loop, int timeout_ms) {
    if (!loop) return ZIRCON_INVALID;
    struct io_uring_cqe *cqe;
    struct __kernel_timespec timeout = {timeout_ms / 1000, (timeout_ms % 1000) * 1000000L};
    int rc = timeout_ms < 0 ? io_uring_wait_cqe(&loop->ring, &cqe) :
             io_uring_wait_cqe_timeout(&loop->ring, &cqe, &timeout);
    if (rc == -ETIME || rc == -EINTR) return 0;
    if (rc < 0) return ZIRCON_ERROR;
    uint64_t token = cqe->user_data;
    int result = cqe->res;
    io_uring_cqe_seen(&loop->ring, cqe);
    int fd = token & 0xffff;
    watch_t *watch = &loop->watches[fd];
    if (!token || watch->token != token) return 0;
    watch->token = 0;
    if (result < 0) return ZIRCON_ERROR;
    event_flags_t flags = EVENT_NONE;
    if (result & POLLIN) flags |= EVENT_READ;
    if (result & POLLOUT) flags |= EVENT_WRITE;
    if (result & (POLLERR | POLLNVAL)) flags |= EVENT_ERROR;
    if (result & POLLHUP) flags |= EVENT_HANGUP;
    watch->callback(loop, fd, flags, watch->userdata);
    if (watch->callback && !watch->token && arm(loop, fd) < 0) return ZIRCON_ERROR;
    return 1;
}

int event_loop_run(event_loop_t *loop) {
    if (!loop) return ZIRCON_INVALID;
    loop->running = true;
    while (loop->running)
        if (event_loop_run_once(loop, loop->timeout_ms) < 0) return ZIRCON_ERROR;
    return ZIRCON_OK;
}

void event_loop_stop(event_loop_t *loop) {
    if (loop) loop->running = false;
}

event_backend_t event_loop_get_backend(event_loop_t *loop) {
    (void)loop;
    return EVENT_BACKEND_IO_URING;
}

event_backend_t event_loop_best_backend(void) {
    return EVENT_BACKEND_IO_URING;
}
#endif
