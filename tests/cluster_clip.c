// Replay real VBSP brush prefixes with synthetic sweeps. Host timing covers
// only the first six sides. No fraction, hit plane or guest state is changed.
#include <assert.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cluster_clip.h"

static double dot(const float *v, const float *n)
{
    return ((double)v[2]*n[2] + (double)v[1]*n[1]) + (double)v[0]*n[0];
}

__attribute__((noinline))
int original(const struct clip_plane *s, const struct clip_query *q)
{
    for (int i = 0; i < 6; i++, s++) {
        float dist = s->dist;
        if (q->point) {
            if (s->bevel) continue;
        } else {
            float offset[3];
            for (int k = 0; k < 3; k++)
                offset[k] = s->n[k] < 0.f ? q->maxs[k] : q->mins[k];
            dist -= (float)dot(offset, s->n);
        }
        float d1 = (float)(dot(q->start, s->n) - dist);
        float d2 = (float)(dot(q->end, s->n) - dist);
        if (d1 > 0 && d2 > 0) return 1;
    }
    return 0;
}

__attribute__((noinline))
int optimized(const struct clip_prefix *p, const struct clip_query *q)
{
    return clip_miss(p, q);
}

#ifndef BL_VITA
static uint32_t state = 74251;
static float coord(void)
{
    state = state * 1664525u + 1013904223u;
    return (int32_t)state * 0x1p-19f;
}

struct brush { struct clip_plane side[6]; };
static struct brush *brushes;
static struct clip_prefix *prefixes;
static unsigned count;
static struct clip_query *cases;

// Alternate point and box sweeps. Center each sweep on this brush or just
// outside it so hits and misses are both common.
static void sample(struct clip_query *q, unsigned b, unsigned i)
{
    *q = (struct clip_query){ .mins={-16,-16,-36}, .maxs={16,16,36}, .point=i%2 };
    for (int k = 0; k < 3; k++) {
        float lo = -prefixes[b].dist[2*k], hi = prefixes[b].dist[2*k+1];
        float mid = (lo+hi)*0.5f;
        float scale = (hi-lo+8.f) * ((i & 2) ? 1.f : .3f);
        q->start[k] = mid + coord() * 0x1p-12f * scale;
        q->end[k] = q->start[k] + coord() / 64.f;
    }
}

static void verify(void)
{
    struct brush invalid = brushes[0];
    struct clip_prefix p;
    assert(!clip_prepare(&p, invalid.side, 5));
    invalid.side[0].n[1] = FLT_MIN;
    assert(!clip_prepare(&p, invalid.side, 6));
    invalid = brushes[0];
    invalid.side[0].dist = NAN;
    assert(!clip_prepare(&p, invalid.side, 6));
    struct clip_query q = {0};
    q.start[0] = INFINITY;
    assert(!clip_finite(&q));
    q.start[0] = NAN;
    assert(!clip_finite(&q));
    for (unsigned i = 0; i < 128; i++)
        for (unsigned b = 0; b < count; b++) {
            sample(&q,b,i);
            if (i < 8) cases[i*count+b] = q;
            assert(clip_finite(&q));
            assert(original(brushes[b].side,&q) == optimized(prefixes+b,&q));
        }
    // Boundary and bevel cases for each axis in isolation.
    const float edge[] = {0.f, -0.f, FLT_TRUE_MIN, -FLT_TRUE_MIN, FLT_MAX, -FLT_MAX, 1.f, -1.f};
    struct brush cube = brushes[0];
    for (int i = 0; i < 6; i++) {
        for (int j = 0; j < 6; j++) cube.side[j].dist = FLT_MAX, cube.side[j].bevel = j != i;
        for (unsigned d = 0; d < sizeof edge / sizeof *edge; d++) {
            cube.side[i].dist = edge[d];
            assert(clip_prepare(&p,cube.side,6));
            for (unsigned x = 0; x < sizeof edge / sizeof *edge; x++) {
                q = (struct clip_query){0};
                q.start[i/2] = q.end[i/2] = edge[x];
                for (q.point=0; q.point<=1; q.point++)
                    assert(original(cube.side,&q) == optimized(&p,&q));
            }
        }
    }
}

static double run(int fast, unsigned *checksum)
{
    unsigned misses = 0;
    clock_t start = clock();
    for (int j = 0; j < 128; j++)
        for (unsigned b = 0; b < count; b++) {
            const struct clip_query *q = &cases[(j%8)*count+b];
            misses += fast ? optimized(prefixes+b, q) : original(brushes[b].side, q);
        }
    clock_t end = clock();
    *checksum = misses;
    return (end-start)*1e9/CLOCKS_PER_SEC/(128.0*count);
}

int main(void)
{
    assert(fread(&count, sizeof count, 1, stdin)==1 && count && count<=65536);
    brushes = calloc(count,sizeof *brushes);
    prefixes = calloc(count,sizeof *prefixes);
    cases = calloc(count*8,sizeof *cases);
    assert(brushes && prefixes && cases);
    assert(fread(brushes,sizeof *brushes,count,stdin)==count);
    for (unsigned i=0; i<count; i++) assert(clip_prepare(prefixes+i, brushes[i].side, 6));
    verify();
    unsigned base, fast;
    double a=0, b=0;
    for (int i=0; i<4; i++) {
        if (i & 1) { b += run(1,&fast); a += run(0,&base); }
        else { a += run(0,&base); b += run(1,&fast); }
        assert(base == fast);
    }
    a /= 4;
    b /= 4;
    printf("%u brushes, %zu bytes, %u comparisons, %u timed misses, host CPU ns/prefix %.2f -> %.2f\n",
           count, sizeof *prefixes * count, count*128, base, a,b);
    free(cases);
    free(prefixes);
    free(brushes);
}
#endif
