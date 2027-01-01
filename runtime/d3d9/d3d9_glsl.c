// D3D9 shader bytecode (vs_1_1-vs_2_x, ps_1_1-ps_2_x) and the fixed-function stages to
// GLSL ES 1.00, for GLES 2 on the PC (Mesa) and vitaGL's GLSL translator on the console.
// Parsing follows d3d9_shader.c; the output is plain: no enhancement variants.
//
// Interface of every generated program (d3d9_render_gl.c binds to these names):
//   vertex:   attribute vec4 a0..a15 (location = register v<n>); uniform vec4 c[256];
//             uniform ivec4 ci[16]; uniform bool cb[16];
//             uniform vec4 bl_vp: x, y the D3D9 half-pixel offset (2/width, 2/height),
//             z the clip y scale (-1 flips into GL's bottom-up targets), w unused.
//   varyings: vec4 v_d0, v_d1, v_t0..v_t7; vec2 v_fog (fog factor, view depth).
//   pixel:    uniform vec4 pc[224]; uniform ivec4 pci[16]; uniform bool pcb[16];
//             uniform sampler2D / samplerCube s0..s15;
//             uniform vec4 bl_bump[8], bl_bumpl[8];
//             uniform vec4 bl_fogc; uniform vec4 bl_fog: start, end, density, mode
//             (0 off, 1 vertex, 2 linear, 3 exp, 4 exp2);
//             uniform vec4 bl_alpha: ref, func (D3DCMPFUNC, 8 = always).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d3d9_glsl.h"

enum {
    OP_NOP = 0, OP_MOV, OP_ADD, OP_SUB, OP_MAD, OP_MUL, OP_RCP, OP_RSQ, OP_DP3, OP_DP4, OP_MIN, OP_MAX, OP_SLT,
    OP_SGE, OP_EXP, OP_LOG, OP_LIT, OP_DST, OP_LRP, OP_FRC, OP_M4x4, OP_M4x3, OP_M3x4, OP_M3x3, OP_M3x2, OP_CALL,
    OP_CALLNZ, OP_LOOP, OP_RET, OP_ENDLOOP, OP_LABEL, OP_DCL, OP_POW, OP_CRS, OP_SGN, OP_ABS, OP_NRM, OP_SINCOS,
    OP_REP, OP_ENDREP, OP_IF, OP_IFC, OP_ELSE, OP_ENDIF, OP_BREAK, OP_BREAKC, OP_MOVA, OP_DEFB, OP_DEFI,
    OP_TEXCOORD = 64, OP_TEXKILL, OP_TEX, OP_TEXBEM, OP_TEXBEML, OP_TEXREG2AR, OP_TEXREG2GB, OP_TEXM3x2PAD,
    OP_TEXM3x2TEX, OP_TEXM3x3PAD, OP_TEXM3x3TEX, OP_RESERVED0, OP_TEXM3x3SPEC, OP_TEXM3x3VSPEC, OP_EXPP, OP_LOGP,
    OP_CND, OP_DEF, OP_TEXREG2RGB, OP_TEXDP3TEX, OP_TEXM3x2DEPTH, OP_TEXDP3, OP_TEXM3x3, OP_TEXDEPTH, OP_CMP,
    OP_BEM, OP_DP2ADD, OP_DSX, OP_DSY, OP_TEXLDD, OP_SETP, OP_TEXLDL, OP_BREAKP,
    OP_PHASE = 0xFFFD, OP_COMMENT = 0xFFFE, OP_END = 0xFFFF,
};

enum {
    REG_TEMP = 0, REG_INPUT, REG_CONST, REG_ADDR, REG_TEXTURE = 3, REG_RASTOUT, REG_ATTROUT, REG_TEXCRDOUT,
    REG_OUTPUT = 6, REG_CONSTINT, REG_COLOROUT, REG_DEPTHOUT, REG_SAMPLER, REG_CONST2, REG_CONST3, REG_CONST4,
    REG_CONSTBOOL, REG_LOOP, REG_TEMPFLOAT16, REG_MISCTYPE, REG_LABEL, REG_PREDICATE,
};

static int sm1_params(int op, int pixel, int minor)
{
    switch (op) {
    case OP_NOP: case OP_PHASE: return 0;
    case OP_TEXCOORD: case OP_TEX: return pixel && minor == 4 ? 2 : 1;
    case OP_TEXKILL: case OP_TEXDEPTH: return 1;
    case OP_MOV: case OP_RCP: case OP_RSQ: case OP_EXP: case OP_LOG: case OP_LIT: case OP_FRC: case OP_EXPP:
    case OP_LOGP: case OP_DCL: case OP_TEXBEM: case OP_TEXBEML: case OP_TEXREG2AR: case OP_TEXREG2GB:
    case OP_TEXM3x2PAD: case OP_TEXM3x2TEX: case OP_TEXM3x3PAD: case OP_TEXM3x3TEX: case OP_TEXM3x3VSPEC:
    case OP_TEXREG2RGB: case OP_TEXDP3TEX: case OP_TEXM3x2DEPTH: case OP_TEXDP3: case OP_TEXM3x3: return 2;
    case OP_ADD: case OP_SUB: case OP_MUL: case OP_DP3: case OP_DP4: case OP_MIN: case OP_MAX: case OP_SLT:
    case OP_SGE: case OP_DST: case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2:
    case OP_TEXM3x3SPEC: case OP_BEM: return 3;
    case OP_MAD: case OP_LRP: case OP_CND: case OP_CMP: return 4;
    case OP_DEF: return 5;
    default: return -1;
    }
}

static int reg_type(uint32_t t) { return (int)(((t >> 28) & 7) | ((t >> 8) & 0x18)); }
static uint32_t reg_num(uint32_t t) { return t & 0x7FF; }

struct out {
    char *s;
    size_t n, cap;
    int indent;
};

static void put(struct out *o, const char *fmt, ...)
{
    va_list ap;
    for (;;) {
        va_start(ap, fmt);
        size_t room = o->cap - o->n;
        int k = vsnprintf(o->s ? o->s + o->n : NULL, o->s ? room : 0, fmt, ap);
        va_end(ap);
        if (o->s && (size_t)k < room) {
            o->n += (size_t)k;
            return;
        }
        o->cap = o->cap * 2 + (size_t)k + 256;
        o->s = realloc(o->s, o->cap);
    }
}

static void line(struct out *o, const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    put(o, "%*s%s\n", 4 * o->indent, "", buf);
}

struct insn {
    int op, control, coissue;
    int nparams;
    const uint32_t *p;
};

struct parser {
    const uint32_t *code, *pc;
    int pixel, major, minor;
    char *err;
    int errlen;
};

static int fail(struct parser *ps, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ps->err, (size_t)ps->errlen, fmt, ap);
    va_end(ap);
    return -1;
}

static int start(struct parser *ps, const uint32_t *code, char *err, int errlen)
{
    ps->code = code, ps->pc = code + 1, ps->err = err, ps->errlen = errlen;
    uint32_t v = code[0];
    ps->pixel = v >> 16 == 0xFFFF;
    if (!ps->pixel && v >> 16 != 0xFFFE) return fail(ps, "bad version token 0x%08x", v);
    ps->major = (int)(v >> 8 & 0xFF), ps->minor = (int)(v & 0xFF);
    if (ps->major < 1 || ps->major > 2) return fail(ps, "unsupported shader model %d.%d", ps->major, ps->minor);
    return 0;
}

