#include "live.h"
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#ifdef __linux__
#include <sys/inotify.h>
#elif defined(__APPLE__)
#include <sys/event.h>
#endif
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

const char live_script[] =
"(()=>{let v=document.currentScript.dataset.version;"
"async function poll(){try{"
"const res=await fetch('/__zircon/version',{cache:'no-store'});"
"if(!res.ok)return;const next=await res.text();"
"if(!/^[0-9]+:[0-9]+$/.test(next)||next===v)return;"
"if(next.split(':')[0]!==v.split(':')[0]){location.reload();return;}"
"v=next;"
"for(const old of document.querySelectorAll('link[rel~=stylesheet]')){"
"const url=new URL(old.href);if(url.origin!==location.origin||old.disabled)continue;"
"const link=old.cloneNode();url.searchParams.set('__zircon',next);link.href=url;"
"link.onload=()=>old.remove();link.onerror=()=>link.remove();old.after(link);"
"}"
"}catch{}finally{setTimeout(poll,500)}}poll()})();";

static pthread_t thread;
static atomic_bool done;
static atomic_uint_fast64_t revision;
static atomic_uint css_revision;
static char directory[4096];

typedef struct { uint64_t page, css; } stamp_t;

static int queue = -1;
#ifdef __APPLE__
static int watched[96];
static unsigned count;
#endif

static void reset_watch(void) {
#ifdef __APPLE__
    while (count) close(watched[--count]);
#endif
    if (queue >= 0) close(queue);
    queue = -1;
}

static void subscribe(const char *path, bool dir) {
    if (queue < 0) return;
#ifdef __linux__
    if (dir && inotify_add_watch(queue, path, IN_CREATE | IN_CLOSE_WRITE | IN_MOVED_FROM |
            IN_MOVED_TO | IN_DELETE | IN_ATTRIB | IN_MODIFY | IN_DELETE_SELF | IN_MOVE_SELF) < 0)
        reset_watch();
#elif defined(__APPLE__)
    (void)dir;
    if (count == sizeof(watched)/sizeof(*watched)) { reset_watch(); return; }
    int fd = open(path, O_EVTONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) { reset_watch(); return; }
    watched[count++] = fd;
    struct kevent change;
    EV_SET(&change, fd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
           NOTE_WRITE | NOTE_DELETE | NOTE_RENAME | NOTE_ATTRIB | NOTE_EXTEND, 0, NULL);
    if (kevent(queue, &change, 1, NULL, 0, NULL)) reset_watch();
#else
    (void)path; (void)dir;
#endif
}

static bool walk(char path[4096], size_t len, stamp_t *stamp, unsigned depth) {
    if (depth > 128) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    subscribe(path, true);
    struct dirent *e;
    bool ok = true;
    while (!done && (e = readdir(dir))) {
        if (e->d_name[0] == '.') continue;
        size_t child = len + 1 + strlen(e->d_name);
        if (child >= 4096) { ok = false; break; }
        path[len] = '/';
        strcpy(path + len + 1, e->d_name);
        struct stat st;
        if (lstat(path, &st)) { ok = false; break; }
        if (S_ISDIR(st.st_mode)) {
            if (!walk(path, child, stamp, depth+1)) { ok = false; break; }
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;
        subscribe(path, false);
#ifdef __APPLE__
        struct timespec mt = st.st_mtimespec;
#else
        struct timespec mt = st.st_mtim;
#endif
        uint64_t hash = st.st_ino;
        for (const unsigned char *p = (unsigned char *)path; *p; p++)
            hash = hash * 131 + *p;
        hash = (hash * 131 + st.st_size) * 131 + mt.tv_sec;
        hash = hash * 131 + mt.tv_nsec;
        const char *ext = strrchr(e->d_name, '.');
        if (ext && !strcasecmp(ext, ".css")) stamp->css += hash;
        else stamp->page += hash;
    }
    path[len] = 0;
    closedir(dir);
    return ok;
}

static bool scan(stamp_t *stamp) {
    reset_watch();
#ifdef __linux__
    queue = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
#elif defined(__APPLE__)
    queue = kqueue();
#endif
    *stamp = (stamp_t){0};
    if (walk(directory, strlen(directory), stamp, 0)) return true;
    reset_watch();
    return false;
}

static stamp_t previous;

static void *watch(void *unused) {
    (void)unused;
    stamp_t published = previous;
    bool pending = false;
    while (!done) {
        if (!pending && queue >= 0) {
            struct pollfd fd = {queue, POLLIN, 0};
            if (poll(&fd, 1, 250) == 0) continue;
        }
        struct timespec delay = {0, queue >= 0 ? 90000000 : 350000000};
        nanosleep(&delay, NULL);
        stamp_t current;
        if (!scan(&current)) continue;
        pending = previous.page != current.page || previous.css != current.css;
        if (!pending) {
            if (published.page != current.page) revision++;
            else if (published.css != current.css) css_revision++;
            published = current;
        }
        previous = current;
    }
    return NULL;
}

bool live_start(const char *root) {
    if (!realpath(root, directory)) return false;
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    revision = (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
    return scan(&previous) && pthread_create(&thread, NULL, watch, NULL) == 0;
}

void live_stop(void) {
    done = true;
    pthread_join(thread, NULL);
    reset_watch();
}

void live_version(char out[64]) {
    snprintf(out, 64, "%llu:%u", (unsigned long long)revision, (unsigned)css_revision);
}
