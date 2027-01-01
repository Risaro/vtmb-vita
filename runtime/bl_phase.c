// BL_PHASES=1: where a game frame goes, one table every BL_PHASES_FRAMES (240) game frames. Needs BL_FRAME_STATS=1.
//
// Three sources: the engine's clock readings of its own frame, the runtime's counters (bl_phase_put), and the profiler the
// game was built with, tier0's CVProfile: its scopes are still in every module and only need to be switched on. Scopes
// lie within each other: times include what is called, "own" leaves out the named scopes inside.
// The switched on scopes cost time themselves (the last line says how many there were and what one reading of the clock takes):
// compare frame rates with BL_PHASES=0.
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_phase.h"
#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

int bl_phases;
unsigned bl_phase_things;

extern char tier0_g__VProfCurrentProfile[], vampire_CreateInterface[];
extern double loc_20B42E60[] __attribute__((weak));
extern void bl_phase_probe(void *cpu), bl_phase_back(void *cpu);

enum { NAMES = 128, NODES = 2048, MOST = 600 };
static const char *const fixed[PHASE_FIXED] = {
    "game: input", "game: server", "game: client", "game: screen", "game: sound and rest", "in server: vphysics Simulate", "in screen: draws queued",
    "wait: render thread, a frame behind", "wait: render thread, other", "render: the game's draws", "render: the game's present",
    "render: scene drawn again", "render: display queue", "chip: the game's scenes", "chip: copies to the screen", "chip: scene drawn again",
};
static _Atomic uint32_t fed[PHASE_FIXED], fed_calls[PHASE_FIXED];
static _Atomic unsigned flips, pictures[2];

struct row { const char *name; uint32_t *us; uint64_t sum, self; uint32_t calls, now; };
static struct row *row;
static int rows, window;
static struct { uint32_t at, calls; uint64_t ns; int row; } *node;

void bl_phase_put(enum bl_phase p, uint64_t us)
{
    atomic_fetch_add_explicit(&fed[p], (uint32_t)us, memory_order_relaxed);
    atomic_fetch_add_explicit(&fed_calls[p], 1, memory_order_relaxed);
}
void bl_phase_picture(int again) { if (bl_phases) atomic_fetch_add_explicit(&pictures[again != 0], 1, memory_order_relaxed); }
void bl_phase_flip(void) { if (bl_phases) atomic_fetch_add_explicit(&flips, 1, memory_order_relaxed); }

void bl_phase_start(void)
{
    if (bl_phases || !getenv("BL_PHASES") || !atoi(getenv("BL_PHASES"))) return;
    window = getenv("BL_PHASES_FRAMES") ? atoi(getenv("BL_PHASES_FRAMES")) : 240;
    if (window < 20 || window > MOST) window = 240;
    row = calloc(NAMES, sizeof *row), node = calloc(NODES, sizeof *node);
    if (!row || !node) return;
    for (int i = 0; i < PHASE_FIXED; i++) {
        row[i].name = fixed[i];
        if (!(row[i].us = calloc((size_t)window, 4))) return;
    }
    rows = PHASE_FIXED, bl_phases = 1;
    plat_log("[phases] on, %d frames a table", window);
}

// --- the game's own profiler -------------------------------------------------------------------
// CVProfile: 100C enabled, 1010 at the root, 1014 the scope it is in, 1018 the root. CVProfNode: 0 name, 10 recursions,
// 14 calls and 18 time of the frame, 30 calls and 38 time of the frames before, 48 parent, 4C child, 50 sibling.
#define W(p, o) (*(uint32_t *)((uint8_t *)(p) + (o)))
#define T(p, o) (*(uint64_t *)((uint8_t *)(p) + (o)))

static void profiler_on(void)
{
    uint8_t *p = (uint8_t *)tier0_g__VProfCurrentProfile;
    uint32_t root = W(p, 0x1018);
    if (!root || W(p, 0x100C)) { plat_log("[phases] the game's profiler cannot be used"); return; }
    // Now the game is deep within scopes it has not counted. Each will count one exit too many, all at the root: with a
    // high count there it is never left.
    uint8_t *r = bl_g2h(root);
    W(r, 0x10) = 1u << 30, W(r, 0x14)++;
    W(p, 0x1014) = root, p[0x1010] = 1, W(p, 0x100C) = 1;
}

static int row_of(const char *name)
{
    for (int i = PHASE_FIXED; i < rows; i++) if (row[i].name == name || !strcmp(row[i].name, name)) return i;
    if (rows == NAMES || !(row[rows].us = calloc((size_t)window, 4))) return -1;
    row[rows].name = name;
    return rows++;
}

