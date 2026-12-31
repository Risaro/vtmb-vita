// What the native (decompiled) client and vampire code calls outside itself; see
// tools/native/bridge.cpp. Pointers are host pointers (guest memory is mapped 1:1).
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "bl_vm.h"

// Where a guest proc run from native code returns to: back to the C caller.
void nat_guest_return(void *cpu) { (void)cpu; }

// VC6's __ftol: truncates to 64 bits, the caller takes the low ones.
int32_t nat_ftol(double x)
{
    if (x > -2147483649.0 && x < 2147483648.0) return (int32_t)x;
    if (!(x > -9223372036854775808.0 && x < 9223372036854775808.0)) return 0;
    return (int32_t)(int64_t)x;
}

// fistp in the default rounding mode: nearest, halves to even.
int nat_x_fist(float f) { return (int)lrintf(f); }

void bl_native_rdtsc(uint32_t out[2]);
void nat_x_rdtsc(void *p) { uint32_t t[2]; bl_native_rdtsc(t); memcpy(p, t, 8); }

double nat_m_sin(double x) { return sin(x); }
double nat_m_cos(double x) { return cos(x); }
double nat_m_tan(double x) { return tan(x); }
double nat_m_atan(double x) { return atan(x); }
double nat_m_atan2(double y, double x) { return atan2(y, x); }
double nat_m_acos(double x) { return acos(x); }
double nat_m_asin(double x) { return asin(x); }
double nat_m_exp(double x) { return exp(x); }
double nat_m_log(double x) { return log(x); }
double nat_m_floor(double x) { return floor(x); }
double nat_m_ceil(double x) { return ceil(x); }
double nat_m_pow(double x, double y) { return pow(x, y); }
double nat_m_fmod(double x, double y) { return fmod(x, y); }

int32_t nat_c_strlen(const char *s) { return (int32_t)strlen(s); }
int32_t nat_c_strcmp(const char *a, const char *b) { int r = strcmp(a, b); return r < 0 ? -1 : r > 0; }
int32_t nat_c_memcmp(const void *a, const void *b, int32_t n) { int r = memcmp(a, b, (uint32_t)n); return r < 0 ? -1 : r > 0; }
char *nat_c_strcpy(char *d, const char *s) { return strcpy(d, s); }
char *nat_c_strcat(char *d, const char *s) { return strcat(d, s); }
