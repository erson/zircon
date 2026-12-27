#ifndef ZIRCON_ASSET_H
#define ZIRCON_ASSET_H
#include <stdbool.h>
#include <sys/stat.h>
#include <time.h>

typedef struct {
    char name[256];
    int fd, root;
    ino_t inode;
    dev_t device;
    struct timespec changed;
} asset_entry_t;

typedef struct {
    asset_entry_t slots[16];
    bool metrics;
} asset_cache_t;

int open_asset(int root, const char *path, const char *suffix, struct stat *st);
int open_static(asset_cache_t *cache, int root, const char *path, struct stat *st);
void asset_cache_close(asset_cache_t *cache);
bool fingerprinted(const char *path);
bool is_allowed_file_type(const char *path);
bool asset_fresh(const struct stat *variant, const struct stat *original);
#endif
