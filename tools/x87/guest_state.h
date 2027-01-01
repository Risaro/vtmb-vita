// Interprocedural elimination of the guest register file (X87_REGS=1|check|poison).
//
// Before: eax..edi, esp and eflags live in *cpu. Every call or exit may read them, so every definition is stored
// before the next one and every use after a call is loaded again.
// After: inside a function they are SSA values. The cpu struct is only the calling convention: a field is written
// before a call only if the callee can read it, and read after it only if the callee can have changed it.
//
// Facts, by fixpoint over the call graph of one module:
//   exit   where a callee-saved register comes from at return: E entry value, R popped after this function saved it,
//          P popped without that (a shared epilogue), S a stack address, B the entry ebp plus a constant, Q popped
//          through B (`leave` in a shared epilogue: a pop if the jump there had a stack address in ebp), O anything
//          else. {E,R} = preserved.
//   use    fields read before written. useCall leaves out `push ebx` of the caller's value (the save in a prologue):
//          a stale value saved and restored is never looked at. useTail has it, because a block reached by a
//          jump may push the register as an argument.
//   may, must   fields written on some / on every path to a return.
//   live   fields some caller reads after the return.
// Calls through pointers and to other modules are assumed to follow the x86 ABI: ecx, edx and the stack in; eax, edx
// out; ecx and flags lost; ebx, ebp, esi, edi kept. X87_REGS=check compares the kept registers after every such
// call and poison overwrites each field whose write was left out; both report through bl_regs_mismatch / crash early.
//
// Memory invariant for callee-saved f: at return cpu->f equals what it was at entry, even if that value is stale.
namespace gs {
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI, FL, NF };
static const char *const NAME[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "flags"};
static const unsigned ALL = 0x1ff, SPB = 1 << ESP, CSV = 1 << EBX | 1 << EBP | 1 << ESI | 1 << EDI;
static const unsigned LOST = 1 << EAX | 1 << ECX | 1 << EDX | 1 << FL;
static const unsigned ABI_IN = 1 << ECX | 1 << EDX | SPB, ABI_OUT = 1 << EAX | 1 << EDX | SPB, ABI_MOD = 1 << EAX | 1 << ECX | 1 << EDX | 1 << FL | SPB;
enum : uint16_t { E0 = 1, S = 1 << 9, P = 1 << 10, R = 1 << 11, O = 1 << 12, Q = 1 << 13, B = 1 << 14 };  // E0 << f: entry value of f
static uint16_t Ev(int f) { return E0 << f; }

struct Info {
    bool opaque = false, taken = false, done = false;
    uint16_t exit[NF] = {};
    unsigned useCall = 0, useTail = 0, may = 0, must = ALL, live = 0;
    unsigned saved = ALL;  // on every path to a return put on the stack (__EH_prolog does it for its caller)
};
struct Site {  // effect of one call or tail call
    Function *g = nullptr; bool tail = false, ret = false, up = false;
    unsigned use = ALL, may = ALL, must = 0; bool known = false;  // for anything that is not a function of this module
};
static std::map<Function *, Info> info;
static std::map<Instruction *, Site> sites;
struct Ext { unsigned use, may, must; };
static std::map<std::string, Ext> ext;
static std::map<std::string, long> unknown;
static std::map<Value *, uint16_t> K;  // kinds of i32 values

static bool frame(uint16_t k) { return k && !(k & ~(Ev(EBP) | B)); }

static int field(Value *p, Value *cpu) {
    if (p == cpu) return 0;
    auto *g = dyn_cast<GEPOperator>(p); APInt off(32, 0);
    if (!g || g->getPointerOperand() != cpu || !g->accumulateConstantOffset(DL0, off)) return -1;
    uint64_t o = off.getZExtValue(); return o <= 32 ? (o & 3 ? -2 : int(o / 4)) : 99;
}
static int access(Instruction &I, Value *cpu) {  // field of a load or store of the cpu, else -1
    Value *p = getLoadStorePointerOperand(&I); if (!p) return -1;
    int f = field(p, cpu); return f >= NF ? -1 : f;
}
static bool is_guest(const Function &F) { return !F.isDeclaration() && F.arg_size() == 1 && F.getArg(0)->getType()->isPointerTy() && F.getReturnType()->isVoidTy(); }

