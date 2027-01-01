#include <fstream>
#include <set>
// x87opt <in.ll|bc> <out.bc>: makes the recompiled code cheaper without changing what it computes.
//   1. merge: llasm makes a function of every basic block, chained by musttail calls. The blocks only one
//      entry leads to become basic blocks of that entry, so loops are loops again.
//   2. x87: the helper calls become plain double arithmetic; the register stack lives in SSA values and is
//      written back to the guest cpu only where other code can see it (calls and exits).
//   3. alias: the guest cpu is never reached through a guest pointer; saying so lets LLVM keep eax..edi
//      in real registers between guest stores.
//   0. calls: a guest call is "push the address of the next block, jump", a guest ret "pop, jump". A call
//      becomes a host call that pushes nat_guest_return (it only returns) and goes on with the next block; a
//      ret to nat_guest_return is a host return. Jumps out of several frames (C++ catch, longjmp) come back
//      with esp far above the call's slot: such a return is passed on to the host frame it belongs to.
// Env for debugging: X87_NOCALL, X87_NOMERGE, X87_NOFP, X87_NOALIAS =1; X87_RANGE=lo-hi (function numbers done by 2).
// X87_PROF=1: marks for the console profiler (BL_PROF=1).
#include "llvm/Analysis/ConstantFolding.h"
#include "llvm/Bitcode/BitcodeWriter.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/MDBuilder.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Verifier.h"
#include "llvm/IRReader/IRReader.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/BasicBlockUtils.h"
#include "llvm/Transforms/Utils/PromoteMemToReg.h"
#include "llvm/Transforms/Utils/Cloning.h"
#include "llvm/IR/Dominators.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/PostOrderIterator.h"
#include <map>
#include <set>
using namespace llvm;

static Type *I32, *F64, *F32, *I8;
static StructType *Cpu;
enum { TOP = 9, SW = 10, CW = 11, ST = 12, RES = 13 };
static std::map<std::string, int> generic;  // helpers still called
static long n_inline, n_merged, n_roots, n_syncs, n_tri;

static CallInst *tail_call(BasicBlock &b) { return b.getTerminatingMustTailCall(); }

// ---- 0. calls -------------------------------------------------------------------------------
static long n_calls, n_rets, n_args;
static DataLayout DL0("e-p:32:32-f64:32:64-n32");
static bool is_esp(Value *p, Value *cpu) {
    auto *g = dyn_cast<GEPOperator>(p); if (!g || g->getPointerOperand() != cpu) return false;
    APInt off(32, 0); return g->accumulateConstantOffset(DL0, off) && off == 16;
}
static std::pair<Value *, int64_t> offset(Value *v) {
    int64_t o = 0;
    while (auto *b = dyn_cast<BinaryOperator>(v)) {
        auto *c = dyn_cast<ConstantInt>(b->getOperand(1)); if (!c) break;
        if (b->getOpcode() == Instruction::Add) o += c->getSExtValue(); else if (b->getOpcode() == Instruction::Sub) o -= c->getSExtValue(); else break;
        v = b->getOperand(0);
    }
    return {v, o};
}
static void calls(Module &M) {
    LLVMContext &C = M.getContext(); auto *P = PointerType::get(C, 0);
    auto *stub = cast<Function>(M.getOrInsertFunction("nat_guest_return", FunctionType::get(Type::getVoidTy(C), {P}, false)).getCallee());
    Constant *stub_i = ConstantExpr::getPtrToInt(stub, I32);
    std::set<Function *> twice;  // setjmp returns again: its caller stays as it is
    for (auto &F : M) if (F.getName().contains("setjmp")) twice.insert(&F);
    for (auto &F : M) for (auto &b : F) if (auto *t = tail_call(b); t && t->getCalledFunction() && t->getCalledFunction()->getName().contains("setjmp")) twice.insert(&F);
    std::vector<CallInst *> ts;
    for (auto &F : M) if (!F.isDeclaration() && F.arg_size() == 1) for (auto &b : F) if (auto *t = tail_call(b); t && t->arg_size() == 1 && t->getArgOperand(0) == F.getArg(0)) ts.push_back(t);
    MDNode *rare = MDBuilder(C).createBranchWeights(1, 4000), *often = MDBuilder(C).createBranchWeights(200, 1);
    for (CallInst *t : ts) {
        Function &F = *t->getFunction(); Value *cpu = F.getArg(0); BasicBlock *b = t->getParent();
        Value *esp = nullptr; StoreInst *push = nullptr, *guest = nullptr; bool lost = false;
        for (Instruction *i = t->getPrevNode(); i; i = i->getPrevNode()) {
            if (isa<CallInst>(i)) { if (!esp) lost = true; break; }
            if (auto *l = dyn_cast<LoadInst>(i); l && !esp && is_esp(l->getPointerOperand(), cpu)) esp = l;
            auto *st = dyn_cast<StoreInst>(i); if (!st) continue;
            if (is_esp(st->getPointerOperand(), cpu)) { if (!esp) esp = st->getValueOperand(); }
            else if (!isa<GEPOperator>(st->getPointerOperand()) && !guest) guest = st;
            if (esp && guest) break;
        }
        if (lost || !esp) continue;
        auto top = offset(esp);
        Function *next = nullptr;
        if (guest) if (auto *ip = dyn_cast<IntToPtrInst>(guest->getPointerOperand()); ip && offset(ip->getOperand(0)) == top)
            if (auto *ce = dyn_cast<ConstantExpr>(guest->getValueOperand()); ce && ce->getOpcode() == Instruction::PtrToInt) next = dyn_cast<Function>(ce->getOperand(0));
        // The return address is the block right after the call. Anything else is an argument: `push offset f; jmp tail`.
        auto after = std::next(F.getIterator());
        if (after != M.end() && after->getName() == ("c_" + F.getName()).str()) ++after;  // a named proc's C entry
        if (next && next != stub && (after == M.end() || &*after != next)) { n_args++; if (getenv("X87_DEBUG")) errs() << "not a call: " << F.getName() << " pushes " << next->getName() << "\n"; next = nullptr; }
        Value *callee = t->getCalledOperand(); auto *direct = dyn_cast<Function>(callee);
        if (next && next != stub && next != callee && !(direct && twice.count(direct)) && next->arg_size() == 1) {
            guest->setOperand(0, stub_i);
            Instruction *ret = b->getTerminator(); IRBuilder<> B(ret);
            t->setTailCallKind(CallInst::TCK_None);
            Value *e2 = B.CreateLoad(I32, B.CreateStructGEP(Cpu, cpu, 4));
            Value *far = B.CreateICmpSGT(B.CreateSub(e2, esp), B.getInt32(516));
            auto *go = BasicBlock::Create(C, "next", &F), *up = BasicBlock::Create(C, "up", &F);
            B.CreateCondBr(far, up, go, rare); ret->eraseFromParent();
            B.SetInsertPoint(up); B.CreateRetVoid();
            B.SetInsertPoint(go); auto *n = B.CreateCall(next, {cpu}); n->setCallingConv(next->getCallingConv()); n->setTailCallKind(CallInst::TCK_MustTail); B.CreateRetVoid();
            n_calls++; continue;
        }
        if (auto *ip = dyn_cast<IntToPtrInst>(callee)) if (auto *l = dyn_cast<LoadInst>(ip->getOperand(0))) if (auto *lp = dyn_cast<IntToPtrInst>(l->getPointerOperand())) {
            auto a = offset(lp->getOperand(0)); if (a.first != top.first || top.second < a.second + 4) continue;
            auto *out = BasicBlock::Create(C, "out", &F), *jmp = b->splitBasicBlock(t->getIterator(), "jmp");
            b->getTerminator()->eraseFromParent(); IRBuilder<> B(b);
            B.CreateCondBr(B.CreateICmpEQ(l, stub_i), out, jmp, often); B.SetInsertPoint(out); B.CreateRetVoid(); n_rets++;
        }
    }
}

