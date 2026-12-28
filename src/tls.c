#include "server.h"
#ifdef ZIRCON_TLS
#include "tls.h"
#include <nghttp2/nghttp2.h>
#include <openssl/err.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

static int alpn(SSL *ssl, const unsigned char **out, unsigned char *outlen,
                const unsigned char *in, unsigned int len, void *arg) {
    (void)ssl;
    (void)arg;
    static const unsigned char protocols[] = "\x02h2\x08http/1.1";
    unsigned char *chosen;
    if (SSL_select_next_proto(&chosen, outlen, protocols, sizeof(protocols)-1, in, len)
        != OPENSSL_NPN_NEGOTIATED) return SSL_TLSEXT_ERR_ALERT_FATAL;
    *out = chosen;
    return SSL_TLSEXT_ERR_OK;
}

static int no_prompt(char *buf, int size, int rw, void *data) {
    (void)buf; (void)size; (void)rw; (void)data;
    return 0;
}

SSL_CTX *tls_context(const server_config_t *cfg) {
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx) return NULL;
    SSL_CTX_set_default_passwd_cb(ctx, no_prompt);
    if (!SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) ||
        !SSL_CTX_set_cipher_list(ctx, "ECDHE+AESGCM:ECDHE+CHACHA20") ||
        SSL_CTX_use_certificate_chain_file(ctx, cfg->cert) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, cfg->key, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(ctx) != 1) {
        ERR_print_errors_fp(stderr);
        SSL_CTX_free(ctx);
        return NULL;
    }
    SSL_CTX_set_options(ctx, SSL_OP_NO_RENEGOTIATION | SSL_OP_NO_COMPRESSION);
    SSL_CTX_set_alpn_select_cb(ctx, alpn, NULL);
    return ctx;
}

typedef struct stream {
    struct stream *next;
    char method[16], path[256], fields[8192];
    char authority[320];
    bool host_seen, authority_seen;
    uint64_t began;
    size_t used, position;
    stream_response_t response;
} stream_t;

struct h2 {
    SSL *ssl;
    connection_handler_t *handler;
    const char *ip;
    nghttp2_session *session;
    unsigned char buffer[16384];
    const uint8_t *pending;
    size_t remaining;
    stream_t *streams;
    uint64_t created, limit;
    bool draining, opened;
};

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int begin(nghttp2_session *s, const nghttp2_frame *frame, void *arg) {
    (void)arg;
    if (frame->headers.cat != NGHTTP2_HCAT_REQUEST) return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
    stream_t *stream = calloc(1, sizeof(*stream));
    if (!stream) return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
    if (nghttp2_session_set_stream_user_data(s, frame->hd.stream_id, stream)) {
        free(stream);
        return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
    }
    h2_t *h = arg;
    stream->began = now_ms();
    h->opened = true;
    stream->next = h->streams;
    h->streams = stream;
    return 0;
}

static int field(nghttp2_session *s, const nghttp2_frame *frame, const uint8_t *key,
                 size_t k, const uint8_t *val, size_t v, uint8_t flags, void *arg) {
    (void)flags; (void)arg;
    stream_t *st = nghttp2_session_get_stream_user_data(s, frame->hd.stream_id);
    if (!st || !k || k > 256 || v > 8192 || memchr(val, 0, v) ||
        memchr(val, '\r', v) || memchr(val, '\n', v)) return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
    if (!strcmp((const char *)key, ":path") || !strcmp((const char *)key, ":method")) {
        bool path = key[1] == 'p';
        if (!v || v >= (path ? sizeof(st->path) : sizeof(st->method)) || memchr(val, ' ', v))
            return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
        memcpy(path ? st->path : st->method, val, v);
        return 0;
    }
    if (!strcmp((const char *)key, ":authority") || !strcmp((const char *)key, "host")) {
        bool *seen = *key == ':' ? &st->authority_seen : &st->host_seen;
        if (*seen || !v || v >= sizeof(st->authority)) return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
        *seen = true;
        if (*st->authority)
            return strcasecmp(st->authority, (const char *)val) ? NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE : 0;
        memcpy(st->authority, val, v);
        key = (const uint8_t *)"Host";
        k = 4;
    }
    else if (key[0] == ':') return 0;
    if (st->used + k + v + 4 >= sizeof(st->fields)) return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
    st->used += snprintf(st->fields + st->used, sizeof(st->fields)-st->used,
                         "%s: %s\r\n", (const char *)key, (const char *)val);
    return 0;
}

