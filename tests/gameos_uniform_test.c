#include <assert.h>
#include "d3d9_uniform_copy.h"

int main(void)
{
    struct d3d_shader_info info = {0};
    uint32_t values[256][4], dest[1032], expected[1032];
    for (unsigned i = 0; i < 256; ++i)
        for (unsigned j = 0; j < 4; ++j)
            values[i][j] = i * 0x01000000u + j * 0x7fc00000u;
    for (unsigned n = 1; n <= 256; n++) {
        for (unsigned pass = 0; pass < 4; ++pass) {
            struct cg_registers map = {0};
            info.ndefs = pass < 2 ? 3 : 0;
            for (int i = 0; i < info.ndefs; i++) {
                info.defs[i].reg = i == 1 ? n : n - 1;
                info.defs[i].value[2] = 0x7fc00100u + i;
            }
            if (pass) {
                for (unsigned i = pass >= 2 ? (n-1)%3 : 0; i < n; i += pass >= 2 ? 3 : 1)
                    map.source[map.count++] = i;
                map.extent = n;
            }
            unsigned count = map.count ? map.count : n;
            memset(dest, 0xab, sizeof dest);
            memcpy(expected, dest, sizeof dest);
            unsigned size = (count+1)*16;
            assert(!bl_uniform_copy(dest, size-1, 4, count*4, values, n, &map, &info));
            assert(!bl_uniform_copy(dest, size, 4, count*4-1, values, n, &map, &info));
            assert(!bl_uniform_copy(dest, size, UINT32_MAX, count*4, values, n, &map, &info));
            assert(!memcmp(expected, dest, sizeof dest));
            for (unsigned i = 0; i < count; ++i) {
                unsigned k = map.count ? map.source[i] : i;
                memcpy(expected+4+4*i, values[k], 16);
                for (int j = 0; j < info.ndefs; ++j)
                    if (info.defs[j].reg == k) memcpy(expected+4+4*i, info.defs[j].value, 16);
            }
            assert(bl_uniform_copy(dest, size, 4, count*4, values, n, &map, &info) == 16*n);
            assert(!memcmp(expected, dest, sizeof dest));
            if (pass == 3 && n > 1) {
                info.ndefs = 1;
                assert(!bl_uniform_copy(dest, size, 4, count*4, values, n, &map, &info));
                assert(!memcmp(expected, dest, sizeof dest));
            }
        }
    }
    return 0;
}
