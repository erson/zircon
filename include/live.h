#ifndef ZIRCON_LIVE_H
#define ZIRCON_LIVE_H
#include <stdbool.h>
bool live_start(const char *root);
void live_stop(void);
void live_version(char out[64]);
extern const char live_script[];
#endif