// ---- 1. merge -------------------------------------------------------------------------------
static void merge(Module &M) {
    std::vector<Function *> fs; DenseMap<Function *, int> id;
    for (auto &F : M) if (!F.isDeclaration()) { id[&F] = fs.size(); fs.push_back(&F); }
    int n = fs.size();
    std::vector<std::vector<int>> succ(n), pred(n); std::vector<char> root(n);
    for (int i = 0; i < n; i++) {
        Function *F = fs[i]; F->removeDeadConstantUsers();
        root[i] = !F->hasLocalLinkage() || F->arg_size() != 1 || F->isVarArg();
        for (User *u : F->users()) {
            auto *c = dyn_cast<CallInst>(u);
            if (c && c->isMustTailCall() && c->getCalledOperand() == F && !is_contained(c->args(), F)) {
                Function *G = c->getFunction();
                if (G->arg_size() == 1 && c->getArgOperand(0) == G->getArg(0)) { succ[id[G]].push_back(i); pred[i].push_back(id[G]); continue; }
            }
            root[i] = 1;
        }
    }
    // owner = the root that dominates a block with no other root between: by fixpoint, blocks with
    // two owners become roots.
    std::vector<int> own(n, -1);
    for (;;) {
        std::fill(own.begin(), own.end(), -1);
        std::vector<int> todo; bool changed = false;
        for (int i = 0; i < n; i++) if (root[i]) own[i] = i, todo.push_back(i);
        while (!todo.empty()) {
            int a = todo.back(); todo.pop_back();
            for (int b : succ[a]) {
                if (root[b]) continue;
                if (own[b] == -1) own[b] = own[a], todo.push_back(b);
                else if (own[b] != own[a]) root[b] = 1, changed = true;
            }
        }
        if (!changed) break;
    }
    // Reached from no root: dead code.
    for (int i = 0; i < n; i++) if (own[i] < 0) fs[i]->dropAllReferences();
    for (int i = 0; i < n; i++) if (own[i] < 0) { fs[i]->eraseFromParent(); fs[i] = nullptr; }
    for (int i = 0; i < n; i++) if (!root[i] && own[i] >= 0) llvm::erase_if(pred[i], [&](int p) { return own[p] < 0; });
    std::vector<BasicBlock *> entry(n);
    for (int i = 0; i < n; i++) if (fs[i]) entry[i] = &fs[i]->getEntryBlock();
    // A root something jumps back to needs an entry block without predecessors.
    for (int i = 0; i < n; i++) if (root[i]) {
        n_roots++;
        bool back = false; for (int p : pred[i]) back |= own[p] == i;
        if (back) { auto *e = BasicBlock::Create(M.getContext(), "start", fs[i], entry[i]); UncondBrInst::Create(entry[i], e); }
    }
    for (int i = 0; i < n; i++) if (!root[i] && own[i] >= 0) {
        Function *R = fs[own[i]];
        fs[i]->getArg(0)->replaceAllUsesWith(R->getArg(0));
        R->splice(R->end(), fs[i]); n_merged++;
    }
    for (int i = 0; i < n; i++) if (fs[i]) {
        for (User *u : make_early_inc_range(fs[i]->users())) {
            auto *c = dyn_cast<CallInst>(u); if (!c || !c->isMustTailCall() || c->getCalledOperand() != fs[i]) continue;
            Function *G = c->getFunction();
            if (G != fs[own[i]]) continue;
            BasicBlock *b = c->getParent();
            b->getTerminator()->eraseFromParent(); c->eraseFromParent(); UncondBrInst::Create(entry[i], b);
        }
        if (!root[i] && own[i] >= 0) { assert(fs[i]->use_empty()); fs[i]->eraseFromParent(); }
    }
}

// ---- 2. x87 ---------------------------------------------------------------------------------
struct State {
    int k = 0; bool top = false, swv = false, swd = false; unsigned valid = 0, dirty = 0;
    bool operator==(const State &o) const { return k == o.k && top == o.top && swv == o.swv && swd == o.swd && valid == o.valid && dirty == o.dirty; }
};