static int next(struct parser *ps, struct insn *in)
{
    for (;;) {
        uint32_t t = *ps->pc;
        int op = (int)(t & 0xFFFF);
        if (op == OP_END) return 0;
        if (op == OP_COMMENT) {
            ps->pc += 1 + (t >> 16 & 0x7FFF);
            continue;
        }
        in->op = op;
        in->control = (int)(t >> 16 & 0xFF);
        in->coissue = (t >> 30) & 1;
        int n = ps->major >= 2 ? (int)(t >> 24 & 0xF) : sm1_params(op, ps->pixel, ps->minor);
        if (op == OP_DEFI) n = 5;
        else if (op == OP_DEFB) n = 2;
        else if (op == OP_DEF) n = 5;
        if (n < 0) return fail(ps, "unknown opcode %d", op);
        in->nparams = n;
        in->p = ps->pc + 1;
        ps->pc += 1 + n;
        return 1;
    }
}

int d3d_shader_parse(const uint32_t *code, struct d3d_shader_info *info, char *err, int errlen)
{
    struct parser ps;
    memset(info, 0, sizeof *info);
    if (start(&ps, code, err, errlen)) return -1;
    info->pixel = ps.pixel, info->major = ps.major, info->minor = ps.minor;
    if (ps.pixel && ps.major == 1) info->color_outputs = 1;
    struct insn in;
    int r;
    while ((r = next(&ps, &in)) > 0) {
        const uint32_t *p = in.p;
        if (in.op == OP_DCL) {
            uint32_t d = p[0], reg = p[1];
            int type = reg_type(reg);
            uint32_t n = reg_num(reg);
            if (!ps.pixel && type == REG_INPUT && n < D3D_SHADER_MAX_INPUTS) {
                info->input_mask |= 1u << n;
                info->input_usage[n] = (uint8_t)(d & 0x1F);
                info->input_index[n] = (uint8_t)(d >> 16 & 0xF);
            } else if (type == REG_SAMPLER && n < D3D_SHADER_MAX_SAMPLERS) {
                info->sampler_mask |= 1u << n;
                info->sampler_type[n] = (uint8_t)(d >> 27 & 0xF);
            }
            continue;
        }
        if (in.op == OP_DEF && info->ndefs < 64) {
            info->defs[info->ndefs].reg = reg_num(p[0]);
            memcpy(info->defs[info->ndefs++].value, p + 1, 16);
            continue;
        }
        if (in.op == OP_DEFI && info->ndefis < 16) {
            info->defis[info->ndefis].reg = reg_num(p[0]);
            memcpy(info->defis[info->ndefis++].value, p + 1, 16);
            continue;
        }
        if (in.op == OP_DEFB && info->ndefbs < 16) {
            info->defbs[info->ndefbs].reg = reg_num(p[0]);
            info->defbs[info->ndefbs++].value = p[1];
            continue;
        }
        if (in.nparams == 0) continue;
        for (int i = 1; i < in.nparams; i++)
            if (reg_type(p[i]) == REG_CONST && reg_num(p[i]) < 256) info->const_read[reg_num(p[i]) >> 5] |= 1u << (reg_num(p[i]) & 31);
        int dtype = reg_type(p[0]);
        if (ps.pixel && dtype == REG_DEPTHOUT) info->writes_depth = 1;
        if (ps.pixel && dtype == REG_COLOROUT) info->color_outputs |= 1u << reg_num(p[0]);
        if (ps.pixel && in.op == OP_TEXDEPTH) info->writes_depth = 1;
        // Shader model 1 pixel shaders sample stage n through t<n> (or r<n> in ps_1_4).
        if (ps.pixel && ps.major == 1) {
            switch (in.op) {
            case OP_TEX: case OP_TEXBEM: case OP_TEXBEML: case OP_TEXREG2AR: case OP_TEXREG2GB: case OP_TEXREG2RGB:
            case OP_TEXM3x2TEX: case OP_TEXM3x3TEX: case OP_TEXM3x3SPEC: case OP_TEXM3x3VSPEC: case OP_TEXDP3TEX:
                info->sampler_mask |= 1u << reg_num(p[0]);
                break;
            }
        }
        if (ps.pixel && ps.major == 2 && in.op == OP_TEX) info->sampler_mask |= 1u << reg_num(p[2]);
    }
    return r < 0 ? -1 : 0;
}

struct gen {
    struct parser ps;
    struct out o;
    const struct d3d_shader_variant *v;
    struct d3d_shader_info info;
    char pending[2][1024];
    int npending;
    int nco;
    int loops;  // nesting of rep/loop, for loop counter names
};

static const char comp[] = "xyzw";

static int reg_name(struct gen *g, uint32_t tok, const uint32_t *rel, char *buf, size_t len)
{
    int type = reg_type(tok);
    uint32_t n = reg_num(tok);
    int pixel = g->ps.pixel;
    switch (type) {
    case REG_TEMP: snprintf(buf, len, "r%u", n); return 0;
    case REG_INPUT: snprintf(buf, len, "v%u", n); return 0;
    case REG_CONST: case REG_CONST2: case REG_CONST3: case REG_CONST4: {
        uint32_t base = n + (type == REG_CONST2 ? 2048 : type == REG_CONST3 ? 4096 : type == REG_CONST4 ? 6144 : 0);
        const char *arr = pixel ? "pc" : "c";
        if (tok & 0x2000) {
            char idx[64];
            if (g->ps.major == 1 || !rel) {
                snprintf(idx, sizeof idx, "ar0.x");
            } else {
                int rt = reg_type(*rel);
                int c = (int)(*rel >> 16 & 3);
                if (rt == REG_LOOP) snprintf(idx, sizeof idx, "aL");
                else snprintf(idx, sizeof idx, "ar0.%c", comp[c]);
            }
            snprintf(buf, len, "%s[int(clamp(float(%s + %u), 0.0, %d.0))]", arr, idx, base, pixel ? 223 : 255);
        } else {
            snprintf(buf, len, "%s[%u]", arr, base);
        }
        return 0;
    }
    case REG_TEXTURE:
        if (!pixel) snprintf(buf, len, "vec4(ar0)");  // vertex: the address register
        else snprintf(buf, len, "t%u", n);
        return 0;
    case REG_RASTOUT: snprintf(buf, len, "%s", n == 0 ? "opos" : n == 1 ? "ofog" : "opts"); return 0;
    case REG_ATTROUT: snprintf(buf, len, "od%u", n); return 0;
    case REG_TEXCRDOUT: snprintf(buf, len, "ot%u", n); return 0;
    case REG_CONSTINT: snprintf(buf, len, "vec4(%s[%u])", pixel ? "pci" : "ci", n); return 0;
    case REG_COLOROUT: snprintf(buf, len, "oc%u", n); return 0;
    case REG_DEPTHOUT: snprintf(buf, len, "odepth"); return 0;
    case REG_CONSTBOOL: snprintf(buf, len, "%s[%u]", pixel ? "pcb" : "cb", n); return 0;
    case REG_LOOP: snprintf(buf, len, "vec4(float(aL))"); return 0;
    default: return fail(&g->ps, "register type %d not supported", type);
    }
}