static bool match_st(GetElementPtrInst *g) { auto *z = dyn_cast<ConstantInt>(g->getOperand(1)), *i = dyn_cast<ConstantInt>(g->getOperand(2)); return z && z->isZero() && i && i->getZExtValue() == ST; }
static bool opaque(Function &F) {
    Value *cpu = F.getArg(0); std::vector<Value *> todo{cpu};
    while (!todo.empty()) {
        Value *v = todo.back(); todo.pop_back();
        for (User *u : v->users()) {
            if (auto *g = dyn_cast<GetElementPtrInst>(u)) { int f = field(g, cpu);
                if (f < 0 && v == cpu && g->getSourceElementType() == Cpu && g->getNumOperands() == 4 && match_st(g)) continue;  // st(i)
                if (f < 0) return true; if (f < NF) todo.push_back(g); continue; }
            if (auto *l = dyn_cast<LoadInst>(u)) { if (l->getType() != I32 || l->isVolatile()) return true; continue; }
            if (auto *s = dyn_cast<StoreInst>(u)) { if (s->getPointerOperand() != v || s->getValueOperand()->getType() != I32 || s->isVolatile()) return true; continue; }
            if (isa<CallInst>(u) && v == cpu) continue;
            return true;
        }
    }
    return false;
}

static void classify(CallInst *c, Value *cpu, Site &s) {
    s.tail = c->isMustTailCall();
    bool passes = is_contained(c->args(), cpu);
    Value *v = c->getCalledOperand();
    if (auto *f = dyn_cast<Function>(v)) {
        if (passes && is_guest(*f)) { s.g = f; return; }
        // Helpers and other modules: what tools/x87/helpers.py and the summaries of those modules say; else everything.
        auto it = ext.find(f->getName().str()); if (it == ext.end()) { if (passes) unknown[f->getName().str()]++; else unknown["(no cpu) " + f->getName().str()]++; return; }
        s.use = it->second.use; s.may = it->second.may; s.must = s.tail ? 0 : it->second.must; s.known = true; return;
    }
    // Through a pointer: the x86 ABI. The compiler did not know the callee, so it had to count eax, ecx, edx as lost (a
    // direct call is different: VC6 keeps values in ecx and edx if it knows the callee leaves them alone).
    if (!s.tail) { s.use = ABI_IN; s.may = ABI_MOD; s.must = LOST; s.known = true; }
}
static bool stack_target(CallInst *c) {
    auto *ip = dyn_cast<IntToPtrInst>(c->getCalledOperand()); auto *l = ip ? dyn_cast<LoadInst>(ip->getOperand(0)) : nullptr;
    auto *a = l ? dyn_cast<IntToPtrInst>(l->getPointerOperand()) : nullptr; if (!a) return false; uint16_t k = K[a->getOperand(0)]; return k == S || frame(k);
}

struct Flow { uint16_t k[NF] = {}; unsigned saved = 0, wrote = 0; bool seen = false;
    bool meet(const Flow &o) { if (!o.seen) return false; if (!seen) { *this = o; return true; } Flow b = *this;
        for (int i = 0; i < NF; i++) k[i] |= o.k[i]; saved &= o.saved; wrote &= o.wrote; return memcmp(b.k, k, sizeof k) || b.saved != saved || b.wrote != wrote; } };

static uint16_t kind(Value *v) { if (isa<Constant>(v) || isa<Argument>(v)) return O; auto it = K.find(v); return it == K.end() ? 0 : it->second; }
static uint16_t arith(uint16_t k) { uint16_t b = Ev(EBP) | B; return (k & S ? S : 0) | (k & b ? B : 0) | (k & ~(S | b) ? O : 0); }

static void must_may(Site &s, unsigned &may, unsigned &must) { if (s.g) may = info[s.g].may, must = info[s.g].done || info[s.g].opaque ? info[s.g].must : ALL; else may = s.may, must = s.must; }
// Is f the same after the call as before it, in the SSA sense?
static bool kept(const Site &s, int f) {
    if (s.g) { auto &G = info[s.g]; if (G.opaque) return false; if (CSV >> f & 1) return !(G.exit[f] & ~(Ev(f) | R)); return !(G.may >> f & 1); }
    return s.known && !(s.may >> f & 1);
}

