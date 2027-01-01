// cc -O2 -Wall -Werror -ffp-contract=off tests/beach_tracks.c -o build/beach_tracks && build/beach_tracks
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../tools/native/beach_tracks.h"

// Dense reference over each index in the declared span.
static unsigned dense(struct beach_active *a, struct beach_track *t, unsigned limit,
                      float old, float now, float delta)
{
    unsigned first = a->first, end = a->end < limit ? a->end : limit;
    if (first >= end) return 0;
    uint32_t mask = a->mask;
    *a = (struct beach_active){0, limit, 0};
    for (unsigned i = first; i < end; i++) {
        if (!(mask & (1u << i)) || old >= t[i].end) continue;
        float step = t[i].end - old;
        if (t[i].end > now) {
            a->mask |= 1u << i;
            if (i < a->first) a->first = i;
            a->end = i + 1;
            step = delta;
        }
        t[i].value = (float)((double)t[i].value + (double)t[i].slope * step);
    }
    return end - first;
}

int main(void)
{
    unsigned cases = 0, visits = 0, sparse = 0;
    for (unsigned limit = 10; limit <= 18; limit += 8) {
        for (unsigned m = 0; m < (1u << limit); m++) {
            struct beach_track x[18], y[18];
            for (unsigned i = 0; i < 18; i++) {
                float finish[] = {0.0f, .5f, .51f, .52f, 1.0f};
                x[i] = (struct beach_track){i * .875f, (int)i - 9.5f, finish[(m+i) % 5]};
            }
            memcpy(y, x, sizeof x);
            struct beach_active a = {m, m ? __builtin_ctz(m) : limit, m ? 32 - __builtin_clz(m) : 0};
            struct beach_active b = a;
            visits += dense(&a, x, limit, .5f, .52f, .02f);
            sparse += __builtin_popcount(m);
            beach_advance_tracks(&b, y, limit, .5f, .52f, .02f);
            assert(a.mask == b.mask && a.first == b.first && a.end == b.end);
            assert(!memcmp(x, y, sizeof x));
            cases++;
        }
    }
    printf("%u synthetic masks, dense visits %u, sparse visits %u\n", cases, visits, sparse);
}