struct X87 {
    Function &F; Value *cpu; State s; bool emit = false; IRBuilder<> B;
    AllocaInst *slot[8] = {}, *base = nullptr, *sw = nullptr;
    std::set<Value *> cpuptr;  // i32 addresses inside the cpu struct
    X87(Function &f) : F(f), cpu(f.getArg(0)), B(f.getContext()) {}
    Value *field(int i) { return B.CreateStructGEP(Cpu, cpu, i); }
    Value *mem(int j) {
        Value *i = B.CreateAnd(B.CreateAdd(B.CreateLoad(I32, base), B.getInt32(j)), B.getInt32(7));
        return B.CreateInBoundsGEP(Cpu, cpu, {B.getInt32(0), B.getInt32(ST), i});
    }
    Value *get(int i) {
        int j = (s.k + i) & 7;
        if (!(s.valid >> j & 1)) { if (emit) B.CreateStore(B.CreateLoad(F64, mem(j)), slot[j]); s.valid |= 1 << j; }
        return emit ? B.CreateLoad(F64, slot[j]) : nullptr;
    }
    void set(int i, Value *v) { int j = (s.k + i) & 7; if (emit) B.CreateStore(v, slot[j]); s.valid |= 1 << j; s.dirty |= 1 << j; }
    void push(Value *v) { s.k = (s.k + 7) & 7; s.top = true; set(0, v); }
    void pop() { s.valid &= ~(1 << s.k); s.dirty &= ~(1 << s.k); s.k = (s.k + 1) & 7; s.top = true; }
    void flush() {
        if (emit) {
            for (int j = 0; j < 8; j++) if (s.dirty >> j & 1) B.CreateStore(B.CreateLoad(F64, slot[j]), mem(j));
            if (s.top) B.CreateStore(B.CreateAnd(B.CreateAdd(B.CreateLoad(I32, base), B.getInt32(s.k)), B.getInt32(7)), field(TOP));
            if (s.swd) B.CreateStore(B.CreateLoad(I32, sw), field(SW));
        }
        s.dirty = 0; s.top = s.swd = false;
    }
    void reload() {
        s = State();
        if (!emit) return;
        // SR and bl_special mask every push, pop and environment restore to three bits.
        // This lets LLVM remove the redundant TOP load/mask/store on balanced paths,
        // while keeping the write-back after a helper changes the stack depth.
        auto *top = B.CreateLoad(I32, field(TOP));
        if (!getenv("X87_NOTOPRANGE"))
            top->setMetadata(LLVMContext::MD_range, MDBuilder(F.getContext()).createRange(B.getInt32(0), B.getInt32(8)));
        B.CreateStore(top, base);
    }
    void cmp(Value *a, Value *b) {
        if (emit) B.CreateStore(B.CreateSelect(B.CreateFCmpOLT(a, b), B.getInt32(0x100), B.CreateSelect(B.CreateFCmpOEQ(a, b), B.getInt32(0x4000), B.getInt32(0))), sw);
        s.swv = s.swd = true;
    }
    // Uses of the address fst/fstp double return: the two halves, read at once.
    bool halves(CallInst *c, std::vector<std::pair<LoadInst *, int>> &out) {
        for (User *u : c->users()) {
            int off = 0; Value *v = cast<Value>(u);
            std::vector<Value *> ps;
            if (auto *a = dyn_cast<BinaryOperator>(u); a && a->getOpcode() == Instruction::Add && isa<ConstantInt>(a->getOperand(1))) {
                off = cast<ConstantInt>(a->getOperand(1))->getSExtValue(); for (User *w : a->users()) ps.push_back(w);
            } else ps.push_back(v);
            for (Value *p : ps) {
                auto *ip = dyn_cast<IntToPtrInst>(p); if (!ip || off != 0 && off != 4) return false;
                for (User *w : ip->users()) {
                    auto *l = dyn_cast<LoadInst>(w); if (!l || l->getType() != I32 || l->getParent() != c->getParent()) return false;
                    out.push_back({l, off});
                }
            }
        }
        return true;
    }
    static bool is_helper(CallInst *c, StringRef &n) {
        auto *f = c->getCalledFunction(); if (!f || !f->isDeclaration()) return false;
        n = f->getName();
        if (n == "bl_x87_fsincos" && c->arg_size() == 1 && c->getType()->isVoidTy() &&
            c->getArgOperand(0) == c->getFunction()->getArg(0) && getenv("X87_SINCOS")) {
            unsigned pops = 0;
            for (Instruction *i = c->getNextNode(); i && pops < 2; i = i->getNextNode()) {
                auto *call = dyn_cast<CallBase>(i);
                if (!call) continue;
                auto *fn = call->getCalledFunction();
                if (!isa<CallInst>(call) || !fn || !fn->isDeclaration() ||
                    fn->getName() != "x87_fstp_float" || call->arg_size() != 1 ||
                    call->getArgOperand(0) != c->getArgOperand(0) || call->isMustTailCall()) return false;
                ++pops;
            }
            if (pops != 2) return false;
            for (auto name : {"sin", "cos"}) {
                auto *sym = f->getParent()->getNamedValue(name);
                if (sym && (!isa<Function>(sym) || !cast<Function>(sym)->isDeclaration() ||
                            cast<Function>(sym)->getFunctionType() != FunctionType::get(F64, {F64}, false) ||
                            cast<Function>(sym)->getCallingConv() != CallingConv::C)) return false;
            }
            return true;
        }
        return n.consume_front("x87_");
    }
    std::vector<CallInst *> dead;
    void op(CallInst *c, StringRef n) {
        LLVMContext &C = F.getContext();
        auto arg = [&](int i) { return c->getArgOperand(i + 1); };
        auto f32 = [&]() -> Value * { return emit ? B.CreateFPExt(B.CreateBitCast(arg(0), F32), F64) : nullptr; };
        auto i64 = [&]() -> Value * { return B.CreateOr(B.CreateZExt(arg(0), B.getInt64Ty()), B.CreateShl(B.CreateZExt(arg(1), B.getInt64Ty()), 32)); };
        auto f64 = [&]() -> Value * { return emit ? B.CreateBitCast(i64(), F64) : nullptr; };
        auto num = [&]() { return (int)cast<ConstantInt>(arg(0))->getZExtValue(); };
        auto ret = [&](Value *v) { if (emit && v) c->replaceAllUsesWith(v); };
        auto bin = [&](StringRef o, Value *a, Value *b) -> Value * {  // a o b
            if (!emit) return nullptr;
            if (o == "add") return B.CreateFAdd(a, b); if (o == "sub") return B.CreateFSub(a, b); if (o == "mul") return B.CreateFMul(a, b);
            if (o == "subr") return B.CreateFSub(b, a); if (o == "divr") return B.CreateFDiv(b, a); return B.CreateFDiv(a, b);
        };
        if (emit) B.SetInsertPoint(c);
        auto [o, t] = n.split('_');  // fadd, float
        bool done = true;
        bool stk = t == "st" || t == "to_st";
        if (stk && !isa<ConstantInt>(arg(0))) done = false;
        else if (n == "bl_x87_fsincos") {
            Value *angle = get(0);
            auto trig = [&](StringRef name) -> Value * {
                if (!emit) return nullptr;
                auto math = F.getParent()->getOrInsertFunction(name, F64, F64);
                return B.CreateCall(math, {angle});
            };
            set(0, trig("sin"));
            push(trig("cos"));
        }
        else if (n == "fld_float") push(f32());
        else if (n == "fld_double") push(f64());
        else if (n == "fld_st") { auto *v = get(num()); push(v); }
        else if (n == "fldz_void") push(emit ? ConstantFP::get(F64, 0.0) : nullptr);
        else if (n == "fld1_void") push(emit ? ConstantFP::get(F64, 1.0) : nullptr);
        else if (n == "fild_int32") push(emit ? B.CreateSIToFP(arg(0), F64) : nullptr);
        else if (n == "fild_int64") push(emit ? B.CreateSIToFP(i64(), F64) : nullptr);
        else if (n == "fst_float" || n == "fstp_float") {
            auto *v = get(0); ret(emit ? B.CreateBitCast(B.CreateFPTrunc(v, F32), I32) : nullptr); if (o == "fstp") pop();
        } else if (n == "fst_double" || n == "fstp_double") {
            auto *v = get(0);
            if (emit) {
                std::vector<std::pair<LoadInst *, int>> ls;
                Value *b = B.CreateBitCast(v, B.getInt64Ty());
                if (halves(c, ls)) {
                    Value *lo = B.CreateTrunc(b, I32), *hi = B.CreateTrunc(B.CreateLShr(b, 32), I32);
                    for (auto &l : ls) { l.first->replaceAllUsesWith(l.second ? hi : lo); l.first->eraseFromParent(); }
                    std::vector<Instruction *> us; for (User *u : c->users()) us.push_back(cast<Instruction>(u));
                    for (auto *u : us) { for (User *w : make_early_inc_range(u->users())) cast<Instruction>(w)->eraseFromParent(); u->eraseFromParent(); }
                } else {
                    B.CreateStore(b, field(RES)); Value *p = B.CreatePtrToInt(field(RES), I32); ret(p); cpuptr.insert(p);
                }
            }
            if (o == "fstp") pop();
        }
        else if (n == "fst_st") { int i = num(); auto *v = get(0); set(i, v); }
        else if (n == "fstp_st") { int i = num(); auto *v = get(0); set(i, v); pop(); }
        else if (n == "fxch_st") { int i = num(); auto *a = get(0), *b = get(i); set(0, b); set(i, a); }
        else if (n == "fabs_void") { auto *v = get(0); set(0, emit ? B.CreateUnaryIntrinsic(Intrinsic::fabs, v) : nullptr); }
        else if (n == "fchs_void") { auto *v = get(0); set(0, emit ? B.CreateFNeg(v) : nullptr); }
        else if (n == "fsqrt_void") { auto *v = get(0); set(0, emit ? B.CreateUnaryIntrinsic(Intrinsic::sqrt, v) : nullptr); }
        else if (n == "ftol_int32") { auto *v = get(0); ret(emit ? B.CreateFPToSI(v, I32) : nullptr); pop(); }
        else if (n == "fnstsw_void") {
            if (!s.swv) { if (emit) B.CreateStore(B.CreateLoad(I32, field(SW)), sw); s.swv = true; }
            if (emit) ret(B.CreateOr(B.CreateLoad(I32, sw), B.CreateShl(B.CreateAnd(B.CreateAdd(B.CreateLoad(I32, base), B.getInt32(s.k)), B.getInt32(7)), 11)));
            s.swd = false;  // read once by the compiler that wrote it
        }
        else if (n == "fnstcw_void") { if (emit) ret(B.CreateLoad(I32, field(CW))); }
        else if (n == "fldcw_uint16") { if (emit) B.CreateStore(B.CreateAnd(arg(0), 0xffff), field(CW)); }
        else if (n == "fcom_float" || n == "fcomp_float") { auto *v = get(0); cmp(v, f32()); if (o == "fcomp") pop(); }
        else if (n == "fcom_double" || n == "fcomp_double") { auto *v = get(0); cmp(v, f64()); if (o == "fcomp") pop(); }
        else if (n == "fucom_st" || n == "fucomp_st") { int i = num(); auto *a = get(0), *b = get(i); cmp(a, b); if (o == "fucomp") pop(); }
        else if (n == "fucompp_void") { auto *a = get(0), *b = get(1); cmp(a, b); pop(); pop(); }
        else {
            StringRef q = o; bool integer = q.consume_front("fi"); if (!integer) q.consume_front("f");
            StringRef r = q; bool p = t == "st" && r.consume_back("p");
            static const std::set<StringRef> ar = {"add", "sub", "subr", "mul", "div", "divr"};
            if (!ar.count(r)) done = false;
            else if (t == "float") { auto *a = get(0); set(0, bin(r, a, f32())); }
            else if (t == "double") { auto *a = get(0); set(0, bin(r, a, f64())); }
            else if (integer && t == "int32") { auto *a = get(0); set(0, bin(r, a, emit ? B.CreateSIToFP(arg(0), F64) : nullptr)); }
            else if (t == "st" && !p) { auto *a = get(0), *b = get(num()); set(0, bin(r, a, b)); }
            else if (stk) { int i = num(); auto *a = get(i), *b = get(0); set(i, bin(r, a, b)); if (p) pop(); }  // ST(i) = ST(i) o ST0
            else done = false;
        }
        if (done) { if (emit) dead.push_back(c), n_inline++; return; }
        if (emit) generic[n.str()]++;
        flush(); if (emit) { B.SetInsertPoint(c->getNextNode()); n_syncs++; if (!c->getType()->isVoidTy()) cpuptr.insert(c); }
        reload();
    }
    void block(BasicBlock &b, bool sync_in, bool sync_out) {
        if (sync_in) { if (emit) B.SetInsertPoint(b.getFirstNonPHIIt()); reload(); }
        Instruction *stop = tail_call(b); if (!stop) stop = b.getTerminator();
        std::vector<Instruction *> is; for (auto &i : b) { if (&i == stop) break; if (isa<CallInst>(i)) is.push_back(&i); }
        for (Instruction *i : is) {
            auto *c = cast<CallInst>(i); StringRef n;
            if (is_helper(c, n)) { op(c, n); continue; }
            auto *f = c->getCalledFunction();
            if (f && (f->isIntrinsic() || f->getName().starts_with("x86_"))) { if (emit && c->getType() == I32) cpuptr.insert(c); continue; }  // integer helpers
            if (emit) { B.SetInsertPoint(c); n_syncs++; }
            flush(); if (emit) B.SetInsertPoint(c->getNextNode()); reload();
        }
        if (isa<CallInst>(stop) || isa<ReturnInst>(stop) || sync_out) { if (emit) B.SetInsertPoint(stop); flush(); }
    }
    void run() {
        bool any = false; StringRef n;
        for (auto &i : instructions(F)) if (auto *c = dyn_cast<CallInst>(&i)) any |= is_helper(c, n);
        if (!any) return;
        ReversePostOrderTraversal<Function *> rpo(&F);
        std::map<BasicBlock *, State> in, out; std::set<BasicBlock *> sync, seen;
        auto needs = [&](BasicBlock *b) { for (auto *t : successors(b)) if (sync.count(t)) return true; return false; };
        BasicBlock *en = &F.getEntryBlock();
        for (bool again = true; again;) {
            again = false; in.clear(); out.clear(); seen.clear();
            for (bool ch = true; ch && !again;) {
                ch = false;
                for (BasicBlock *b : rpo) {
                    State m; bool first = true;
                    if (b != en && !sync.count(b)) {
                        for (auto *p : predecessors(b)) {
                            if (!seen.count(p)) continue;
                            State &o = out[p];
                            if (first) { m = o; first = false; continue; }
                            if (m.k != o.k) { sync.insert(b); again = true; break; }
                            m.valid &= o.valid; m.dirty |= o.dirty; m.top |= o.top; m.swv &= o.swv; m.swd |= o.swd;
                        }
                        if (again || (m.dirty & ~m.valid) || (m.swd && !m.swv)) { sync.insert(b); again = true; break; }
                    }
                    s = m; block(*b, b == en || sync.count(b), needs(b));
                    if (!seen.count(b) || !(out[b] == s) || !(in[b] == m)) { ch = true; seen.insert(b); out[b] = s; in[b] = m; }
                }
            }
        }
        BasicBlock *ab = en; std::vector<AllocaInst *> al; B.SetInsertPoint(en, en->begin());
        for (auto &x : slot) al.push_back(x = B.CreateAlloca(F64));
        al.push_back(base = B.CreateAlloca(I32)); al.push_back(sw = B.CreateAlloca(I32));
        emit = true; std::vector<BasicBlock *> order(rpo.begin(), rpo.end());
        for (BasicBlock *b : order) {
            s = in[b];
            if (b == en) { B.SetInsertPoint(sw->getNextNode()); reload(); block(*b, false, needs(b)); }
            else block(*b, sync.count(b), needs(b));
        }
        for (auto *c : dead) { if (!c->use_empty()) c->replaceAllUsesWith(PoisonValue::get(c->getType())); c->eraseFromParent(); }
        EliminateUnreachableBlocks(F);
        DominatorTree DT(F); PromoteMemToReg(al, DT);
    }
};

