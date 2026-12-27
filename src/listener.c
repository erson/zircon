#include "listener.h"
#include "platform/compat.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

const char *peer_address(const struct sockaddr_storage *addr, char *out) {
    if (addr->ss_family == AF_INET6)
        return inet_ntop(AF_INET6, &((const struct sockaddr_in6 *)addr)->sin6_addr, out, INET6_ADDRSTRLEN);
    return inet_ntop(AF_INET, &((const struct sockaddr_in *)addr)->sin_addr, out, INET6_ADDRSTRLEN);
}

int listen_tcp(server_config_t *cfg) {
    struct addrinfo hints = {.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV, .ai_socktype = SOCK_STREAM};
    struct addrinfo *ai;
    char port[8];
    snprintf(port, sizeof(port), "%u", cfg->port);
    if (getaddrinfo(cfg->bind_addr, port, &hints, &ai)) return -1;
    int fd = -1;
    int yes = 1;
    struct sockaddr_storage bound;
    socklen_t len = sizeof(bound);
#ifdef __linux__
    char pid[32];
    snprintf(pid, sizeof(pid), "%ld", (long)getpid());
    if (getenv("LISTEN_PID") && !strcmp(getenv("LISTEN_PID"), pid)) {
        int listening = 0, type = 0;
        socklen_t n = sizeof(int);
        if (!getenv("LISTEN_FDS") || strcmp(getenv("LISTEN_FDS"), "1") ||
            getsockopt(3, SOL_SOCKET, SO_ACCEPTCONN, &listening, &n) || !listening ||
            getsockopt(3, SOL_SOCKET, SO_TYPE, &type, &n) || type != SOCK_STREAM) {
            fprintf(stderr, "Expected one listening TCP socket on fd 3\n");
            freeaddrinfo(ai);
            return -1;
        }
        fd = 3;
        unsetenv("LISTEN_FDS");
        unsetenv("LISTEN_PID");
    } else
#endif
    {
        fd = socket(ai->ai_family, SOCK_STREAM, 0);
        if (fd < 0 || zircon_set_reuseaddr(fd) < 0 ||
            (ai->ai_family == AF_INET6 && setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &yes, sizeof(yes))) ||
            bind(fd, ai->ai_addr, ai->ai_addrlen) || listen(fd, SOMAXCONN)) goto fail;
    }
    char ip[INET6_ADDRSTRLEN];
    if (getsockname(fd, (struct sockaddr *)&bound, &len) || bound.ss_family != ai->ai_family ||
        !peer_address(&bound, ip) || zircon_set_nonblocking(fd) < 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) goto fail;
    unsigned actual = ntohs(bound.ss_family == AF_INET6 ?
        ((struct sockaddr_in6 *)&bound)->sin6_port : ((struct sockaddr_in *)&bound)->sin_port);
    if ((cfg->port && cfg->port != actual) || strcmp(ip, cfg->bind_addr)) {
        fprintf(stderr, "Listener does not match configured address or port\n");
        if (fd >= 0) close(fd);
        freeaddrinfo(ai);
        return -1;
    }
    cfg->port = actual;
    freeaddrinfo(ai);
    return fd;
fail:
    perror("TCP listener");
    if (fd >= 0) close(fd);
    freeaddrinfo(ai);
    return -1;
}

#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <ifaddrs.h>
#include <net/if.h>
extern char **environ;

static void launch(char **args, bool wait) {
    pid_t pid;
    posix_spawn_file_actions_t actions;
    int rc = posix_spawn_file_actions_init(&actions);
    if (rc) { fprintf(stderr, "spawn: %s\n", strerror(rc)); return; }
    posix_spawnattr_t attr;
    rc = posix_spawnattr_init(&attr);
    if (rc) {
        posix_spawn_file_actions_destroy(&actions);
        fprintf(stderr, "spawn attributes: %s\n", strerror(rc));
        return;
    }
#ifdef __APPLE__
    rc = posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
    for (int fd = 0; !rc && fd < 3; fd++)
        if (wait || fd == 2) rc = posix_spawn_file_actions_addinherit_np(&actions, fd);
#elif (defined(__GLIBC__) && defined(__GLIBC_MINOR__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 34))
    rc = posix_spawn_file_actions_addclosefrom_np(&actions, 3);
#endif
    if (!wait) {
        signal(SIGCHLD, SIG_IGN);
        if (!rc) rc = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        if (!rc) rc = posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    }
    if (!rc) rc = posix_spawnp(&pid, args[0], &actions, &attr, args, environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    if (rc) {
        fprintf(stderr, "%s: %s\n", args[0], strerror(rc));
        return;
    }
    if (!wait) return;
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return;
    }
    if (status) fprintf(stderr, "%s failed\n", args[0]);
}

static void qr(char *url) {
    fflush(stdout);
    launch((char *[]){"qrencode", "-t", "UTF8", url, NULL}, true);
}

static void show_codes(const server_config_t *cfg, const char *host, int v6, char *local) {
    char url[640];
    if (strcmp(host, "0.0.0.0") && strcmp(host, "::")) {
        qr(local);
        return;
    }
    struct ifaddrs *list;
    if (getifaddrs(&list)) { perror("getifaddrs"); return; }
    for (struct ifaddrs *i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK) ||
            i->ifa_addr->sa_family != (v6 ? AF_INET6 : AF_INET)) continue;
        if (v6 && IN6_IS_ADDR_LINKLOCAL(&((struct sockaddr_in6 *)i->ifa_addr)->sin6_addr)) continue;
        char ip[INET6_ADDRSTRLEN];
        if (!peer_address((struct sockaddr_storage *)i->ifa_addr, ip)) continue;
        snprintf(url, sizeof(url), "%s://%s%s%s:%u%s", *cfg->cert ? "https" : "http", v6 ? "[" : "", ip, v6 ? "]" : "", cfg->port, cfg->open_path);
        printf("  %s   %s\n", i->ifa_name, url);
        qr(url);
    }
    freeifaddrs(list);
}

void announce(const server_config_t *cfg, unsigned workers) {
    const char *host = *cfg->domain ? cfg->domain : cfg->bind_addr;
    bool v6 = strchr(host, ':') != NULL;
    const char *local = !strcmp(host, "0.0.0.0") ? "127.0.0.1" : !strcmp(host, "::") ? "::1" : host;
    char url[640];
    snprintf(url, sizeof(url), "%s://%s%s%s:%u%s", *cfg->cert ? "https" : "http",
             v6 ? "[" : "", local, v6 ? "]" : "", cfg->port, cfg->open_path);
    printf("Zircon   %s\n  Root   %s\n  Workers   %u\n", url, cfg->root_dir, workers);
    if (local != host) printf("  Listening on all %s interfaces\n", v6 ? "IPv6" : "IPv4");
    if (cfg->live) puts("  Live reload enabled");
    fflush(stdout);
    if (cfg->qr) show_codes(cfg, host, v6, url);
    if (!cfg->open_browser) return;
    if (*cfg->browser) {
        launch((char *[]){(char *)cfg->browser, url, NULL}, false);
        return;
    }
#ifdef __APPLE__
    launch((char *[]){"open", url, NULL}, false);
#else
    if (getenv("DISPLAY") || getenv("WAYLAND_DISPLAY"))
        launch((char *[]){"xdg-open", url, NULL}, false);
    else fprintf(stderr, "Headless session, skipping browser launch\n");
#endif
}
