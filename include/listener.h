#ifndef ZIRCON_LISTENER_H
#define ZIRCON_LISTENER_H
#include "server.h"
#include <sys/socket.h>
int listen_tcp(server_config_t *cfg);
const char *peer_address(const struct sockaddr_storage *addr, char *out);
void announce(const server_config_t *cfg, unsigned workers);
#endif