static void step(Instruction &I, Value *cpu, Flow &st, bool &changed) {
    auto put = [&](uint16_t k) { auto &r = K[&I]; if ((r | k) != r) r |= k, changed = true; };
    if (int f = access(I, cpu); f >= 0) {
        if (isa<LoadInst>(I)) { put(st.k[f]); return; }
        uint16_t k = kind(cast<StoreInst>(I).getValueOperand());
        for (int g = 0; g < NF; g++) if (g != f && (k & Ev(g))) k = (k & ~Ev(g)) | O;
        if ((k & P) && (st.saved >> f & 1)) k = (k & ~P) | R;
        st.k[f] = k; st.wrote |= 1u << f; return;
    }
    if (auto *s = dyn_cast<StoreInst>(&I)) {
        auto *a = dyn_cast<IntToPtrInst>(s->getPointerOperand()); if (!a || s->getValueOperand()->getType() != I32 || kind(a->getOperand(0)) != S) return;
        uint16_t k = kind(s->getValueOperand()); for (int f = 0; f < NF; f++) if ((CSV >> f & 1) && k == Ev(f)) st.saved |= 1u << f;
        return;
    }
    if (I.getType() != I32 && !isa<CallInst>(I)) return;
    if (auto *l = dyn_cast<LoadInst>(&I)) { auto *a = dyn_cast<IntToPtrInst>(l->getPointerOperand()); uint16_t at = a ? kind(a->getOperand(0)) : 0; put(at == S ? P : frame(at) ? Q : O); return; }
    if (auto *b = dyn_cast<BinaryOperator>(&I)) {
        bool c = isa<Constant>(b->getOperand(1)) && (b->getOpcode() == Instruction::Add || b->getOpcode() == Instruction::Sub || b->getOpcode() == Instruction::And || b->getOpcode() == Instruction::Or);
        // esp minus a run-time size (alloca) is still the stack.
        bool dyn = !c && (b->getOpcode() == Instruction::Sub || b->getOpcode() == Instruction::Add) && kind(b->getOperand(0)) == S;
        put(c || dyn ? arith(kind(b->getOperand(0))) : O); return;
    }
    if (auto *p = dyn_cast<PHINode>(&I)) { uint16_t k = 0; for (Value *v : p->incoming_values()) k |= kind(v); put(k); return; }
    if (auto *p = dyn_cast<SelectInst>(&I)) { put(kind(p->getTrueValue()) | kind(p->getFalseValue())); return; }
    auto it = sites.find(&I);
    if (it == sites.end()) { if (I.getType() == I32) put(O); return; }
    Site &s = it->second; if (I.getType() == I32) put(O);
    if (s.tail) return;
    unsigned may, must; must_may(s, may, must); st.wrote |= must;
    if (s.g && !info[s.g].opaque) for (int f = 0; f < NF; f++) if ((CSV & info[s.g].saved) >> f & 1 && (info[s.g].exit[f] & S) && st.k[f] == Ev(f)) st.saved |= 1u << f;
    for (int f = 0; f < NF; f++) {
        if (f == ESP) { st.k[f] = S; continue; }
        if (s.g && !info[s.g].opaque) {
            uint16_t e = info[s.g].exit[f]; if (!(CSV >> f & 1)) { st.k[f] = may >> f & 1 ? uint16_t(O) : st.k[f]; continue; }
            st.k[f] = (e & (Ev(f) | R) ? st.k[f] : 0) | (e & S) | (e & (P | O | Q | B) ? O : 0);
        } else if (s.known && (may >> f & 1)) st.k[f] = O;
        else if (!s.known && !(CSV >> f & 1)) st.k[f] = O;
    }
}

static bool reaches(Function &F, Site &s) { return !s.g || info[s.g].opaque || info[s.g].done; }

