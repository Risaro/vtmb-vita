#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "bl_frame_times.h"

static char result[256];
static unsigned logs;

void plat_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(result, sizeof result, fmt, ap);
    va_end(ap);
    logs++;
}

int main(void)
{
    uint64_t now = 50000;
    bl_frame_sample("sample", now);
    for (unsigned i = 0; i < 240; i++) {
        assert(!logs);
        now += i < 2 ? 30000 : i < 12 ? 20000 : 10000;
        bl_frame_sample("sample", now);
    }
    assert(logs == 1 && strstr(result, "p95 10.00 ms, p99 20.00 ms, max 30.00 ms"));
    assert(strstr(result, "12/240"));
    for (unsigned i = 0; i < 240; i++) {
        now += 16666 + i % 2;
        bl_frame_sample("sample", now);
    }
    assert(logs == 2 && strstr(result, "60.0 fps") && strstr(result, "120/240"));
    return 0;
}