// A value that depends only on one x87 comparison takes three values: less, equal, greater/unordered.
// fnstsw; test ah,5; jp and the parity arithmetic it stands for come down to one fcmp.
static void tristate(Function &F) {
    struct T { FCmpInst *lt, *eq; Constant *v[3]; };
    MapVector<Value *, T> m; const DataLayout &DL = F.getParent()->getDataLayout();
    ReversePostOrderTraversal<Function *> rpo(&F);
    std::vector<Instruction *> kill;
    for (BasicBlock *b : rpo) for (auto &I : *b) {
        if (I.getType()->isVectorTy()) continue;
        if (auto *c = dyn_cast<FCmpInst>(&I)) {
            auto k = [&](int v) { return ConstantInt::getBool(F.getContext(), v); };
            if (c->getPredicate() == FCmpInst::FCMP_OLT) m[c] = {c, nullptr, {k(1), k(0), k(0)}};
            else if (c->getPredicate() == FCmpInst::FCMP_OEQ) m[c] = {nullptr, c, {k(0), k(1), k(0)}};
            continue;
        }
        if (!isa<BinaryOperator>(I) && !isa<CastInst>(I) && !isa<ICmpInst>(I) && !isa<SelectInst>(I)) continue;
        T t{nullptr, nullptr, {}}; bool ok = true, any = false; FCmpInst *ref = nullptr;
        for (Value *o : I.operands()) {
            if (isa<Constant>(o)) continue;
            auto it = m.find(o); if (it == m.end()) { ok = false; break; }
            any = true; FCmpInst *r = it->second.lt ? it->second.lt : it->second.eq;
            if (ref && (ref->getOperand(0) != r->getOperand(0) || ref->getOperand(1) != r->getOperand(1))) { ok = false; break; }
            ref = ref ? ref : r; if (!t.lt) t.lt = it->second.lt; if (!t.eq) t.eq = it->second.eq;
        }
        if (!ok || !any) continue;
        for (int i = 0; i < 3 && ok; i++) {
            SmallVector<Constant *, 4> ops; for (Value *o : I.operands()) ops.push_back(isa<Constant>(o) ? cast<Constant>(o) : m[o].v[i]);
            Constant *r = isa<ICmpInst>(I) ? ConstantFoldCompareInstOperands(cast<ICmpInst>(I).getPredicate(), ops[0], ops[1], DL) : ConstantFoldInstOperands(&I, ops, DL);
            if (!r || !isa<ConstantInt>(r)) ok = false; t.v[i] = r;
        }
        if (ok) m[&I] = t;
    }
    for (auto &p : m) {
        auto *I = cast<Instruction>(p.first); T &t = p.second; if (isa<FCmpInst>(I)) continue;
        bool out = false;  // used by something outside the set
        for (User *u : I->users()) out |= !m.count(u);
        if (!out) continue;
        FCmpInst *r = t.lt ? t.lt : t.eq; IRBuilder<> B(I); Value *n;
        auto cond = [&](bool l, bool e, bool g) -> Value * {
            static const CmpInst::Predicate P[8] = {FCmpInst::FCMP_FALSE, FCmpInst::FCMP_OLT, FCmpInst::FCMP_OEQ, FCmpInst::FCMP_OLE,
                                                    FCmpInst::FCMP_UGT, FCmpInst::FCMP_UNE, FCmpInst::FCMP_UGE, FCmpInst::FCMP_TRUE};
            int k = l | e << 1 | g << 2; if (k == 0 || k == 7) return B.getInt1(k == 7);
            return B.CreateFCmp(P[k], r->getOperand(0), r->getOperand(1));
        };
        auto *a = t.v[0], *b = t.v[1], *c = t.v[2];
        if (a == b && b == c) n = a;
        else if (I->getType()->isIntegerTy(1)) n = cond(a->isOneValue(), b->isOneValue(), c->isOneValue());
        else if (a == b) n = B.CreateSelect(cond(1, 1, 0), a, c);
        else if (b == c) n = B.CreateSelect(cond(1, 0, 0), a, b);
        else if (a == c) n = B.CreateSelect(cond(0, 1, 0), b, a);
        else continue;
        I->replaceUsesWithIf(n, [&](Use &u) { return !m.count(u.getUser()); }); n_tri++;
    }
}