static unsigned scopes;

// The time since the last look at `at` and what is in it, in ns. up: the rows it is within.
static uint64_t visit(uint32_t at, const int *up, int depth)
{
    uint8_t *n = bl_g2h(at);
    uint32_t h = (at >> 3) * 2654435761u >> 21;
    for (int i = 0; node[h].at && node[h].at != at; h = (h + 1) % NODES) if (++i == NODES / 2) return 0;
    if (!node[h].at) node[h].at = at, node[h].row = row_of(bl_g2h(W(n, 0)));
    uint64_t ns = T(n, 0x18) + T(n, 0x38), d = ns - node[h].ns, in = 0;
    uint32_t calls = W(n, 0x14) + W(n, 0x30), c = calls - node[h].calls;
    if (ns < node[h].ns) d = ns, c = calls;  // it was reset
    node[h].ns = ns, node[h].calls = calls;
    int path[32], r = node[h].row, nested = 0;
    for (int i = 0; i < depth; i++) path[i] = up[i], nested |= up[i] == r;
    path[depth] = r;
    if (depth < 31) for (uint32_t k = W(n, 0x4C); k; k = W(bl_g2h(k), 0x50)) in += visit(k, path, depth + 1);
    scopes += c;
    if (r >= 0) {
        row[r].calls += c, row[r].self += d > in ? (d - in) / 1000 : 0;
        if (!nested) row[r].now += (uint32_t)(d / 1000);
    }
    return d;
}

// --- vphysics ------------------------------------------------------------------------------------
// IPhysicsEnvironment's slot 26, Simulate. The object gets a copy of its table. The probe puts its own return address in
// place of the caller's, so it does not need to know the arguments.
static uint32_t simulate, back[16];
static uint64_t since[16];
static int inside;

void bl_phase_probe_c(void *vcpu)
{
    _cpu *cpu = vcpu;
    uint32_t *ret = bl_g2h(esp);
    if (inside < 16) back[inside] = *ret, since[inside++] = plat_us(), *ret = bl_h2g((void *)bl_phase_back);
    esp -= 4, *(uint32_t *)bl_g2h(esp) = simulate;  // where the probe goes on
}

void bl_phase_back_c(void *vcpu)
{
    _cpu *cpu = vcpu;
    bl_phase_put(PHASE_PHYSICS, plat_us() - since[--inside]);
    esp -= 4, *(uint32_t *)bl_g2h(esp) = back[inside];
}

// What the server has in its data, by the distance from the object its CreateInterface gives (1070B17C).
static uint32_t server_dll;
static uint32_t server(uint32_t address) { return *(uint32_t *)bl_g2h(server_dll + (address - 0x1070B17C)); }

static void attach(void *cpu)
{
    uint32_t args[2] = { bl_guest_malloc(32), 0 };
    strcpy(bl_g2h(args[0]), "ServerGameDLL002");
    server_dll = bl_call_guest(cpu, bl_h2g(vampire_CreateInterface), BL_CDECL, 0, 2, args);
    plat_log("[phases] server at %x", (unsigned)server_dll);
}

static void probe_physics(void)
{
    static uint32_t table;
    uint32_t env = server_dll ? server(0x10723940) : 0, was;
    if (!env || (was = *(uint32_t *)bl_g2h(env)) == table) return;
    if (!table) {
        uint32_t copy = bl_guest_malloc(65 * 4), *t = bl_g2h(copy);
        memcpy(t, (uint32_t *)bl_g2h(was) - 1, 65 * 4);
        simulate = t[1 + 26], t[1 + 26] = bl_h2g((void *)bl_phase_probe), table = copy + 4;
    }
    *(uint32_t *)bl_g2h(env) = table;  // one class: a new map's object is the same
}

// --- the table ----------------------------------------------------------------------------------

static int by_value(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}
static int by_sum(const void *a, const void *b)
{
    uint64_t x = row[*(const int *)a].sum, y = row[*(const int *)b].sum;
    return (x < y) - (x > y);
}

static uint32_t clock_ns(void)
{
    uint64_t a = plat_us();
    for (int i = 0; i < 2000; i++) (void)*(volatile uint64_t *)&(uint64_t){ plat_us() };
    return (uint32_t)((plat_us() - a) / 2);
}

