// Collision: counts and times of the engine's traces and partition queries (BL_PHYS_PROF=<first frame>:<frames>).
// The functions are the engine's own, taken over at the link (hooks.txt, tools/hook_object.py); orig_* are the old bodies.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"

typedef void guest_fn(_cpu *cpu);
void nat_guest_return(void *cpu);

enum { SERVER, TRACE_S, TRACE_C, CLIP, POINT, SWEEP, ENUM_RAY, ENUM_BOX, BOX_TRACE, BOX_MOVED, HITBOX, LEAF, BRUSH,
       P_MOVE, P_BOX, P_RAY, P_HULL, P_POINT, PC_SWEEP, PC_RAY, PHYS_FRAME, KINDS };
static const char *const names[KINDS] = { "server frame", "TraceRay server", "TraceRay client", "ClipRayToCollideable", "GetPointContents",
    "SweepCollideable", "EnumerateAlongRay", "EnumerateInBox", "CM_BoxTrace", "CM_TransformedBoxTrace", "box and hitbox test", "leaf", "brush",
    "partition move", "partition box", "partition ray", "partition hull", "partition point", "collide sweep", "collide ray", "PhysFrame" };
static struct { uint64_t us, own; uint32_t n, server; } stat[KINDS];
static int on = -1, in_server;
static unsigned frame, first, frames;
static uint64_t inner;  // time of the timed calls inside the current one

// The guest's return goes through us: the return address is taken off and put back.
static void timed(_cpu *cpu, int kind, guest_fn *orig)
{
    uint32_t back = *(uint32_t *)REG2PTR(esp);
    *(uint32_t *)REG2PTR(esp) = bl_h2g((void *)nat_guest_return);
    uint64_t was = inner, t = plat_us();
    inner = 0;
    orig(cpu);
    t = plat_us() - t;
    stat[kind].us += t, stat[kind].own += t - inner, stat[kind].n++, stat[kind].server += (uint32_t)in_server;
    inner = was + t;
    ((guest_fn *)REG2PTR(back))(cpu);
}

#define ON (__builtin_expect(on > 0, 0) && cpu == (_cpu *)bl_thread_cpu)
#define HOOK(name, kind) extern guest_fn orig_##name; void name(_cpu *cpu) { if (ON) timed(cpu, kind, orig_##name); else orig_##name(cpu); }
#define COUNT(name, kind) extern guest_fn orig_##name; void name(_cpu *cpu) { if (ON) stat[kind].n++, stat[kind].server += (uint32_t)in_server; orig_##name(cpu); }
HOOK(loc_20069730, CLIP) HOOK(loc_20068B10, POINT) HOOK(loc_2006AE30, SWEEP) HOOK(loc_2006AFF0, ENUM_RAY) HOOK(loc_2006B090, ENUM_BOX)
HOOK(loc_200312D0, BOX_TRACE) HOOK(loc_20031940, BOX_MOVED) HOOK(loc_20037EE0, HITBOX)
COUNT(loc_20030AA0, LEAF) COUNT(loc_200305E0, BRUSH)
HOOK(loc_20041EB0, P_MOVE) HOOK(loc_20042170, P_POINT) HOOK(loc_20042550, P_BOX) HOOK(loc_20042770, P_RAY) HOOK(loc_20042910, P_HULL)
HOOK(loc_2600AAB0, PC_SWEEP) HOOK(loc_2600AA80, PC_RAY)
HOOK(loc_1002EA40, PHYS_FRAME) HOOK(vampire_fn_1002EA40, PHYS_FRAME)

extern guest_fn orig_loc_200F7E40;
void loc_200F7E40(_cpu *cpu)
{
    if (!ON) { orig_loc_200F7E40(cpu); return; }
    uint32_t back = *(uint32_t *)REG2PTR(esp);
    *(uint32_t *)REG2PTR(esp) = bl_h2g((void *)nat_guest_return);
    in_server = 1;
    uint64_t t = plat_us();
    orig_loc_200F7E40(cpu);
    stat[SERVER].us += plat_us() - t, stat[SERVER].n++, in_server = 0;
    ((guest_fn *)REG2PTR(back))(cpu);
}

// Who asks: the return addresses on the host's stack (a word above a BL or BLX in the code), and whether the same
// question was asked before in this frame.
#define DEPTH 5
struct who { uint32_t at[DEPTH], n, us, again, point, hull; };
static struct who who[512];
static struct ask { uint32_t ray[14], mask, filter[5], frame; } asked[1024];
static uint32_t again_ray, again_all;
extern char etext[];

