#ifndef ZIRCON_METRICS_H
#define ZIRCON_METRICS_H
#include <stddef.h>
#include <stdbool.h>
void metrics_cache(bool hit);
void metrics_begin(void);
void metrics_worker(bool started);
void metrics_connection(bool accepted, bool transition);
void metrics_record(unsigned status, size_t bytes, double ms, const char *coding);
void metrics_render(char out[4096]);
#endif
