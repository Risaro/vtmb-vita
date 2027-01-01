// Differential and microbenchmark driver for tests/model_fast.sh.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "llasm_cpu.h"
#include "bl_vm.h"

int bl_model_fast(void *);
void guest(void *);
void nat_guest_return(void *p) { (void)p; }
void bl_simd_trap(void *p, unsigned pc) { (void)p; (void)pc; abort(); }

enum { N = 64, MAX_EDGES = 192 };
static uint32_t stack[32], self[32], header[16 + MAX_EDGES * 4];
static float points[N][4], initial[N][4], expected[N][4];

static uint32_t random_bits(void)
{
    static uint32_t seed = 8099;
    seed ^= seed << 13;
    seed ^= seed >> 17;
    return seed ^= seed << 5;
}

static _cpu setup(int count)
{
    _cpu state = {0}, *cpu = &state;
    for (unsigned i = 0; i < 12; ++i) {
        uint32_t v = random_bits();
        memcpy((char *)cpu + 4*i, &v, 4);
    }
    cpu->_st_top &= 7;
    ecx = bl_h2g(self);
    esp = bl_h2g(&stack[30]);
    stack[30] = bl_h2g(nat_guest_return);
    stack[31] = bl_h2g(header);
    self[12] = bl_h2g(points);
    self[17] = 0xabcdefab;
    header[6] = (uint32_t)count;
    header[8] = 64;
    for (int i = 0; i < count; ++i) {
        uint32_t *edge = &header[16 + i * 4];
        edge[0] = (random_bits() % N) | ((random_bits() % N) << 16);
        float values[] = { -0.5f, 0.5f, (float)(random_bits() & 65535) / 300 };
        memcpy(edge + 1, values, sizeof values);
    }
    for (int i = 0; i < N; ++i)
        for (int k = 0; k < 4; ++k)
            initial[i][k] = (int32_t)random_bits() / 1234567.0f;
    return state;
}

static void check(_cpu state)
{
    _cpu baseline = state;
    memcpy(points, initial, sizeof points);
    guest(&baseline);
    memcpy(expected, points, sizeof points);
    assert(self[17] == 0xabcd0000);
    self[17] = 0xabcdefab;
    memcpy(points, initial, sizeof points);
    assert(bl_model_fast(&state));
    assert(!memcmp(expected, points, sizeof points));
    assert(!memcmp(&state, &baseline, sizeof state));
    assert(self[17] == 0xabcd0000);
    assert(stack[30] == bl_h2g(nat_guest_return) && stack[31] == bl_h2g(header));
}

static double bench(_cpu initial_cpu, int native)
{
    const int iterations = 10000;
    clock_t start = clock();
    for (int i = 0; i < iterations; ++i) {
        _cpu state = initial_cpu;
        memcpy(points, initial, sizeof points);
        if (native) assert(bl_model_fast(&state));
        else guest(&state);
    }
    return (clock() - start) * 1e9 / CLOCKS_PER_SEC / iterations / MAX_EDGES;
}

int main(void)
{
    check(setup(-1));
    check(setup(0));
    for (unsigned i = 0; i < 2048; ++i)
        check(setup(1 + random_bits() % MAX_EDGES));

    _cpu state = setup(4);
    header[16] = 1u << 16;
    header[20] = 2 | (3u << 16);
    header[24] = 4 | (5u << 16);
    header[28] = 6 | (6u << 16);
    initial[0][0] = -0.0f;
    initial[1][1] = 0x1p-149f;
    initial[2][1] = INFINITY;
    initial[4][1] = NAN;
    check(state);

    _cpu before = state;
    self[8] = 1;
    assert(!bl_model_fast(&state));
    self[8] = 0;
    header[8]++;
    assert(!bl_model_fast(&state));
    header[8]--;
    self[12] += 2;
    assert(!bl_model_fast(&state));
    self[12] -= 2;
    header[6] = 65537;
    assert(!bl_model_fast(&state));
    assert(!memcmp(&state, &before, sizeof state));
    assert(!memcmp(expected, points, sizeof points));
    state = setup(MAX_EDGES);
    double guest_ns = bench(state, 0), fast_ns = bench(state, 1);
    printf("2051 bit-exact guest comparisons passed. Host ns/edge guest %.2f native %.2f\n",
           guest_ns, fast_ns);
}