// ---- 3. alias -------------------------------------------------------------------------------
static bool in_cpu(Value *p, Value *cpu) { p = p->stripInBoundsOffsets(); while (auto *g = dyn_cast<GetElementPtrInst>(p)) p = g->getPointerOperand()->stripPointerCasts(); return p == cpu; }
static void alias(Function &F, MDNode *scopes, const std::set<Value *> &cpuptr) {
    Value *cpu = F.getArg(0);
    std::set<Value *> t(cpuptr.begin(), cpuptr.end());
    std::vector<Value *> todo(cpuptr.begin(), cpuptr.end());
    while (!todo.empty()) { auto *v = todo.back(); todo.pop_back(); for (User *u : v->users()) if (!isa<LoadInst>(u) && t.insert(u).second) todo.push_back(u); }
    for (auto &I : instructions(F)) {
        Value *p = getLoadStorePointerOperand(&I); if (!p) continue;
        if (t.count(p) || t.count(&I)) continue;
        I.setMetadata(in_cpu(p, cpu) ? LLVMContext::MD_alias_scope : LLVMContext::MD_noalias, scopes);
    }
}

static long zero_tails;

static int word_offset(Value *p, Value *cpu) {
    if (p == cpu) return 0;
    auto *g = dyn_cast<GEPOperator>(p);
    APInt off(32, 0);
    if (!g || g->getPointerOperand() != cpu || !g->accumulateConstantOffset(DL0, off)) return -1;
    return off.getZExtValue() < 32 && !(off.getZExtValue() & 3) ? int(off.getZExtValue()) : -1;
}

