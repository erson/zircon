#include "agent.h"
#include <stdio.h>
#include <unistd.h>

/* Protocol strings are constants or canonical numeric loopback addresses.
 * Keep arbitrary paths and diagnostics out of the machine output. */
void agent_describe(void) {
    puts("{\"schema\":1,\"event\":\"capabilities\",\"loopback_only\":true,"
         "\"default_port\":\"auto\",\"shutdown\":[\"stdin_pipe_eof\",\"SIGTERM\"],"
         "\"events\":[\"valid\",\"ready\",\"error\",\"stopped\"],"
#ifdef ZIRCON_TLS
         "\"tls_build\":true}");
#else
         "\"tls_build\":false}");
#endif
}

void agent_ready(const server_config_t *cfg, unsigned workers, bool reload) {
    const char *host = cfg->bind_addr[0] == ':' ? "[::1]" : "127.0.0.1";
    printf("{\"schema\":1,\"event\":\"ready\",\"pid\":%ld,"
           "\"url\":\"%s://%s:%u/\",\"port\":%u,\"workers\":%u,"
           "\"live\":%s,\"health\":%s,\"reload\":%s,\"stdin_pipe\":%s}\n",
           (long)getpid(), *cfg->cert ? "https" : "http", host, cfg->port,
           cfg->port, workers, cfg->live ? "true" : "false",
           cfg->health ? "true" : "false", reload ? "true" : "false",
           cfg->stdin_pipe ? "true" : "false");
    fflush(stdout);
}

void agent_result(const char *event, const char *code) {
    printf("{\"schema\":1,\"event\":\"%s\",\"code\":\"%s\"}\n", event, code);
    fflush(stdout);
}
