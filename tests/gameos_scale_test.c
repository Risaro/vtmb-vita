#include <assert.h>
#include "d3d9_scale.h"
#include "d3d9_vconstants.h"
#include "vita_quality.h"

int main(void)
{
    const char *names[] = {"960x544","720x408","576x328","480x272"};
    assert(!bl_resolution(NULL).w && !bl_resolution("960x5440").h);
    uint8_t src[3][16], dst[5][24];
    for (unsigned i = 0; i < 4; i++) {
        struct bl_resolution r = bl_resolution(names[i]);
        assert(r.w && !(r.w % 8) && r.h && !(r.h % 8));
        assert(bl_edge(854,854,r.w)==r.w && bl_edge(480,480,r.h)==r.h);
        for (unsigned x=1; x<=854; x++)
            assert(bl_edge(x-1,854,r.w) <= bl_edge(x,854,r.w));
    }
    memset(src, 7, sizeof src);
    memset(dst, 0, sizeof dst);
    src[2][8] = 9;
    bl_copy_scaled(*dst,24,5,5,*src,16,3,3);
    assert(dst[4][16]==9 && dst[4][20]==0 && dst[0][0]==7);
    bl_copy_scaled(*src,16,3,3,*dst,24,5,5);
    assert(src[2][8]==9 && src[2][12]==7);
    struct bl_vertex_snapshot v = {0};
    uint32_t values[1024]={0}, vp[6]={0}, buffer;
    bl_vertex_save(&v,&v,vp,values,256,&buffer);
    assert(bl_vertex_hit(&v,&v,vp,values,256)==&buffer);
    assert(!bl_vertex_hit(&v,&buffer,vp,values,256));
    values[1023]=0x80000000;
    assert(!bl_vertex_hit(&v,&v,vp,values,256));
    values[1023]=0;
    vp[2]++;
    assert(!bl_vertex_hit(&v,&v,vp,values,256));
    v.variant=NULL;
    vp[2]--;
    assert(!bl_vertex_hit(&v,&v,vp,values,256));
    setenv("BL_PRESET","PERFORMANCE",1);
    setenv("BL_SHADOW_LEVEL","1",1);
    unsetenv("BL_INTERNAL_RES");
    vita_quality();
    assert(!strcmp(getenv("BL_SHADOW_LEVEL"),"1"));
    assert(!strcmp(getenv("BL_INTERNAL_RES"),"480x272"));
}