static int is_call(uint32_t w)
{
    uint32_t top = (uint32_t)(uintptr_t)etext;
    if (w & 3 || w >= top || w < top - 0x2000000 || w < (uint32_t)(uintptr_t)0x81000000) return 0;
    uint32_t op = *(const uint32_t *)(uintptr_t)(w - 4);
    return (op & 0x0f000000) == 0x0b000000 || (op & 0x0ffffff0) == 0x012fff30;
}

extern guest_fn orig_loc_2006A5C0;
extern uint32_t loc_20A57200[];  // the server's IEngineTrace
void loc_2006A5C0(_cpu *cpu)
{
    if (!ON) { orig_loc_2006A5C0(cpu); return; }
    const uint32_t *a = (uint32_t *)REG2PTR(esp) + 1;  // ray, mask, filter, result
    struct who w = { 0 };
    const uint32_t *sp = __builtin_frame_address(0);
    int n = 0;
    for (int i = 0; i < 400 && n < DEPTH; i++) if (is_call(sp[i])) w.at[n++] = sp[i];
    struct ask q = { .mask = a[1], .frame = frame };
    memcpy(q.ray, REG2PTR(a[0]), 0x31);
    if (a[2]) memcpy(q.filter, REG2PTR(a[2]), sizeof q.filter);
    uint32_t h = 0;
    for (int i = 0; i < 15; i++) h = (h ^ ((uint32_t *)&q)[i]) * 16777619u, h ^= h >> 15;
    struct ask *s = &asked[h % 1024];
    int same = s->frame == frame && !memcmp(s, &q, 15 * 4);
    again_ray += (uint32_t)same;
    w.again = (uint32_t)(same && !memcmp(s, &q, sizeof q));
    again_all += w.again;
    *s = q;
    w.point = ((uint8_t *)q.ray)[0x30] != 0, w.hull = !w.point;
    uint64_t t = plat_us();
    timed(cpu, ecx == bl_h2g(loc_20A57200) ? TRACE_S : TRACE_C, orig_loc_2006A5C0);
    w.us = (uint32_t)(plat_us() - t);
    for (int i = 0; i < 512; i++) {
        if (who[i].n && memcmp(who[i].at, w.at, sizeof w.at)) continue;
        memcpy(who[i].at, w.at, sizeof w.at);
        who[i].n++, who[i].us += w.us, who[i].again += w.again, who[i].point += w.point, who[i].hull += w.hull;
        break;
    }
}

static int by_time(const void *a, const void *b)
{
    const struct who *x = a, *y = b;
    return x->us < y->us ? 1 : x->us > y->us ? -1 : 0;
}

void bl_trace_report(unsigned pictures);

// Once a picture, from the game's thread.
void bl_phys_frame(void)
{
    frame++;
    if (frame % 300 == 0) bl_trace_report(300);
    if (on < 0) {
        const char *e = getenv("BL_PHYS_PROF");
        on = 0, first = e ? (unsigned)atoi(e) : 0, frames = e && strchr(e, ':') ? (unsigned)atoi(strchr(e, ':') + 1) : 120;
    }
    if (!first) return;
    if (frame == first) on = 1;
    if (frame != first + frames) return;
    on = 0;
    float n = (float)frames;
    plat_log("[phys] %u pictures from %u, code ends at %x; a picture:", frames, first, (unsigned)(uintptr_t)etext);
    for (int i = 0; i < KINDS; i++)
        plat_log("[phys] %-24s %8.1f calls (%.1f in the server) %8.3f ms, %8.3f without the lines it calls", names[i], stat[i].n / n, stat[i].server / n,
                 stat[i].us / 1000.0 / n, stat[i].own / 1000.0 / n);
    plat_log("[phys] repeated in the same picture: %.1f rays, %.1f with the same filter", again_ray / n, again_all / n);
    qsort(who, 512, sizeof who[0], by_time);
    for (int i = 0; i < 40 && who[i].n; i++)
        plat_log("[who] %7.1f calls %8.3f ms again %.1f point %.1f hull %.1f: %x %x %x %x %x", who[i].n / n, who[i].us / 1000.0 / n, who[i].again / n,
                 who[i].point / n, who[i].hull / n, (unsigned)who[i].at[0], (unsigned)who[i].at[1], (unsigned)who[i].at[2], (unsigned)who[i].at[3], (unsigned)who[i].at[4]);
}
