// Reference: the same test DLL source compiled natively for 32-bit x86 Linux,
// printing the same lines as host.c. Output of both must match byte for byte.
#include <stdint.h>
#include <stdio.h>

#define __declspec(x)
#define __cdecl
#define __stdcall __attribute__((stdcall))
void host_log(const char *msg, int value) { printf("  host_log(\"%s\", %d)\n", msg, value); }
#include "testdll.c"

int main(void)
{
    printf("DllMain=%u\n", (unsigned)DllMain(0, 1, 0));
    for (int k = -1; k <= 8; k++) printf("switch(%d)=%d\n", k, t_switch(k));
    printf("float=%.12f\n", t_float(1.5, 2.25f, 1000));
    printf("int64=%lld\n", (long long)t_int64(123456789012LL, -98765));
    for (int w = 0; w < 2; w++) printf("callback(%d,12)=%d\n", w, t_callback(w, 12));
    for (int i = 0; i < 3; i++) printf("name(%d)=%s\n", i * 3, t_name(i * 3));
    char out[64];
    unsigned n = t_string(out, "Vampire Bloodlines");
    printf("string=%u '%s'\n", n, out);
    return 0;
}
