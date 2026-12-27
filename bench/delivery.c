// Local immutable fixture only. Do not map mutable document roots.
#include "platform/sendfile.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(void) {
    char path[] = "/tmp/zircon-delivery-XXXXXX";
    int file = mkstemp(path), pair[2];
    char data[4096], buf[4096];
    memset(data, 'a', sizeof(data));
    assert(file >= 0 && write(file, data, sizeof(data)) == sizeof(data));
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    const char *map = mmap(NULL, sizeof(data), PROT_READ, MAP_PRIVATE, file, 0);
    assert(map != MAP_FAILED);
    for (int run = 0; run < 4; run++) {
        const char *names[] = {"open+stat", "stat+dup", "pread+write", "mmap+write", "sendfile"};
        for (int mode = 0; mode < 5; mode++) {
            double start = now();
            unsigned i;
            for (i = 0; i < 20000; i++) {
                if (mode < 2) {
                    struct stat st;
                    int fd = mode ? dup(file) : open(path, O_RDONLY | O_NOFOLLOW);
                    assert(fd >= 0);
                    assert((mode ? lstat(path, &st) : fstat(fd, &st)) == 0 && st.st_size == sizeof(data));
                    close(fd);
                    continue;
                }
                if (mode == 4) {
                    size_t count;
                    off_t offset = 0;
                    if (platform_sendfile(pair[0], file, &offset, sizeof(data), &count) != SENDFILE_OK ||
                        count != sizeof(data)) {
                        puts("sendfile unavailable for socketpair");
                        break;
                    }
                } else {
                    if (mode == 2) assert(pread(file, buf, sizeof(buf), 0) == sizeof(buf));
                    assert(write(pair[0], mode == 2 ? buf : map, sizeof(data)) == sizeof(data));
                }
                assert(recv(pair[1], buf, sizeof(buf), MSG_WAITALL) == sizeof(buf));
                assert(!memcmp(data, buf, sizeof(data)));
            }
            if (i == 20000) printf("%s %.0f ns/op\n", names[mode], (now()-start)*1e9/20000);
        }
    }
    munmap((void *)map, sizeof(data));
    close(pair[0]);
    close(pair[1]);
    close(file);
    unlink(path);
}
