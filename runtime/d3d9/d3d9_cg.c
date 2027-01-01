// GLSL ES 1.00 from d3d9_glsl.c to the Cg dialect of SceShaccCg (compiled with vitashark).
//
// SceShaccCg reads GLSL's types and built-ins itself (vec4, mix, texture2D...): redefining
// them as macros made it fail with "fatal internal error", and the failed compile left the
// compiler broken for every later one. So this does what vitaGL's translator does for the same
// text (its header, MIT, below): drops `precision`, turns attributes into `varying in` and the
// varyings into global `varying in/out` with explicit semantics -- colours on COLOR0/1, texture
// coordinates on TEXCOORD0-7, fog on TEXCOORD8, the same on both sides of every program pair.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d3d9_cg.h"
#include "../bl_vm.h"

// vitaGL's glsl_hdr (source/shaders/glsl_translator_hdr.h).
static const char *const cg_head =
    "#define GL_ES 1\n"
    "#define VITAGL\n"
    "#define GLFixedToFloat(fx) (float(bit_cast<short2>(fx).y + (bit_cast<unsigned short2>(fx).x * (1.0f / 65536.0f))))\n"
    "inline float vglUnpack(float v) {\n"
    "	int bits = bit_cast<int>(v);\n"
    "	int exponent = (bits >> 23) & 0xFF;\n"
    "	if ((exponent == 0) || (exponent == 255))\n"
    "		return GLFixedToFloat(v);\n"
    "	return v;\n"
    "}\n"
    "inline float2 vglUnpack(float2 v) {\n"
    "	return float2(vglUnpack(v.x), vglUnpack(v.y));\n"
    "}\n"
    "inline float3 vglUnpack(float3 v) {\n"
    "		return float3(vglUnpack(v.x), vglUnpack(v.y), vglUnpack(v.z));\n"
    "}\n"
    "inline float4 vglUnpack(float4 v) {\n"
    "		return float4(vglUnpack(v.x), vglUnpack(v.y), vglUnpack(v.z), vglUnpack(v.w));\n"
    "}\n"
    "inline float4x4 vglMul(float4x4 M1, float4x4 M2) { return mul(M2, M1); }\n"
    "inline float3x3 vglMul(float3x3 M1, float3x3 M2) { return mul(M2, M1); }\n"
    "inline float2x2 vglMul(float2x2 M1, float2x2 M2) { return mul(M2, M1); }\n"
    "inline float4x4 vglMul(float4x4 M, float v) { return v * M; }\n"
    "inline float3x3 vglMul(float3x3 M, float v) { return v * M; }\n"
    "inline float2x2 vglMul(float2x2 M, float v) { return v * M; }\n"
    "inline float4x4 vglMul(float v, float4x4 M) { return M * v; }\n"
    "inline float3x3 vglMul(float v, float3x3 M) { return M * v; }\n"
    "inline float2x2 vglMul(float v, float2x2 M) { return M * v; }\n"
    "inline float4 vglMul(float4x4 M, float4 v) { return mul(v, M); }\n"
    "inline float3 vglMul(float3x3 M, float3 v) { return mul(v, M); }\n"
    "inline float2 vglMul(float2x2 M, float2 v) { return mul(v, M); }\n"
    "inline float4 vglMul(float4 v, float4x4 M) { return mul(M, v); }\n"
    "inline float3 vglMul(float3 v, float3x3 M) { return mul(M, v); }\n"
    "inline float2 vglMul(float2 v, float2x2 M) { return mul(M, v); }\n"
    "inline float4 vglMul(float v1, float4 v2) { return v1 * v2; }\n"
    "inline float3 vglMul(float v1, float3 v2) { return v1 * v2; }\n"
    "inline float2 vglMul(float v1, float2 v2) { return v1 * v2; }\n"
    "inline float vglMul(float v1, float v2) { return v1 * v2; }\n"
    "inline float4 vglMul(float4 v1, float4 v2) { return v1 * v2; }\n"
    "inline float3 vglMul(float3 v1, float3 v2) { return v1 * v2; }\n"
    "inline float2 vglMul(float2 v1, float2 v2) { return v1 * v2; }\n"
    "inline float4 vglMul(float4 v1, float v2) { return v1 * v2; }\n"
    "inline float3 vglMul(float3 v1, float v2) { return v1 * v2; }\n"
    "inline float2 vglMul(float2 v1, float v2) { return v1 * v2; }\n"
    "inline int4 vglMul(int4 v1, int4 v2) { return v1 * v2; }\n"
    "inline int3 vglMul(int3 v1, int3 v2) { return v1 * v2; }\n"
    "inline int2 vglMul(int2 v1, int2 v2) { return v1 * v2; }\n"
    "inline int4 vglMul(int v1, int4 v2) { return v1 * v2; }\n"
    "inline int3 vglMul(int v1, int3 v2) { return v1 * v2; }\n"
    "inline int2 vglMul(int v1, int2 v2) { return v1 * v2; }\n"
    "inline int vglMul(int v1, int v2) { return v1 * v2; }\n"
    "inline int4 vglMul(int4 v1, int v2) { return v1 * v2; }\n"
    "inline int3 vglMul(int3 v1, int v2) { return v1 * v2; }\n"
    "inline int2 vglMul(int2 v1, int v2) { return v1 * v2; }\n"
    "inline int greaterThanEqual(int a, int b) { return (a >= b ? 1 : 0); }\n"
    "inline int2 greaterThanEqual(int2 a, int2 b) { return int2(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0); }\n"
    "inline int3 greaterThanEqual(int3 a, int3 b) { return int3(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0); }\n"
    "inline int4 greaterThanEqual(int4 a, int4 b) { return int4(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0, a.w >= b.w ? 1 : 0); }\n"
    "inline int greaterThanEqual(float a, float b) { return (a >= b ? 1 : 0); }\n"
    "inline int2 greaterThanEqual(float2 a, float2 b) { return int2(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0); }\n"
    "inline int3 greaterThanEqual(float3 a, float3 b) { return int3(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0); }\n"
    "inline int4 greaterThanEqual(float4 a, float4 b) { return int4(a.x >= b.x ? 1 : 0, a.y >= b.y ? 1 : 0, a.z >= b.z ? 1 : 0, a.w >= b.w ? 1 : 0); }\n"
    "inline int greaterThan(int a, int b) { return (a > b ? 1 : 0); }\n"
    "inline int2 greaterThan(int2 a, int2 b) { return int2(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0); }\n"
    "inline int3 greaterThan(int3 a, int3 b) { return int3(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0); }\n"
    "inline int4 greaterThan(int4 a, int4 b) { return int4(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0, a.w > b.w ? 1 : 0); }\n"
    "inline int greaterThan(float a, float b) { return (a > b ? 1 : 0); }\n"
    "inline int2 greaterThan(float2 a, float2 b) { return int2(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0); }\n"
    "inline int3 greaterThan(float3 a, float3 b) { return int3(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0); }\n"
    "inline int4 greaterThan(float4 a, float4 b) { return int4(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0, a.z > b.z ? 1 : 0, a.w > b.w ? 1 : 0); }\n"
    "#define lessThan(x, y) greaterThan(y, x)\n"
    "#define lessThanEqual(x, y) greaterThanEqual(y, x)\n"
    "inline int equal(int a, int b) { return (a == b ? 1 : 0); }\n"
    "inline int2 equal(int2 a, int2 b) { return int2(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0); }\n"
    "inline int3 equal(int3 a, int3 b) { return int3(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0); }\n"
    "inline int4 equal(int4 a, int4 b) { return int4(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0, a.w == b.w ? 1 : 0); }\n"
    "inline int equal(float a, float b) { return (a == b ? 1 : 0); }\n"
    "inline int2 equal(float2 a, float2 b) { return int2(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0); }\n"
    "inline int3 equal(float3 a, float3 b) { return int3(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0); }\n"
    "inline int4 equal(float4 a, float4 b) { return int4(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0, a.w == b.w ? 1 : 0); }\n"
    "inline int equal(bool a, bool b) { return (a == b ? 1 : 0); }\n"
    "inline int2 equal(bool2 a, bool2 b) { return int2(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0); }\n"
    "inline int3 equal(bool3 a, bool3 b) { return int3(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0); }\n"
    "inline int4 equal(bool4 a, bool4 b) { return int4(a.x == b.x ? 1 : 0, a.y == b.y ? 1 : 0, a.z == b.z ? 1 : 0, a.w == b.w ? 1 : 0); }\n"
    "inline int notEqual(int a, int b) { return (a != b ? 1 : 0); }\n"
    "inline int2 notEqual(int2 a, int2 b) { return int2(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0); }\n"
    "inline int3 notEqual(int3 a, int3 b) { return int3(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0); }\n"
    "inline int4 notEqual(int4 a, int4 b) { return int4(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0, a.w != b.w ? 1 : 0); }\n"
    "inline int notEqual(float a, float b) { return (a != b ? 1 : 0); }\n"
    "inline int2 notEqual(float2 a, float2 b) { return int2(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0); }\n"
    "inline int3 notEqual(float3 a, float3 b) { return int3(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0); }\n"
    "inline int4 notEqual(float4 a, float4 b) { return int4(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0, a.w != b.w ? 1 : 0); }\n"
    "inline int notEqual(bool a, bool b) { return (a != b ? 1 : 0); }\n"
    "inline int2 notEqual(bool2 a, bool2 b) { return int2(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0); }\n"
    "inline int3 notEqual(bool3 a, bool3 b) { return int3(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0); }\n"
    "inline int4 notEqual(bool4 a, bool4 b) { return int4(a.x != b.x ? 1 : 0, a.y != b.y ? 1 : 0, a.z != b.z ? 1 : 0, a.w != b.w ? 1 : 0); }\n"
    "inline bool2 not(bool2 a) { return bool2(!a.x, !a.y); }\n"
    "inline bool3 not(bool3 a) { return bool3(!a.x, !a.y, !a.z); }\n"
    "inline bool4 not(bool4 a) { return bool4(!a.x, !a.y, !a.z, !a.w); }\n"
    "inline float4 texture2DProj(sampler2D s, float3 c) { return tex2Dproj(s, c); }\n"
    "inline float4 texture2DProj(sampler2D s, float4 c) { return tex2Dproj(s, c.xyw); }\n"
    "inline float4 texture2DProj(sampler2D s, float4 c, float b) { return tex2Dbias(s, float4(c.xy / c.w, 1, b)); }\n"
    "inline float4 texture2DProj(sampler2D s, float3 c, float b) { return tex2Dbias(s, float4(c.xy / c.z, 1, b)); }\n"
    "#define inversesqrt rsqrt\n"
    "#define samplerCube samplerCUBE\n"
    "inline float4 glslTexture2D(sampler2D x, float2 s) { return tex2D(x,s); }\n"
    "inline float4 glslTexture2D(sampler2D x, float3 s) { return tex2D(x,s); }\n"
    "inline float4 glslTexture2D(sampler2D x, float2 s, float b) { return tex2Dbias(x,float4(s,1,b)); }\n"
    "inline float4 textureCube(samplerCUBE x, float3 s) { return texCUBE(x,s); }\n"
    "inline float4 textureCube(samplerCUBE x, float4 s) { return texCUBE(x,s); }\n"
    "inline float4 textureCube(samplerCUBE x, float3 s, float b) { return texCUBEbias(x,float4(s,b)); }\n"
    "inline float4 texture2DLod(sampler2D x, float2 coord, float lod) { return tex2Dlod(x, float4(coord, 0.0f, lod)); }\n"
    "inline float4 texture2DProjLod(sampler2D x, float3 coord, float lod) { return tex2Dlod(x, float4(coord.xy / coord.z, 0.0f, lod)); }\n"
    "inline float4 texture2DProjLod(sampler2D x, float4 coord, float lod) { return tex2Dlod(x, float4(coord.xy / coord.w, 0.0f, lod)); }\n"
    "inline float4 textureCubeLod(samplerCUBE x, float3 coord, float lod) { return texCUBElod(x, float4(coord, lod)); }\n"
    "#define dFdx(a) ddx(a)\n"
    "#define dFdy(a) ddy(a)\n"
    "#define s x\n"
    "#define t y\n"
    "#define st xy\n"
    "#define ts yx\n"
    "#define ss xx\n"
    "#define tt yy\n"
    "#define texture2D glslTexture2D\n"
    "#define lowp\n"
    "#define mediump\n"
    "#define highp\n"
    "#define centroid\n"
    "#define vec2 float2\n"
    "#define vec3 float3\n"
    "#define vec4 float4\n"
    "#define mix(a,b,c) lerp(a,b,c)\n"
    "inline float vgl_atan(float x, float y) { return atan2(x, y); }\n"
    "inline float2 vgl_atan(float2 x, float2 y) { return atan2(x, y); }\n"
    "inline float3 vgl_atan(float3 x, float3 y) { return atan2(x, y); }\n"
    "inline float4 vgl_atan(float4 x, float4 y) { return atan2(x, y); }\n"
    "inline float vgl_atan(float x) { return atan(x); }\n"
    "inline float2 vgl_atan(float2 x) { return atan(x); }\n"
    "inline float3 vgl_atan(float3 x) { return atan(x); }\n"
    "inline float4 vgl_atan(float4 x) { return atan(x); }\n"
    "#define atan vgl_atan\n"
    "#define ivec2 int2\n"
    "#define ivec3 int3\n"
    "#define ivec4 int4\n"
    "#define bvec2 bool2\n"
    "#define bvec3 bool3\n"
    "#define bvec4 bool4\n"
    "#define fract(x) frac(x)\n"
    "inline float vgl_mod(float x, float y) { return x - y * floor(x / y); }\n"
    "inline float2 vgl_mod(float2 x, float y) { return x - y * floor(x / y); }\n"
    "inline float3 vgl_mod(float3 x, float y) { return x - y * floor(x / y); }\n"
    "inline float4 vgl_mod(float4 x, float y) { return x - y * floor(x / y); }\n"
    "inline float2 vgl_mod(float2 x, float2 y) { return x - y * floor(x / y); }\n"
    "inline float3 vgl_mod(float3 x, float3 y) { return x - y * floor(x / y); }\n"
    "inline float4 vgl_mod(float4 x, float4 y) { return x - y * floor(x / y); }\n"
    "#define mod vgl_mod\n"
    "#define mat2 float2x2\n"
    "#define mat3 float3x3\n"
    "#define mat4 float4x4\n"
    "#define matrixCompMult(x, y) ((x) * (y))\n"
    "#define matrix _matrix\n"
    "#define Matrix _Matrix\n"
    "#define sampler _sampler\n"
    "#define vgl varying\n"
    "#define POUT(x, y) \\\n"
    "	varying out x : CLP##y\n"
    "#define FOUT(x, y) \\\n"
    "	varying out x : FOGC\n"
    "#define COUT(x, y) \\\n"
    "	varying out x : COLOR##y\n"
    "#define VOUT(x, y) \\\n"
    "	varying out x : TEXCOORD##y\n"
    "#define FIN(x, y) \\\n"
    "	varying in x : FOGC\n"
    "#define ZIN(x, y) \\\n"
    "	varying in x : FOG_CENTROID\n"
    "#define CIN(x, y) \\\n"
    "	varying in x : COLOR##y\n"
    "#define JIN(x, y) \\\n"
    "	varying in x : COLOR##y_CENTROID\n"
    "#define VIN(x, y) \\\n"
    "	varying in x : TEXCOORD##y\n"
    "#define BIN(x, y) \\\n"
    "	varying in x : TEXCOORD##y##_CENTROID\n"
    "#ifdef VGL_IS_VERTEX_SHADER\n"
    "varying out float4 gl_Position : POSITION;\n"
    "#else\n"
    "varying out float4 gl_FragColor : COLOR;\n"
    "#endif\n";

