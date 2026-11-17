// Stand-ins for the few macOS-only calls the shared runtime makes. Included in every
// runtime file (tools/build_runtime.sh: -include bl_compat.h).
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include <pthread.h>
#include <stdint.h>
#include <time.h>

#define CLOCK_UPTIME_RAW 0
static inline uint64_t clock_gettime_nsec_np(int clk)
{
    (void)clk;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

// A stable number per thread (Win32 thread ids, GetCurrentThreadId).
int pthread_threadid_np(pthread_t thread, uint64_t *id);

// Save migration copies between macOS folders; nothing to migrate here.
#define COPYFILE_ALL 0
#define COPYFILE_RECURSIVE 0
static inline int copyfile(const char *from, const char *to, void *state, int flags)
{
    (void)from, (void)to, (void)state, (void)flags;
    return -1;
}

// stat times as (seconds, nanoseconds).
#ifdef BL_VITA
#define BL_ST_CTIME(st) (st).st_ctime, 0
#define BL_ST_ATIME(st) (st).st_atime, 0
#define BL_ST_MTIME(st) (st).st_mtime, 0
#else
#define BL_ST_CTIME(st) (st).st_ctim.tv_sec, (st).st_ctim.tv_nsec
#define BL_ST_ATIME(st) (st).st_atim.tv_sec, (st).st_atim.tv_nsec
#define BL_ST_MTIME(st) (st).st_mtim.tv_sec, (st).st_mtim.tv_nsec
#endif

// Windows wildcard match (* and ?), ignoring case: FindFirstFile patterns.
static inline int bl_wild_match(const char *p, const char *s)
{
    const char *star = 0, *back = 0;
    while (*s) {
        char a = *p >= 'A' && *p <= 'Z' ? *p + 32 : *p, b = *s >= 'A' && *s <= 'Z' ? *s + 32 : *s;
        if (*p == '*') star = p++, back = s;
        else if (*p == '?' || (*p && a == b)) p++, s++;
        else if (star) p = star + 1, s = ++back;
        else return 0;
    }
    while (*p == '*') p++;
    return !*p;
}

#ifdef BL_VITA
#include <setjmp.h>
#define _setjmp setjmp
#define _longjmp longjmp
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
static inline ssize_t bl_getline(char **line, size_t *cap, FILE *f)
{
    size_t n = 0;
    if (!*line || *cap < 256) *cap = 256, *line = realloc(*line, *cap);
    for (;;) {
        if (!fgets(*line + n, (int)(*cap - n), f)) return n ? (ssize_t)n : -1;
        n += strlen(*line + n);
        if (n && (*line)[n - 1] == '\n') return (ssize_t)n;
        *cap *= 2, *line = realloc(*line, *cap);
    }
}
#define getline bl_getline
#include <time.h>
#ifndef CLOCK_PROCESS_CPUTIME_ID
#define CLOCK_PROCESS_CPUTIME_ID CLOCK_MONOTONIC
#endif
// UTC broken-down time to seconds since 1970.
static inline time_t bl_timegm(struct tm *t)
{
    int y = t->tm_year + 1900, m = t->tm_mon + 1;
    if (m <= 2) y--, m += 12;
    long days = 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + t->tm_mday - 719469;
    return (time_t)(days * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec);
}
#define timegm bl_timegm
#endif