// exit, may, must
static bool forward(Function &F, std::map<BasicBlock *, Flow> *keep) {
    Info &N = info[&F]; Value *cpu = F.getArg(0); std::map<BasicBlock *, Flow> in; ReversePostOrderTraversal<Function *> rpo(&F);
    Flow e; e.seen = true; for (int f = 0; f < NF; f++) e.k[f] = CSV >> f & 1 ? Ev(f) : O; e.k[ESP] = S; in[&F.getEntryBlock()] = e;
    bool changed = true, out = false; uint16_t ex[NF] = {}; unsigned may = 0, must = ALL, sav = ALL; bool done = false;
    auto leave = [&](Flow &st) { for (int f = 0; f < NF; f++) ex[f] |= st.k[f]; must &= st.wrote; sav &= st.saved; done = true; };
    for (int round = 0; changed; round++) {
        changed = false; may = 0; must = sav = ALL; done = false; memset(ex, 0, sizeof ex);
        for (BasicBlock *b : rpo) {
            Flow st = in[b]; if (!st.seen) continue; bool cut = false;
            for (Instruction &I : *b) {
                if (int f = access(I, cpu); f >= 0 && isa<StoreInst>(I)) may |= 1u << f;
                auto it = sites.find(&I);
                if (it != sites.end()) {
                    Site &s = it->second; unsigned m, u; must_may(s, m, u);
                    if (s.g) for (int f = 0; f < NF; f++) if ((CSV >> f & 1) && kept(s, f)) m &= ~(1u << f);
                    may |= m;
                    if (!reaches(F, s)) { cut = true; break; }  // not known to return yet
                    if (s.tail) {
                        if (s.g && !info[s.g].opaque) {
                            Info &G = info[s.g]; Flow t = st; t.wrote |= G.must;
                            for (int f = 0; f < NF; f++) { uint16_t g = G.exit[f]; if (!(CSV >> f & 1)) { t.k[f] = O; continue; }
                                if ((g & P) && (st.saved >> f & 1)) g = (g & ~P) | R;
                                if (g & Q) g = (g & ~Q) | (st.k[EBP] == S ? st.saved >> f & 1 ? R : P : frame(st.k[EBP]) ? Q : O);
                                t.k[f] = (g & Ev(f) ? st.k[f] : 0) | (g & ~Ev(f)); }
                            leave(t);
                        } else if (!s.g && !stack_target(cast<CallInst>(&I))) {
                            // Jump table or a tail call through a pointer: the whole function follows the ABI, so a register it saved gets
                            // restored there. One it changed without saving is its caller's business (P), as in the pow code of the CRT.
                            Flow t = st; for (int f = 0; f < NF; f++) if (CSV >> f & 1) t.k[f] = (st.k[f] & Ev(f)) | (!(st.k[f] & ~Ev(f)) ? 0 : st.saved >> f & 1 ? R : P);
                            may |= ABI_MOD; leave(t);
                        } else { if (!s.g) s.ret = true; leave(st); }
                        cut = true; break;
                    }
                }
                step(I, cpu, st, changed);
            }
            if (cut) continue;
            if (isa<ReturnInst>(b->getTerminator())) { if (!b->getName().starts_with("up")) leave(st); continue; }
            for (BasicBlock *t : successors(b)) changed |= in[t].meet(st);
        }
    }
    may |= SPB;
    if (!done) must = ALL;
    if (memcmp(ex, N.exit, sizeof ex) || N.may != may || N.must != must || N.done != done || N.saved != sav) { N.saved = sav; memcpy(N.exit, ex, sizeof ex); N.may = may; N.must = must; N.done = done; out = true; }
    if (keep) *keep = in;
    return out;
}

