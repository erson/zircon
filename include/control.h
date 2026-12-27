#ifndef ZIRCON_CONTROL_H
#define ZIRCON_CONTROL_H

#include <stdbool.h>
#include <sys/un.h>

typedef struct {
    int fd;
    struct sockaddr_un address, reply;
} control_t;

void control_open(control_t *control);
void control_close(control_t *control);
bool control_receive(control_t *control);
void control_result(control_t *control, bool accepted);
int control_reload(int pid);

#endif