static void table(int n, uint64_t us, double game, unsigned things, unsigned draws, unsigned ticks)
{
    double s = us / 1e6, k = 1 / (1000.0 * n), per = things ? 100.0 * n / things : 0;
    unsigned shown = atomic_exchange(&flips, 0), again = atomic_exchange(&pictures[1], 0), itself = atomic_exchange(&pictures[0], 0);
    plat_log("[phases] %d game frames in %.2f s: display %.1f/s, unique game frames %.1f/s, simulation %.1f ticks/s, game time %.3f of real; "
             "%.1f%% of the pictures shown repeat a game frame (sent: %u between two frames, %u of the frame itself)",
             n, s, shown / s, n / s, ticks / s, game / s, shown > (unsigned)n ? 100.0 * (shown - (unsigned)n) / shown : 0.0, again, itself);
    plat_log("[phases] a frame: %.2f ms, %.1f renderables, %.1f draws", us * k, (double)things / n, (double)draws / n);
    plat_log("[phases] %-44s %8s %8s %8s %8s %7s %7s %7s", "phase", "ms/frame", "own", "calls", "ms/100r", "p50", "p95", "p99");
    int order[NAMES];
    for (int i = 0; i < rows; i++) order[i] = i;
    qsort(order + PHASE_FIXED, (size_t)(rows - PHASE_FIXED), sizeof *order, by_sum);
    for (int i = 0; i < rows; i++) {
        struct row *r = &row[order[i]];
        if (i < PHASE_FIXED ? !r->sum : r->sum < 20u * (unsigned)n) continue;  // scopes under 0.02 ms a frame are left out
        qsort(r->us, (size_t)n, 4, by_value);
#define P(q) (r->us[((q) * n + 99) / 100 - 1] / 1000.0)
        plat_log("[phases] %-44.44s %8.3f %8.3f %8.1f %8.3f %7.2f %7.2f %7.2f", r->name, r->sum * k, (i < PHASE_FIXED ? r->sum : r->self) * k,
                 (double)r->calls / n, r->sum * k * per, P(50), P(95), P(99));
    }
    static uint32_t clock;
    if (!clock) clock = clock_ns();
    plat_log("[phases] the game's profiler: %.0f scopes a frame, two readings of the clock each, %u ns a reading", (double)scopes / n, (unsigned)clock);
}

static void clear(void)
{
    for (int i = 0; i < rows; i++) row[i].sum = row[i].self = row[i].calls = 0;
    scopes = 0;
}

void bl_phase_frame(void *cpu, unsigned draws)
{
    static uint64_t from, last;
    static unsigned n, things, drawn, ticks;
    static float curtime;
    static double game;
    static double old[10];
    if (!bl_phases) return;
    uint64_t now = plat_us();
    if (!last) { profiler_on(), last = from = now; return; }
    if (!server_dll) attach(cpu);
    probe_physics();
    // As phases() in d3d9_render_mt.c: present is inside "screen", so what follows it is of the frame before.
    if (loc_20B42E60) {
        const double *t = loc_20B42E60;
        if (old[0] > 0 && t[0] > old[0] && old[4] <= t[5] && t[5] <= t[9] && t[9] <= t[0] + 1) {
            const double ms[5] = { t[2] - t[0], t[3] - t[2], t[4] - t[3], t[5] - old[4], t[9] - t[5] };
            for (int i = 0; i < 5; i++) if (ms[i] >= 0 && ms[i] < 1) bl_phase_put((enum bl_phase)i, (uint64_t)(ms[i] * 1e6));
        }
        memcpy(old, t, sizeof old);
    }
    uint32_t root = W(tier0_g__VProfCurrentProfile, 0x1018);
    for (uint32_t k = root ? W(bl_g2h(root), 0x4C) : 0; k; k = W(bl_g2h(k), 0x50)) visit(k, NULL, 0);
    for (int i = 0; i < PHASE_FIXED; i++) row[i].now = atomic_exchange(&fed[i], 0), row[i].calls += atomic_exchange(&fed_calls[i], 0);
    uint32_t g = server_dll ? server(0x1070B228) : 0;
    float time = g ? ((float *)bl_g2h(g))[3] : 0, step = time - curtime;
    curtime = time;
    int load = now - last > 1000000 || !(step >= 0 && step < 1);  // a load, a menu: not a frame of the game
    last = now;
    for (int i = 0; i < rows; i++) row[i].us[n] = row[i].now, row[i].sum += row[i].now, row[i].now = 0;
    if (load) {
        clear(), n = things = drawn = ticks = 0, game = 0, from = now, bl_phase_things = 0;
        atomic_store(&flips, 0), atomic_store(&pictures[0], 0), atomic_store(&pictures[1], 0);
        return;
    }
    things += bl_phase_things, bl_phase_things = 0, drawn += draws, ticks += step > 0, game += step;
    if (++n < (unsigned)window) return;
    table((int)n, now - from, game, things, drawn, ticks);
    clear(), n = things = drawn = ticks = 0, game = 0;
    last = from = plat_us();
}
