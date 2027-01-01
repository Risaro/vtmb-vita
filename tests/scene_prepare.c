#include <assert.h>
#include "bl_scene.c"

static uint32_t stack_words[16],self[32],hdr[160],input[12],out[12],planes[20],bounds[6];
static unsigned original_calls,corrupt;
static void reference(void *v)
{
    _cpu *cpu=v;
    original_calls++;
    if (word(esp+4)==model_header) {
        for (int i=0;i<12;i++) out[i]=input[i]^hdr[(0x100+0x58)/4+i]^corrupt;
        eax=1;
        esp+=8;
    } else {
        eax=planes[19]&1;
        esp+=4;
    }
    edx=3;
}

static void run(int pose)
{
    _cpu state={0},*cpu=&state;
    esp=bl_h2g(stack_words);
    ecx=bl_h2g(self);
    stack_words[1]=pose ? model_header : bl_h2g(bounds);
    stack_words[2]=bl_h2g(bounds+3);
    stack_words[3]=bl_h2g(planes);
    prepare(cpu,pose,reference);
    assert(eax==(pose?1u:(planes[19]&1)));
    assert(esp==bl_h2g(stack_words)+(pose?8:4));
    assert(edx==3 && ecx==bl_h2g(self));
}

int main(void)
{
    assert((uintptr_t)hdr<=UINT32_MAX);
    mode=VERIFY;
    prop=42;
    prop_id=9;
    model_header=bl_h2g(hdr);
    hdr[0]=0x54534449;
    hdr[0x8c/4]=sizeof hdr;
    hdr[0xf0/4]=1;
    hdr[0xf4/4]=0x100;
    self[0x5c/4]=bl_h2g(input);
    self[0x60/4]=bl_h2g(out);
    input[5]=20;
    for (int i=0;i<3;i++) {run(0);run(1);}
    assert(checks[0]==2 && checks[1]==2 && !disabled && original_calls==6);
    mode=REUSE;
    memset(out,0,sizeof out);
    run(1);run(0);
    assert(original_calls==7 && out[5]==20 && reused[0]==0 && reused[1]==1);
    planes[19]=1;
    run(0);
    bounds[3]++;
    run(0);
    input[5]++;
    run(1);
    hdr[(0x100+0x58)/4+5]=11;
    run(1);
    assert(original_calls==11 && out[5]==(21^11));
    self[0x60/4]=bl_h2g(input);
    run(1);
    assert(rejected[1]==1);
    self[0x60/4]=bl_h2g(out);
    corrupt=1;
    run(1);
    assert(disabled && mismatches==1);
    return 0;
}