static int src(struct gen *g, const uint32_t **pp, char *buf, size_t len)
{
    uint32_t tok = *(*pp)++;
    const uint32_t *rel = NULL;
    if ((tok & 0x2000) && g->ps.major >= 2) rel = (*pp)++;
    char name[160];
    if (reg_name(g, tok, rel, name, sizeof name)) return -1;
    uint32_t sw = tok >> 16 & 0xFF;
    char swz[8] = "";
    if (sw != 0xE4 && reg_type(tok) != REG_CONSTBOOL) {
        swz[0] = '.';
        for (int i = 0; i < 4; i++) swz[1 + i] = comp[sw >> (2 * i) & 3];
        swz[5] = 0;
    }
    int mod = (int)(tok >> 24 & 0xF);
    char x[240];
    snprintf(x, sizeof x, "%s%s", name, swz);
    switch (mod) {
    case 0: snprintf(buf, len, "%s", x); break;
    case 1: snprintf(buf, len, "(-%s)", x); break;
    case 2: snprintf(buf, len, "(%s - 0.5)", x); break;
    case 3: snprintf(buf, len, "(0.5 - %s)", x); break;
    case 4: snprintf(buf, len, "(2.0 * %s - 1.0)", x); break;
    case 5: snprintf(buf, len, "(1.0 - 2.0 * %s)", x); break;
    case 6: snprintf(buf, len, "(1.0 - %s)", x); break;
    case 7: snprintf(buf, len, "(2.0 * %s)", x); break;
    case 8: snprintf(buf, len, "(-2.0 * %s)", x); break;
    case 9: snprintf(buf, len, "(%s / %s.z)", x, name); break;
    case 10: snprintf(buf, len, "(%s / %s.w)", x, name); break;
    case 11: snprintf(buf, len, "abs(%s)", x); break;
    case 12: snprintf(buf, len, "(-abs(%s))", x); break;
    default: return fail(&g->ps, "source modifier %d not supported", mod);
    }
    return 0;
}

static int scalar_src(struct gen *g, const uint32_t **pp, char *buf, size_t len)
{
    char x[300];
    if (src(g, pp, x, sizeof x)) return -1;
    snprintf(buf, len, "(%s).w", x);
    return 0;
}

static void mask_str(uint32_t mask, char *m)
{
    int k = 1;
    m[0] = '.';
    for (int i = 0; i < 4; i++)
        if (mask & (1u << i)) m[k++] = comp[i];
    m[k] = 0;
}

static int emit_dst(struct gen *g, uint32_t tok, const char *expr, int coissue)
{
    char name[160];
    if (reg_name(g, tok, NULL, name, sizeof name)) return -1;
    int type = reg_type(tok);
    uint32_t mask = tok >> 16 & 0xF;
    int mod = (int)(tok >> 20 & 0xF);
    int shift = (int)(tok >> 24 & 0xF);
    if (shift & 8) shift -= 16;
    char e[1200];
    if (shift > 0) snprintf(e, sizeof e, "((%s) * %d.0)", expr, 1 << shift);
    else if (shift < 0) snprintf(e, sizeof e, "((%s) * %.6f)", expr, 1.0 / (1 << -shift));
    else snprintf(e, sizeof e, "(%s)", expr);
    char f[1300];
    if (mod & 1) snprintf(f, sizeof f, "clamp(%s, 0.0, 1.0)", e);
    else snprintf(f, sizeof f, "%s", e);
    char stmt[1500], m[8];
    mask_str(mask, m);
    if (type == REG_ADDR && !g->ps.pixel) {
        if (mask == 0xF) snprintf(stmt, sizeof stmt, "ar0 = ivec4(floor(%s + 0.5));", f);
        else snprintf(stmt, sizeof stmt, "ar0%s = ivec4(floor(%s + 0.5))%s;", m, f, m);
    } else if (type == REG_DEPTHOUT) {
        snprintf(stmt, sizeof stmt, "odepth = (%s).x;", f);
    } else if (mask == 0xF || mask == 0) {
        snprintf(stmt, sizeof stmt, "%s = %s;", name, f);
    } else {
        snprintf(stmt, sizeof stmt, "%s%s = (%s)%s;", name, m, f, m);
    }
    if (!coissue && !g->npending) {
        line(&g->o, "%s", stmt);
        return 0;
    }
    int t = g->nco++;
    line(&g->o, "vec4 _co%d = %s;", t, f);
    char *at = strstr(stmt, f);
    if (!at) return fail(&g->ps, "internal: co-issue rewrite");
    snprintf(g->pending[g->npending], sizeof g->pending[0], "%.*s_co%d%s", (int)(at - stmt), stmt, t, at + strlen(f));
    g->npending++;
    return 0;
}

static void flush_pending(struct gen *g)
{
    for (int i = 0; i < g->npending; i++) line(&g->o, "%s", g->pending[i]);
    g->npending = 0;
}

static int tex_kind(struct gen *g, uint32_t stage)
{
    int k = stage < D3D_SHADER_MAX_SAMPLERS ? g->info.sampler_type[stage] : 0;
    if (!k && g->v && stage < D3D_SHADER_MAX_SAMPLERS) k = g->v->tex_kind[stage];
    return k == D3D_TEX_CUBE ? D3D_TEX_CUBE : D3D_TEX_2D;  // no 3D textures in GLES 2: read as 2D
}

static void sample(struct gen *g, uint32_t stage, const char *coord, const char *bias, char *buf, size_t len)
{
    int sgn = g->v && stage < D3D_SHADER_MAX_SAMPLERS && g->v->signed_tex[stage];
    if (tex_kind(g, stage) == D3D_TEX_CUBE)
        snprintf(buf, len, "%stextureCube(s%u, (%s).xyz%s%s)%s", sgn ? "(" : "", stage, coord, bias ? ", " : "",
                 bias ? bias : "", sgn ? " * 2.0 - 1.0)" : "");
    else
        snprintf(buf, len, "%stexture2D(s%u, (%s).xy%s%s)%s", sgn ? "(" : "", stage, coord, bias ? ", " : "",
                 bias ? bias : "", sgn ? " * 2.0 - 1.0)" : "");
}

static void ps1_coord(struct gen *g, uint32_t n, char *buf, size_t len)
{
    int proj = g->v ? g->v->projected[n] : 0;
    if (proj == 3) snprintf(buf, len, "(v_t%u / v_t%u.z)", n, n);
    else if (proj == 4) snprintf(buf, len, "(v_t%u / v_t%u.w)", n, n);
    else snprintf(buf, len, "v_t%u", n);
}