static bool rep_call(CallInst *c, Value *cpu, StringRef name) {
    auto *f = c->getCalledFunction();
    return f && f->isDeclaration() && f->getName() == name && c->arg_size() == 1 &&
           c->getArgOperand(0) == cpu && c->getType()->isVoidTy() &&
           !c->isMustTailCall() && !c->hasOperandBundles();
}

static bool aligned_tail(CallInst *tail, Value *cpu) {
    auto *s = dyn_cast_or_null<StoreInst>(tail->getPrevNode());
    if (!s || !s->isSimple() || word_offset(s->getPointerOperand(), cpu) != 4) return false;
    auto *mask = dyn_cast<BinaryOperator>(s->getValueOperand());
    if (!mask || mask->getType() != I32 || mask->getOpcode() != Instruction::And ||
        mask->getOperand(1) != ConstantInt::get(I32, 3)) return false;
    auto *load = dyn_cast<LoadInst>(mask->getOperand(0));
    if (!load || !load->isSimple() || load->getParent() != tail->getParent() ||
        word_offset(load->getPointerOperand(), cpu) != 0) return false;
    bool copied = false;
    for (auto *i = s->getPrevNode(); i; i = i->getPrevNode()) {
        if (auto *call = dyn_cast<CallInst>(i)) {
            if (copied || !rep_call(call, cpu, "x86_rep_movsd") || !call->comesBefore(load)) return false;
            copied = true;
        } else if (i->mayWriteToMemory()) {
            auto *write = dyn_cast<StoreInst>(i);
            if (!copied || !write || !write->isSimple() || write->getValueOperand()->getType() != I32)
                return false;
            int off = word_offset(write->getPointerOperand(), cpu);
            if (off < 0) return false;
            if (off) continue;
            auto *shift = dyn_cast<BinaryOperator>(write->getValueOperand());
            if (!shift || shift->getOpcode() != Instruction::Shl) return false;
            auto *bits = dyn_cast<ConstantInt>(shift->getOperand(1));
            return bits && bits->getZExtValue() >= 2 && bits->getZExtValue() < 32;
        }
    }
    return false;
}

static void fold_copy_tail(Function &F) {
    auto *cpu = F.getArg(0);
    for (auto &block : F) {
        for (auto it = block.begin(); it != block.end();) {
            auto *c = dyn_cast<CallInst>(&*it++);
            if (c && rep_call(c, cpu, "x86_rep_movsb") && aligned_tail(c, cpu)) {
                c->getPrevNode()->eraseFromParent();
                c->eraseFromParent();
                ++zero_tails;
            }
        }
    }
}

static bool nativeGate(Module &M, StringRef name, StringRef helper) {
    auto *F = M.getFunction(name);
    auto *stub = M.getFunction("nat_guest_return");
    if (!F || F->isDeclaration() || !stub || F->getCallingConv()!=CallingConv::Fast ||
        F->arg_size()!=1 || F->isVarArg() || !F->getReturnType()->isVoidTy() ||
        !F->getArg(0)->getType()->isPointerTy() || M.getFunction(helper)) {
        errs() << "unsupported fast path " << name << "\n";
        return false;
    }
    auto &C = M.getContext();
    auto *cpu = F->getArg(0);
    auto *original = &F->getEntryBlock();
    auto *entry = BasicBlock::Create(C, "native_gate", F, original);
    auto *check = BasicBlock::Create(C, "native_check", F, original);
    auto *done = BasicBlock::Create(C, "native_done", F, original);
    IRBuilder<> B(entry);
    auto *sp = B.CreateLoad(I32, B.CreateStructGEP(Cpu,cpu,4));
    auto *ret = B.CreateAlignedLoad(I32,B.CreateIntToPtr(sp,cpu->getType()),Align(1));
    B.CreateCondBr(B.CreateICmpEQ(ret,B.CreatePtrToInt(stub,I32)),check,original);
    B.SetInsertPoint(check);
    auto fn = M.getOrInsertFunction(helper, FunctionType::get(I32,{cpu->getType()},false));
    auto *taken = B.CreateCall(fn,{cpu});
    B.CreateCondBr(B.CreateICmpNE(taken,B.getInt32(0)),done,original);
    B.SetInsertPoint(done);
    B.CreateRetVoid();
    outs() << "native " << name << " through " << helper << ", ";
    return true;
}

