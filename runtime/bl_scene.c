#include "bl_scene.h"
#include "bl_scene_index.h"
#include "bl_arch_bench.h"
#include "bl_vm.h"
#include "llasm_cpu.h"
#include "plat.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern uint32_t bl_cache_map_epoch(void);
enum phase { NONE, VIEW, STAGE, STATIC_PROP, MODEL, STUDIO, PASSES, MESH, MATERIAL,
             PARTICLES, EFFECTS, VISIBILITY, TRANSFORM, DRAW, SERVER, GAMEFRAME, SERVER_CHILD, WORLD_LIST, WORLD_DRAW, BRUSH, VIS_SETUP, LIGHTS, TRANSLUCENT, BONES, SHADOW, PHASES };
static const char *names[] = {"outside","view","stage","static","model","studio","passes","mesh",
    "material","particles","effects","visibility","transform","draw","server","gameframe","server_child",
    "world_list","world_draw","brush","vis_setup","lights","translucent","bones","shadow"};
static struct { uint64_t us, self; unsigned calls; } totals[PHASES];
static unsigned parent, instances, sample_count, static_draws, studio_draws, invalid;
static uint64_t edge, static_us[PHASES], server_us[PHASES];
static unsigned in_server;
static void *game;
static uint32_t prop, model_header, generation, index_epoch;
static int mode, indexed, disabled, prop_id=-1;
static unsigned found, reused[2], checks[2], rejected[2], mismatches;
enum { OBSERVE, VERIFY, REUSE };

void bl_scene_init(void)
{
    const char *opt=getenv("BL_SCENE_PATH"), *cmd=getenv("BL_CMDLINE");
    mode=opt && !strcmp(opt,"reuse") ? REUSE : opt && !strcmp(opt,"verify") ? VERIFY : OBSERVE;
    if (mode && cmd) {
        const char *map=strstr(cmd,"+map sm_pier_1 ") ? "sm_pier_1" :
                        strstr(cmd,"+map sm_hub_1 ") ? "sm_hub_1" : NULL;
        const char *mod=strstr(cmd,"-game Unofficial_Patch_RU ") ? "Unofficial_Patch_RU" : "Unofficial_Patch";
        if (map) {
            char path[128], bsp[128];
            snprintf(path,sizeof path,"ux0:data/vtmb/scene46/%s.vsc",map);
            snprintf(bsp,sizeof bsp,"ux0:vtmb/%s/maps/%s.bsp",mod,map);
            indexed=bl_scene_load(path,bsp);
        }
    }
    plat_log("[scene-init] mode=%d props=%d",mode,indexed);
}

static inline void advance(unsigned next, uint64_t now)
{
    if (parent) {
        uint64_t delta=now-edge;
        totals[parent].self+=delta;
        if (prop) static_us[parent]+=delta;
        if (in_server) server_us[parent]+=delta;
    }
    edge=now;
    parent=next;
}

static inline struct bl_draw_scope enter(unsigned scope)
{
    struct bl_draw_scope result={plat_us(),parent};
    advance(scope,result.start);
    totals[scope].calls++;
    return result;
}

static inline void leave(struct bl_draw_scope *s)
{
    uint64_t now=plat_us();
    totals[parent].us+=now-s->start;
    advance(s->parent,now);
}

struct bl_draw_scope bl_scene_draw_begin(void)
{
    if (!bl_arch_sample || bl_thread_cpu!=game) return (struct bl_draw_scope){0};
    static_draws+=prop!=0;
    studio_draws+=model_header!=0;
    return enter(DRAW);
}

void bl_scene_draw_end(struct bl_draw_scope *s)
{
    if (s->start) leave(s);
}

#define ORIGINAL(id) extern void scene_original_##id(void *)
#define TIMED(id,scope) ORIGINAL(id); void loc_##id(void *vcpu) { \
    if (!bl_arch_sample || game!=vcpu) return scene_original_##id(vcpu); \
    struct bl_draw_scope s=enter(scope); \
    scene_original_##id(vcpu); leave(&s); }