struct buf {
    char *s;
    size_t n, cap;
};

static void add(struct buf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        b->cap = (b->n + n + 1) * 2;
        char *s2 = realloc(b->s, b->cap);
        if (!s2) bl_fatal("out of C heap for a shader's text, %u bytes", (unsigned)b->cap);
        b->s = s2;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void adds(struct buf *b, const char *s) { add(b, s, strlen(s)); }

// "v_d0" -> "COLOR0", "v_t3" -> "TEXCOORD3", "v_fog" -> "TEXCOORD8".
static const char *semantic(const char *name, char *buf, size_t len)
{
    if (!strncmp(name, "v_d", 3)) snprintf(buf, len, "COLOR%c", name[3]);
    else if (!strncmp(name, "v_t", 3)) snprintf(buf, len, "TEXCOORD%c", name[3]);
    else if (!strcmp(name, "v_fog")) snprintf(buf, len, "TEXCOORD8");
    else return NULL;
    return buf;
}

char *d3d_glsl_to_cg(const char *glsl, int pixel)
{
    struct buf b = { 0 };
    if (!pixel) {
        adds(&b, "#define VGL_IS_VERTEX_SHADER\n");
        if (strstr(glsl, "gl_PointSize")) adds(&b, "varying out float gl_PointSize : PSIZE;\n");
    } else if (strstr(glsl, "gl_FragCoord")) {
        adds(&b, "varying in float4 gl_FragCoord : WPOS;\n");
    }
    adds(&b, cg_head);
    const char *p = glsl;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) + 1 : strlen(p);
        char ln[256];
        if (!strncmp(p, "precision ", 10) || !strncmp(p, "#version", 8)) {
            // dropped
        } else if (n < sizeof ln && !strncmp(p, "attribute ", 10)) {
            adds(&b, "varying in ");
            add(&b, p + 10, n - 10);
        } else if (n < sizeof ln && !strncmp(p, "varying ", 8)) {
            // "varying vec4 v_d0;" (the generator writes one declaration per line)
            char type[16], name[32], sem[24];
            if (sscanf(p + 8, "%15s %31[^;];", type, name) == 2 && semantic(name, sem, sizeof sem)) {
                snprintf(ln, sizeof ln, "varying %s %s %s : %s;\n", pixel ? "in" : "out", type, name, sem);
                adds(&b, ln);
            } else {
                add(&b, p, n);
            }
        } else {
            add(&b, p, n);
        }
        p += n;
    }
    return b.s;
}

