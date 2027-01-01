// cc -Wall -Werror -Iruntime -Iruntime/d3d9 tests/gameos_draw_profile_test.c -o build/draw_profile && build/draw_profile
#include <assert.h>
#include "d3d9_draw_profile.h"

int main(void)
{
    struct draw_totals d = {0};
    uint32_t rs[256] = {0};
    draw_classify(&d, rs, 0, 0, 1, BL_DETAIL_COUNT, 0);
    rs[168] = 8;
    draw_classify(&d, rs, 0, 1, 0, BL_DETAIL_DEFAULT, 1);
    rs[168] = 15;
    draw_classify(&d, rs, 1, 0, 1, BL_DETAIL_CAST, 2);
    rs[15] = 1;
    draw_classify(&d, rs, 1, 1, 1, BL_DETAIL_BEAM, 3);
    rs[27] = 1;
    draw_classify(&d, rs, 1, 1, 1, BL_DETAIL_UI, 10);
    draw_classify(&d, rs, 1, 1, 1, BL_DETAIL_PROP, 10);
    assert(d.draws == 6 && d.dp == 1 && d.dip == 1 && d.up == 1 && d.iup == 3);
    assert(d.back == 5 && d.offscreen == 1 && d.tiny == 2);
    assert(d.opaque == 1 && d.tested == 1 && d.blended == 2 && d.alpha_only == 1 && d.no_color == 1);
    assert(d.tex_none == 1 && d.tex_default == 1 && d.tex_model == 1 &&
           d.tex_beam == 1 && d.tex_ui == 1 && d.tex_world == 1);

    unsigned v = 1, p = 2, other = 3;
    struct draw_binding a = {.list = 1, .ib_serial = 1, .next_index = 24, .vu = &v, .pu = &p,
                             .vs_bytes = sizeof v, .ps_bytes = sizeof p};
    struct draw_binding b = a;
    b.list = 0;
    draw_pair(&d, &a, &b, 24);
    b.list = b.wide = 1;
    draw_pair(&d, &a, &b, 24);
    assert(!d.pairs);
    b.wide = 0;
    b.program_changed = b.fixed_changed = b.texture_changed = b.stream_changed = 1;
    draw_pair(&d, &a, &b, 24);
    b.program_changed = 0;
    draw_pair(&d, &a, &b, 24);
    b.fixed_changed = 0;
    draw_pair(&d, &a, &b, 24);
    b.texture_changed = 0;
    draw_pair(&d, &a, &b, 24);
    b.stream_changed = 0;
    b.pu = &other;
    draw_pair(&d, &a, &b, 24);
    assert(d.pairs == 5 && d.program == 4 && d.fixed == 3 && d.texture == 2 && d.stream == 1 && !d.uniform);
    other = p;
    draw_pair(&d, &a, &b, 22);
    b.ib_serial = 2;
    draw_pair(&d, &a, &b, 24);
    assert(d.uniform == 2 && !d.contiguous);
    b.ib_serial = 1;
    draw_pair(&d, &a, &b, 24);
    assert(d.uniform == 3 && d.contiguous == 1);
    return 0;
}
