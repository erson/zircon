#ifndef ZIRCON_CORS_H
#define ZIRCON_CORS_H
#include <stdbool.h>
typedef struct {
    char origins[256], methods[64], headers[160], expose[160];
    bool credentials;
} cors_t;
bool cors_option(cors_t *policy, const char *key, const char *value);
bool cors_response(const cors_t *policy, const char *request, const char *method, char out[1024]);
#endif