// The translator emits literal register subscripts or relative expressions.
// Validate the whole stage before changing anything. Renumber in ascending
// order so a replacement never occupies more digits than the original.
static char *constant_ref(char *text, const char *name)
{
    char *p = text;
    while ((p = strstr(p, name))) {
        if (p == text || !(isalnum((unsigned char)p[-1]) || p[-1] == '_')) return p + strlen(name);
        p++;
    }
    return NULL;
}

static void replace_number(char *p, unsigned value)
{
    char digits[12];
    int n = snprintf(digits, sizeof digits, "%u", value);
    memcpy(p, digits, (size_t)n);
    for (p += n; *p != ']'; p++) *p = ' ';
}

void d3d_cg_pack(char *cg, int pixel, struct cg_registers *map)
{
    map->count = map->extent = 0;
    const char *decl = pixel ? "uniform vec4 pc[224];" : "uniform vec4 c[256];";
    const char *name = pixel ? "pc[" : "c[";
    char *start = strstr(cg, decl);
    if (!start) return;
    char *body = start + strlen(decl);
    unsigned limit = pixel ? 224 : 256;
    uint8_t used[256] = {0};
    for (char *p = body; (p = constant_ref(p, name)); ) {
        char *end;
        if (!isdigit((unsigned char)*p)) return;
        unsigned long reg = strtoul(p, &end, 10);
        if (*end != ']' || reg >= limit) return;
        used[reg] = 1;
        p = end + 1;
    }
    for (unsigned i = 0; i < limit; i++) {
        if (!used[i]) continue;
        map->source[map->count] = (uint8_t)i;
        used[i] = (uint8_t)map->count++;
        map->extent = (uint16_t)(i + 1);
    }
    if (!map->count || map->count == limit) return;
    replace_number(strchr(start, '[') + 1, map->count);
    for (char *p = body; (p = constant_ref(p, name)); ) {
        char *end;
        unsigned long reg = strtoul(p, &end, 10);
        replace_number(p, used[reg]);
        p = end + 1;
    }
}

