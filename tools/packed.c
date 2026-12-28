#define _DARWIN_C_SOURCE
#define _XOPEN_SOURCE 700
#include <errno.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>
#include "metadata.h"

#ifdef __APPLE__
__asm__(".const\n.globl _payload\n_payload:\n.incbin \"data\"\n.text");
#else
__asm__(".section .rodata\n.globl payload\npayload:\n.incbin \"data\"\n.text");
#endif
extern const unsigned char payload[];
extern int zircon_main(int argc, char **argv);
static char root[] = "/tmp/zircon-site-XXXXXX";
static const struct asset {
    const char *name;
    size_t offset, compressed, length;
} assets[] = {
#include "assets.h"
};

static int erase(const char *path, const struct stat *st, int type, struct FTW *info) {
    (void)st; (void)type; (void)info;
    return remove(path);
}

static void cleanup(void) {
    if (nftw(root, erase, 16, FTW_DEPTH | FTW_PHYS)) perror("Site cleanup");
}

static int extract(const struct asset *asset) {
    char path[512];
    if (snprintf(path, sizeof(path), "%s/%s", root, asset->name) >= (int)sizeof(path)) return 1;
    for (char *p = path + strlen(root) + 1; (p = strchr(p, '/')); p++) {
        *p = 0;
        if (mkdir(path, 0700) && errno != EEXIST) return 1;
        *p = '/';
    }
    FILE *file = fopen(path, "wbx");
    if (!file) return 1;
    z_stream stream = {0};
    if (inflateInit(&stream) != Z_OK) { fclose(file); return 1; }
    unsigned char buffer[65536];
    size_t offset = 0, total = 0;
    int rc;
    do {
        if (!stream.avail_in && offset < asset->compressed) {
            size_t n = asset->compressed - offset;
            if (n > sizeof(buffer)) n = sizeof(buffer);
            stream.next_in = (Bytef *)payload + asset->offset + offset;
            stream.avail_in = (uInt)n;
            offset += n;
        }
        stream.next_out = buffer;
        stream.avail_out = sizeof(buffer);
        rc = inflate(&stream, Z_NO_FLUSH);
        size_t n = sizeof(buffer) - stream.avail_out;
        if (n > asset->length - total || fwrite(buffer, 1, n, file) != n) {
            rc = Z_ERRNO;
            break;
        }
        total += n;
    } while (rc == Z_OK);
    inflateEnd(&stream);
    return fclose(file) || rc != Z_STREAM_END || total != asset->length;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--about")) {
        puts(SITE_INFO);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--version")) return zircon_main(argc, argv);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--root") || !strcmp(argv[i], "--config") ||
            (i == 1 && argv[i][0] != '-')) {
            fprintf(stderr, "Packed sites use their embedded root and command-line options only\n");
            return 1;
        }
    }
    if (!mkdtemp(root)) { perror("Temporary directory"); return 1; }
    if (atexit(cleanup)) { cleanup(); return 1; }
    for (size_t i = 0; i < sizeof(assets)/sizeof(*assets); i++) {
        if (extract(&assets[i])) {
            fprintf(stderr, "Cannot unpack %s\n", assets[i].name);
            return 1;
        }
    }
    if (argc == 2 && !strcmp(argv[1], "--verify")) {
        printf("Verified %zu files\n", sizeof(assets)/sizeof(*assets));
        return 0;
    }
    char **args = calloc(argc + 4, sizeof(*args));
    if (!args) return 1;
    args[0] = argv[0];
    args[1] = "serve";
    for (int i = 1; i < argc; i++) args[i+1] = argv[i];
    args[argc+1] = "--root";
    args[argc+2] = root;
    int result = zircon_main(argc+3, args);
    free(args);
    return result;
}
