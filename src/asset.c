#include "asset.h"
#include "metrics.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

bool is_allowed_file_type(const char *path) {
    const char *ext = strrchr(path, '.');
    if (!ext) return false;

    const char *allowed[] = {
        ".html", ".htm", ".css", ".js", ".mjs", ".wasm", ".webmanifest", ".txt", ".ico",
        ".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg",
        ".woff", ".woff2", ".ttf", ".eot", ".json", ".xml",
        ".pdf", ".zip", NULL
    };

    for (const char **a = allowed; *a; a++) {
        if (strcasecmp(ext, *a) == 0) return true;
    }
    return false;
}

bool fingerprinted(const char *path) {
    const char *ext = strrchr(path, '.');
    if (!ext || (strcasecmp(ext, ".js") && strcasecmp(ext, ".css"))) return false;
    const char *hash = ext;
    while (hash > path && isxdigit((unsigned char)hash[-1])) hash--;
    return ext - hash >= 8 && hash > path && (hash[-1] == '.' || hash[-1] == '-');
}

// Routing needs the original openat or fstat error after cleanup.
static void close_preserving_errno(int fd) {
    int saved = errno;
    close(fd);
    errno = saved;
}

// Resolve every component relative to the already-open directory.
int open_asset(int root, const char *path, const char *suffix, struct stat *st) {
    char name[272];
    if (snprintf(name, sizeof(name), "%s%s", path + 1, suffix) >= (int)sizeof(name)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    char *part = name, *slash;
    int dir = root;
    while ((slash = strchr(part, '/'))) {
        *slash = 0;
        int next = openat(dir, part, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        if (dir != root) close_preserving_errno(dir);
        if (next < 0) return -1;
        dir = next;
        part = slash + 1;
    }
    int fd = openat(dir, part, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (dir != root) close_preserving_errno(dir);
    if (fd < 0) return -1;
    if (fstat(fd, st)) {
        close_preserving_errno(fd);
        return -1;
    }
    if (!S_ISREG(st->st_mode)) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    return fd;
}

static struct timespec change_time(const struct stat *st) {
#ifdef __APPLE__
    return st->st_ctimespec;
#else
    return st->st_ctim;
#endif
}

static void drop_entry(asset_entry_t *entry) {
    if (entry->name[0]) close(entry->fd);
    entry->name[0] = 0;
}

// A single component permits no-follow revalidation without walking parent directories.
int open_static(asset_cache_t *cache, int root, const char *path, struct stat *st) {
    if (strchr(path + 1, '/') || strlen(path) >= 256)
        return open_asset(root, path, "", st);
    unsigned hash = (unsigned)root;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) hash = hash * 31 + *p;
    asset_entry_t *entry = &cache->slots[hash % 16];
    if (entry->root == root && !strcmp(entry->name, path) &&
        !fstatat(root, path + 1, st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st->st_mode) &&
        st->st_dev == entry->device && st->st_ino == entry->inode) {
        struct timespec t = change_time(st);
        if (t.tv_sec == entry->changed.tv_sec && t.tv_nsec == entry->changed.tv_nsec) {
            int copy = fcntl(entry->fd, F_DUPFD_CLOEXEC, 0);
            if (copy >= 0) {
                if (cache->metrics) metrics_cache(true);
                return copy;
            }
        }
    }
    drop_entry(entry);
    if (cache->metrics) metrics_cache(false);
    int fd = open_asset(root, path, "", st);
    if (fd < 0 && errno == EMFILE) {
        asset_cache_close(cache);
        return open_asset(root, path, "", st);
    }
    if (fd >= 0 && (entry->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0)) >= 0) {
        entry->root = root;
        entry->inode = st->st_ino;
        entry->device = st->st_dev;
        entry->changed = change_time(st);
        strcpy(entry->name, path);
    }
    return fd;
}

void asset_cache_close(asset_cache_t *cache) {
    for (unsigned i = 0; i < 16; i++) drop_entry(&cache->slots[i]);
}

bool asset_fresh(const struct stat *variant, const struct stat *original) {
    if (variant->st_mtime != original->st_mtime) return variant->st_mtime > original->st_mtime;
#ifdef __APPLE__
    return variant->st_mtimespec.tv_nsec >= original->st_mtimespec.tv_nsec;
#else
    return variant->st_mtim.tv_nsec >= original->st_mtim.tv_nsec;
#endif
}
