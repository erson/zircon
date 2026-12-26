#include "http.h"
#include <stdint.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    http_request_t request;
    http_parse_request((const char *)data, size, &request);
    return 0;
}