static int gen_body(struct gen *g)
{
    struct insn in;
    int r;
    char a[600], b[600], c[600], e[2000];
    int m3x2_row = 0;
    while ((r = next(&g->ps, &in)) > 0) {
        if (!in.coissue && g->npending) flush_pending(g);
        const uint32_t *p = in.p;
        uint32_t dst = in.nparams ? p[0] : 0;
        const uint32_t *s = p + 1;
        switch (in.op) {
        case OP_NOP: case OP_PHASE: case OP_DCL: case OP_DEF: case OP_DEFI: case OP_DEFB: continue;
        case OP_MOV: case OP_MOVA:
            if (src(g, &s, a, sizeof a)) return -1;
            snprintf(e, sizeof e, "%s", a);
            break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_MIN: case OP_MAX: case OP_SLT: case OP_SGE: case OP_DP3:
        case OP_DP4: case OP_DST: case OP_CRS:
            if (src(g, &s, a, sizeof a) || src(g, &s, b, sizeof b)) return -1;
            switch (in.op) {
            case OP_ADD: snprintf(e, sizeof e, "%s + %s", a, b); break;
            case OP_SUB: snprintf(e, sizeof e, "%s - %s", a, b); break;
            case OP_MUL: snprintf(e, sizeof e, "%s * %s", a, b); break;
            case OP_MIN: snprintf(e, sizeof e, "min(%s, %s)", a, b); break;
            case OP_MAX: snprintf(e, sizeof e, "max(%s, %s)", a, b); break;
            case OP_SLT: snprintf(e, sizeof e, "vec4(lessThan(%s, %s))", a, b); break;
            case OP_SGE: snprintf(e, sizeof e, "vec4(greaterThanEqual(%s, %s))", a, b); break;
            case OP_DP3: snprintf(e, sizeof e, "vec4(dot((%s).xyz, (%s).xyz))", a, b); break;
            case OP_DP4: snprintf(e, sizeof e, "vec4(dot(%s, %s))", a, b); break;
            case OP_DST: snprintf(e, sizeof e, "vec4(1.0, (%s).y * (%s).y, (%s).z, (%s).w)", a, b, a, b); break;
            case OP_CRS: snprintf(e, sizeof e, "vec4(cross((%s).xyz, (%s).xyz), 0.0)", a, b); break;
            }
            break;
        case OP_MAD: case OP_LRP: case OP_CMP: case OP_CND: case OP_DP2ADD:
            if (src(g, &s, a, sizeof a) || src(g, &s, b, sizeof b) || src(g, &s, c, sizeof c)) return -1;
            switch (in.op) {
            case OP_MAD: snprintf(e, sizeof e, "%s * %s + %s", a, b, c); break;
            case OP_LRP: snprintf(e, sizeof e, "mix(%s, %s, %s)", c, b, a); break;
            case OP_CMP: snprintf(e, sizeof e, "mix(%s, %s, vec4(greaterThanEqual(%s, vec4(0.0))))", c, b, a); break;
            case OP_CND:
                if (g->ps.minor < 4) snprintf(e, sizeof e, "((%s).w > 0.5 ? %s : %s)", a, b, c);
                else snprintf(e, sizeof e, "mix(%s, %s, vec4(greaterThan(%s, vec4(0.5))))", c, b, a);
                break;
            case OP_DP2ADD: snprintf(e, sizeof e, "vec4(dot((%s).xy, (%s).xy) + (%s).w)", a, b, c); break;
            }
            break;
        case OP_RCP: case OP_RSQ: case OP_EXP: case OP_EXPP: case OP_LOG: case OP_LOGP: case OP_FRC: case OP_LIT:
        case OP_ABS: case OP_SGN: case OP_NRM:
            if (in.op == OP_FRC || in.op == OP_LIT || in.op == OP_ABS || in.op == OP_SGN || in.op == OP_NRM) {
                if (src(g, &s, a, sizeof a)) return -1;
            } else if (scalar_src(g, &s, a, sizeof a)) {
                return -1;
            }
            switch (in.op) {
            case OP_RCP: snprintf(e, sizeof e, "vec4(bl_rcp(%s))", a); break;
            case OP_RSQ: snprintf(e, sizeof e, "vec4(bl_rsq(%s))", a); break;
            case OP_EXP: case OP_EXPP: snprintf(e, sizeof e, "vec4(exp2(%s))", a); break;
            case OP_LOG: case OP_LOGP: snprintf(e, sizeof e, "vec4(bl_log(%s))", a); break;
            case OP_FRC: snprintf(e, sizeof e, "fract(%s)", a); break;
            case OP_LIT: snprintf(e, sizeof e, "bl_lit(%s)", a); break;
            case OP_ABS: snprintf(e, sizeof e, "abs(%s)", a); break;
            case OP_SGN: snprintf(e, sizeof e, "sign(%s)", a); break;
            case OP_NRM: snprintf(e, sizeof e, "(%s) * inversesqrt(max(dot((%s).xyz, (%s).xyz), 1e-30))", a, a, a); break;
            }
            break;
        case OP_POW:
            if (scalar_src(g, &s, a, sizeof a) || scalar_src(g, &s, b, sizeof b)) return -1;
            snprintf(e, sizeof e, "vec4(pow(abs(%s), %s))", a, b);
            break;
        case OP_SINCOS:
            if (scalar_src(g, &s, a, sizeof a)) return -1;
            snprintf(e, sizeof e, "vec4(cos(%s), sin(%s), 0.0, 0.0)", a, a);
            break;
        case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2: {
            if (src(g, &s, a, sizeof a)) return -1;
            int rows = in.op == OP_M4x4 || in.op == OP_M3x4 ? 4 : in.op == OP_M3x2 ? 2 : 3;
            int four = in.op == OP_M4x4 || in.op == OP_M4x3;
            char rowexpr[4][440];
            for (int k = 0; k < rows; k++) {
                uint32_t mt[2] = { s[0] + (uint32_t)k, s[1] };
                const uint32_t *mp = mt;
                if (src(g, &mp, b, sizeof b)) return -1;
                if (four) snprintf(rowexpr[k], sizeof rowexpr[k], "dot(%s, %s)", a, b);
                else snprintf(rowexpr[k], sizeof rowexpr[k], "dot((%s).xyz, (%s).xyz)", a, b);
            }
            if (rows == 4) snprintf(e, sizeof e, "vec4(%s, %s, %s, %s)", rowexpr[0], rowexpr[1], rowexpr[2], rowexpr[3]);
            else if (rows == 3) snprintf(e, sizeof e, "vec4(%s, %s, %s, 0.0)", rowexpr[0], rowexpr[1], rowexpr[2]);
            else snprintf(e, sizeof e, "vec4(%s, %s, 0.0, 0.0)", rowexpr[0], rowexpr[1]);
            break;
        }
        // GLSL ES 1.00 wants loops with constant bounds: count up to 255, break at the end.
        case OP_REP: {
            if (src(g, &p, a, sizeof a)) return -1;
            int d = g->loops++;
            line(&g->o, "for (int _r%d = 0; _r%d < 255; _r%d++) {", d, d, d);
            g->o.indent++;
            line(&g->o, "if (_r%d >= int((%s).x)) break;", d, a);
            continue;
        }
        case OP_LOOP: {
            if (in.nparams < 2) return -1;
            uint32_t it = p[1];
            int d = g->loops++;
            const char *arr = g->ps.pixel ? "pci" : "ci";
            line(&g->o, "aL = %s[%u].y;", arr, reg_num(it));
            line(&g->o, "for (int _r%d = 0; _r%d < 255; _r%d++) {", d, d, d);
            g->o.indent++;
            line(&g->o, "if (_r%d >= %s[%u].x) break;", d, arr, reg_num(it));
            continue;
        }
        case OP_ENDLOOP: {
            uint32_t it = 0;
            (void)it;
            g->loops--;
            g->o.indent--;
            line(&g->o, "}");
            continue;
        }
        case OP_ENDREP:
            g->loops--;
            g->o.indent--;
            line(&g->o, "}");
            continue;
        case OP_ENDIF:
            g->o.indent--;
            line(&g->o, "}");
            continue;
        case OP_ELSE:
            g->o.indent--;
            line(&g->o, "} else {");
            g->o.indent++;
            continue;
        case OP_IF:
            if (src(g, &p, a, sizeof a)) return -1;
            line(&g->o, "if (%s) {", a);
            g->o.indent++;
            continue;
        case OP_IFC: case OP_BREAKC: {
            static const char *const ops[] = { "", ">", "==", ">=", "<", "!=", "<=" };
            if (src(g, &p, a, sizeof a) || src(g, &p, b, sizeof b)) return -1;
            if (in.control < 1 || in.control > 6) return fail(&g->ps, "bad comparison %d", in.control);
            if (in.op == OP_IFC) {
                line(&g->o, "if ((%s).x %s (%s).x) {", a, ops[in.control], b);
                g->o.indent++;
            } else {
                line(&g->o, "if ((%s).x %s (%s).x) break;", a, ops[in.control], b);
            }
            continue;
        }
        case OP_BREAK: line(&g->o, "break;"); continue;
        case OP_TEXCOORD:
            if (g->ps.minor < 4) {
                snprintf(e, sizeof e, "vec4(clamp(v_t%u.xyz, 0.0, 1.0), 1.0)", reg_num(dst));
            } else {
                if (src(g, &s, a, sizeof a)) return -1;
                snprintf(e, sizeof e, "vec4((%s).xyz, 1.0)", a);
            }
            break;
        case OP_TEXKILL: {
            char reg[160];
            if (reg_name(g, dst, NULL, reg, sizeof reg)) return -1;
            if (g->ps.major == 1 && reg_type(dst) == REG_TEXTURE && g->ps.minor == 4) snprintf(reg, sizeof reg, "v_t%u", reg_num(dst));
            line(&g->o, "if (any(lessThan((%s).%s, %s(0.0)))) discard;", reg, g->ps.major == 1 ? "xyz" : "xyzw",
                 g->ps.major == 1 ? "vec3" : "vec4");
            continue;
        }
        case OP_TEX: {
            if (g->ps.major == 2) {
                if (src(g, &s, a, sizeof a)) return -1;
                uint32_t stage = reg_num(*s);
                if (in.control == 1) {
                    snprintf(b, sizeof b, "((%s) / (%s).w)", a, a);
                    sample(g, stage, b, NULL, e, sizeof e);
                } else if (in.control == 2) {
                    snprintf(c, sizeof c, "(%s).w", a);
                    sample(g, stage, a, c, e, sizeof e);
                } else {
                    sample(g, stage, a, NULL, e, sizeof e);
                }
            } else if (g->ps.minor == 4) {
                if (src(g, &s, a, sizeof a)) return -1;
                uint32_t st = s[-1];
                if (reg_type(st) == REG_TEXTURE) {
                    char co[128];
                    ps1_coord(g, reg_num(st), co, sizeof co);
                    int mod = (int)(st >> 24 & 0xF);
                    if (mod == 9) snprintf(a, sizeof a, "(%s / %s.z)", co, co);
                    else if (mod == 10) snprintf(a, sizeof a, "(%s / %s.w)", co, co);
                    else snprintf(a, sizeof a, "%s", co);
                }
                sample(g, reg_num(dst), a, NULL, e, sizeof e);
            } else {
                uint32_t n = reg_num(dst);
                ps1_coord(g, n, a, sizeof a);
                sample(g, n, a, NULL, e, sizeof e);
            }
            break;
        }
        case OP_TEXBEM: case OP_TEXBEML: {
            uint32_t n = reg_num(dst);
            if (src(g, &s, a, sizeof a)) return -1;
            ps1_coord(g, n, c, sizeof c);
            snprintf(b, sizeof b,
                     "vec4((%s).xy + vec2(bl_bump[%u].x * (%s).x + bl_bump[%u].z * (%s).y, "
                     "bl_bump[%u].y * (%s).x + bl_bump[%u].w * (%s).y), 0.0, 1.0)",
                     c, n, a, n, a, n, a, n, a);
            sample(g, n, b, NULL, e, sizeof e);
            if (in.op == OP_TEXBEML) {
                char t[2000];
                snprintf(t, sizeof t, "(%s * clamp((%s).z * bl_bumpl[%u].x + bl_bumpl[%u].y, 0.0, 1.0))", e, a, n, n);
                snprintf(e, sizeof e, "%s", t);
            }
            break;
        }
        case OP_TEXREG2AR: case OP_TEXREG2GB: case OP_TEXREG2RGB: {
            if (src(g, &s, a, sizeof a)) return -1;
            const char *sw = in.op == OP_TEXREG2AR ? "wxxx" : in.op == OP_TEXREG2GB ? "yzzz" : "xyzz";
            snprintf(b, sizeof b, "(%s).%s", a, sw);
            sample(g, reg_num(dst), b, NULL, e, sizeof e);
            break;
        }
        case OP_TEXM3x2PAD: case OP_TEXM3x3PAD:
            if (src(g, &s, a, sizeof a)) return -1;
            line(&g->o, "_m.%c = dot(v_t%u.xyz, (%s).xyz);", comp[m3x2_row], reg_num(dst), a);
            m3x2_row++;
            continue;
        case OP_TEXM3x2TEX: case OP_TEXM3x2DEPTH: case OP_TEXM3x3TEX: case OP_TEXM3x3: case OP_TEXM3x3SPEC:
        case OP_TEXM3x3VSPEC: case OP_TEXDP3TEX: case OP_TEXDP3: {
            uint32_t n = reg_num(dst);
            if (src(g, &s, a, sizeof a)) return -1;
            if (in.op == OP_TEXDP3TEX || in.op == OP_TEXDP3) {
                snprintf(b, sizeof b, "vec4(dot(v_t%u.xyz, (%s).xyz))", n, a);
                if (in.op == OP_TEXDP3) snprintf(e, sizeof e, "%s", b);
                else {
                    snprintf(c, sizeof c, "vec4((%s).x, 0.0, 0.0, 1.0)", b);
                    sample(g, n, c, NULL, e, sizeof e);
                }
                break;
            }
            line(&g->o, "_m.%c = dot(v_t%u.xyz, (%s).xyz);", comp[m3x2_row], n, a);
            m3x2_row = 0;
            if (in.op == OP_TEXM3x2TEX) {
                sample(g, n, "vec4(_m.xy, 0.0, 1.0)", NULL, e, sizeof e);
            } else if (in.op == OP_TEXM3x2DEPTH) {
                continue;  // no depth output in GLES 2
            } else if (in.op == OP_TEXM3x3) {
                snprintf(e, sizeof e, "vec4(_m.xyz, 1.0)");
            } else if (in.op == OP_TEXM3x3TEX) {
                sample(g, n, "vec4(_m.xyz, 1.0)", NULL, e, sizeof e);
            } else {
                char eye[300];
                if (in.op == OP_TEXM3x3SPEC) {
                    if (src(g, &s, c, sizeof c)) return -1;
                    snprintf(eye, sizeof eye, "(%s).xyz", c);
                } else {
                    snprintf(eye, sizeof eye, "vec3(v_t%u.w, v_t%u.w, v_t%u.w)", n - 2, n - 1, n);
                }
                line(&g->o, "vec3 _e%u = %s;", n, eye);
                char co[300];
                snprintf(co, sizeof co, "vec4(2.0 * _m.xyz * dot(_m.xyz, _e%u) / dot(_m.xyz, _m.xyz) - _e%u, 1.0)", n, n);
                sample(g, n, co, NULL, e, sizeof e);
            }
            break;
        }
        case OP_TEXDEPTH: continue;
        case OP_BEM: {
            uint32_t n = reg_num(dst);
            if (src(g, &s, a, sizeof a) || src(g, &s, b, sizeof b)) return -1;
            snprintf(e, sizeof e,
                     "vec4((%s).x + bl_bump[%u].x * (%s).x + bl_bump[%u].z * (%s).y, "
                     "(%s).y + bl_bump[%u].y * (%s).x + bl_bump[%u].w * (%s).y, 0.0, 0.0)",
                     a, n, b, n, b, a, n, b, n, b);
            break;
        }
        default:
            return fail(&g->ps, "opcode %d not supported", in.op);
        }
        if (emit_dst(g, dst, e, in.coissue)) return -1;
    }
    if (g->npending) flush_pending(g);
    return r;
}

