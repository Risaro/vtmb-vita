// The server half of the engine's networking, made for one machine.
//
// Every frame SV_PackEntity (engine 200F77A0) turns each entity into a bit stream (SendTable_Encode),
// compares it with the last one bit by bit (SendTable_CalcDelta) and nearly always finds nothing new. The bits
// depend only on the values the send proxies give, so here those values are read and compared instead: the
// same as last time means the same bits, and the entity's last packet is used again, which is what the engine
// itself does after an empty delta. Anything else goes the engine's own way.
//
// BL_SV_PACK=0 turns it off, =2 checks it: nothing is skipped, and an entity called unchanged for which the
// engine then made a new packet is reported.  BL_SV_STATS=1 prints how many entities were skipped.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bl_prof.h"
#include "bl_vm.h"
#include "llasm_cpu.h"

extern void nat_guest_return(void *cpu);
extern void engine_PackEntityOrig(void *cpu);

#define G32(a) (*(uint32_t *)bl_g2h(a))
#define G16(a) (*(uint16_t *)bl_g2h(a))
#define G8(a) (*(uint8_t *)bl_g2h(a))

// SendProp
enum { P_TYPE = 8, P_STRLEN = 0x10, P_INNER = 0x20, P_COUNTFN = 0x24, P_COUNT = 0x28, P_STRIDE = 0x2c,
       P_PROXY = 0x40, P_TABLEPROXY = 0x44, P_OFFSET = 0x4c, P_RECIPIENT = 0x50 };
enum { T_INT, T_FLOAT, T_VECTOR, T_STRING, T_ARRAY };
// CSendNode, CSendTablePrecalc
enum { N_CHILDREN = 0, N_NCHILDREN = 0xc, N_PROP = 0x14, N_FIRST = 0x20, N_COUNT = 0x22 };
enum { C_PROPS = 4, C_TABLEPROPS = 0x18, C_ROOT = 0x2c };

#define MAX_EDICTS 2048
#define MAX_WORDS 6144

static struct { uint32_t *v, n, cap, table, serial; } last[MAX_EDICTS];
static uint32_t cur[MAX_WORDS + 64], ncur;
static uint32_t props, tableprops, object;

// A guest cdecl call without bl_call_guest's bookkeeping; the callee is plain game code.
static inline uint32_t call(_cpu *cpu, uint32_t fn, int n, const uint32_t *a)
{
    uint32_t sp = esp;
    esp = sp - 4 * n - 4;
    uint32_t *s = REG2PTR(esp);
    s[0] = bl_h2g((void *)nat_guest_return);
    for (int i = 0; i < n; i++) s[i + 1] = a[i];
    ((void (*)(void *))bl_g2h(fn))(cpu);
    esp = sp;
    return eax;
}

static void value(_cpu *cpu, uint32_t prop, uint32_t base, uint32_t at, uint32_t i)
{
    // The variant lives on the guest stack, as the engine's does.
    uint32_t type = G32(prop + P_TYPE), var = esp - 32;
    uint32_t a[5] = {base, at, var, i, object};
    esp -= 32;
    G32(var) = G32(var + 4) = G32(var + 8) = 0;
    call(cpu, G32(prop + P_PROXY), 5, a);
    esp += 32;
    cur[ncur++] = G32(var);
    if (type == T_VECTOR) {
        cur[ncur++] = G32(var + 4);
        cur[ncur++] = G32(var + 8);
    } else if (type == T_STRING) {  // the text, not where it is
        const char *t = bl_g2h(cur[--ncur]);
        uint32_t max = G32(prop + P_STRLEN), n = 0;
        while (n < max && t[n]) n++;
        if (ncur + n / 4 + 2 > MAX_WORDS) { ncur = MAX_WORDS; return; }
        cur[ncur++] = n;
        if (n) cur[ncur + (n - 1) / 4] = 0;
        memcpy(&cur[ncur], t, n);
        ncur += (n + 3) / 4;
    }
}

static void node(_cpu *cpu, uint32_t nd, uint32_t base)
{
    cur[ncur++] = base != 0;
    if (!base) return;  // a table its proxy hides, with everything below
    if (G32(base + 0x24) == 0x5f766e65 && G32(base + 0x28) == 0x69727073 && G8(base + 0x1a3)) {
        // The Unofficial Patch's own code in this loop (engine 20172FB0): env_spri...
        G8(base + 0x464) = G8(base + 0x1a3);
        if (G8(base + 0x16c) == 3) G8(base + 0x16c)++;
    }
    uint32_t first = G16(nd + N_FIRST), n = G16(nd + N_COUNT);
    for (uint32_t k = 0; k < n && ncur < MAX_WORDS; k++) {
        uint32_t prop = G32(props + 4 * (first + k));
        if (G32(prop + P_TYPE) != T_ARRAY) { value(cpu, prop, base, base + G32(prop + P_OFFSET), 0); continue; }
        uint32_t inner = G32(prop + P_INNER), count = G32(prop + P_COUNT), fn = G32(prop + P_COUNTFN);
        if (fn) {
            uint32_t a[2] = {base, object}, c = call(cpu, fn, 2, a);
            if ((int32_t)c <= (int32_t)count) count = c;
        }
        cur[ncur++] = count;
        uint32_t at = base + G32(inner + P_OFFSET);
        for (uint32_t i = 0; (int32_t)i < (int32_t)count && ncur < MAX_WORDS; i++, at += G32(prop + P_STRIDE)) value(cpu, inner, base, at, i);
    }
    n = G32(nd + N_NCHILDREN);
    for (uint32_t k = 0; k < n && ncur < MAX_WORDS; k++) {
        uint32_t child = G32(G32(nd + N_CHILDREN) + 4 * k), prop = G32(tableprops + 4 * G32(child + N_PROP));
        uint32_t recipients = esp - 32, a[4] = {base, base + G32(prop + P_OFFSET), recipients, object};
        esp -= 32;
        G32(recipients) = 0xffffffff;
        uint32_t sub = call(cpu, G32(prop + P_TABLEPROXY), 4, a);
        esp += 32;
        if (G8(prop + P_RECIPIENT) != 0xff) cur[ncur++] = G32(recipients);
        node(cpu, child, sub);
    }
}

