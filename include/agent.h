#ifndef ZIRCON_AGENT_H
#define ZIRCON_AGENT_H

#include "server.h"

void agent_describe(void);
void agent_ready(const server_config_t *cfg, unsigned workers, bool reload);
void agent_result(const char *event, const char *code);

#endif