static ssize_t read_data(nghttp2_session *s, int32_t id, uint8_t *buf, size_t size,
                         uint32_t *flags, nghttp2_data_source *source, void *arg) {
    (void)s; (void)id; (void)arg;
    stream_t *st = source->ptr;
    stream_response_t *r = &st->response;
    size_t count = 0;
    if (st->position < r->length) {
        count = r->length - st->position;
        if (count > size) count = size;
        memcpy(buf, r->data + st->position, count);
        st->position += count;
    } else if ((size_t)r->offset < r->end) {
        count = r->end - r->offset;
        ssize_t n = pread(r->file, buf, count > size ? size : count, r->offset);
        if (n <= 0) return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
        r->offset += n;
        count = n;
    }
    if (st->position == r->length && (size_t)r->offset >= r->end) *flags |= NGHTTP2_DATA_FLAG_EOF;
    return (ssize_t)count;
}

static int received(nghttp2_session *s, const nghttp2_frame *frame, void *arg) {
    if (frame->hd.type != NGHTTP2_HEADERS) return 0;
    h2_t *h = arg;
    int32_t id = frame->hd.stream_id;
    stream_t *st = nghttp2_session_get_stream_user_data(s, id);
    if (!st || !(frame->hd.flags & NGHTTP2_FLAG_END_STREAM) || !*st->path ||
        st->response.request || h->draining)
        return nghttp2_submit_rst_stream(s, 0, id, NGHTTP2_REFUSED_STREAM);
    // The periodic check can run after the last header arrives.
    if (now_ms() - st->began > h->limit)
        return nghttp2_submit_rst_stream(s, 0, id, NGHTTP2_REFUSED_STREAM);
    char request[8600];
    snprintf(request, sizeof(request), "%s %s HTTP/1.1\r\n%s\r\n", st->method, st->path, st->fields);
    if (!stream_prepare(h->handler, h->ip, request, &st->response))
        return nghttp2_submit_rst_stream(s, 0, id, NGHTTP2_INTERNAL_ERROR);
    char *line = st->response.data;
    nghttp2_nv fields[96] = {{(uint8_t *)":status", (uint8_t *)line+9, 7, 3, 0}};
    size_t n = 1;
    line = strstr(line, "\r\n") + 2;
    while (*line != '\r') {
        char *end = strstr(line, "\r\n"), *colon = strchr(line, ':');
        if (!end || !colon || colon >= end || n == 96) return NGHTTP2_ERR_CALLBACK_FAILURE;
        for (char *p = line; p < colon; p++) *p = (char)tolower((unsigned char)*p);
        if (strncmp(line, "connection:", 11)) {
            char *value = colon+1;
            while (value < end && *value == ' ') value++;
            fields[n++] = (nghttp2_nv){(uint8_t *)line, (uint8_t *)value,
                (size_t)(colon-line), (size_t)(end-value), 0};
        }
        line = end + 2;
    }
    st->position = (size_t)(line + 2 - st->response.data);
    nghttp2_data_provider provider = {.source.ptr = st, .read_callback = read_data};
    bool body = st->position < st->response.length || (size_t)st->response.offset < st->response.end;
    return nghttp2_submit_response(s, id, fields, n, body ? &provider : NULL);
}

