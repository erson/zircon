#include "cors.h"
#include "http.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static bool contains(const char *list, const char *item, bool fold) {
    size_t len = strlen(item);
    while (*list) {
        list += strspn(list, " \t");
        size_t n = strcspn(list, ", \t");
        if (n && len == n && !(fold ? strncasecmp(list, item, n) : strncmp(list, item, n))) return true;
        list += n;
        list += strspn(list, ", \t");
    }
    return false;
}

bool cors_option(cors_t *policy, const char *key, const char *value) {
    char copy[256];
    if (strlen(value) >= sizeof(copy)) return false;
    strcpy(copy, value);
    bool origins = !strcmp(key, "cors_origin"), methods = !strcmp(key, "cors_methods");
    bool expose = !strcmp(key, "cors_expose");
    if (!origins && !methods && !expose && strcmp(key, "cors_headers")) return false;
    if (strlen(value) >= (origins ? sizeof(policy->origins) :
                          methods ? sizeof(policy->methods) : sizeof(policy->headers))) return false;
    char *cursor = copy, *token;
    while ((token = strsep(&cursor, ","))) {
        token += strspn(token, " ");
        size_t n = strlen(token);
        while (n && token[n-1] == ' ') token[--n] = 0;
        if (!n) return false;
        if (origins) {
            size_t scheme = !strncmp(token, "https://", 8) ? 8 : !strncmp(token, "http://", 7) ? 7 : 0;
            if (!scheme || n <= scheme ||
                strspn(token+scheme, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:[]") != n-scheme)
                return false;
        } else if (methods) {
            if (strcmp(token, "GET") && strcmp(token, "HEAD")) return false;
        } else if (strspn(token, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != n)
            return false;
    }
    strcpy(origins ? policy->origins : methods ? policy->methods :
           expose ? policy->expose : policy->headers, value);
    return true;
}

bool cors_response(const cors_t *p, const char *request, const char *method, char out[1024]) {
    *out = 0;
    if (!*p->origins) return false;
    strcpy(out, "Vary: Origin\r\n");
    char origin[256], requested[32], fields[1024];
    if (!http_header(request, "Origin", origin, sizeof(origin)) || !contains(p->origins, origin, false))
        return false;
    const char *methods = *p->methods ? p->methods : "GET, HEAD";
    const char *headers = *p->headers ? p->headers : "Content-Type, Range";
    if (!method) {
        if (!http_header(request, "Access-Control-Request-Method", requested, sizeof(requested))) return false;
        method = requested;
        if (http_header(request, "Access-Control-Request-Headers", fields, sizeof(fields))) {
            char *list = fields, *field;
            while ((field = strsep(&list, ","))) {
                field += strspn(field, " \t");
                size_t n = strlen(field);
                while (n && (field[n-1] == ' ' || field[n-1] == '\t')) field[--n] = 0;
                if (!contains(headers, field, true)) return false;
            }
        }
    }
    if (!contains(methods, method, false)) return false;
    int n = snprintf(out, 1024, "Vary: Origin\r\nAccess-Control-Allow-Origin: %s\r\n"
        "Access-Control-Allow-Methods: %s\r\nAccess-Control-Allow-Headers: %s\r\n"
        "Access-Control-Expose-Headers: %s\r\n%s", origin, methods, headers,
        *p->expose ? p->expose : "ETag, Content-Range",
        p->credentials ? "Access-Control-Allow-Credentials: true\r\n" : "");
    return n > 0 && n < 1024;
}
