#include <stdint.h>

__declspec(dllimport) void __cdecl host_log(const char *msg, int value);

static const char *names[] = { "zero", "one", "two", "three", "four", "five", "six", "seven" };
static int counter = 7;

__declspec(dllexport) int __cdecl t_switch(int k)
{
    switch (k) {
    case 0: return 11;
    case 1: return 23;
    case 2: return 37;
    case 3: return 41;
    case 4: return 59;
    case 5: return 61;
    case 6: return 73;
    default: return -1;
    }
}

__declspec(dllexport) double __cdecl t_float(double a, float b, int n)
{
    double acc = a;
    for (int i = 0; i < n; i++)
        acc = acc * 1.0001 + (double)b / (i + 1);
    return acc;
}

__declspec(dllexport) int64_t __cdecl t_int64(int64_t a, int64_t b)
{
    return a * b / 7 + (a % 13);
}

typedef int (__stdcall *cb_t)(int);

static int __stdcall square(int x) { return x * x; }
static int __stdcall twice(int x) { return x + x; }
static cb_t table[2] = { square, twice };

__declspec(dllexport) int __cdecl t_callback(int which, int x)
{
    return table[which & 1](x);
}

__declspec(dllexport) const char * __cdecl t_name(int i)
{
    counter++;
    host_log(names[i & 7], counter);
    return names[i & 7];
}

__declspec(dllexport) unsigned __cdecl t_string(char *dst, const char *src)
{
    unsigned n = 0;
    while (src[n]) { dst[n] = src[n] ^ 0x20; n++; }
    dst[n] = 0;
    return n;
}

int __stdcall DllMain(void *h, unsigned reason, void *reserved)
{
    (void)h; (void)reserved;
    if (reason == 1) counter = 100;
    return 1;
}