static const char *const common =
    "float bl_log(float x) { return x == 0.0 ? -3.0e38 : log2(abs(x)); }\n"
    "float bl_rcp(float x) { return x == 0.0 ? 3.0e38 : 1.0 / x; }\n"
    "float bl_rsq(float x) { return x == 0.0 ? 3.0e38 : inversesqrt(abs(x)); }\n"
    "vec4 bl_lit(vec4 ls) {\n"
    "    vec4 d = vec4(1.0, 0.0, 0.0, 1.0);\n"
    "    if (ls.x > 0.0) { d.y = ls.x; d.z = ls.y > 0.0 ? pow(ls.y, clamp(ls.w, -128.0, 128.0)) : 0.0; }\n"
    "    return d;\n"
    "}\n";

static const char *const vs_head =
    "precision highp float;\n"
    "precision highp int;\n"
    "uniform vec4 c[256];\n"
    "uniform ivec4 ci[16];\n"
    "uniform bool cb[16];\n"
    "uniform vec4 bl_vp;\n"
    "varying vec4 v_d0;\nvarying vec4 v_d1;\nvarying vec4 v_t0;\nvarying vec4 v_t1;\nvarying vec4 v_t2;\nvarying vec4 v_t3;\n"
    "varying vec4 v_t4;\nvarying vec4 v_t5;\nvarying vec4 v_t6;\nvarying vec4 v_t7;\n"
    "varying vec2 v_fog;\n";

