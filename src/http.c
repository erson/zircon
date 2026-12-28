#include "http.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <errno.h>
#include <arpa/inet.h>

#define HEURISTIC_READ_SIZE 16 // Max bytes to read for heuristic MIME detection

// Define the structure for magic byte sequences and MIME types
typedef struct {
    unsigned char *magic;
    size_t magic_len;
    const char *mime_type;
} magic_mime_map_t;

// Define the array of magic byte maps
static magic_mime_map_t magic_mime_maps[] = {
    // PNG: \x89PNG\r\n\x1a\n (8 bytes) -> image/png
    { (unsigned char *)"\x89PNG\r\n\x1a\n", 8, "image/png" },
    // JPEG: \xFF\xD8\xFF (3 bytes) -> image/jpeg (variants like JFIF, Exif start with this)
    { (unsigned char *)"\xFF\xD8\xFF", 3, "image/jpeg" },
    // GIF: GIF87a or GIF89a (6 bytes) -> image/gif
    { (unsigned char *)"GIF87a", 6, "image/gif" },
    { (unsigned char *)"GIF89a", 6, "image/gif" },
    // PDF: %PDF- (5 bytes, e.g., \x25PDF-) -> application/pdf
    { (unsigned char *)"%PDF-", 5, "application/pdf" }, // or { (unsigned char *)"\x25PDF-", 5, "application/pdf" }
    // ZIP: PK\x03\x04 (4 bytes) -> application/zip
    { (unsigned char *)"PK\x03\x04", 4, "application/zip" }
};

/**
 * Get appropriate MIME type based on file extension
 * 
 * This function determines the Content-Type header value based on the file extension.
 * Supports common web file types including HTML, CSS, JavaScript, images and more.
 *
 * @param path The file path to analyze
 * @return A string containing the MIME type (defaults to application/octet-stream)
 */
const char *http_get_mime_type(const char *path) {
    const char *ext = strrchr(path, '.');
    if (!ext) return "application/octet-stream";
    
    ext++; /* Skip the dot */
    
    if (strcasecmp(ext, "html") == 0 || strcasecmp(ext, "htm") == 0)
        return "text/html";
    if (strcasecmp(ext, "css") == 0)
        return "text/css";
    if (strcasecmp(ext, "js") == 0)
        return "application/javascript";
    if (strcasecmp(ext, "png") == 0)
        return "image/png";
    if (strcasecmp(ext, "jpg") == 0 || strcasecmp(ext, "jpeg") == 0)
        return "image/jpeg";
    if (strcasecmp(ext, "gif") == 0)
        return "image/gif";
    if (strcasecmp(ext, "svg") == 0)
        return "image/svg+xml";
    if (strcasecmp(ext, "ico") == 0)
        return "image/x-icon";
    if (strcasecmp(ext, "json") == 0)
        return "application/json";
    if (strcasecmp(ext, "xml") == 0)
        return "application/xml";
    if (strcasecmp(ext, "txt") == 0)
        return "text/plain";
    if (strcasecmp(ext, "pdf") == 0)
        return "application/pdf";
    if (strcasecmp(ext, "zip") == 0)
        return "application/zip";

    if (!strcasecmp(ext, "mjs")) return "application/javascript";
    if (!strcasecmp(ext, "wasm")) return "application/wasm";
    if (!strcasecmp(ext, "webmanifest")) return "application/manifest+json";
    if (!strcasecmp(ext, "woff")) return "font/woff";
    if (!strcasecmp(ext, "woff2")) return "font/woff2";
    if (!strcasecmp(ext, "ttf")) return "font/ttf";
    if (!strcasecmp(ext, "eot")) return "application/vnd.ms-fontobject";
    if (!strcasecmp(ext, "webp")) return "image/webp";
    // If no extension match, try heuristic detection based on magic numbers
    fprintf(stderr, "INFO: File extension not recognized for '%s'. Attempting heuristic MIME detection.\n", path);
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "Could not open file %s for heuristic MIME detection: %s\n", path, strerror(errno));
        return "application/octet-stream"; // Fallback if file can't be opened
    }

    unsigned char buffer[HEURISTIC_READ_SIZE];
    size_t bytes_read = fread(buffer, 1, HEURISTIC_READ_SIZE, fp);
    fclose(fp);

    if (bytes_read == 0) {
        // Empty file or read error, fallback
        return "application/octet-stream";
    }

    for (size_t i = 0; i < sizeof(magic_mime_maps) / sizeof(magic_mime_maps[0]); ++i) {
        if (bytes_read >= magic_mime_maps[i].magic_len) {
            if (memcmp(buffer, magic_mime_maps[i].magic, magic_mime_maps[i].magic_len) == 0) {
                fprintf(stderr, "INFO: Heuristic detection for '%s' identified MIME type as '%s'.\n", path, magic_mime_maps[i].mime_type);
                return magic_mime_maps[i].mime_type; // Found a match
            }
        }
    }
    
    fprintf(stderr, "INFO: Heuristic detection for '%s' found no matching magic number. Defaulting to application/octet-stream.\n", path);
    return "application/octet-stream"; // Default fallback
}