// What a callee overwrites for sure, as far as the caller may rely on it. A saved register that some path leaves as it
// was, or pops, is not among them: that path skips the store (see restore), so cpu->f stays what the caller left there.
static unsigned overwrites(const Info &G) {
    unsigned m = G.must; for (int f = 0; f < NF; f++) if ((CSV >> f & 1) && (G.exit[f] & (Ev(f) | R))) m &= ~(1u << f);
    return m;
}
// Fields that have to be right in the cpu struct when control leaves through this call.
static unsigned need(const Site &s, unsigned after, unsigned live) {
    if (s.g) {
        Info &G = info[s.g]; if (G.opaque) return ALL;
        unsigned pass = s.tail ? live & ~overwrites(G) & ~CSV : 0;
        if (!s.tail) for (int f = 0; f < NF; f++) if ((after >> f & 1) && !kept(s, f) && !(overwrites(G) >> f & 1)) pass |= 1u << f;
        return (s.tail ? G.useTail : G.useCall) | pass | SPB;
    }
    if (s.ret) return (live & ~CSV) | SPB;  // a raw return address also gets ABI_OUT, see rewrite
    if (!s.known) return ALL;
    return s.use | (s.tail ? 0 : after & s.may & ~s.must) | SPB;
}
// Uses that do not look at the value the caller left: `push ebx` in a prologue, and `mov al, ..`, which keeps
// the other bits of eax.
static bool ignores(LoadInst *l, int f) {
    bool save = (CSV >> f & 1) && kind(l) == Ev(f);
    for (User *u : l->users()) {
        if (auto *b = dyn_cast<BinaryOperator>(u)) { auto *c = b->getOpcode() == Instruction::And ? dyn_cast<ConstantInt>(b->getOperand(1)) : nullptr; uint64_t v = c ? c->getZExtValue() : 0;
            if (v == 0xffffff00u || v == 0xffff0000u || v == 0xffff00ffu) continue; return false; }
        auto *s = dyn_cast<StoreInst>(u); auto *a = s && save ? dyn_cast<IntToPtrInst>(s->getPointerOperand()) : nullptr;
        if (!a || s->getValueOperand() != l || kind(a->getOperand(0)) != S) return false;
    }
    return true;
}
// Liveness; returns the fields live at entry. With `calls`, reports what is live after each call.
static unsigned backward(Function &F, bool strict, unsigned live, std::map<Instruction *, unsigned> *calls) {
    Value *cpu = F.getArg(0); std::map<BasicBlock *, unsigned> in;
    std::vector<BasicBlock *> po; for (BasicBlock *b : post_order(&F)) po.push_back(b);
    for (bool ch = true; ch;) {
        ch = false;
        for (BasicBlock *b : po) {
            unsigned l = 0; for (auto *t : successors(b)) l |= in[t];
            if (isa<ReturnInst>(b->getTerminator()) && !b->getName().starts_with("up") && !b->getTerminatingMustTailCall()) l = live;
            for (Instruction &I : reverse(*b)) {
                if (auto it = sites.find(&I); it != sites.end()) {
                    Site &s = it->second; if (calls) (*calls)[&I] = l;
                    unsigned may, must; must_may(s, may, must); unsigned n = need(s, l, live);
                    if (s.g && !info[s.g].opaque) must &= overwrites(info[s.g]);
                    if (s.tail) l = n; else l = (l & ~must) | n;
                    continue;
                }
                int f = access(I, cpu); if (f < 0) continue;
                if (isa<StoreInst>(I)) l &= ~(1u << f);
                else if (!I.use_empty() && (strict || !ignores(cast<LoadInst>(&I), f))) l |= 1u << f;
            }
            if (in[b] != l) in[b] = l, ch = true;
        }
    }
    return in[&F.getEntryBlock()];
}

struct Mem { Flow k; unsigned valid = 0, same = 0; bool seen = false; };  // valid: cpu->f == value; same: cpu->f not touched since entry
static long nflush, nskip, nreload, nkeep, nrestore;

