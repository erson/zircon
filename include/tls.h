#ifndef ZIRCON_TLS_H
#define ZIRCON_TLS_H
#include "connection.h"
#include <openssl/ssl.h>
#include <stdint.h>

typedef struct h2 h2_t;
typedef struct {
    char *data;
    size_t length;
    int file;
    off_t offset;
    size_t end;
    void *request;
} stream_response_t;
bool stream_prepare(connection_handler_t *handler, const char *ip, const char *request,
                    stream_response_t *result);
void stream_release(stream_response_t *result, bool complete);
SSL_CTX *tls_context(const server_config_t *cfg);
h2_t *h2_create(SSL *ssl, connection_handler_t *handler, const char *ip, uint64_t limit_ms);
void h2_free(h2_t *h);
event_flags_t h2_step(h2_t *h, event_flags_t events);
void h2_drain(h2_t *h);
bool h2_overdue(const h2_t *h);
#endif