// Writes the varyings from the D3D9 output registers. D3D9's clip z runs 0 to w, GL's -w
// to w; D3D9 samples pixel centres at integer coordinates (half a pixel to move).
static void vs_tail(struct out *o)
{
    line(o, "gl_Position = opos;");
    line(o, "gl_Position.xy += vec2(-bl_vp.x, bl_vp.y) * opos.w;");
    line(o, "gl_Position.y *= bl_vp.z;");
    line(o, "gl_Position.z = 2.0 * opos.z - opos.w;");
    line(o, "gl_PointSize = opts.x;");
    line(o, "v_d0 = clamp(od0, 0.0, 1.0); v_d1 = clamp(od1, 0.0, 1.0);");
    line(o, "v_t0 = ot0; v_t1 = ot1; v_t2 = ot2; v_t3 = ot3; v_t4 = ot4; v_t5 = ot5; v_t6 = ot6; v_t7 = ot7;");
    line(o, "v_fog = vec2(ofog.x, opos.w);");
}

static void vs_locals(struct out *o)
{
    line(o, "vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0), r3 = vec4(0.0), r4 = vec4(0.0), r5 = vec4(0.0);");
    line(o, "vec4 r6 = vec4(0.0), r7 = vec4(0.0), r8 = vec4(0.0), r9 = vec4(0.0), r10 = vec4(0.0), r11 = vec4(0.0);");
    line(o, "vec4 r12 = vec4(0.0), r13 = vec4(0.0), r14 = vec4(0.0), r15 = vec4(0.0);");
    line(o, "ivec4 ar0 = ivec4(0); int aL = 0;");  // not a0: that is the attribute (vitaGL rejects the shadowing)
    line(o, "vec4 opos = vec4(0.0), ofog = vec4(1.0), opts = vec4(1.0), od0 = vec4(1.0), od1 = vec4(0.0);");
    line(o, "vec4 ot0 = vec4(0.0), ot1 = vec4(0.0), ot2 = vec4(0.0), ot3 = vec4(0.0);");
    line(o, "vec4 ot4 = vec4(0.0), ot5 = vec4(0.0), ot6 = vec4(0.0), ot7 = vec4(0.0);");
}

static const char *const ps_head =
    "precision highp float;\n"
    "precision highp int;\n"
    "varying vec4 v_d0;\nvarying vec4 v_d1;\nvarying vec4 v_t0;\nvarying vec4 v_t1;\nvarying vec4 v_t2;\nvarying vec4 v_t3;\n"
    "varying vec4 v_t4;\nvarying vec4 v_t5;\nvarying vec4 v_t6;\nvarying vec4 v_t7;\n"
    "varying vec2 v_fog;\n"
    "uniform vec4 pc[224];\n"
    "uniform ivec4 pci[16];\n"
    "uniform bool pcb[16];\n"
    "uniform vec4 bl_bump[8];\nuniform vec4 bl_bumpl[8];\n"
    "uniform vec4 bl_fogc;\nuniform vec4 bl_fog;\nuniform vec4 bl_alpha;\n"
    "bool bl_cmp(float f, float a, float b) {\n"
    "    if (f < 1.5) return false;\n"
    "    if (f < 2.5) return a < b;\n"
    "    if (f < 3.5) return abs(a - b) < 0.5 / 255.0;\n"
    "    if (f < 4.5) return a <= b + 0.5 / 255.0;\n"
    "    if (f < 5.5) return a > b;\n"
    "    if (f < 6.5) return abs(a - b) >= 0.5 / 255.0;\n"
    "    if (f < 7.5) return a >= b - 0.5 / 255.0;\n"
    "    return true;\n"
    "}\n";

