#include "rules.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    char path[256], value[512];
    int status;
} rule_t;

struct rules {
    unsigned count;
    rule_t items[64];
};

static bool local_path(const char *s) {
    return *s == '/' && !strstr(s, "//") && !strchr(s, '\\') && !strstr(s, "..") &&
           !strpbrk(s, " \t\r\n");
}

static const char *match(const char *pattern, const char *path) {
    size_t n = strlen(pattern);
    if (pattern[n-1] == '*')
        return strncmp(pattern, path, n-1) ? NULL : path + n-1;
    return strcmp(pattern, path) ? NULL : "";
}

int rules_redirect(const rules_t *rules, const char *path, const char *query, char location[1024]) {
    if (!rules) return 0;
    for (unsigned i = 0; i < rules->count; i++) {
        const rule_t *r = &rules->items[i];
        if (!r->status) continue;
        const char *suffix = match(r->path, path);
        if (!suffix) continue;
        const char *slot = strstr(r->value, ":splat");
        int n = snprintf(location, 1024, "%.*s%s%s",
                         slot ? (int)(slot-r->value) : (int)strlen(r->value), r->value,
                         slot ? suffix : "", strchr(r->value, '?') ? "" : query);
        if (n < 0 || n >= 1024 || !local_path(location)) return -1;
        return r->status;
    }
    return 0;
}

bool valid_header(const char *line) {
    size_t n = strspn(line, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-");
    if (!n || strncmp(line + n, ": ", 2) || !line[n+2]) return false;
    for (const unsigned char *p = (const unsigned char *)line; *p; p++)
        if (*p < 32 || *p > 126) return false;
    return !strncasecmp(line, "X-", 2) || !strncasecmp(line, "Cache-Control: ", 15) ||
           !strncasecmp(line, "Link: ", 6) || !strncasecmp(line, "Content-Language: ", 18);
}

bool rules_headers(const rules_t *rules, const char *path, char out[2048], const char **cache) {
    *out = 0;
    if (!rules) return true;
    for (unsigned i = 0; i < rules->count; i++) {
        const rule_t *r = &rules->items[i];
        if (r->status || !match(r->path, path)) continue;
        if (!strncasecmp(r->value, "Cache-Control: ", 15)) {
            *cache = r->value + 15;
            continue;
        }
        if (!strcasecmp(r->value, "X-Content-Type-Options: nosniff")) continue;
        if (strlen(out) + strlen(r->value) + 2 >= 2048) return false;
        strcat(out, r->value);
        strcat(out, "\r\n");
    }
    return true;
}

static bool read_rules(int root, const char *file, bool redirects, rules_t **out) {
    int fd = openat(root, file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); return false; }
    FILE *f = fdopen(fd, "r");
    if (!f) { close(fd); return false; }
    if (!*out) *out = calloc(1, sizeof(**out));
    bool ok = *out != NULL;
    char line[800], path[256] = "";
    unsigned number = 0;
    while (ok && fgets(line, sizeof(line), f)) {
        number++;
        if (!strchr(line, '\n') && !feof(f)) { ok = false; break; }
        line[strcspn(line, "\n")] = 0;
        size_t n = strlen(line);
        if (n && line[n-1] == '\r') line[n-1] = 0;
        char *text = line + strspn(line, " \t");
        if (!*text || *text == '#') continue;
        if ((*out)->count == 64) { ok = false; break; }
        rule_t *r = &(*out)->items[(*out)->count];
        if (redirects) {
            char extra;
            if (sscanf(text, "%255s %511s %3d %c", path, r->value, &r->status, &extra) != 3 ||
                !local_path(r->value) || (r->status != 301 && r->status != 302 &&
                r->status != 307 && r->status != 308)) { ok = false; break; }
            const char *slot = strstr(r->value, ":splat");
            if (slot && slot[6]) { ok = false; break; }
        } else if (line == text) {
            if (strlen(text) >= sizeof(path)) { ok = false; break; }
            strcpy(path, text);
        } else {
            if (!valid_header(text) || strlen(text) >= sizeof(r->value) ||
                (!strncasecmp(text, "X-Content-Type-Options:", 23) &&
                 strcasecmp(text, "X-Content-Type-Options: nosniff")) ||
                !strncasecmp(text, "X-Frame-Options:", 16) || !strncasecmp(text, "X-XSS-Protection:", 17)) {
                ok = false; break;
            }
            strcpy(r->value, text);
        }
        char *star = strchr(path, '*');
        if (!local_path(path) || (star && star[1])) { ok = false; break; }
        if (!redirects && line == text) continue;
        strcpy(r->path, path);
        (*out)->count++;
    }
    if (ferror(f)) ok = false;
    fclose(f);
    if (!ok) fprintf(stderr, "%s:%u: invalid rule\n", file, number);
    return ok;
}

bool rules_load(int root, rules_t **out) {
    if (!read_rules(root, "_redirects", true, out) || !read_rules(root, "_headers", false, out))
        return false;
    if (!*out) return true;
    // Exact and prefix matches overlap only along the same prefix chain.
    for (unsigned i = 0; i < (*out)->count; i++) {
        const rule_t *r = &(*out)->items[i];
        if (r->status) continue;
        char path[256], headers[2048];
        const char *cache = NULL;
        strcpy(path, r->path);
        path[strcspn(path, "*")] = 0;
        if (!rules_headers(*out, path, headers, &cache)) {
            fprintf(stderr, "_headers: combined fields exceed 2047 bytes at %s\n", path);
            return false;
        }
    }
    for (unsigned i = 0; i < (*out)->count; i++) {
        const rule_t *r = &(*out)->items[i];
        if (!r->status) continue;
        char path[1024], next[1024];
        strcpy(path, r->path);
        path[strcspn(path, "*")] = 0;
        for (unsigned depth = 0; ; depth++) {
            int status = rules_redirect(*out, path, "", next);
            if (!status) break;
            if (status < 0 || depth >= (*out)->count) {
                fprintf(stderr, "Invalid redirect chain from %s\n", r->path);
                return false;
            }
            next[strcspn(next, "?")] = 0;
            strcpy(path, next);
        }
    }
    return true;
}
