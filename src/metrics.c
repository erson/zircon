#include "metrics.h"
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>

static atomic_ulong hits, misses;
static atomic_ulong active, closed, requests, transferred, classes[6], compressed, buckets[5], usec;
static const unsigned bounds[] = {1, 5, 25, 100, 1000};
static struct timespec started;

void metrics_cache(bool hit) {
    if (hit) hits++;
    else misses++;
}

void metrics_begin(void) {
    clock_gettime(CLOCK_MONOTONIC, &started);
}

static atomic_uint workers, busy;

void metrics_worker(bool started_worker) {
    if (started_worker) workers++;
    else workers--;
}

void metrics_connection(bool accepted, bool transition) {
    if (transition) {
        if (accepted) busy++;
        else busy--;
    }
    if (accepted) active++;
    else { active--; closed++; }
}

void metrics_record(unsigned status, size_t bytes, double ms, const char *coding) {
    transferred += bytes;
    classes[status / 100]++;
    if (coding && strcmp(coding, "identity")) compressed++;
    usec += (unsigned long)(ms * 1000);
    for (unsigned i = 0; i < 5; i++)
        if (ms <= bounds[i]) buckets[i]++;
    requests++;
}

void metrics_render(char out[4096]) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int n = snprintf(out, 4096,
        "zircon_connections_active %lu\nzircon_connections_closed_total %lu\n"
        "zircon_requests_total %lu\nzircon_body_bytes_total %lu\n"
        "zircon_compressed_total %lu\nzircon_uptime_seconds %.3f\n",
        (unsigned long)active, (unsigned long)closed, (unsigned long)requests,
        (unsigned long)transferred, (unsigned long)compressed,
        now.tv_sec - started.tv_sec + (now.tv_nsec - started.tv_nsec) / 1e9);
    n += snprintf(out + n, 4096 - n,
                  "zircon_cache_hits_total %lu\nzircon_cache_misses_total %lu\n",
                  (unsigned long)hits, (unsigned long)misses);
    n += snprintf(out + n, 4096 - n,
                  "zircon_workers %u\nzircon_workers_with_connections %u\n",
                  (unsigned)workers, (unsigned)busy);
    for (unsigned i = 2; i <= 5; i++)
        n += snprintf(out + n, 4096 - n, "zircon_responses_total{class=\"%uxx\"} %lu\n",
                      i, (unsigned long)classes[i]);
    n += snprintf(out + n, 4096 - n, "# TYPE zircon_duration_seconds histogram\n");
    for (unsigned i = 0; i < 5; i++)
        n += snprintf(out + n, 4096 - n, "zircon_duration_seconds_bucket{le=\"%g\"} %lu\n",
                      bounds[i] / 1000., (unsigned long)buckets[i]);
    unsigned long count = requests;
    snprintf(out + n, 4096 - n,
        "zircon_duration_seconds_bucket{le=\"+Inf\"} %lu\n"
        "zircon_duration_seconds_count %lu\nzircon_duration_seconds_sum %.6f\n",
        count, count, (unsigned long)usec / 1e6);
}