/**
 * Generate an ETag based on file metadata
 * 
 * Creates a weak ETag (prefixed with W/) based on the file's last modification time
 * and size. This allows browsers to cache content and validate freshness without
 * downloading the entire file again.
 *
 * @param mtime The file's last modification time
 * @param size The file size in bytes
 * @return A newly allocated string containing the ETag (caller must free)
 */
char *http_generate_etag(time_t mtime, size_t size) {
    char *etag = malloc(64);
    if (!etag) return NULL;
    
    /* Generate weak ETag based on modification time and size */
    snprintf(etag, 64, "W/\"%lx-%lx\"", (unsigned long)mtime, (unsigned long)size);
    return etag;
}

/**
 * Check if the client's provided ETag matches the server's ETag
 * 
 * This function checks if the If-None-Match header in the client's request
 * matches the ETag generated by the server. Used to implement HTTP 304
 * Not Modified responses for efficient caching.
 *
 * @param request The full HTTP request from the client
 * @param etag The server-generated ETag value
 * @return true if the ETags match, false otherwise
 */
bool http_check_etag_match(const char *request, const char *etag) {
    if (!request || !etag) return false;
    
    char value[1024];
    if (!http_header(request, "If-None-Match", value, sizeof(value))) return false;
    if (!strcmp(value, "*")) return true;
    if (!strncmp(etag, "W/", 2)) etag += 2;
    char *cursor = value;
    while (cursor) {
        char *tag = strsep(&cursor, ",");
        tag += strspn(tag, " \t");
        if (!strncmp(tag, "W/", 2)) tag += 2;
        size_t len = strcspn(tag, " \t");
        if (strlen(etag) == len && !memcmp(tag, etag, len) &&
            !tag[len + strspn(tag + len, " \t")]) return true;
    }
    return false;
}

bool http_header(const char *request, const char *name, char *out, size_t size) {
    const char *line = strstr(request, "\r\n");
    size_t n = strlen(name);
    while (line) {
        line += 2;
        const char *end = strstr(line, "\r\n");
        if (!end || line == end) break;
        if ((size_t)(end - line) > n && line[n] == ':' && !strncasecmp(line, name, n)) {
            line += n + 1;
            line += strspn(line, " \t");
            while (end > line && (end[-1] == ' ' || end[-1] == '\t')) end--;
            size_t len = end - line;
            if (len >= size) return false;
            memcpy(out, line, len);
            out[len] = 0;
            return true;
        }
        line = end;
    }
    return false;
}

// Return an exclusive end offset. Ignore malformed and multipart ranges.
int http_range(const char *value, size_t length, size_t *start, size_t *end) {
    if (strncasecmp(value, "bytes=", 6)) return 200;
    const char *first = value + 6;
    const char *dash = first + strspn(first, "0123456789");
    if (*dash != '-' || (dash == first && !dash[1])) return 200;
    const char *last = dash + 1;
    if (last[strspn(last, "0123456789")]) return 200;
    unsigned long long b = strtoull(last, NULL, 10);
    if (dash == first) {
        if (!b || !length) return 416;
        *start = b >= length ? 0 : length - b;
        *end = length;
    } else {
        unsigned long long a = strtoull(first, NULL, 10);
        if (*last && a > b) return 200;
        if (a >= length) return 416;
        *start = a;
        *end = !*last || b >= length ? length : b + 1;
    }
    return 206;
}

int http_quality(const char *value, const char *coding) {
    int wildcard = -1;
    while (*value) {
        value += strspn(value, " \t");
        size_t len = strcspn(value, ",; \t");
        const char *p = value + len;
        p += strspn(p, " \t");
        int q = 1000;
        if (*p == ';') {
            p++;
            p += strspn(p, " \t");
            if (strncasecmp(p, "q=", 2)) return 0;
            p += 2;
            if (*p != '0' && *p != '1') return 0;
            q = (*p++ - '0') * 1000;
            if (*p == '.') {
                p++;
                for (int scale = 100; scale && *p >= '0' && *p <= '9'; scale /= 10)
                    q += (*p++ - '0') * scale;
            }
            p += strspn(p, " \t");
        }
        if (q > 1000 || (*p && *p != ',')) return 0;
        if (len == strlen(coding) && !strncasecmp(value, coding, len)) return q;
        if (len == 1 && *value == '*') wildcard = q;
        value = *p ? p + 1 : p;
    }
    if (!strcmp(coding, "identity")) return wildcard == 0 ? 0 : 1;
    return wildcard < 0 ? 0 : wildcard;
}

