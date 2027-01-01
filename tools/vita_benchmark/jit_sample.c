// Samples the busiest threads of a running Vita3K (perf_event_open, user code only):
//   jit_sample <pid> <seconds> <out>      -> lines "<tid> <ip>"; tools/vita_benchmark/jit_profile.py reads them.
// No probes in the game: dynarmic names its blocks by guest address in the perf map (PERF_BUILDID_DIR).
#define _GNU_SOURCE
#include <dirent.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

enum { MAXT = 512, TOP = 8, PAGES = 16 };
struct thr { int tid; long ticks; char name[32]; };

static int scan(int pid, struct thr *t)
{
    char path[64]; snprintf(path, sizeof path, "/proc/%d/task", pid);
    DIR *d = opendir(path); if (!d) return 0;
    int n = 0;
    for (struct dirent *e; (e = readdir(d)) && n < MAXT;) {
        if (e->d_name[0] == '.') continue;
        char p[96], s[512]; snprintf(p, sizeof p, "/proc/%d/task/%.16s/stat", pid, e->d_name);
        FILE *f = fopen(p, "r"); if (!f) continue;
        size_t k = fread(s, 1, sizeof s - 1, f); fclose(f); s[k] = 0;
        char *a = strchr(s, '('), *b = strrchr(s, ')'); if (!a || !b) continue;
        long u = 0, y = 0;
        sscanf(b + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %ld %ld", &u, &y);
        *b = 0; t[n].tid = atoi(e->d_name); t[n].ticks = u + y; snprintf(t[n].name, 32, "%s", a + 1); n++;
    }
    closedir(d);
    return n;
}
static int desc(const void *a, const void *b) { return (int)(((const struct thr *)b)->ticks - ((const struct thr *)a)->ticks); }

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    int pid = atoi(argv[1]); double secs = atof(argv[2]);
    static struct thr a[MAXT], b[MAXT];
    int na = scan(pid, a); sleep(2); int nb = scan(pid, b);
    for (int i = 0; i < nb; i++) for (int j = 0; j < na; j++) if (a[j].tid == b[i].tid) b[i].ticks -= a[j].ticks;
    qsort(b, (size_t)nb, sizeof *b, desc);
    FILE *out = fopen(argv[3], "w"); if (!out) return 1;
    int fd[TOP], n = 0; struct perf_event_mmap_page *m[TOP];
    for (int i = 0; i < nb && n < TOP; i++) {
        struct perf_event_attr at = { .type = PERF_TYPE_SOFTWARE, .size = sizeof at, .config = PERF_COUNT_SW_CPU_CLOCK, .sample_period = 500000,
            .sample_type = PERF_SAMPLE_IP | PERF_SAMPLE_TID, .exclude_kernel = 1, .exclude_hv = 1, .disabled = 1 };
        int f = (int)syscall(SYS_perf_event_open, &at, b[i].tid, -1, -1, 0);
        if (f < 0) { perror("perf_event_open"); continue; }
        void *p = mmap(0, (PAGES + 1) * 4096, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
        if (p == MAP_FAILED) { perror("mmap"); close(f); break; }
        fd[n] = f, m[n] = p, n++;
        fprintf(out, "# %d %ld %s\n", b[i].tid, b[i].ticks, b[i].name);
    }
    for (int i = 0; i < n; i++) ioctl(fd[i], PERF_EVENT_IOC_ENABLE, 0);
    struct timespec t0, t; clock_gettime(CLOCK_MONOTONIC, &t0);
    unsigned long lost = 0;
    do {
        usleep(20000);
        for (int i = 0; i < n; i++) {
            uint64_t head = __atomic_load_n(&m[i]->data_head, __ATOMIC_ACQUIRE), tail = m[i]->data_tail;
            uint8_t *d = (uint8_t *)m[i] + 4096;
            while (tail < head) {
                uint64_t r[4]; for (int k = 0; k < 4; k++) memcpy(&r[k], d + ((tail + 8u * k) & (PAGES * 4096 - 1)), 8);
                struct perf_event_header h; memcpy(&h, r, 8);
                if (h.type == PERF_RECORD_SAMPLE) fprintf(out, "%u %lx\n", (unsigned)(r[2] >> 32), (unsigned long)r[1]);
                else if (h.type == PERF_RECORD_LOST) lost += r[2];
                tail += h.size;
            }
            __atomic_store_n(&m[i]->data_tail, tail, __ATOMIC_RELEASE);
        }
        clock_gettime(CLOCK_MONOTONIC, &t);
    } while ((t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) * 1e-9 < secs && !kill(pid, 0));
    fprintf(out, "# lost %lu\n", lost);
    return fclose(out) != 0;
}