// --- what passes between the stages ---------------------------------------------------------------
// Every vertex program of d3d9_glsl.c writes two colours, eight 4-component coordinates and the fog: 46 numbers a vertex in the
// chip's parameter buffer, of which a draw reads six or so.

static const char *const between[11] = { "v_d0", "v_d1", "v_t0", "v_t1", "v_t2", "v_t3", "v_t4", "v_t5", "v_t6", "v_t7", "v_fog" };

static int word_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

static const char *next_word(const char *p, const char *w)
{
    size_t n = strlen(w);
    for (const char *q = p; (q = strstr(q, w)); q += n)
        if (!(q > p && word_char(q[-1])) && !word_char(q[n])) return q;
    return NULL;
}

// Components read by the word at p: a swizzle straight after it, or after the brackets that hold nothing else; or all four.
static int reads(const char *body, const char *p, size_t n)
{
    const char *q = p + n;
    if (*q == ')' && p - body >= 2 && p[-1] == '(' && !word_char(p[-2])) q++;
    if (*q != '.') return 4;
    int most = 0;
    for (q++; *q >= 'a' && *q <= 'z'; q++) {
        int c = *q == 'x' ? 1 : *q == 'y' ? 2 : *q == 'z' ? 3 : 4;
        if (c > most) most = c;
    }
    return most ? most : 4;
}