bool http_parse_request(const char *buffer, size_t length, http_request_t *req) {
    if (!buffer || !req || !length) return false;
    const char *end = memchr(buffer, '\r', length);
    if (!end || end - buffer >= 288 || memchr(buffer, 0, end - buffer)) return false;
    const char *space = memchr(buffer, ' ', end - buffer);
    if (!space || space - buffer >= 16 || end - space < 11 || end[-9] != ' ') return false;
    size_t path_len = (size_t)(end - space - 10);
    if (!path_len || path_len >= sizeof(req->path)) return false;
    for (size_t i = 0; i < path_len; i++)
        if ((unsigned char)space[i + 1] <= ' ' || (unsigned char)space[i+1] >= 127) return false;
    char method[16];
    memcpy(method, buffer, space - buffer);
    method[space - buffer] = 0;
    memcpy(req->path, space + 1, path_len);
    req->path[path_len] = 0;
    memcpy(req->version, end - 8, 8);
    req->version[8] = 0;
    if (strcmp(req->version, "HTTP/1.1") && strcmp(req->version, "HTTP/1.0")) return false;
    if (strcmp(method, "GET") == 0) {
        req->method = HTTP_GET;
    } else if (strcmp(method, "HEAD") == 0) {
        req->method = HTTP_HEAD;
    } else if (strcmp(method, "POST") == 0) {
        req->method = HTTP_POST;
    } else if (!strcmp(method, "PUT")) {
        req->method = HTTP_PUT;
    } else if (!strcmp(method, "PATCH")) {
        req->method = HTTP_PATCH;
    } else if (!strcmp(method, "DELETE")) {
        req->method = HTTP_DELETE;
    } else if (!strcmp(method, "OPTIONS")) {
        req->method = HTTP_OPTIONS;
    } else {
        req->method = HTTP_UNSUPPORTED;
        return false;
    }

    return true;
}

// Validate framing before routing. Scalar lookups alone cannot detect duplicates.
bool http_validate_fields(const char *request, bool require_host, bool *keep_alive, char host[320], size_t *length) {
    *length = 0;
    const char *line = strstr(request, "\r\n");
    bool length_seen = false;
    host[0] = 0;
    if (!line) return false;
    while (true) {
        line += 2;
        const char *end = strstr(line, "\r\n");
        if (!end) return false;
        if (end == line) break;
        size_t n = strspn(line, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'*+-.^_`|~");
        if (!n || line[n] != ':') return false;
        const char *value = line + n + 1;
        value += strspn(value, " \t");
        const char *tail = end;
        while (tail > value && (tail[-1] == ' ' || tail[-1] == '\t')) tail--;
        for (const char *p = value; p < tail; p++)
            if (((unsigned char)*p < 32 && *p != '\t') || *p == 127) return false;
        if (n == 4 && !strncasecmp(line, "Host", n)) {
            size_t len = (size_t)(tail-value);
            if (*host || !len || len >= 320) return false;
            memcpy(host, value, len);
            host[len] = 0;
            char *port = NULL;
            if (*host == '[') {
                char *bracket = strchr(host, ']');
                if (!bracket || (bracket[1] && bracket[1] != ':')) return false;
                if (bracket[1]) port = bracket + 1;
                *bracket = 0;
                struct in6_addr addr;
                if (inet_pton(AF_INET6, host + 1, &addr) != 1) return false;
                *bracket = ']';
            } else {
                port = strchr(host, ':');
                if (port) *port = 0;
                if (!*host || host[strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_")])
                    return false;
            }
            if (port) {
                *port++ = 0;
                if (!*port || strlen(port) > 5 || port[strspn(port, "0123456789")] || atoi(port) > 65535)
                    return false;
            }
        } else if (n == 17 && !strncasecmp(line, "Transfer-Encoding", n)) {
            return false;
        } else if (n == 14 && !strncasecmp(line, "Content-Length", n)) {
            if (length_seen || value == tail) return false;
            for (; value < tail; value++) {
                unsigned digit = (unsigned)(*value - '0');
                if (digit > 9 || *length > (SIZE_MAX - digit) / 10) return false;
                *length = *length * 10 + digit;
            }
            length_seen = true;
        } else if (n == 10 && !strncasecmp(line, "Connection", n)) {
            while (value < tail) {
                value += strspn(value, " \t,");
                size_t size = strcspn(value, ", \t\r\n");
                if (size == 5 && !strncasecmp(value, "close", 5)) *keep_alive = false;
                value += size;
            }
        }
        line = end;
    }
    return *host || !require_host;
}
