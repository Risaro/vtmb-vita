// How many frames a second can be shown? Empty GXM scenes through the display queue, several ways. Log: ux0:data/present.txt
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 960
#define H 544
struct d { void *base; int mode; };
static volatile int shown;
static void show(const void *p)
{
    const struct d *d = p;
    SceDisplayFrameBuf f = { sizeof f, d->base, W, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, W, H };
    sceDisplaySetFrameBuf(&f, d->mode & 1 ? SCE_DISPLAY_SETBUF_IMMEDIATE : SCE_DISPLAY_SETBUF_NEXTFRAME);
    if (d->mode & 2) sceDisplayWaitVblankStart();
    shown++;
}
static void *mem(unsigned size, unsigned type, unsigned attr)
{
    void *p = NULL; unsigned al = type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 256 << 10 : 4096;
    SceUID u = sceKernelAllocMemBlock("m", type, (size + al - 1) & ~(al - 1), NULL);
    sceKernelGetMemBlockBase(u, &p); sceGxmMapMemory(p, (size + al - 1) & ~(al - 1), attr); return p;
}
int main(void)
{
    SceUID log = sceIoOpen("ux0:data/present.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); char s[200];
    SceGxmInitializeParams ip = { 0, 7, show, sizeof(struct d), 8 << 20 };
    sceGxmInitialize(&ip);
    unsigned ram = SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, rw = SCE_GXM_MEMORY_ATTRIB_RW, fo;
    SceUID fu = sceKernelAllocMemBlock("f", ram, 32 << 10, NULL); void *fp; sceKernelGetMemBlockBase(fu, &fp); sceGxmMapFragmentUsseMemory(fp, 32 << 10, &fo);
    SceGxmContextParams cp; memset(&cp, 0, sizeof cp);
    cp.hostMem = malloc(cp.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    cp.vdmRingBufferMem = mem(cp.vdmRingBufferMemSize = 128 << 10, ram, rw); cp.vertexRingBufferMem = mem(cp.vertexRingBufferMemSize = 1 << 20, ram, rw);
    cp.fragmentRingBufferMem = mem(cp.fragmentRingBufferMemSize = 512 << 10, ram, rw);
    cp.fragmentUsseRingBufferMem = fp, cp.fragmentUsseRingBufferMemSize = 32 << 10, cp.fragmentUsseRingBufferOffset = fo;
    SceGxmContext *c; sceGxmCreateContext(&cp, &c);
    SceGxmRenderTargetParams tp; memset(&tp, 0, sizeof tp); tp.width = W, tp.height = H, tp.scenesPerFrame = 1, tp.driverMemBlock = -1;
    SceGxmRenderTarget *rt; sceGxmCreateRenderTarget(&tp, &rt);
    void *buf[8]; SceGxmSyncObject *sync[8]; SceGxmColorSurface cs[8];
    for (int i = 0; i < 8; i++) {
        buf[i] = mem(W * H * 4, SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, rw); memset(buf[i], 25 * i, W * H * 4); sceGxmSyncObjectCreate(&sync[i]);
        sceGxmColorSurfaceInit(&cs[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, W, H, W, buf[i]);
    }
    static const char *name[] = { "queue", "", "", "", "direct call" };
    static const int nbs[] = { 4, 6, 8 };
    for (int mode = 0; mode < 5; mode += 4) for (int q = 0; q < 3; q++) {
        int nb = nbs[q];
        sceGxmFinish(c); sceGxmDisplayQueueFinish();
        uint64_t t0 = sceKernelGetProcessTimeWide(), t = t0, last = t0, worst = 0; int n = 0, s0 = shown, b = 0;
        while (t - t0 < 2500000) {
            int p = (b + nb - 1) % nb; struct d d = { buf[b], mode };
            sceGxmBeginScene(c, 0, rt, NULL, NULL, mode ? NULL : sync[b], &cs[b], NULL); sceGxmEndScene(c, NULL, NULL);
            if (mode) { sceGxmFinish(c); show(&d); } else { sceGxmPadHeartbeat(&cs[b], sync[b]); sceGxmDisplayQueueAddEntry(sync[p], sync[b], &d); }
            b = (b + 1) % nb, n++, t = sceKernelGetProcessTimeWide(); if (t - last > worst) worst = t - last; last = t;
        }
        int k = snprintf(s, sizeof s, "%-20s %d buffers: submitted %.1f shown %.1f per second, longest gap %.2f ms\n", name[mode], nb, n * 1e6 / (t - t0), (shown - s0) * 1e6 / (t - t0), worst / 1000.0);
        sceIoWrite(log, s, k);
    }
    sceIoWrite(log, "end\n", 4); sceIoClose(log); sceKernelExitProcess(0); return 0;
}