TIMED(2010E660,VIEW)
TIMED(2010EE50,WORLD_LIST)
TIMED(2010EEA0,WORLD_DRAW)
TIMED(2010E8C0,BRUSH)
TIMED(2010F080,VIS_SETUP)
TIMED(2010EF60,LIGHTS)
TIMED(200A8230,LIGHTS)
TIMED(200A7DA0,LIGHTS)
TIMED(2010EFB0,TRANSLUCENT)
TIMED(200E78F0,BONES)
TIMED(200A6990,SHADOW)
TIMED(2001C150,STAGE)
TIMED(200A6640,MODEL)
TIMED(200CEB40,PARTICLES)
TIMED(200CECB0,PARTICLES)
TIMED(200CF760,EFFECTS)
TIMED(2C01A600,PASSES)
TIMED(2C01D9F0,MESH)
TIMED(10029C40,MATERIAL)
TIMED(200F7E40,GAMEFRAME)
TIMED(200F9990,SERVER_CHILD)

ORIGINAL(200F62B0);
void loc_200F62B0(void *vcpu)
{
    if (!bl_arch_sample || game!=vcpu) return scene_original_200F62B0(vcpu);
    struct bl_draw_scope s=enter(SERVER);
    in_server++;
    scene_original_200F62B0(vcpu);
    leave(&s);
    in_server--;
}

ORIGINAL(200E7C30);
void loc_200E7C30(void *vcpu)
{
    if (game!=vcpu) return scene_original_200E7C30(vcpu);
    _cpu *cpu=vcpu;
    uint32_t old=prop;
    struct bl_draw_scope s={0};
    if (bl_arch_sample) s=enter(STATIC_PROP);
    prop=ecx;
    scene_original_200E7C30(vcpu);
    if (s.start) leave(&s);
    prop=old;
}

void bl_scene_studio(void *vcpu, uint32_t fn, uint32_t self, uint32_t *args)
{
    _cpu *cpu=vcpu;
    if (game!=vcpu) {
        eax=bl_call_guest(cpu,fn,BL_THISCALL,self,5,args);
        return;
    }
    uint32_t saved=model_header;
    int previous_id=prop_id;
    prop_id=-1;
    uint32_t *info=bl_g2h(args[0]);
    model_header=info ? info[0] : 0;
    struct bl_draw_scope s={0};
    if (bl_arch_sample) s=enter(STUDIO);
    if (prop && model_header && info[6]==prop && args[1]==prop+8) {
        instances++;
        if (indexed && index_epoch==generation &&
            (prop_id=bl_scene_lookup(bl_g2h(args[1]),bl_g2h(model_header+12)))>=0) found++;
    }
    eax=bl_call_guest(cpu,fn,BL_THISCALL,self,5,args);
    if (s.start) leave(&s);
    model_header=saved;
    prop_id=previous_id;
}

/* Source inputs are compared byte for byte. No old object address is ever dereferenced. */
struct key { uint32_t owner, header, src, bind, dest, input[26]; };
struct entry { struct key k; uint32_t a,c,d, output[12]; unsigned ready; };
static struct entry matrices[512], boxes[512];

static uint32_t word(uint32_t p)
{
    uint32_t v;
    memcpy(&v,bl_g2h(p),4);
    return v;
}

static int overlaps(uint32_t a,uint32_t b)
{
    return a-b<48 || b-a<48;
}

static struct entry *key_for(_cpu *cpu, unsigned kind, struct key *k)
{
    if (kind) {
        if (!prop || !model_header || word(esp+4)!=model_header ||
            word(model_header+0xf0)!=1 || word(model_header)!=0x54534449) return NULL;
        uint32_t offset=word(model_header+0xf4);
        if (offset<0xf8 || offset>0x100000 || offset+0x88>word(model_header+0x8c)) return NULL;
        k->owner=prop;
        k->header=model_header;
        k->src=word(ecx+0x5c);
        k->dest=word(ecx+0x60);
        k->bind=model_header+offset+0x58;
        if (!k->src || !k->dest || overlaps(k->dest,k->src) || overlaps(k->dest,k->bind)) return NULL;
        memcpy(k->input,bl_g2h(k->src),48);
        memcpy(k->input+12,bl_g2h(k->bind),48);
        k->input[24]=ecx;
        return matrices+(prop_id&511);
    }
    k->src=word(esp+4);
    k->bind=word(esp+8);
    k->dest=word(esp+12);
    if (!k->src || !k->bind || !k->dest) return NULL;
    memcpy(k->input,bl_g2h(k->src),12);
    memcpy(k->input+3,bl_g2h(k->bind),12);
    memcpy(k->input+6,bl_g2h(k->dest),80);
    uint32_t hash=k->input[0]*2654435761u ^ k->input[1]*2246822519u ^ k->input[2]*3266489917u;
    return boxes+(hash>>23);
}

