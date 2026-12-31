#include <assert.h>
#include "d3d9_gxm_state.h"

int main(void)
{
    struct gxm_state_cache cache = {0};
    struct d3d_state s = {0};
    struct obj depth = {0};
    int a, b, c;
    assert(gxm_programs_changed(&cache, &a, &b));
    assert(gxm_state_changes(&cache, &s) == 63);
    assert(!gxm_programs_changed(&cache, &a, &b));
    assert(gxm_programs_changed(&cache, &a, &c));
    assert(gxm_programs_changed(&cache, &b, &c));
    cache.valid = 0;
    assert(gxm_programs_changed(&cache, &b, &c));
    assert(gxm_state_changes(&cache, &s) == 63);
    assert(!gxm_state_changes(&cache, &s));
    s.depth_stencil = &depth;
    assert(gxm_state_changes(&cache, &s) == (GXM_UPDATE_DEPTH | GXM_UPDATE_STENCIL));
    for (unsigned i = 0; i < 256; i++) {
        unsigned expected = 0;
        if (i == 7 || i == 14 || i == 23) expected = GXM_UPDATE_DEPTH;
        if (i == 22) expected = GXM_UPDATE_CULL;
        if (i >= 52 && i <= 59) expected = GXM_UPDATE_STENCIL;
        if (i == 174) expected = GXM_UPDATE_CLIP;
        if (i == 175 || i == 195) expected = GXM_UPDATE_BIAS;
        s.rs[i]++;
        assert(gxm_state_changes(&cache, &s) == expected);
        assert(!gxm_state_changes(&cache, &s));
    }
    for (int i = 0; i < 6; i++) {
        s.viewport[i]++;
        assert(gxm_state_changes(&cache, &s) == (GXM_UPDATE_VIEW | GXM_UPDATE_CLIP));
    }
    for (int i = 0; i < 4; i++) {
        s.scissor[i]++;
        assert(gxm_state_changes(&cache, &s) == GXM_UPDATE_CLIP);
    }
    s.rs[174] = 0;
    assert(gxm_state_changes(&cache, &s) == GXM_UPDATE_CLIP);
    s.scissor[2]++;
    assert(!gxm_state_changes(&cache, &s));
    s.rs[174] = 1;
    assert(gxm_state_changes(&cache, &s) == GXM_UPDATE_CLIP);
    assert(!memcmp(cache.scissor, s.scissor, sizeof s.scissor));
    cache.valid = 0;
    assert(gxm_state_changes(&cache, &s) == 63);
    unsigned char seen[2048] = {0};
    uint32_t *ss = s.ss[0];
    for (ss[1] = 0; ss[1] < 6; ss[1]++)
        for (ss[2] = 0; ss[2] < 6; ss[2]++)
            for (ss[5] = 0; ss[5] < 2; ss[5]++)
                for (ss[6] = 0; ss[6] < 2; ss[6]++)
                    for (ss[7] = 0; ss[7] < 3; ss[7]++) {
                        uint32_t key = gxm_sampler_key(ss);
                        assert(key && key < sizeof seen && !seen[key]);
                        seen[key] = 1;
                    }
    return 0;
}
