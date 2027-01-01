// Run with and without BL_BENCH. No device or disk access required.
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "bl_win32.h"
#include "plat.h"

uint32_t bl_k32_GetLastError_c(void);
uint32_t bl_k32_ReadFile_c(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

static unsigned reads, logged, timers, elapsed;
static uint64_t now;
static char data[16384], line[255];
static uint32_t got;
static int fail;

_Noreturn void bl_fatal(const char *fmt, ...) { abort(); }
void plat_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    ++logged;
}

uint64_t plat_us(void)
{
    timers++;
    errno = EACCES;
    return now;
}

ssize_t __wrap_read(int fd, void *buf, size_t n)
{
    assert(fd == 9 && n <= sizeof data && buf == data);
    reads++;
    now += elapsed;
    if (fail) { errno = fail; fail = 0; return -1; }
    return n;
}

int main(void)
{
    struct { int fd, pipe; } file = {9, 0};
    uint32_t h = bl_handle_new(BL_H_FILE, &file);
    assert(bl_k32_ReadFile_c(h, (uintptr_t)data, 16383, (uintptr_t)&got, 0) && got == 16383);
    assert(!timers);
    elapsed = 2000;
    fail = EINTR;
    for (unsigned i = 0; i < 16; ++i)
        assert(bl_k32_ReadFile_c(h, (uintptr_t)data, 16384, (uintptr_t)&got, 0) && got == 16384);
    int bench = getenv("BL_BENCH") && atoi(getenv("BL_BENCH"));
    assert(reads == 18 && logged == bench);
    if (bench) assert(!strcmp(line, "[io] bulk 16 calls 262144 bytes 32000 us 16 stalls 32000 stall_us 2000 max_us"));
    elapsed = 33333;
    assert(bl_k32_ReadFile_c(h, (uintptr_t)data, 16384, (uintptr_t)&got, 0));
    if (bench) assert(!strcmp(line, "[io] bulk 1 calls 16384 bytes 33333 us 1 stalls 33333 stall_us 33333 max_us"));
    fail = EBADF;
    assert(!bl_k32_ReadFile_c(h, (uintptr_t)data, 16384, (uintptr_t)&got, 0));
    assert(!got && bl_k32_GetLastError_c() == BL_ERROR_INVALID_HANDLE);
    assert(logged == 2 * bench && timers == 38 * bench);
}