typedef void (*scene_fn)(void *);
static void prepare(_cpu *cpu,unsigned kind,scene_fn fallback)
{
    struct key key={0};
    struct entry *e=key_for(cpu,kind,&key);
    if (!e) {
        rejected[kind]++;
        return fallback(cpu);
    }
    uint32_t after=esp+(kind?8:4);
    unsigned hit=e->ready && !memcmp(&key,&e->k,sizeof key);
    if (kind && hit && mode==REUSE && e->ready>=3 && !disabled) {
        if (kind) memcpy(bl_g2h(key.dest),e->output,48);
        eax=e->a; ecx=e->c; edx=e->d;
        esp=after;
        reused[kind]++;
        return;
    }
    fallback(cpu);
    if (esp!=after || (kind ? eax!=1 : eax>1)) {
        rejected[kind]++;
        return;
    }
    if (hit) {
        checks[kind]++;
        if (eax!=e->a || ecx!=e->c || edx!=e->d ||
            (kind && memcmp(bl_g2h(key.dest),e->output,48))) {
            mismatches++;
            disabled=1;
        } else if (e->ready<3) e->ready++;
    } else {
        e->k=key;
        e->a=eax; e->c=ecx; e->d=edx;
        if (kind) memcpy(e->output,bl_g2h(key.dest),48);
        e->ready=1;
    }
}

#define PREPARE(id,kind,scope) ORIGINAL(id); void loc_##id(void *vcpu) { \
    if (game!=vcpu) return scene_original_##id(vcpu); \
    struct bl_draw_scope s={0}; \
    if (bl_arch_sample) s=enter(scope); \
    if (mode && !disabled && (kind ? prop_id>=0 : mode==VERIFY && prop!=0)) \
        prepare(vcpu,kind,scene_original_##id); \
    else scene_original_##id(vcpu); \
    if (s.start) leave(&s); }

PREPARE(20078440,0,VISIBILITY)
PREPARE(2C004E10,1,TRANSFORM)

void bl_scene_frame(unsigned frame)
{
    game=bl_thread_cpu;
    uint32_t map=bl_cache_map_epoch();
    if (generation!=map) {
        generation=map;
        if (!index_epoch) index_epoch=map;
        memset(matrices,0,sizeof matrices);
        memset(boxes,0,sizeof boxes);
    }
    sample_count+=bl_arch_sample;
    if (frame%60) return;
    if (parent) invalid++;
    for (unsigned i=1;i<PHASES;i++)
        plat_log("[scene] %u %s n=%u calls=%u us=%llu self=%llu static=%llu server=%llu",
                 frame,names[i],sample_count,totals[i].calls,
                 (unsigned long long)totals[i].us,(unsigned long long)totals[i].self,
                 (unsigned long long)static_us[i],(unsigned long long)server_us[i]);
    plat_log("[scene-cache] %u map=%u instances=%u found=%u static_draws=%u studio_draws=%u box=%u/%u/%u pose=%u/%u/%u mismatch=%u disabled=%d invalid=%u",
        frame,map,instances,found,static_draws,studio_draws,reused[0],checks[0],rejected[0],
        reused[1],checks[1],rejected[1],mismatches,disabled,invalid);
    memset(totals,0,sizeof totals);
    memset(static_us,0,sizeof static_us);
    memset(server_us,0,sizeof server_us);
    memset(reused,0,sizeof reused);
    memset(checks,0,sizeof checks);
    memset(rejected,0,sizeof rejected);
    sample_count=instances=found=static_draws=studio_draws=mismatches=invalid=0;
}