static bool specializeHot(Module &M) {
    auto hot = [](Function *f) {
        return f && !f->isDeclaration() && f->getSection() == ".text.hot" &&
               f->getName().starts_with("loc_") && f->getCallingConv() == CallingConv::Fast &&
               f->getReturnType()->isVoidTy() && f->arg_size() == 1 &&
               f->getArg(0)->getType()->isPointerTy() && !f->isVarArg() &&
               !f->hasFnAttribute(Attribute::ReturnsTwice) && !f->hasFnAttribute(Attribute::OptimizeNone);
    };
    unsigned functions = 0, edges = 0, growth = 0;
    for (auto &F : M) {
        if (!hot(&F)) continue;
        ++functions;
        F.removeFnAttr(Attribute::OptimizeForSize);
        F.removeFnAttr(Attribute::MinSize);
        SmallVector<WeakTrackingVH, 8> sites;
        for (auto &I : instructions(F))
            if (auto *c = dyn_cast<CallInst>(&I); c && !c->isTailCall() && !c->hasOperandBundles() &&
                c->arg_size() == 1 && c->getArgOperand(0) == F.getArg(0) &&
                c->getCallingConv() == CallingConv::Fast && !c->isNoInline() &&
                c->getCalledFunction() != &F && hot(c->getCalledFunction()))
                sites.push_back(c);
        unsigned budget = 384;
        for (auto &site : sites) {
            auto *c = dyn_cast_or_null<CallInst>(site);
            if (!c) continue;
            Function *target = c->getCalledFunction();
            if (!hot(target) || target->hasFnAttribute(Attribute::NoInline)) continue;
            unsigned size = target->getInstructionCount();
            bool ranked = (F.getName() == "loc_200CC960" && target->getName() == "loc_200CE380") ||
                          (F.getName() == "loc_20030AA0" && target->getName() == "loc_200305E0");
            if (ranked ? size > 2304 : size > 128 || size > budget || growth + size > 32000) continue;
            InlineFunctionInfo info;
            if (!InlineFunction(*c, info).isSuccess()) continue;
            if (!ranked) budget -= size;
            else outs() << "fused " << F.getName() << "/" << target->getName() << ", ";
            growth += size;
            ++edges;
        }
    }
    outs() << "speed " << functions << ", fused calls " << edges << ", cloned IR " << growth << ", ";
    return functions != 0;
}

#include "guest_state.h"