static void rewrite(Function &F, int mode, MDNode *scopes, std::map<BasicBlock *, Flow> &kin) {
    LLVMContext &C = F.getContext(); Value *cpu = F.getArg(0); Info &N = info[&F];
    std::map<Instruction *, unsigned> after; backward(F, true, N.live, &after);
    BasicBlock *en = &F.getEntryBlock(); IRBuilder<> B(C);
    AllocaInst *a[NF];
    auto ptr = [&](int f) { return f ? B.CreateStructGEP(Cpu, cpu, f) : cpu; };
    auto rd = [&](int f) { auto *l = B.CreateLoad(I32, ptr(f)); l->setMetadata(LLVMContext::MD_alias_scope, scopes); return l; };
    auto wr = [&](int f, Value *v) { B.CreateStore(v, ptr(f))->setMetadata(LLVMContext::MD_alias_scope, scopes); };
    ReversePostOrderTraversal<Function *> order(&F); std::vector<BasicBlock *> rpo(order.begin(), order.end());
    std::map<BasicBlock *, Mem> in; Mem e; e.valid = e.same = ALL; e.seen = true; in[en] = e;
    bool emit = false, dummy = false;
    auto flush = [&](Mem &m, unsigned want, Instruction *at) {
        for (int f = 0; f < NF; f++) {
            if (m.valid >> f & 1) continue;
            if (want >> f & 1) { if (emit) { B.SetInsertPoint(at); wr(f, B.CreateLoad(I32, a[f])); nflush++; } m.valid |= 1u << f; m.same &= ~(1u << f); }
            else if (emit) { nskip++; if (mode == 2 && !(CSV >> f & 1)) { B.SetInsertPoint(at); wr(f, B.getInt32(0xBAD00000u | f)); } }
        }
    };
    // callee-saved registers on the way out: cpu->f has to be what it was at entry
    auto restore = [&](Mem &m, unsigned which) {
        unsigned want = 0;
        for (int f = 0; f < NF; f++) if ((CSV & which) >> f & 1) { bool ok = !(m.k.k[f] & ~(Ev(f) | R)) && (m.same >> f & 1); if (!ok || mode == 1) want |= 1u << f; else if (emit && !(m.valid >> f & 1)) nrestore++; }
        return want;
    };
    auto walk = [&](BasicBlock *b, Mem m) {
        for (Instruction &I : make_early_inc_range(*b)) {
            if (int f = access(I, cpu); f >= 0) {
                step(I, cpu, m.k, dummy);
                if (isa<StoreInst>(I)) m.valid &= ~(1u << f);
                if (emit) { B.SetInsertPoint(&I); if (auto *s = dyn_cast<StoreInst>(&I)) B.CreateStore(s->getValueOperand(), a[f]); else { auto *v = B.CreateLoad(I32, a[f]); K[v] = K[&I]; I.replaceAllUsesWith(v); } I.eraseFromParent(); }
                continue;
            }
            auto it = sites.find(&I);
            if (it != sites.end()) {
                Site s = it->second; unsigned want = mode == 1 ? ALL : need(s, after[&I], N.live);
                if (s.tail) {
                    if (s.g && !info[s.g].opaque) { unsigned pass = 0; for (int f = 0; f < NF; f++) if ((CSV >> f & 1) && (info[s.g].exit[f] & (Ev(f) | R))) pass |= 1u << f; want |= restore(m, pass); }
                    else if (s.known || s.ret) want |= s.ret ? CSV | ABI_OUT : restore(m, CSV);  // a raw return address: nobody kept the registers
                    flush(m, want, &I); return m;
                }
                bool quiet = s.known && !s.use && !s.may;
                if (!quiet) flush(m, s.known && !s.g && !(s.use & SPB) && mode != 1 ? want & ~SPB : want, &I);
                step(I, cpu, m.k, dummy);
                if (emit && !quiet) B.SetInsertPoint(I.getNextNode());
                Value *far = nullptr;
                for (int f = 0; f < NF && !quiet; f++) {
                    bool gone = f == ESP ? !(s.known && !s.g && !(s.may & SPB)) : !kept(s, f);
                    if (gone) { if (emit) { B.CreateStore(rd(f), a[f]); nreload++; } m.valid |= 1u << f; if (!(CSV >> f & 1) || !s.known) m.same &= ~(1u << f); }
                    else if (emit) nkeep++;
                }
                if (emit && mode == 1 && !quiet) {
                    auto fn = F.getParent()->getOrInsertFunction("bl_regs_check", Type::getVoidTy(C), cpu->getType(), I32, I32, I32, I32);
                    for (int f = 0; f < NF; f++) if (f != ESP && kept(s, f)) {
                        Value *tag = B.getInt32((s.g ? 1 : 0) << 8 | f), *callee = s.g ? (Value *)B.CreatePtrToInt(s.g, I32) : B.getInt32(0);
                        B.CreateCall(fn, {cpu, B.CreatePtrToInt(&F, I32), callee, tag, B.CreateLoad(I32, a[f])});
                    }
                }
                continue;
            }
            step(I, cpu, m.k, dummy);
        }
        if (isa<ReturnInst>(b->getTerminator()) && !b->getName().starts_with("up")) flush(m, (mode == 1 ? ALL : (N.live & ~CSV) | SPB) | restore(m, CSV), b->getTerminator());
        return m;
    };
    for (bool ch = true; ch;) {
        ch = false;
        for (BasicBlock *b : rpo) {
            Mem m = in[b]; if (!m.seen) continue; m.k = kin[b]; m = walk(b, m);
            for (auto *t : successors(b)) { Mem &o = in[t]; if (!o.seen) { o = m; ch = true; } else { unsigned v = o.valid & m.valid, s = o.same & m.same; if (v != o.valid || s != o.same) o.valid = v, o.same = s, ch = true; } }
        }
    }
    emit = true;
    for (BasicBlock *b : rpo) { Mem m = in[b]; if (!m.seen) continue; m.k = kin[b];
        if (b == en) { B.SetInsertPoint(en, en->begin()); for (int f = 0; f < NF; f++) a[f] = B.CreateAlloca(I32);
            Instruction *first = a[NF - 1]->getNextNode(); B.SetInsertPoint(first); for (int f = 0; f < NF; f++) { auto *l = rd(f); B.CreateStore(l, a[f]); sites.erase(l); }
            // the new loads are not accesses of the program: walk the rest only
            BasicBlock *rest = en->splitBasicBlock(first, "body"); in[rest] = m; kin[rest] = m.k; walk(rest, m); continue; }
        walk(b, m); }
    EliminateUnreachableBlocks(F);
    DominatorTree DT(F); std::vector<AllocaInst *> al(a, a + NF); PromoteMemToReg(al, DT);
}