static int closed(nghttp2_session *s, int32_t id, uint32_t code, void *arg) {
    (void)arg;
    stream_t *st = nghttp2_session_get_stream_user_data(s, id);
    if (st) {
        h2_t *h = arg;
        stream_t **p = &h->streams;
        while (*p && *p != st) p = &(*p)->next;
        if (*p) *p = st->next;
        stream_release(&st->response, code == NGHTTP2_NO_ERROR);
        free(st);
    }
    return 0;
}

h2_t *h2_create(SSL *ssl, connection_handler_t *handler, const char *ip, uint64_t limit_ms) {
    h2_t *h = calloc(1, sizeof(*h));
    nghttp2_session_callbacks *cb;
    if (!h || nghttp2_session_callbacks_new(&cb)) { free(h); return NULL; }
    h->ssl = ssl;
    h->handler = handler;
    h->ip = ip;
    h->created = now_ms();
    h->limit = limit_ms;
    nghttp2_session_callbacks_set_on_begin_headers_callback(cb, begin);
    nghttp2_session_callbacks_set_on_header_callback(cb, field);
    nghttp2_session_callbacks_set_on_frame_recv_callback(cb, received);
    nghttp2_session_callbacks_set_on_stream_close_callback(cb, closed);
    int rc = nghttp2_session_server_new(&h->session, cb, h);
    nghttp2_session_callbacks_del(cb);
    nghttp2_settings_entry settings[] = {{NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 32},
                                         {NGHTTP2_SETTINGS_MAX_HEADER_LIST_SIZE, 8192}};
    if (rc || nghttp2_submit_settings(h->session, 0, settings, 2)) {
        h2_free(h);
        return NULL;
    }
    return h;
}

// A stream without a response still waits for the end of its request.
// So does a connection that has not yet opened its first stream.
bool h2_overdue(const h2_t *h) {
    uint64_t now = now_ms();
    if (!h->opened && now - h->created > h->limit) return true;
    for (const stream_t *st = h->streams; st; st = st->next)
        if (!st->response.request && now - st->began > h->limit) return true;
    return false;
}

void h2_drain(h2_t *h) {
    h->draining = true;
    nghttp2_submit_goaway(h->session, 0, nghttp2_session_get_last_proc_stream_id(h->session),
                          NGHTTP2_NO_ERROR, NULL, 0);
}

void h2_free(h2_t *h) {
    if (!h) return;
    nghttp2_session_del(h->session);
    while (h->streams) {
        stream_t *st = h->streams;
        h->streams = st->next;
        stream_release(&st->response, false);
        free(st);
    }
    free(h);
}

event_flags_t h2_step(h2_t *h, event_flags_t events) {
    nghttp2_session *s = h->session;
    if ((events & EVENT_READ) && !h->remaining) {
        do {
            ERR_clear_error();
            int n = SSL_read(h->ssl, h->buffer, sizeof(h->buffer));
            if (n <= 0) {
                int err = SSL_get_error(h->ssl, n);
                if (err != SSL_ERROR_WANT_READ) return EVENT_ERROR;
                break;
            }
            if (nghttp2_session_mem_recv(s, h->buffer, n) != n) return EVENT_ERROR;
        } while (SSL_pending(h->ssl));
    }
    for (int i = 0; i < 16; i++) {
        if (!h->remaining) {
            ssize_t n = nghttp2_session_mem_send(s, &h->pending);
            if (n < 0) return EVENT_ERROR;
            if (!n) return nghttp2_session_want_read(s) ? EVENT_READ : EVENT_ERROR;
            h->remaining = (size_t)n;
        }
        ERR_clear_error();
        int n = SSL_write(h->ssl, h->pending, (int)h->remaining);
        if (n <= 0) {
            int err = SSL_get_error(h->ssl, n);
            return err == SSL_ERROR_WANT_WRITE ? EVENT_WRITE :
                   err == SSL_ERROR_WANT_READ ? EVENT_READ : EVENT_ERROR;
        }
        h->remaining -= n;
        h->pending += n;
    }
    return EVENT_READ | EVENT_WRITE;
}
#endif