int main(int argc, char **argv) {
    LLVMContext C; SMDiagnostic e; auto M = parseIRFile(argv[1], e, C);
    if (!M) { e.print(argv[0], errs()); return 1; }
    I32 = Type::getInt32Ty(C); F64 = Type::getDoubleTy(C); F32 = Type::getFloatTy(C); I8 = Type::getInt8Ty(C);
    Cpu = StructType::getTypeByName(C, "_cpu"); if (!Cpu) { errs() << "no %_cpu\n"; return 1; }
    auto on = [](const char *n) { return !getenv(n); };
    if (auto *opt = getenv("X87_COLD_TRAPS"); opt && StringRef(opt) == "1") {
        auto *trap = M->getFunction("bl_simd_trap");
        if (trap && trap->isDeclaration() && !trap->isVarArg() && trap->arg_size() == 2 &&
            trap->getReturnType()->isVoidTy() && trap->getArg(0)->getType()->isPointerTy() &&
            trap->getArg(1)->getType() == I32) {
            trap->addFnAttr(Attribute::NoReturn);
            trap->addFnAttr(Attribute::Cold);
        }
    }
    // llasm keeps registers in allocas in a block with a conditional call (rep movs, scas): promote them first, or calls()
    // does not see that such a block pushes a return address, and the call stays a jump out of the function.
    if (getenv("X87_REGS")) for (auto &F : *M) {
        if (F.isDeclaration()) continue;
        std::vector<AllocaInst *> al; for (auto &I : F.getEntryBlock()) if (auto *a = dyn_cast<AllocaInst>(&I); a && isAllocaPromotable(a)) al.push_back(a);
        if (!al.empty()) { DominatorTree DT(F); PromoteMemToReg(al, DT); }
    }
    if (on("X87_NOCALL")) calls(*M);
    if (on("X87_NOMERGE")) merge(*M);
    long lo = 0, hi = 1L << 40; if (auto *r = getenv("X87_RANGE")) sscanf(r, "%ld-%ld", &lo, &hi);
    MDBuilder mb(C); MDNode *dom = mb.createAnonymousAliasScopeDomain("cpu"), *sc = mb.createAnonymousAliasScope(dom, "cpu"), *scopes = MDNode::get(C, {sc});
    std::string er; { raw_string_ostream os(er); if (verifyModule(*M, &os)) { errs() << "merge: " << er.substr(0, 2000) << "\n"; return 1; } }
    FunctionAnalysisManager FA; LoopAnalysisManager LA; CGSCCAnalysisManager GA; ModuleAnalysisManager MA; PassBuilder pb;
    pb.registerModuleAnalyses(MA); pb.registerCGSCCAnalyses(GA); pb.registerFunctionAnalyses(FA); pb.registerLoopAnalyses(LA); pb.crossRegisterProxies(LA, FA, GA, MA);
    FunctionPassManager early; if (auto x = pb.parsePassPipeline(early, "sroa,early-cse<memssa>,instcombine<no-verify-fixpoint>,simplifycfg,gvn,instcombine<no-verify-fixpoint>")) { errs() << "passes\n"; return 1; }
    FunctionPassManager light; if (auto x = pb.parsePassPipeline(light, "mem2reg,instsimplify,early-cse,instsimplify,dce")) { errs() << "passes\n"; return 1; }
    const char *rep = getenv("X87_REP_TAIL");
    bool tails = rep && StringRef(rep) == "1";
    long num = 0;
    for (auto &F : *M) {
        if (F.isDeclaration() || F.arg_size() != 1 || !F.getArg(0)->getType()->isPointerTy()) continue;
        long k = num++;
        if (tails) fold_copy_tail(F);
        X87 x(F); if (on("X87_NOFP") && k >= lo && k < hi) x.run();
        else for (auto &I : instructions(F)) if (auto *c = dyn_cast<CallInst>(&I); c && c->getType() == I32) x.cpuptr.insert(c);
        if (getenv("X87_VERIFY") && verifyFunction(F, &errs())) { errs() << F.getName() << "\n"; return 1; }
        if (on("X87_NOALIAS")) alias(F, scopes, x.cpuptr);
        if (getenv("X87_REGS")) {
            std::vector<AllocaInst *> late; for (auto &I : instructions(F)) if (auto *a = dyn_cast<AllocaInst>(&I); a && a->getParent() != &F.getEntryBlock() && isa<Constant>(a->getArraySize())) late.push_back(a);
            for (auto *a : late) a->moveBefore(F.getEntryBlock(), F.getEntryBlock().begin());  // blocks merged into F brought their own
            light.run(F, FA); FA.clear(F, F.getName()); continue; }
        early.run(F, FA);
        tristate(F); FA.clear(F, F.getName());
    }
    // X87_REGS=1: guest registers in SSA values across calls (guest_state.h). check, poison: test builds of it.
    if (auto *r = getenv("X87_REGS")) {
        StringRef m(r); if (m != "1" && m != "check" && m != "poison") { errs() << "unknown X87_REGS mode\n"; return 1; }
        if (auto *d = getenv("X87_REGS_IR")) if (auto *F = M->getFunction(d)) errs() << *F;
        gs::run(*M, m == "check" ? 1 : m == "poison" ? 2 : 0, scopes);
        { raw_string_ostream os(er); if (verifyModule(*M, &os)) { errs() << "regs: " << er.substr(0, 2000) << "\n"; return 1; } }
        for (auto &F : *M) if (gs::is_guest(F)) { early.run(F, FA); tristate(F); FA.clear(F, F.getName()); }
    }
    // X87_PROF: every function writes its address to the cpu's spare field (byte 112) on entry and after each
    // call; runtime/bl_prof.c samples it from another core.
    if (getenv("X87_PROF")) for (auto &F : *M) {
        if (F.isDeclaration() || F.arg_size() != 1 || !F.getArg(0)->getType()->isPointerTy()) continue;
        std::vector<Instruction *> at{&*F.getEntryBlock().getFirstInsertionPt()};
        for (auto &I : instructions(F)) if (auto *c = dyn_cast<CallInst>(&I); c && !c->isMustTailCall() && !isa<IntrinsicInst>(c) && c->arg_size() >= 1 && c->getArgOperand(0) == F.getArg(0)) at.push_back(I.getNextNode());
        for (auto *i : at) { IRBuilder<> B(i); B.CreateStore(B.CreatePtrToInt(&F, I32), B.CreateConstGEP1_32(I8, F.getArg(0), 112), true); }
    }
    // X87_COV=<module>: every function counts its calls in section "blcov" ({"module:name", count}); the stand's script
    // command "cov <file>" writes them. X87_HOT=<file>: the functions named there ("module:name") go to one section,
    // .text.hot, which the linker keeps together: the A9 has a 32 KB instruction cache and a TLB for 512 KB.
    if (auto *mod = getenv("X87_COV")) {
        auto *I64 = Type::getInt64Ty(C); auto *P = PointerType::get(C, 0); auto *ST = StructType::get(C, {P, I64});
        for (auto &F : *M) {
            if (F.isDeclaration() || F.arg_size() != 1 || !F.getArg(0)->getType()->isPointerTy()) continue;
            auto *str = ConstantDataArray::getString(C, std::string(mod) + ":" + F.getName().str());
            auto *nm = new GlobalVariable(*M, str->getType(), true, GlobalValue::PrivateLinkage, str);
            auto *g = new GlobalVariable(*M, ST, false, GlobalValue::PrivateLinkage, ConstantStruct::get(ST, {nm, ConstantInt::get(I64, 0)}), mod + std::string("_covcell"));
            g->setSection("blcov"); g->setAlignment(Align(16));
            IRBuilder<> B(&*F.getEntryBlock().getFirstInsertionPt()); auto *c = B.CreateStructGEP(ST, g, 1);
            B.CreateStore(B.CreateAdd(B.CreateLoad(I64, c, true), ConstantInt::get(I64, 1)), c, true);
        }
    }
    if (auto *hot = getenv("X87_HOT")) {
        std::set<std::string> h; std::ifstream f(hot); std::string l; std::string mod = getenv("X87_MOD") ? getenv("X87_MOD") : ""; long n = 0;
        while (std::getline(f, l)) if (l.compare(0, mod.size() + 1, mod + ":") == 0) h.insert(l.substr(mod.size() + 1));
        for (auto &F : *M) if (!F.isDeclaration() && h.count(F.getName().str())) F.setSection(".text.hot"), n++;
        outs() << "hot " << n << ", ";
    }
    if (auto *mode = getenv("X87_HOT_EDGES"); mode && StringRef(mode) == "1") {
        if (getenv("X87_NATIVE_GATE") || getenv("X87_PROF") || getenv("X87_COV") || !specializeHot(*M)) {
            errs() << "hot edges need a populated hot section without probes or native gates\n";
            return 1;
        }
    }
    if (const char *native = getenv("X87_NATIVE_GATE"); native && *native) {
        StringRef mode(native);
        if (mode == "particle") {
            if (!nativeGate(*M,"loc_200CE380","bl_particle_fast")) return 1;
        } else if (mode == "model") {
            if (!nativeGate(*M,"loc_2C002D90","bl_model_fast")) return 1;
        } else {
            errs() << "unknown X87_NATIVE_GATE mode\n"; return 1;
        }
    }
    { raw_string_ostream os(er); if (verifyModule(*M, &os)) { errs() << er.substr(0, 2000) << "\n"; return 1; } }
    std::error_code ec; raw_fd_ostream o(argv[2], ec); WriteBitcodeToFile(*M, o);
    if (tails) outs() << "zero REP tails " << zero_tails << ", ";
    outs() << "calls " << n_calls << ", pushed functions " << n_args << ", rets " << n_rets << ", functions " << num << ", blocks merged " << n_merged << "; x87 inline " << n_inline << ", comparisons " << n_tri << ", write-backs " << n_syncs << "; still called:";
    for (auto &g : generic) outs() << " " << g.first << "=" << g.second; outs() << "\n";
}