static int most_read(const char *body, const char *from, const char *w)
{
    int most = 0;
    for (const char *p = from; (p = next_word(p, w)); p += strlen(w)) {
        int c = reads(body, p, strlen(w));
        if (c > most) most = c;
    }
    return most;
}

void d3d_cg_reads(const char *cg, struct cg_link *link)
{
    memset(link->n, 4, sizeof link->n);
    const char *body = strstr(cg, "void main()");
    if (!body) return;
    // A D3D program starts by copying them all to its registers v<n> and t<n>.
    const char *v = strstr(body, "vec4 v0 = v_d0, v1 = v_d1;"), *t = strstr(body, "vec4 t0 = v_t0, t1 = v_t1,");
    const char *rest = body;
    if (v && t) rest = strchr(t, '\n');
    else if (v || t) return;
    if (!rest) return;
    for (int i = 0; i < 11; i++) {
        int n = most_read(body, rest, between[i]);
        if (v && i < 10) {
            char reg[4] = { i < 2 ? 'v' : 't', (char)('0' + (i < 2 ? i : i - 2)), 0 }, set[8];
            snprintf(set, sizeof set, "%s = ", reg);
            const char *p = next_word(rest, reg);
            // In ps_1_x a texture read replaces the whole register: what follows reads that, not the coordinates.
            int replaced = 0;
            if (p && !strncmp(p, set, strlen(set))) {
                const char *s = p, *e = strchr(p, '\n'), *again = next_word(p + 1, reg);
                while (s > body && s[-1] == ' ') s--;
                replaced = s[-1] == '\n' && e && (!again || again > e);
                int depth = 0;
                for (const char *b = body; b < p; b++) depth += (*b == '{') - (*b == '}');
                replaced &= depth == 1;
            }
            int m = replaced ? 0 : most_read(body, rest, reg);
            if (m > n) n = m;
        }
        link->n[i] = (uint8_t)(!n ? 0 : i < 2 ? 4 : i == 10 ? 2 : n < 2 ? 2 : n);
    }
}

