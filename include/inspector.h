#ifndef ZIRCON_INSPECTOR_H
#define ZIRCON_INSPECTOR_H
#include <stdbool.h>
void inspector_begin(void);
bool inspector_input(void);
void inspector_log(const char *line);
#endif