static uint32_t original(_cpu *cpu, const uint32_t *arg)
{
    return call(cpu, bl_h2g((void *)engine_PackEntityOrig), 5, arg);
}

// The entity's values are in cur; keep them for the next frame.
static void remember(uint32_t ent, uint32_t table, uint32_t serial)
{
    if (last[ent].cap < ncur) {
        free(last[ent].v);
        last[ent].cap = ncur + ncur / 4;
        last[ent].v = malloc(4 * last[ent].cap);
        if (!last[ent].v) last[ent].cap = 0;
    }
    last[ent].n = last[ent].v ? ncur : 0;
    if (last[ent].n) memcpy(last[ent].v, cur, 4 * ncur);
    last[ent].table = table;
    last[ent].serial = serial;
}

// SV_PackEntity (engine 200F77A0): entity number, edict, SendTable, change state, snapshot; cdecl.
// The hook pushes the address of the engine's frame snapshot manager pointer on top.
void bl_engine_PackEntity(void *vcpu)
{
    static int mode = -1, stats;
    static unsigned long seen, skipped, wrong, other;
    _cpu *cpu = vcpu;
    uint32_t manager = G32(G32(esp)), arg[5];
    esp += 4;
    memcpy(arg, (uint32_t *)REG2PTR(esp) + 1, sizeof arg);
    if (mode < 0) {
        const char *m = getenv("BL_SV_PACK");
        mode = m ? atoi(m) : 1;
        stats = getenv("BL_SV_STATS") != NULL;
    }
    uint32_t ent = arg[0], edict = arg[1], table = arg[2], snapshot = arg[4], precalc = G32(table + 0xc);
    // State 1: the engine knows by itself that nothing changed.
    if (stats && ++seen % 60000 == 0)
        fprintf(stderr, "[sv] packed %lu, unchanged %lu, wrong %lu, not looked at %lu\n", seen, skipped, wrong, other);
    if (!mode || ent >= MAX_EDICTS || arg[3] == 1 || !G8(edict + 0x44) || !precalc) {
        if (ent < MAX_EDICTS) last[ent].n = 0;
        other++;
        original(cpu, arg);
        return;
    }
    uint32_t serial = G8(snapshot + 8 * ent + 9);
    props = G32(precalc + C_PROPS);
    tableprops = G32(precalc + C_TABLEPROPS);
    object = ent;
    ncur = 0;
    node(cpu, precalc + C_ROOT, G32(edict + 0x40));
    int fits = ncur < MAX_WORDS;
    int same = fits && last[ent].n == ncur && last[ent].table == table && last[ent].serial == serial &&
               !memcmp(last[ent].v, cur, 4 * ncur);
    if (same && mode != 2) {
        uint32_t a[3] = {snapshot, ent, serial};
        if (bl_call_guest(cpu, G32(G32(manager) + 0x14), BL_THISCALL, manager, 3, a) & 0xff) {
            skipped++;
            return;
        }
    }
    if (!same) {
        if (fits) remember(ent, table, serial);
        else last[ent].n = 0;
    }
    if (mode != 2) { original(cpu, arg); return; }
    // PackedEntity: +0x10 recipients (+0x1c how many), +0x28 the packet (its bits from +4), +0x30 its size in bits.
    static uint8_t old[8192];
    static unsigned long recips;
    uint32_t a[2] = {ent, serial}, bits = 0, nrec = 0, rec[64];
    uint32_t p = bl_call_guest(cpu, G32(G32(manager) + 0x18), BL_THISCALL, manager, 2, a);
    if (p && G32(p + 0x28)) {
        bits = G32(p + 0x30);
        nrec = G32(p + 0x1c);
        if (bits / 8 <= sizeof old) memcpy(old, bl_g2h(G32(p + 0x28) + 4), bits / 8);
        if (nrec <= 64) memcpy(rec, bl_g2h(G32(p + 0x10)), 4 * nrec);
    }
    // Two kinds of garbage at a packet's end: the bits after the last one come from the engine's buffer on the
    // stack (cleared here), and the size is rounded up to 4 bytes without copying them (3 bytes not compared).
    memset(bl_g2h(esp - 0x1800), 0, 0x1800);
    original(cpu, arg);
    if (!same || !bits) return;
    skipped++;
    p = bl_call_guest(cpu, G32(G32(manager) + 0x18), BL_THISCALL, manager, 2, a);
    if (!p || bits != G32(p + 0x30) || memcmp(old, bl_g2h(G32(p + 0x28) + 4), bits / 8 - 3)) {
        if (wrong++ < 40)
            fprintf(stderr, "[sv] entity %u (table %s) called unchanged, but its bits differ\n", ent, (char *)bl_g2h(G32(table + 8)));
    } else if (nrec != G32(p + 0x1c) || memcmp(rec, bl_g2h(G32(p + 0x10)), 4 * nrec)) {
        if (recips++ % 5000 == 0)
            for (uint32_t i = 0; i < nrec; i++)
                if (rec[i] != G32(G32(p + 0x10) + 4 * i))
                    fprintf(stderr, "[sv] %s: recipients %u of %u: %08x -> %08x\n", (char *)bl_g2h(G32(table + 8)), i, nrec, rec[i], G32(G32(p + 0x10) + 4 * i));
    }
}
