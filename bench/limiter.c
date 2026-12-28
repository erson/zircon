/* Measure insertions without sending any network traffic. */
#include "rate_limiter.h"
#include <stdio.h>
#include <time.h>

int main(void) {
    rate_limit_config_t config = {.requests_per_second=10, .window_seconds=60};
    for (int run = 0; run < 4; run++) {
        rate_limiter_t *limiter = rate_limiter_create(&config);
        if (!limiter) return 1;
        clock_t start = clock();
        for (unsigned i = 0; i < 2000; i++) {
            char ip[46];
            snprintf(ip, sizeof(ip), "2001:db8:0:%x::1", (i * 37) % 2000);
            if (!rate_limiter_check(limiter, ip)) return 1;
        }
        printf("%.3f ms\n", 1000.0 * (clock() - start) / CLOCKS_PER_SEC);
        rate_limiter_destroy(limiter);
    }
    return 0;
}
