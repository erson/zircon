#ifndef ZIRCON_RULES_H
#define ZIRCON_RULES_H
#include <stdbool.h>
typedef struct rules rules_t;
bool rules_load(int root, rules_t **out);
int rules_redirect(const rules_t *rules, const char *path, const char *query, char location[1024]);
bool rules_headers(const rules_t *rules, const char *path, char out[2048], const char **cache);
bool valid_header(const char *line);
#endif