static void ps_samplers(struct gen *g, struct out *o, uint32_t mask)
{
    for (uint32_t i = 0; i < D3D_SHADER_MAX_SAMPLERS; i++)
        if (mask & (1u << i)) put(o, "uniform %s s%u;\n", tex_kind(g, i) == D3D_TEX_CUBE ? "samplerCube" : "sampler2D", i);
}

// The general tail asks the uniforms; a variant has the draw's own alpha comparison and fog in it (enum below). A `discard`
// left in a program costs the chip its hidden surface removal even when it never runs.
static void ps_tail(struct out *o, const struct d3d_shader_variant *v)
{
    static const char *const cmp[9] = { "", "false", "oc0.w < bl_alpha.x", "abs(oc0.w - bl_alpha.x) < 0.5 / 255.0",
        "oc0.w <= bl_alpha.x + 0.5 / 255.0", "oc0.w > bl_alpha.x", "abs(oc0.w - bl_alpha.x) >= 0.5 / 255.0",
        "oc0.w >= bl_alpha.x - 0.5 / 255.0", "true" };
    static const char *const fog[5] = { "", "v_fog.x", "(bl_fog.y - v_fog.y) / (bl_fog.y - bl_fog.x)", "exp(-bl_fog.z * v_fog.y)",
        "exp(-(bl_fog.z * v_fog.y) * (bl_fog.z * v_fog.y))" };
    unsigned k = v ? v->omit_alpha_fog : 0;
    if (k & D3D_TAIL_OWN) {
        unsigned func = k & 15, mode = k >> 4 & 7;
        if (func < 8) line(o, "if (!(%s)) discard;", cmp[func]);
        if (mode) line(o, "oc0.xyz = mix(bl_fogc.xyz, oc0.xyz, clamp(%s, 0.0, 1.0));", fog[mode]);
        line(o, "gl_FragColor = clamp(oc0, 0.0, 1.0);");
        return;
    }
    if (k) {
        line(o, "gl_FragColor = clamp(oc0, 0.0, 1.0);");
        return;
    }
    line(o, "if (!bl_cmp(bl_alpha.y, oc0.w, bl_alpha.x)) discard;");
    line(o, "if (bl_fog.w > 0.5) {");
    line(o, "    float z = v_fog.y, f = v_fog.x;");
    line(o, "    if (bl_fog.w > 3.5) f = exp(-(bl_fog.z * z) * (bl_fog.z * z));");
    line(o, "    else if (bl_fog.w > 2.5) f = exp(-bl_fog.z * z);");
    line(o, "    else if (bl_fog.w > 1.5) f = (bl_fog.y - z) / (bl_fog.y - bl_fog.x);");
    line(o, "    oc0.xyz = mix(bl_fogc.xyz, oc0.xyz, clamp(f, 0.0, 1.0));");
    line(o, "}");
    line(o, "gl_FragColor = clamp(oc0, 0.0, 1.0);");
}

char *d3d_shader_glsl(const uint32_t *code, const struct d3d_shader_variant *v, char *err, int errlen)
{
    struct gen g;
    memset(&g, 0, sizeof g);
    g.v = v;
    if (d3d_shader_parse(code, &g.info, err, errlen)) return NULL;
    if (start(&g.ps, code, err, errlen)) return NULL;
    struct out *o = &g.o;
    if (!g.ps.pixel) {
        put(o, "%s", vs_head);
        for (int i = 0; i < D3D_SHADER_MAX_INPUTS; i++)
            if (g.info.input_mask & (1u << i)) put(o, "attribute vec4 a%d;\n", i);
        put(o, "%s", common);
        put(o, "void main() {\n");
        o->indent = 1;
        for (int i = 0; i < D3D_SHADER_MAX_INPUTS; i++)
            if (g.info.input_mask & (1u << i)) line(o, "vec4 v%d = a%d;", i, i);
        vs_locals(o);
        if (gen_body(&g)) goto failed;
        vs_tail(o);
        put(o, "}\n");
    } else {
        put(o, "%s", ps_head);
        ps_samplers(&g, o, g.info.sampler_mask);
        put(o, "%s", common);
        put(o, "void main() {\n");
        o->indent = 1;
        line(o, "vec4 v0 = v_d0, v1 = v_d1;");
        line(o, "vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0), r3 = vec4(0.0), r4 = vec4(0.0), r5 = vec4(0.0);");
        line(o, "vec4 r6 = vec4(0.0), r7 = vec4(0.0), r8 = vec4(0.0), r9 = vec4(0.0), r10 = vec4(0.0), r11 = vec4(0.0);");
        line(o, "vec4 t0 = v_t0, t1 = v_t1, t2 = v_t2, t3 = v_t3, t4 = v_t4, t5 = v_t5, t6 = v_t6, t7 = v_t7;");
        line(o, "vec4 oc0 = vec4(0.0), oc1 = vec4(0.0), oc2 = vec4(0.0), oc3 = vec4(0.0); float odepth = 0.0;");
        line(o, "vec3 _m = vec3(0.0); int aL = 0;");
        if (gen_body(&g)) goto failed;
        if (g.ps.major == 1) line(o, "oc0 = r0;");
        ps_tail(o, v);
        put(o, "}\n");
    }
    return o->s;
failed:
    free(o->s);
    return NULL;
}

// --- fixed-function pixel stages ------------------------------------------------------

static void ff_arg(uint8_t arg, int alpha, char *buf, size_t len)
{
    static const char *const srcs[] = { "v_d0", "cur", "tex", "pc[0]", "v_d1", "tmp", "pc[0]" };
    const char *b = srcs[(arg & 7) < 7 ? arg & 7 : 1];
    char v[64];
    if (arg & 0x20 || alpha) snprintf(v, sizeof v, "%s.wwww", b);
    else snprintf(v, sizeof v, "%s", b);
    if (arg & 0x10) snprintf(buf, len, "(1.0 - %s)", v);
    else snprintf(buf, len, "%s", v);
}

static int ff_op(uint8_t op, const char *a1, const char *a2, const char *a0, char *buf, size_t len)
{
    switch (op) {
    case 2: snprintf(buf, len, "%s", a1); break;
    case 3: snprintf(buf, len, "%s", a2); break;
    case 4: snprintf(buf, len, "%s * %s", a1, a2); break;
    case 5: snprintf(buf, len, "%s * %s * 2.0", a1, a2); break;
    case 6: snprintf(buf, len, "%s * %s * 4.0", a1, a2); break;
    case 7: snprintf(buf, len, "%s + %s", a1, a2); break;
    case 8: snprintf(buf, len, "%s + %s - 0.5", a1, a2); break;
    case 9: snprintf(buf, len, "(%s + %s - 0.5) * 2.0", a1, a2); break;
    case 10: snprintf(buf, len, "%s - %s", a1, a2); break;
    case 11: snprintf(buf, len, "%s + %s - %s * %s", a1, a2, a1, a2); break;
    case 12: snprintf(buf, len, "mix(%s, %s, v_d0.w)", a2, a1); break;
    case 13: snprintf(buf, len, "mix(%s, %s, tex.w)", a2, a1); break;
    case 14: snprintf(buf, len, "mix(%s, %s, pc[0].w)", a2, a1); break;
    case 15: snprintf(buf, len, "%s + %s * (1.0 - tex.w)", a1, a2); break;
    case 16: snprintf(buf, len, "mix(%s, %s, cur.w)", a2, a1); break;
    case 18: snprintf(buf, len, "%s + %s.wwww * %s", a1, a1, a2); break;
    case 19: snprintf(buf, len, "%s * %s + %s.wwww", a1, a2, a1); break;
    case 20: snprintf(buf, len, "%s + (1.0 - %s.wwww) * %s", a1, a1, a2); break;
    case 21: snprintf(buf, len, "(1.0 - %s) * %s + %s.wwww", a1, a2, a1); break;
    case 24: snprintf(buf, len, "vec4(clamp(dot((%s).xyz - 0.5, (%s).xyz - 0.5) * 4.0, 0.0, 1.0))", a1, a2); break;
    case 25: snprintf(buf, len, "%s + %s * %s", a0, a1, a2); break;
    case 26: snprintf(buf, len, "mix(%s, %s, %s)", a2, a1, a0); break;
    default: return -1;
    }
    return 0;
}