char *d3d_cg_link(const char *cg, int pixel, const struct cg_link *link, int points)
{
    const char *end = strrchr(cg, '}');
    if (!end) return NULL;
    struct buf b = { 0 };
    int found = 0;
    for (const char *p = cg; *p; ) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) + 1 : strlen(p);
        char type[16], name[32], sem[16], ln[200];
        if (!pixel && p <= end && end < p + n) {
            // The values live in globals: hand over the components that are read.
            add(&b, p, (size_t)(end - p));
            for (int i = 0; i < 11; i++) {
                static const char *const part[5] = { "", "", ".xy", ".xyz", "" };
                if (!link->n[i]) continue;
                snprintf(ln, sizeof ln, "    %s_o = %s%s;\n", between[i], between[i], i == 10 ? "" : part[link->n[i]]);
                adds(&b, ln);
            }
            add(&b, end, (size_t)(p + n - end));
            p += n;
            continue;
        }
        if (!pixel && !points && !strncmp(p, "varying out float gl_PointSize", 30)) {
            adds(&b, "static float gl_PointSize;\n");
            p += n;
            continue;
        }
        int k = -1;
        if (n < sizeof ln && !strncmp(p, pixel ? "varying in " : "varying out ", pixel ? 11 : 12) &&
            sscanf(p + (pixel ? 11 : 12), "%15s %31s : %15[A-Z0-9]", type, name, sem) == 3)
            for (int i = 0; i < 11; i++) if (!strcmp(name, between[i])) k = i;
        if (k < 0) { add(&b, p, n); p += n; continue; }
        found++;
        int c = link->n[k], all = k == 10 ? 2 : 4;
        if (!pixel) {
            snprintf(ln, sizeof ln, "static %s %s;\n", type, name);
            adds(&b, ln);
            if (c) snprintf(ln, sizeof ln, "varying out float%d %s_o : %s;\n", c, name, sem), adds(&b, ln);
        } else if (c == all) {
            add(&b, p, n);
        } else if (!c) {
            snprintf(ln, sizeof ln, "#define %s %s(0.0)\n", name, type);
            adds(&b, ln);
        } else {
            snprintf(ln, sizeof ln, "varying in float%d %s_o : %s;\n#define %s vec4(%s_o, %s)\n", c, name, sem, name, name, c == 2 ? "0.0, 1.0" : "1.0");
            adds(&b, ln);
        }
        p += n;
    }
    if (found != 11) { free(b.s); return NULL; }
    return b.s;
}
