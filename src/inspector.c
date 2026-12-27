#include "inspector.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static bool interactive, paused;
static char filter[128];

void inspector_begin(void) {
    interactive = isatty(STDIN_FILENO) && isatty(STDERR_FILENO);
    if (interactive)
        fprintf(stderr, "Inspector   /text filter   / reset   p pause   c clear   q quit   (Enter)\n");
}

bool inspector_input(void) {
    if (!interactive) return false;
    struct pollfd p = {STDIN_FILENO, POLLIN, 0};
    if (poll(&p, 1, 0) <= 0) return false;
    char command[130];
    ssize_t n = read(STDIN_FILENO, command, sizeof(command)-1);
    if (n <= 0) { interactive = false; return false; }
    command[n] = 0;
    command[strcspn(command, "\r\n")] = 0;
    if (!strcmp(command, "q")) return true;
    pthread_mutex_lock(&lock);
    if (*command == '/' && strlen(command+1) < sizeof(filter)) strcpy(filter, command+1);
    else if (!strcmp(command, "p")) {
        paused = !paused;
        fprintf(stderr, "Inspector %s\n", paused ? "paused" : "resumed");
    } else if (!strcmp(command, "c")) fputs("\033[2J\033[H", stderr);
    pthread_mutex_unlock(&lock);
    return false;
}

void inspector_log(const char *line) {
    pthread_mutex_lock(&lock);
    if (!paused && strstr(line, filter)) fprintf(stderr, "%s\n", line);
    pthread_mutex_unlock(&lock);
}
