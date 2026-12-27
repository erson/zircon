#include "control.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* Never discover a PID and signal it. A connected datagram socket pins
 * the peer even if the process exits and its PID is reused. */
static bool location(char dir[40], char prefix[48], bool create) {
    struct stat st;
    snprintf(dir, 40, "/tmp/zircon-%lu", (unsigned long)geteuid());
    if (create && mkdir(dir, 0700) && errno != EEXIST) return false;
    if (lstat(dir, &st)) return false;
    if (!S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077)) {
        errno = EACCES;
        return false;
    }
    if (stat(".", &st)) return false;
    snprintf(prefix, 48, "s-%jx-%jx-", (uintmax_t)st.st_dev, (uintmax_t)st.st_ino);
    return true;
}

static int endpoint(struct sockaddr_un *addr, const char *dir, const char *prefix) {
    *addr = (struct sockaddr_un){.sun_family = AF_UNIX};
    if (snprintf(addr->sun_path, sizeof(addr->sun_path), "%s/%s%ld",
                 dir, prefix, (long)getpid()) >= (int)sizeof(addr->sun_path)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    /* Only this process can own this name. A crash can leave a stale socket. */
    struct stat st;
    if (!lstat(addr->sun_path, &st) && S_ISSOCK(st.st_mode)) unlink(addr->sun_path);
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) || fcntl(fd, F_SETFL, O_NONBLOCK) ||
        bind(fd, (struct sockaddr *)addr, sizeof(*addr))) {
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

void control_open(control_t *c) {
    char dir[40], prefix[48];
    *c = (control_t){.fd = -1};
    if (location(dir, prefix, true)) c->fd = endpoint(&c->address, dir, prefix);
    if (c->fd < 0) perror("Local reload socket unavailable, use SIGHUP");
}

void control_close(control_t *c) {
    if (c->fd < 0) return;
    close(c->fd);
    unlink(c->address.sun_path);
    c->fd = -1;
}

bool control_receive(control_t *c) {
    if (c->fd < 0) return false;
    char msg[2];
    socklen_t n = sizeof(c->reply);
    c->reply = (struct sockaddr_un){0};
    if (recvfrom(c->fd, msg, sizeof(msg), 0, (struct sockaddr *)&c->reply, &n) == 1 &&
        msg[0] == 'R' && c->reply.sun_path[0]) return true;
    c->reply.sun_path[0] = 0;
    return false;
}

void control_result(control_t *c, bool accepted) {
    if (!c->reply.sun_path[0]) return;
    if (sendto(c->fd, accepted ? "Y" : "N", 1, 0,
               (struct sockaddr *)&c->reply, sizeof(c->reply)) < 0)
        perror("Reload acknowledgement");
    c->reply.sun_path[0] = 0;
}

int control_reload(int pid) {
    char dir[40], prefix[48], suffix[24];
    if (!location(dir, prefix, false)) { perror("No local control directory"); return 1; }
    DIR *entries = opendir(dir);
    if (!entries) { perror("Reload discovery"); return 1; }
    control_t client = {0};
    client.fd = endpoint(&client.address, dir, "c-");
    if (client.fd < 0) { perror("Reload client"); closedir(entries); return 1; }
    snprintf(suffix, sizeof(suffix), "-%d", pid);
    int result = 1;
    bool found = false;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(entries);
        if (!e) {
            if (errno) { perror("Reload discovery"); goto done; }
            break;
        }
        const char *name = e->d_name;
        if (strncmp(name, "s-", 2)) continue;
        if (pid ? strcmp(strrchr(name, '-'), suffix) : strncmp(name, prefix, strlen(prefix))) continue;
        struct sockaddr_un peer = {.sun_family = AF_UNIX};
        if (snprintf(peer.sun_path, sizeof(peer.sun_path), "%s/%s", dir, name)
            >= (int)sizeof(peer.sun_path)) continue;
        int probe = found ? socket(AF_UNIX, SOCK_DGRAM, 0) : client.fd;
        if (probe < 0) { perror("Reload probe"); goto done; }
        int rc = connect(probe, (struct sockaddr *)&peer, sizeof(peer));
        int error = errno;
        if (found) close(probe);
        if (rc) {
            errno = error;
            if (errno == ENOENT || errno == ECONNREFUSED) continue;
            perror("Reload connection");
            goto done;
        }
        if (found) {
            fprintf(stderr, "Multiple Zircon servers found. Specify zircon reload PID.\n");
            goto done;
        }
        found = true;
    }
    if (!found) { fprintf(stderr, "No matching Zircon server found\n"); goto done; }
    if (send(client.fd, "R", 1, 0) != 1) { perror("Reload request"); goto done; }
    struct pollfd p = {client.fd, POLLIN, 0};
    char response;
    if (poll(&p, 1, 10000) <= 0 || recv(client.fd, &response, 1, 0) != 1) {
        fprintf(stderr, "Reload result unknown. Check the server log.\n");
    } else if (response == 'Y') {
        puts("Configuration reloaded");
        result = 0;
    } else fprintf(stderr, "Reload rejected. Previous configuration retained.\n");
done:
    closedir(entries);
    control_close(&client);
    return result;
}
