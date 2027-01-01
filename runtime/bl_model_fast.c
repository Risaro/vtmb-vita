// StudioRender loc_2C002D90, scalar point constraints (2C002FE0..2C003085).
// The caller's LLVM gate handles the fastcc continuation. This helper emulates
// the thiscall state and ret 4 only. Leave the unrelated SIMD layout untouched.
#include <stdint.h>
#include <string.h>
#include "llasm_cpu.h"
#include "bl_vm.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize ("fp-contract=off")
#endif

struct __attribute__((may_alias)) constraint {
    uint16_t a, b;
    float scale_a, scale_b, rest;
};
typedef float coord __attribute__((may_alias));
_Static_assert(sizeof(struct constraint) == 16, "guest constraint layout");

int bl_model_fast(void *vcpu)
{
    _cpu *cpu = vcpu;
    if (!ecx || !esp) return 0;
    uint8_t *self = bl_g2h(ecx);
    if (self[0x20]) return 0;

    uint32_t header, points, offset;
    int32_t count;
    memcpy(&header, bl_g2h(esp + 4), 4);
    if (!header) return 0;
    memcpy(&count, bl_g2h(header + 0x18), 4);
    memcpy(&offset, bl_g2h(header + 0x20), 4);
    memcpy(&points, self + 0x30, 4);
    uint32_t next = header + offset;
    if (count > 0 && (!points || !next || ((points | next) & 3u) || count > 65536 ||
                      next > UINT32_MAX - 16u * count ||
                      points > UINT32_MAX - 16u * 65536)) return 0;

    uint32_t last = edx & ~255u;
    for (int32_t i = 0; i < count; ++i, next += 16) {
        const struct constraint *c = bl_g2h(next);
        uint32_t first = points + 16u * c->a;
        last = points + 16u * c->b;
        coord *a = bl_g2h(first), *b = bl_g2h(last);
        // x87opt uses doubles. Preserve both guest single-precision spills
        // (z at 2C003004 and second scale at 2C003034) and the add order.
        double x = (double)a[0] - b[0], y = (double)a[1] - b[1], z = (double)a[2] - b[2];
        float z32 = (float)z;
        double d2 = z * z32 + y * y + x * x;
        double correction = c->rest / (d2 + 0.0001f + c->rest) - 0.5;
        double sa = correction * c->scale_a;
        float sb = (float)(correction * c->scale_b);
        a[0] = (float)(sa * x + a[0]);
        a[1] = (float)(sa * y + a[1]);
        a[2] = (float)(sa * z32 + a[2]);
        // Updates are in place, including a possible self edge. The next
        // constraint must see both writes. The fourth float is never touched.
        b[0] = (float)((double)sb * x + b[0]);
        b[1] = (float)((double)sb * y + b[1]);
        b[2] = (float)((double)sb * z32 + b[2]);
    }
    self[0x44] = self[0x45] = 0;
    eax = count > 0 ? 0u : (uint32_t)count;
    edx = last;
    if (count > 0) eflags |= ZF;
    esp += 8;
    return 1;
}
