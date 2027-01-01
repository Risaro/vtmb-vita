// Exercise the shared Win32 write loop without touching real files.
#include <assert.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include "bl_win32.h"
#include "plat.h"

uint32_t bl_k32_GetLastError_c(void);
uint32_t bl_k32_WriteFile_c(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
void plat_log(const char *fmt, ...) {}

static unsigned calls;
static int failure;
static uint32_t data[2], written;

ssize_t __wrap_write(int fd, const void *buf, size_t n)
{
    assert(fd == 1 && ++calls <= 3);
    if (calls == 1) { errno = EINTR; return -1; }
    if (calls == 2) { assert(buf == data && n == 8); return 3; }
    assert(buf == (char *)data + 3 && n == 5);
    if (failure < 0) return 5;
    errno = failure;
    return failure ? -1 : 0;
}

static void check(int error, uint32_t expected)
{
    calls = written = 0;
    failure = error;
    uint32_t ok = bl_k32_WriteFile_c(0x10000004, (uintptr_t)data, 8, (uintptr_t)&written, 0);
    assert(calls == 3 && ok == !expected && written == (expected ? 3 : 8));
    if (expected) assert(bl_k32_GetLastError_c() == expected);
}

int main(void)
{
    check(-1, 0);
    check(0, BL_ERROR_WRITE_FAULT);
    check(EIO, BL_ERROR_WRITE_FAULT);
    check(ENOSPC, BL_ERROR_DISK_FULL);
    return 0;
}