static int ff_uses_texture(const struct d3d_ff_ps *k, int i)
{
    for (int j = 0; j < 3; j++)
        if ((k->colorarg[i][j] & 7) == 2 || (k->alphaop[i] > 1 && (k->alphaarg[i][j] & 7) == 2)) return 1;
    uint8_t op = k->colorop[i];
    return op == 13 || op == 15 || (k->alphaop[i] == 13 || k->alphaop[i] == 15);
}

uint32_t d3d_ff_ps_samplers(const struct d3d_ff_ps *k)
{
    uint32_t mask = 0;
    for (int i = 0; i < 8 && k->colorop[i] > 1; i++)
        if (ff_uses_texture(k, i)) mask |= 1u << i;
    return mask;
}

char *d3d_ff_ps_glsl(const struct d3d_ff_ps *k, const struct d3d_shader_variant *v, char *err, int errlen)
{
    struct gen g;
    memset(&g, 0, sizeof g);
    g.v = v;
    struct out *o = &g.o;
    put(o, "%s", ps_head);
    uint32_t samplers = d3d_ff_ps_samplers(k);
    ps_samplers(&g, o, samplers);
    put(o, "void main() {\n");
    o->indent = 1;
    line(o, "vec4 cur = v_d0, tmp = vec4(0.0), tex = vec4(0.0);");
    for (int i = 0; i < 8 && k->colorop[i] > 1; i++) {
        if (samplers & (1u << i)) {
            int tc = k->texcoord[i] & 7, proj = v ? v->projected[i] : 0;
            char coord[64], smp[256];
            if (proj == 3) snprintf(coord, sizeof coord, "(v_t%d / v_t%d.z)", tc, tc);
            else if (proj == 4) snprintf(coord, sizeof coord, "(v_t%d / v_t%d.w)", tc, tc);
            else snprintf(coord, sizeof coord, "v_t%d", tc);
            sample(&g, (uint32_t)i, coord, NULL, smp, sizeof smp);
            line(o, "tex = %s;", smp);
        }
        char a[3][80], rgb[500], alpha[500];
        for (int j = 0; j < 3; j++) ff_arg(k->colorarg[i][j], 0, a[j], sizeof a[j]);
        if (ff_op(k->colorop[i], a[1], a[2], a[0], rgb, sizeof rgb)) {
            snprintf(err, (size_t)errlen, "stage %d color op %u not supported", i, k->colorop[i]);
            free(o->s);
            return NULL;
        }
        if (k->alphaop[i] > 1) {
            for (int j = 0; j < 3; j++) ff_arg(k->alphaarg[i][j], 1, a[j], sizeof a[j]);
            if (ff_op(k->alphaop[i], a[1], a[2], a[0], alpha, sizeof alpha)) {
                snprintf(err, (size_t)errlen, "stage %d alpha op %u not supported", i, k->alphaop[i]);
                free(o->s);
                return NULL;
            }
        } else {
            snprintf(alpha, sizeof alpha, "cur");
        }
        const char *dst = k->resultarg[i] == 5 ? "tmp" : "cur";
        line(o, "%s = clamp(vec4((%s).xyz, (%s).w), 0.0, 1.0);", dst, rgb, alpha);
    }
    if (k->specular) line(o, "cur.xyz = clamp(cur.xyz + v_d1.xyz, 0.0, 1.0);");
    line(o, "vec4 oc0 = cur;");
    ps_tail(o, v);
    put(o, "}\n");
    return o->s;
}

// --- fixed-function vertex stage --------------------------------------------------
// Attribute 0 the position (untransformed, or POSITIONT screen coordinates with RHW),
// 1 and 2 the diffuse and specular colours, 3 + n texture coordinate set n.
// Untransformed positions use c[0..3], the columns of world * view * projection;
// POSITIONT uses c[0] = (viewport x, y, 1/width, 1/height). No lighting.
char *d3d_ff_vs_glsl(const struct d3d_ff_vs *k, char *err, int errlen)
{
    (void)err, (void)errlen;
    struct out out = { 0 }, *o = &out;
    put(o, "%s", vs_head);
    put(o, "attribute vec4 a0;\n");
    if (k->color[0]) put(o, "attribute vec4 a1;\n");
    if (k->color[1]) put(o, "attribute vec4 a2;\n");
    for (int n = 0; n < 8; n++)
        if (k->tex_mask & (1u << n)) put(o, "attribute vec4 a%d;\n", 3 + n);
    put(o, "void main() {\n");
    o->indent = 1;
    line(o, "vec4 opos;");
    if (k->positiont) {
        line(o, "float w = a0.w != 0.0 ? 1.0 / a0.w : 1.0;");
        line(o, "vec2 ndc = vec2(2.0, -2.0) * (a0.xy + 0.5 - c[0].xy) * c[0].zw + vec2(-1.0, 1.0);");
        line(o, "opos = vec4(ndc * w, a0.z * w, w);");
        line(o, "gl_Position = opos;");
    } else {
        line(o, "vec4 P = vec4(a0.xyz, 1.0);");
        line(o, "opos = vec4(dot(P, c[0]), dot(P, c[1]), dot(P, c[2]), dot(P, c[3]));");
        line(o, "gl_Position = opos;");
        line(o, "gl_Position.xy += vec2(-bl_vp.x, bl_vp.y) * opos.w;");
    }
    line(o, "gl_Position.y *= bl_vp.z;");
    line(o, "gl_Position.z = 2.0 * opos.z - opos.w;");
    line(o, "gl_PointSize = 1.0;");
    line(o, "v_d0 = %s; v_d1 = %s;", k->color[0] ? "a1" : "vec4(1.0)", k->color[1] ? "a2" : "vec4(0.0)");
    for (int n = 0; n < 8; n++) {
        if (k->tex_mask & (1u << n)) line(o, "v_t%d = a%d;", n, 3 + n);
        else line(o, "v_t%d = vec4(0.0);", n);
    }
    line(o, "v_fog = vec2(1.0, opos.w);");
    put(o, "}\n");
    return o->s;
}