static void save(const char *path) {  // for the other modules: X87_REGS_EXT
    std::error_code ec; raw_fd_ostream o(path, ec);
    for (auto &p : info) { Function *F = p.first; Info &N = p.second; if (F->hasLocalLinkage()) continue; unsigned may = N.may;
        for (int f = 0; f < NF; f++) if ((CSV >> f & 1) && !N.opaque && !(N.exit[f] & ~(Ev(f) | R))) may &= ~(1u << f);
        o << F->getName() << " " << format_hex_no_prefix(N.useCall | SPB, 1) << " " << format_hex_no_prefix(may, 1) << " " << format_hex_no_prefix(LOST, 1) << "\n"; }  // an import: LOST as through a pointer
}

static bool run(Module &M, int mode, MDNode *scopes) {
    if (auto *e = getenv("X87_REGS_EXT")) { std::ifstream f(e); std::string n; Ext x; while (f >> n >> std::hex >> x.use >> x.may >> x.must) { auto r = ext.emplace(n, x); if (!r.second) { auto &o = r.first->second; o.use |= x.use; o.may |= x.may; o.must &= x.must; } } }
    std::vector<Function *> fs; std::map<Function *, std::set<Function *>> callers; long nop = 0;
    for (auto &F : M) if (is_guest(F)) fs.push_back(&F);
    for (Function *F : fs) {
        Info &N = info[F]; N.opaque = opaque(*F) || F->isVarArg();
        N.taken = !F->hasLocalLinkage();
        for (User *u : F->users()) { auto *c = dyn_cast<CallInst>(u); if (!c || c->getCalledOperand() != F || is_contained(c->args(), F)) N.taken = true; }
        if (N.opaque) { nop++; N.useCall = N.useTail = N.may = ALL; N.must = 0; N.done = true; for (int f = 0; f < NF; f++) N.exit[f] = Ev(f); N.live = ALL; }
        for (auto &I : instructions(*F)) if (auto *c = dyn_cast<CallInst>(&I)) { auto *g = c->getCalledFunction(); if (g && g->isIntrinsic()) continue; Site s; classify(c, F->getArg(0), s); sites[c] = s; if (s.g) callers[s.g].insert(F); }
    }
    auto solve = [&](auto fn) { std::vector<Function *> todo(fs.rbegin(), fs.rend()); std::set<Function *> in(fs.begin(), fs.end());
        while (!todo.empty()) { Function *F = todo.back(); todo.pop_back(); in.erase(F); if (info[F].opaque) continue; if (fn(F)) for (Function *c : callers[F]) if (in.insert(c).second) todo.push_back(c); } };
    solve([&](Function *F) { return forward(*F, nullptr); });
    // A function never seen to return (an error exit, a server loop): say nothing about it.
    long never = 0; for (Function *F : fs) if (!info[F].done) { never++; Info &N = info[F]; N.opaque = true; N.useCall = N.useTail = N.may = ALL; N.must = 0; N.live = ALL; for (int f = 0; f < NF; f++) N.exit[f] = Ev(f); }
    solve([&](Function *F) { return forward(*F, nullptr); });
    solve([&](Function *F) { Info &N = info[F]; unsigned c = backward(*F, false, 0, nullptr), t = backward(*F, true, 0, nullptr); bool ch = c != N.useCall || t != N.useTail; N.useCall |= c; N.useTail |= t; return ch; });
    if (auto *o = getenv("X87_REGS_SUMMARY")) save(o);
    if (getenv("X87_REGS_LOG")) for (auto &u : unknown) errs() << "unknown " << u.second << " " << u.first << "\n";
    for (Function *F : fs) if (info[F].taken) info[F].live |= ABI_OUT; else info[F].live |= SPB;
    for (bool ch = true; ch;) {  // live: callers to callees
        ch = false;
        for (Function *F : fs) { if (info[F].opaque) { for (auto &I : instructions(*F)) if (auto it = sites.find(&I); it != sites.end() && it->second.g) { auto &l = info[it->second.g].live; if (l != ALL) l = ALL, ch = true; } continue; }
            std::map<Instruction *, unsigned> after; backward(*F, true, info[F].live, &after);
            for (auto &p : after) { Site &s = sites[p.first]; if (!s.g) continue; unsigned l = s.tail ? info[F].live : p.second; auto &o = info[s.g].live; if ((o | l) != o) o |= l, ch = true; } }
    }
    long notkept = 0, in_regs = 0;
    for (Function *F : fs) { Info &N = info[F]; if (N.opaque) continue; bool bad = false; for (int f = 0; f < NF; f++) if ((CSV >> f & 1) && (N.exit[f] & ~(Ev(f) | R))) bad = true;
        unsigned u = N.useCall & ~ABI_IN & ~(1u << FL);
        if (bad && N.taken) notkept++; if (u && N.taken) in_regs++;
        if (getenv("X87_REGS_LOG") && N.taken && (bad || u)) { errs() << F->getName() << (bad ? " changes" : ""); for (int f = 0; f < NF; f++) if ((CSV >> f & 1) && (N.exit[f] & ~(Ev(f) | R))) errs() << " " << NAME[f] << (N.exit[f] & P ? "(pop)" : ""); if (u) errs() << " reads"; for (int f = 0; f < NF; f++) if (u >> f & 1) errs() << " " << NAME[f]; errs() << "\n"; } }
    if (getenv("X87_REGS_DUMP")) for (Function *F : fs) { Info &N = info[F]; auto mask = [&](unsigned m) { std::string t; for (int f = 0; f < NF; f++) if (m >> f & 1) t += std::string(" ") + NAME[f]; return t; };
        errs() << "fn " << F->getName() << (N.taken ? " taken" : "") << (N.opaque ? " opaque" : "") << " use[" << mask(N.useCall) << " ] tail[" << mask(N.useTail) << " ] may[" << mask(N.may) << " ] must[" << mask(N.must) << " ] live[" << mask(N.live) << " ] exit";
        for (int f : {EBX, EBP, ESI, EDI}) { errs() << " " << NAME[f] << "="; uint16_t k = N.exit[f]; if (k & Ev(f)) errs() << "E"; if (k & R) errs() << "R"; if (k & P) errs() << "P"; if (k & S) errs() << "S"; if (k & O) errs() << "O"; if (k & Q) errs() << "Q"; if (k & B) errs() << "B"; } errs() << "\n"; }
    for (Function *F : fs) { if (info[F].opaque) continue; std::map<BasicBlock *, Flow> kin; forward(*F, &kin); rewrite(*F, mode, scopes, kin); }
    outs() << "regs: functions " << fs.size() << " opaque " << nop << " never return " << never << " taken: changing saved " << notkept << " reading others " << in_regs << "; flushes " << nflush << " left out " << nskip << " reloads " << nreload << " kept " << nkeep << " restores left out " << nrestore << ", ";
    K.clear(); sites.clear(); return true;
}
}  // namespace gs
