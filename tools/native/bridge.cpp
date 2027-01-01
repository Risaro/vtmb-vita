// Turns the decompiled blocks of a game module (LLVM bitcode with the MSVC x86 ABI, see
// cc.sh) into native code that lives beside the recompiled module:
//   bridge <module> <bitcode dir> <tables file> <out.bc> <out.hooks>
// tables file: "sec <name> <va> <size>", "sym <name> <va>", "blk <va> <symbol>", "stub <va> <va>",
// "proc <va>" (a recompiled proc starts there), "deny <va>".
//
// Every native function takes the guest CPU first, then its own arguments. Function addresses
// in memory are always guest procs, so a call through a pointer, or to a function that is not
// native, pushes its arguments on the guest stack and runs the recompiled proc (out_*); a hooked
// proc jumps to its thunk (nat_thunk_*), which reads the arguments the way the x86 callee would.
// Pointers in memory are 32 bits wide and locals live on the guest stack, so the same code runs
// on the 64-bit PC stand.
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SHA256.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/GetElementPtrTypeIterator.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Mangler.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Verifier.h"
#include "llvm/IRReader/IRReader.h"
#include "llvm/Bitcode/BitcodeWriter.h"
#include "llvm/Linker/Linker.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/TargetParser/Triple.h"
#include "llvm/Transforms/Scalar/SROA.h"
#include "llvm/Transforms/Utils/Local.h"
using namespace llvm;
typedef uint32_t u32;

static std::string gmod;

// Optional experiment for the pinned server. The PE and both input blocks
// must match the inspected ABI. A stale input keeps the ordinary bridge.
static bool server_pair;
static bool matches_file(const std::string &path, StringRef expected) {
    auto buf = MemoryBuffer::getFile(path);
    return buf && toHex(SHA256::hash(arrayRefFromStringRef((*buf)->getBuffer())), true) == expected;
}

static bool server_inputs(const std::string &dir, const std::string &table) {
    const char *pe = getenv("BRIDGE_SERVER_PE");
    if (gmod != "vampire" || !pe || !*pe) return false;
    bool ok = matches_file(pe, "f8c61cccdf36351b7f9ba8c528419e484b38a31ab3d6a8b7b03dd3a0360a5d12") &&
        matches_file(table, "62c7fe9278feb8426c4a7893940bb851e8da16bbb635e9fbf8e1c5c3c29237e5") &&
        matches_file(dir + "/1003bad0.bc", "654d09de05613acfc73043379bc63092e34554044851f9d82bc8f26593e6825e") &&
        matches_file(dir + "/1003bdd0.bc", "7e2e1e527e2b9efb5fb6e39c1199a4ff8275941f481765328421c7aa2076f274");
    if (!ok) errs() << "Server experiment disabled: input mismatch\n";
    return ok;
}

struct Sec { std::string name; u32 va, size; };
static std::vector<Sec> secs;
static std::map<std::string, u32> sym;
static std::map<u32, std::string> blk;
static std::map<u32, u32> stub;
static std::map<u32, std::string> imp;  // IAT cell -> symbol
static std::map<u32, u32> impn;         // its stdcall argument bytes
static std::map<u32, int> live;         // registers a function reads: eax 1, ecx 2, edx 4 (regs.py)
static std::map<u32, u32> stk, pops;    // bytes of stack arguments it reads; its ret N
static std::map<u32, std::set<u32>> calls;  // what the original calls directly
static std::map<u32, std::set<u32>> leas;   // distances below the return address of the locals it takes the address of
static int laid, notlaid;
static std::set<u32> procs, deny, used, amb, bymem;
static std::map<std::string, int> why;

static std::string hex(u32 v) { char b[16]; snprintf(b, sizeof b, "%08X", v); return b; }
static u32 real_fn(u32 a) { for (int i = 0; i < 4; i++) { auto s = stub.find(a); if (s == stub.end()) break; a = s->second; } return a; }

struct Reject { std::string r; };
[[noreturn]] static void reject(const std::string &r) { throw Reject{r}; }

static std::string symname(const GlobalValue &g) {
    static Mangler m; SmallString<128> s; m.getNameWithPrefix(s, &g, false); return std::string(s);
}
static bool addr_of(const GlobalValue &g, u32 &a) { auto i = sym.find(symname(g)); if (i == sym.end()) return false; a = i->second; return true; }

static bool has_ptr(Type *t) {
    if (t->isPointerTy()) return true;
    for (Type *s : t->subtypes()) if (has_ptr(s)) return true;
    return false;
}

// Math the C library does natively; everything else of the CRT stays the game's own.
static const std::map<std::string, int> native_math = {{"_sqrt",1},{"_fabs",1},{"_sin",1},{"_cos",1},{"_tan",1},{"_atan",1},{"_atan2",2},
    {"_acos",1},{"_asin",1},{"_exp",1},{"_log",1},{"_floor",1},{"_ceil",1},{"_pow",2},{"_fmod",2}};

struct Lower {
    Module &M; const DataLayout DL; LLVMContext &C; IntegerType *I32; PointerType *P; StructType *Cpu;
    std::string tag; u32 va;
    std::map<Function *, Function *> nf;
    Lower(Module &m, std::string t) : M(m), DL(m.getDataLayout()), C(m.getContext()), tag(t), va(strtoul(t.c_str(), 0, 16)) {
        I32 = Type::getInt32Ty(C); P = PointerType::get(C, 0);
        Cpu = StructType::get(C, {I32,I32,I32,I32,I32,I32,I32,I32,I32,I32,I32,I32, ArrayType::get(Type::getDoubleTy(C), 8), Type::getInt64Ty(C)});
    }
    enum { EAX, ECX, EDX, EBX, ESP, TOP = 9, ST = 12 };
    Value *reg(IRBuilder<> &B, Value *cpu, int r) { return B.CreateConstInBoundsGEP1_32(B.getInt8Ty(), cpu, r * 4); }
    Value *get(IRBuilder<> &B, Value *cpu, int r) { return B.CreateAlignedLoad(I32, reg(B, cpu, r), Align(4)); }
    void set(IRBuilder<> &B, Value *cpu, int r, Value *v) { B.CreateAlignedStore(v, reg(B, cpu, r), Align(4)); }
    Value *slot(IRBuilder<> &B, Value *cpu, Value *top) {
        return B.CreateGEP(B.getInt8Ty(), cpu, B.CreateAdd(B.CreateShl(top, 3), B.getInt32(48)));
    }
    // An x86 slot or register as a narrow integer; a bool is any non-zero byte.
    static Value *narrow(IRBuilder<> &B, Value *v, Type *t) {
        if (t->isIntegerTy(1)) return B.CreateICmpNE(B.CreateTrunc(v, B.getInt8Ty()), B.getInt8(0));
        return B.CreateTruncOrBitCast(v, t);
    }
    Value *ptr(IRBuilder<> &B, Value *i) { return B.CreateIntToPtr(i, P); }

    Constant *guest_fn(u32 a) {  // the recompiled proc at a, as an address
        a = real_fn(a);
        if (!procs.count(a)) reject("address of a function with no proc");
        return cast<Constant>(M.getOrInsertFunction(gmod + "_fn_" + hex(a), FunctionType::get(Type::getVoidTy(C), {P}, false)).getCallee());
    }
    Constant *import(u32 cell) {  // the recompiler binds imports by name; the cells hold nothing
        auto i = imp.find(cell);
        if (i == imp.end() || i->second == "-") reject("import without a symbol");
        if (GlobalValue *g = M.getNamedValue(i->second)) return g;
        return cast<Constant>(M.getOrInsertFunction(i->second, FunctionType::get(Type::getVoidTy(C), {P}, false)).getCallee());
    }
    // A function's address as a value: the incremental linker's jump (stub), as every pointer in
    // the game is; saves find think functions by comparing it.
    Constant *guest_ptr(u32 a) {
        static std::map<u32, u32> rev; if (rev.empty() && !stub.empty()) for (auto &s : stub) rev[s.second] = s.first;
        if (!stub.count(a)) if (auto i = rev.find(a); i != rev.end()) a = i->second;
        if (!procs.count(a)) return guest_fn(a);
        return cast<Constant>(M.getOrInsertFunction(gmod + "_fn_" + hex(a), FunctionType::get(Type::getVoidTy(C), {P}, false)).getCallee());
    }
    Constant *guest_data(u32 a) {
        if (imp.count(a)) return cast<Constant>(M.getOrInsertGlobal("impcell_" + hex(a), Type::getInt8Ty(C)));  // see body()
        for (auto &s : secs)
            if (a >= s.va && a < s.va + s.size) {
                if (s.name == "text") return guest_ptr(a);  // a function declared as data
                Constant *g = M.getOrInsertGlobal(gmod + "_sec_" + s.name, Type::getInt8Ty(C));
                return a == s.va ? g : ConstantExpr::getGetElementPtr(Type::getInt8Ty(C), g, ConstantInt::get(I32, a - s.va));
            }
        reject("data outside the sections");
    }

    // The x86 argument slots of a signature.
    struct Arg { int regno; u32 off, size; bool byref; Type *ty; };
    struct Sig { std::vector<Arg> a; u32 stack = 0; bool pops = false, sret = false; int sret_i = -1; };
    Sig sig(FunctionType *ft, CallingConv::ID cc, const AttributeList &at, unsigned nargs, function_ref<Type *(unsigned)> tyof) {
        Sig s; int regs = 0;
        bool va = ft->isVarArg();
        if (cc != CallingConv::C && cc != CallingConv::X86_StdCall && cc != CallingConv::X86_ThisCall && cc != CallingConv::X86_FastCall) reject("calling convention");
        s.pops = cc != CallingConv::C && !va;
        for (unsigned i = 0; i < nargs; i++) {
            Type *t = tyof(i); Arg a{-1, 0, 0, false, t};
            Type *bt = nullptr;
            if (i < ft->getNumParams()) {
                if (at.hasParamAttr(i, Attribute::ByVal)) bt = at.getParamByValType(i);
                if (at.hasParamAttr(i, Attribute::InAlloca)) bt = at.getParamInAllocaType(i);
                if (at.hasParamAttr(i, Attribute::StructRet)) s.sret = true, s.sret_i = (int)i;
            }
            if (bt) { a.byref = true; a.size = (u32)DL.getTypeAllocSize(bt); a.ty = bt; }
            else {
                if (!t->isIntegerTy() && !t->isPointerTy() && !t->isFloatTy() && !t->isDoubleTy()) reject("argument type");
                a.size = (u32)DL.getTypeStoreSize(t);
                if (a.size > 8) reject("argument type");
                if (cc == CallingConv::X86_ThisCall && i == 0) a.regno = ECX;
                if (cc == CallingConv::X86_FastCall && at.hasParamAttr(i, Attribute::InReg)) a.regno = regs++ == 0 ? ECX : EDX;
            }
            if (a.regno < 0) { a.off = s.stack; s.stack += (a.size + 3) & ~3u; }
            s.a.push_back(a);
        }
        return s;
    }
    // The registers a declaration passes must cover the ones the code reads.
    static void check_regs(u32 a, const Sig &s, bool va = false) {
        if (auto k = stk.find(a); k != stk.end() && k->second > s.stack) reject("implicit stack argument");
        if (auto k = pops.find(a); !va && k != pops.end() && k->second != (s.pops ? s.stack : 0)) reject("another calling convention");
        auto i = live.find(a); if (i == live.end()) return;
        int m = i->second;
        for (auto &x : s.a) if (x.regno == ECX) m &= ~2; else if (x.regno == EDX) m &= ~4;
        if (m) reject("implicit register argument");
    }
    void check_ret(Type *t) {
        if (t->isVoidTy() || t->isPointerTy() || t->isFloatTy() || t->isDoubleTy()) return;
        if (t->isIntegerTy() && t->getIntegerBitWidth() <= 64) return;
        reject("return type");
    }

    // One helper per signature: runs the guest proc at an address.
    Function *out_fn(FunctionType *ft, CallingConv::ID cc, const AttributeList &at, std::vector<Type *> tys) {
        Sig s = sig(ft, cc, at, tys.size(), [&](unsigned i) { return tys[i]; });
        check_ret(ft->getReturnType());
        std::string key = "out_" + std::to_string(cc) + "_";
        raw_string_ostream os(key); ft->getReturnType()->print(os);
        for (auto &a : s.a) { os << "." ; if (a.byref) os << "b" << a.size; else a.ty->print(os); if (a.regno >= 0) os << "r" << a.regno; }
        if (s.sret) os << ".s";
        os.flush();
        if (Function *f = M.getFunction(key)) return f;
        std::vector<Type *> ps = {P, I32};
        for (auto t : tys) ps.push_back(t);
        Function *f = Function::Create(FunctionType::get(ft->getReturnType(), ps, false), GlobalValue::WeakODRLinkage, key, M);
        f->addFnAttr(Attribute::NoUnwind); f->addFnAttr(Attribute::NoInline); f->addFnAttr(Attribute::NullPointerIsValid);
        IRBuilder<> B(BasicBlock::Create(C, "", f));
        Value *cpu = f->getArg(0), *esp = get(B, cpu, ESP);
        Value *base = B.CreateSub(esp, B.getInt32(s.stack));
        for (unsigned i = 0; i < s.a.size(); i++) {
            auto &a = s.a[i]; Value *v = f->getArg(i + 2);
            if (a.byref) { B.CreateMemCpy(ptr(B, B.CreateAdd(base, B.getInt32(a.off))), Align(4), v, Align(1), a.size); continue; }
            if (v->getType()->isPointerTy()) v = B.CreatePtrToInt(v, I32);
            if (v->getType()->isIntegerTy() && v->getType()->getIntegerBitWidth() < 32) v = B.CreateZExt(v, I32);
            if (a.regno >= 0) { if (v->getType() != I32) v = B.CreateBitCast(v, I32); set(B, cpu, a.regno, v); }
            else B.CreateAlignedStore(v, ptr(B, B.CreateAdd(base, B.getInt32(a.off))), Align(4));
        }
        Value *sp = B.CreateSub(base, B.getInt32(4));
        // BRIDGE_CHECK=1: a call declared with other arguments than the callee pops, or one that loses a
        // register of the caller, is reported by nat_check (stand_check.c) with the native function's address.
        static const bool chk = getenv("BRIDGE_CHECK");
        Value *whr = chk ? B.CreateAlignedLoad(I32, M.getOrInsertGlobal("nat_where", I32), Align(4)) : nullptr;
        Value *sv[4]; const int sr[4] = {EBX, 5, 6, 7};
        if (chk) for (int i = 0; i < 4; i++) sv[i] = get(B, cpu, sr[i]);
        Function *back = cast<Function>(M.getOrInsertFunction("nat_guest_return", FunctionType::get(B.getVoidTy(), {P}, false)).getCallee());
        back->setCallingConv(CallingConv::Fast);
        B.CreateAlignedStore(B.CreatePtrToInt(back, I32), ptr(B, sp), Align(4));
        set(B, cpu, ESP, sp);
        CallInst *ci = B.CreateCall(FunctionType::get(B.getVoidTy(), {P}, false), ptr(B, f->getArg(1)), {cpu});
        ci->setCallingConv(CallingConv::Fast);
        if (chk) {
            Value *d = B.CreateXor(get(B, cpu, ESP), s.pops ? esp : base);
            for (int i = 0; i < 4; i++) d = B.CreateOr(d, B.CreateXor(get(B, cpu, sr[i]), sv[i]));
            B.CreateCall(M.getOrInsertFunction("nat_check", FunctionType::get(B.getVoidTy(), {I32, I32, I32, I32}, false)),
                         {d, whr, f->getArg(1), B.CreateSub(get(B, cpu, ESP), s.pops ? esp : base)});
        }
        set(B, cpu, ESP, esp);
        Type *rt = ft->getReturnType();
        if (rt->isVoidTy()) B.CreateRetVoid();
        else if (rt->isFloatTy() || rt->isDoubleTy()) {
            Value *top = get(B, cpu, TOP), *d = B.CreateAlignedLoad(B.getDoubleTy(), slot(B, cpu, top), Align(4));
            set(B, cpu, TOP, B.CreateAnd(B.CreateAdd(top, B.getInt32(1)), 7));
            B.CreateRet(rt->isFloatTy() ? B.CreateFPTrunc(d, rt) : d);
        } else {
            Value *v = get(B, cpu, EAX);
            if (rt->isPointerTy()) v = ptr(B, v);
            else if (rt->getIntegerBitWidth() > 32)
                v = B.CreateTrunc(B.CreateOr(B.CreateZExt(v, B.getInt64Ty()), B.CreateShl(B.CreateZExt(get(B, cpu, EDX), B.getInt64Ty()), 32)), rt);
            else v = narrow(B, v, rt);
            B.CreateRet(v);
        }
        return f;
    }

    // The guest side of a native function.
    void thunk(Function *nat, u32 a, FunctionType *ft, CallingConv::ID cc, const AttributeList &at) {
        Sig s = sig(ft, cc, at, ft->getNumParams(), [&](unsigned i) { return ft->getParamType(i); });
        check_ret(ft->getReturnType());
        FunctionType *pt = FunctionType::get(Type::getVoidTy(C), {P}, false);
        Function *f = Function::Create(pt, GlobalValue::ExternalLinkage, "nat_thunk_" + gmod + "_" + hex(a), M);
        f->setCallingConv(CallingConv::Fast); f->addFnAttr(Attribute::NoUnwind); f->addFnAttr(Attribute::NullPointerIsValid);
        IRBuilder<> B(BasicBlock::Create(C, "", f));
        Value *cpu = f->getArg(0), *esp = get(B, cpu, ESP);
        std::vector<Value *> av = {cpu}; Value *sr = nullptr;
        for (unsigned i = 0; i < s.a.size(); i++) {
            auto &x = s.a[i]; Value *v;
            if (x.byref) v = ptr(B, B.CreateAdd(esp, B.getInt32(4 + x.off)));
            else if (x.regno >= 0) { v = get(B, cpu, x.regno); if (x.ty->isPointerTy()) v = ptr(B, v); else if (x.ty->isIntegerTy()) v = narrow(B, v, x.ty); else v = B.CreateBitCast(v, x.ty); }
            else {
                Value *p = ptr(B, B.CreateAdd(esp, B.getInt32(4 + x.off)));
                if (x.ty->isPointerTy()) v = ptr(B, B.CreateAlignedLoad(I32, p, Align(4)));
                else if (x.ty->isIntegerTy() && x.ty->getIntegerBitWidth() < 32) v = narrow(B, B.CreateAlignedLoad(I32, p, Align(4)), x.ty);
                else v = B.CreateAlignedLoad(x.ty, p, Align(4));
            }
            if ((int)i == s.sret_i) sr = v;
            av.push_back(v);
        }
        Value *back = B.CreateAlignedLoad(I32, ptr(B, esp), Align(4));  // before the call: byval slots are the callee's
        Type *rt = ft->getReturnType();
        // VC6 knows which registers a callee leaves alone and keeps values in them across the call.
        Value *kc = get(B, cpu, ECX), *kd = get(B, cpu, EDX);
        Value *r = B.CreateCall(nat, av);
        set(B, cpu, ECX, kc); set(B, cpu, EDX, kd);
        if (sr) set(B, cpu, EAX, B.CreatePtrToInt(sr, I32));
        else if (rt->isFloatTy() || rt->isDoubleTy()) {
            Value *top = B.CreateAnd(B.CreateAdd(get(B, cpu, TOP), B.getInt32(7)), 7);
            set(B, cpu, TOP, top);
            B.CreateAlignedStore(rt->isFloatTy() ? B.CreateFPExt(r, B.getDoubleTy()) : r, slot(B, cpu, top), Align(4));
        } else if (rt->isPointerTy()) set(B, cpu, EAX, B.CreatePtrToInt(r, I32));
        else if (rt->isIntegerTy()) {
            Value *w = B.CreateZExt(r, B.getInt64Ty());
            set(B, cpu, EAX, B.CreateTrunc(w, I32));
            if (rt->getIntegerBitWidth() > 32) set(B, cpu, EDX, B.CreateTrunc(B.CreateLShr(w, 32), I32));
        }
        set(B, cpu, ESP, B.CreateAdd(esp, B.getInt32(4 + (s.pops ? s.stack : 0))));
        CallInst *ci = B.CreateCall(pt, ptr(B, back), {cpu});
        ci->setCallingConv(CallingConv::Fast); ci->setTailCallKind(CallInst::TCK_MustTail);
        B.CreateRetVoid();
    }

    static FunctionType *native_type(FunctionType *ft, PointerType *P) {
        std::vector<Type *> ps = {P}; ps.insert(ps.end(), ft->param_begin(), ft->param_end());
        return FunctionType::get(ft->getReturnType(), ps, false);
    }
    static std::string type_key(FunctionType *ft) { std::string s; raw_string_ostream o(s); ft->print(o); return o.str(); }

    // The guest lookup has an indirect tail jump at 101CDA1C. regs.py
    // conservatively sets stk to 1 MiB. Only the two cdecl call sites at
    // 1003BBB3 and 1003BEFC were audited. Keep the lookup itself in guest
    // code and leave the sentinel in place for every other caller.
    bool server_lookup(u32 a, const std::string &n, CallInst *ci, const Sig &s) {
        if (!server_pair || a != 0x101cd9e0 ||
            !((va == 0x1003bad0 && n == "?sub_101cd9e0@@YAPAUCPlrE@@H@Z") ||
              (va == 0x1003bdd0 && n == "?sub_101cd9e0@@YAPAXH@Z"))) return false;
        FunctionType *ft = ci->getFunctionType();
        return ci->getCallingConv() == CallingConv::C && !ft->isVarArg() &&
            ft->getReturnType()->isPointerTy() && ft->getNumParams() == 1 &&
            ft->getParamType(0)->isIntegerTy(32) && s.stack == 4 && !s.pops &&
            !s.sret && !s.a[0].byref && calls.at(va).count(0x1000ac8b) &&
            real_fn(0x1000ac8b) == a && stk.at(a) == (1u << 20) &&
            pops.at(a) == 0 && !live.count(a);
    }

    void call(CallInst *ci, Value *cpu) {
        IRBuilder<> B(ci);
        Value *cv = ci->getCalledOperand()->stripPointerCasts();
        if (isa<InlineAsm>(cv)) reject("inline asm");
        Function *cf = dyn_cast<Function>(cv);
        if (cf && (cf->isIntrinsic() || cf->getName() == "nat_ftol")) return;
        std::vector<Value *> args(ci->arg_begin(), ci->arg_end());
        FunctionType *ft = ci->getFunctionType();
        // Imports declared by hand through their cell: the @N of the real name must fit.
        if (auto *l = dyn_cast<LoadInst>(cv)) if (auto *g = dyn_cast<GlobalVariable>(l->getPointerOperand()->stripPointerCasts())) {
            u32 x;
            if (addr_of(*g, x) && impn.count(x)) {
                Sig s = sig(ft, ci->getCallingConv(), ci->getAttributes(), args.size(), [&](unsigned i) { return args[i]->getType(); });
                if (!s.pops || s.stack != impn[x]) reject("import with other arguments");
            }
        }
        auto finish = [&](Value *r) { if (!ci->getType()->isVoidTy()) ci->replaceAllUsesWith(r); ci->eraseFromParent(); };
        if (getenv("BRIDGE_CHECK")) B.CreateAlignedStore(B.getInt32(~va), M.getOrInsertGlobal("nat_where", I32), Align(4));
        bool mem = false;
        for (unsigned i = 0; i < ci->arg_size(); i++) mem |= ci->paramHasAttr(i, Attribute::ByVal) || ci->paramHasAttr(i, Attribute::InAlloca);
        u32 a = 0; Value *target = nullptr;
        if (cf && nf.count(cf)) {
            if (nf[cf]->getFunctionType() != native_type(ft, P)) reject("local call with another type");
            if (mem) {  // the callee owns its copy of a by-value argument: keep the caller's
                for (unsigned i = 0; i < ci->arg_size(); i++)
                    if (ci->paramHasAttr(i, Attribute::ByVal)) {
                        Type *t = ci->getParamByValType(i);
                        IRBuilder<> E(&*ci->getFunction()->getEntryBlock().begin());
                        AllocaInst *t2 = E.CreateAlloca(ArrayType::get(E.getInt8Ty(), DL.getTypeAllocSize(t)));
                        t2->setAlignment(Align(4)); extra.push_back(t2);
                        B.CreateMemCpy(t2, Align(4), args[i], Align(1), DL.getTypeAllocSize(t)); args[i] = t2;
                    }
            }
            args.insert(args.begin(), cpu);
            CallInst *n = B.CreateCall(nf[cf], args); return finish(n);
        }
        if (cf) {
            std::string n = symname(*cf);
            auto nm = native_math.find(n);
            if (nm != native_math.end() && ft->getReturnType()->isDoubleTy() && (int)args.size() == nm->second) {
                if (n == "_sqrt" || n == "_fabs") return finish(B.CreateUnaryIntrinsic(n == "_sqrt" ? Intrinsic::sqrt : Intrinsic::fabs, args[0]));
                std::vector<Type *> ps(args.size(), B.getDoubleTy());
                return finish(B.CreateCall(M.getOrInsertFunction("nat_m" + n, FunctionType::get(B.getDoubleTy(), ps, false)), args));
            }
            if (n.compare(0, 7, "_nat_x_") == 0) return finish(B.CreateCall(M.getOrInsertFunction(n.substr(1), ft), args));
            static const std::map<std::string, unsigned> str = {{"_strlen",1},{"_strcmp",2},{"_memcmp",3},{"_strcpy",2},{"_strcat",2}};
            auto sf = str.find(n);
            if (sf != str.end() && args.size() == sf->second && !ci->getType()->isVoidTy())
                return finish(B.CreateCall(M.getOrInsertFunction("nat_c" + n, ft), args));
            if (n == "??_U@YAPAXI@Z" && !sym.count(n)) n = "??2@YAPAXI@Z";
            if (n == "??_V@YAXPAX@Z" && !sym.count(n)) n = "??3@YAXPAX@Z";
            auto si = sym.find(n);
            if (si != sym.end()) {
                a = real_fn(si->second);
                Sig s = sig(ft, ci->getCallingConv(), ci->getAttributes(), args.size(), [&](unsigned i) { return args[i]->getType(); });
                bool guest_lookup = server_lookup(a, n, ci, s);
                if (!guest_lookup) check_regs(a, s, ft->isVarArg());
                if (!guest_lookup && !ft->isVarArg() && !mem && blk.count(a) && !deny.count(a) && procs.count(a)) {
                    // Maybe native: settled after every block is in (finish_calls).
                    FunctionType *nt = native_type(ft, P);
                    std::vector<Type *> tys; for (auto v : args) tys.push_back(v->getType());
                    Function *o = out_fn(ft, ci->getCallingConv(), ci->getAttributes(), tys);
                    FunctionCallee d = M.getOrInsertFunction("maybe_" + hex(a) + "|" + type_key(nt) + "|" + std::string(o->getName()), nt);
                    args.insert(args.begin(), cpu);
                    return finish(B.CreateCall(d, args));
                }
                target = B.CreatePtrToInt(guest_fn(a), I32);
            } else if (sym.count("__imp_" + n)) target = B.CreatePtrToInt(import(sym["__imp_" + n]), I32);
            else reject("unknown callee " + n);
        } else target = B.CreatePtrToInt(ci->getCalledOperand(), I32);
        std::vector<Type *> tys; for (auto v : args) tys.push_back(v->getType());
        for (unsigned i = ft->getNumParams(); i < args.size(); i++) if (ci->paramHasAttr(i, Attribute::ByVal)) reject("struct in ...");
        Function *o = out_fn(ft, ci->getCallingConv(), ci->getAttributes(), tys);
        args.insert(args.begin(), {cpu, target});
        finish(B.CreateCall(o, args));
    }

    std::vector<AllocaInst *> extra;
    // Folds a constant expression/global operand into guest addresses.
    std::map<Constant *, Constant *> cmap;
    Constant *cst(Constant *c) {
        if (isa<ConstantData>(c) || isa<BlockAddress>(c)) return c;
        auto it = cmap.find(c); if (it != cmap.end()) return it->second;
        Constant *r = c;
        if (auto *g = dyn_cast<GlobalValue>(c)) {
            u32 a;
            auto *gv = dyn_cast<GlobalVariable>(g);
            if (gv && gv->isThreadLocal()) reject("thread local");
            static std::set<std::string> isym; if (isym.empty()) for (auto &x : imp) isym.insert(x.second);
            if (isym.count(g->getName().str()) || g->getName() == "nat_where") r = c;
            else if (gv && (g->getName().starts_with(gmod + "_sec_") || g->getName().starts_with("impcell_"))) r = c;
            else if (g->getName().starts_with(gmod + "_fn_")) r = c;
            else if (addr_of(*g, a)) r = isa<Function>(g) || (isa<GlobalAlias>(g) && g->getValueType()->isFunctionTy()) ? guest_ptr(a) : guest_data(a);
            else if (auto si = sym.find("__imp_" + symname(*g)); si != sym.end()) r = import(si->second);
            else if (gv && gv->hasInitializer() && gv->isConstant()) { if (has_ptr(gv->getValueType())) reject("constant with pointers"); }
            else if (gv) reject(gv->hasInitializer() ? "static variable without an address" : "unknown variable " + symname(*g));
            else reject("address of an unknown function");
        } else if (auto *e = dyn_cast<ConstantExpr>(c)) {
            if (auto *ge = dyn_cast<GEPOperator>(e)) {
                APInt off(32, 0); if (!ge->accumulateConstantOffset(DL, off)) reject("constant expression");
                Constant *b = cst(cast<Constant>(ge->getPointerOperand()));
                r = off.isZero() ? b : ConstantExpr::getGetElementPtr(Type::getInt8Ty(C), b, ConstantInt::get(I32, off));
            } else {
                std::vector<Constant *> ops; for (auto &o : e->operands()) ops.push_back(cst(cast<Constant>(o)));
                r = e->getWithOperands(ops);
            }
        } else for (auto &o : c->operands()) if (cst(cast<Constant>(o)) != o) reject("aggregate constant");
        return cmap[c] = r;
    }

    void body(Function *F, Value *cpu) {
        // x86 float -> int goes through __ftol (64 bits, then cut): right below 2^31, the slow way above.
        std::vector<Instruction *> is; for (auto &I : instructions(F)) is.push_back(&I);
        for (Instruction *I : is) {
            if (auto *f = dyn_cast<CastInst>(I); f && (isa<FPToUIInst>(f) || isa<FPToSIInst>(f))) {
                if (f->getType()->isVectorTy()) reject("vector");
                if (f->getType()->getIntegerBitWidth() > 32) continue;
                IRBuilder<> B(I);
                Function *h = M.getFunction("nat_ftol");
                if (!h) h = cast<Function>(M.getOrInsertFunction("nat_ftol", FunctionType::get(I32, {B.getDoubleTy()}, false)).getCallee());
                Value *v = B.CreateCall(h, {B.CreateFPExt(f->getOperand(0), B.getDoubleTy())});
                f->replaceAllUsesWith(B.CreateTruncOrBitCast(v, f->getType())); f->eraseFromParent();
            }
        }
        // Calls first (they still carry the x86 types and attributes).
        std::vector<CallInst *> cs;
        for (auto &I : instructions(F)) {
            if (isa<InvokeInst>(I) || isa<CallBrInst>(I) || I.isEHPad()) reject("exceptions");
            if (auto *c = dyn_cast<CallInst>(&I)) cs.push_back(c);
        }
        std::vector<Instruction *> saves;
        for (auto *c : cs) {
            if (auto *ii = dyn_cast<IntrinsicInst>(c)) {
                auto id = ii->getIntrinsicID();
                if (id == Intrinsic::stacksave) saves.push_back(ii);
                else if (id == Intrinsic::stackrestore) ii->eraseFromParent();
                else if (id == Intrinsic::lifetime_start || id == Intrinsic::lifetime_end || id == Intrinsic::assume || id == Intrinsic::experimental_noalias_scope_decl) ii->eraseFromParent();
                else if (id == Intrinsic::vastart || id == Intrinsic::vaend || id == Intrinsic::frameaddress || id == Intrinsic::returnaddress || id == Intrinsic::addressofreturnaddress) reject("varargs or frame address");
                continue;
            }
            call(c, cpu);
        }
        for (auto *s : saves) { if (!s->use_empty()) reject("stacksave"); s->eraseFromParent(); }
        // Locals: one frame on the guest stack.
        std::vector<AllocaInst *> al; u32 size = 0; std::vector<u32> off;
        for (auto &I : instructions(F)) if (auto *a = dyn_cast<AllocaInst>(&I)) {
            auto *n = dyn_cast<ConstantInt>(a->getArraySize()); if (!n) reject("alloca of a variable size");
            al.push_back(a); size = alignTo(size, std::max<uint64_t>(4, std::min<uint64_t>(16, a->getAlign().value())));
            off.push_back(size); size += (u32)(DL.getTypeAllocSize(a->getAllocatedType()) * n->getZExtValue());
        }
        // Two locals can be one struct of the original (its first field and the rest), so they go in
        // the order its frame had them: the one whose borders are all addresses the code takes.
        auto le = leas.find(va);
        if (al.size() > 1 && le != leas.end()) {
            std::vector<u32> z; for (auto *a : al) z.push_back(alignTo(DL.getTypeAllocSize(a->getAllocatedType()) * cast<ConstantInt>(a->getArraySize())->getZExtValue(), 4));
            std::vector<int> ord; std::vector<bool> used(al.size()); int steps = 0;
            std::function<bool(u32)> place = [&](u32 below) {  // bytes from here up to the return address
                if (ord.size() == al.size()) return true;
                if (++steps > 20000 || !le->second.count(below)) return false;
                for (int i = (int)al.size() - 1; i >= 0; i--) {
                    if (used[i] || z[i] > below) continue;
                    used[i] = true; ord.push_back(i);
                    if (place(below - z[i])) return true;
                    used[i] = false; ord.pop_back();
                }
                return false;
            };
            for (auto x = le->second.rbegin(); x != le->second.rend(); ++x) if (place(*x)) {
                size = 0; for (int i : ord) { off[i] = size; size += z[i]; }
                laid++; break;
            }
            if (ord.empty()) notlaid++;
        }
        if (!al.empty()) {
            size = alignTo(size, 16);
            IRBuilder<> B(&*F->getEntryBlock().begin());
            Value *e0 = get(B, cpu, ESP), *fr = B.CreateAnd(B.CreateSub(e0, B.getInt32(size)), ~15u);
            set(B, cpu, ESP, fr);
            for (size_t i = 0; i < al.size(); i++) {
                Value *p = ptr(B, B.CreateAdd(fr, B.getInt32(off[i]))); p->takeName(al[i]);
                al[i]->replaceAllUsesWith(p);
            }
            for (auto *a : al) a->eraseFromParent();
            for (auto &bb : *F) if (auto *r = dyn_cast<ReturnInst>(bb.getTerminator())) { IRBuilder<> R(r); set(R, cpu, ESP, e0); }
        }
        is.clear(); for (auto &I : instructions(F)) is.push_back(&I);
        for (Instruction *I : is) {
            for (unsigned i = 0; i < I->getNumOperands(); i++)
                if (auto *c = dyn_cast<Constant>(I->getOperand(i))) {
                    if (auto *ci = dyn_cast<CallInst>(I); ci && &ci->getCalledOperandUse() == &I->getOperandUse(i)) continue;
                    if (auto *k = dyn_cast<ConstantInt>(c); k && k->getBitWidth() == 32 && !isa<SwitchInst>(I))
                        for (auto &s : secs) if (k->getZExtValue() - s.va < s.size) reject("address as a number");
                    Constant *n = cst(c); if (n != c) I->setOperand(i, n);
                }
            IRBuilder<> B(I);
            if (auto *l = dyn_cast<LoadInst>(I)) l->setAtomic(AtomicOrdering::NotAtomic);  // VC6's volatile is a plain access
            if (auto *s = dyn_cast<StoreInst>(I)) s->setAtomic(AtomicOrdering::NotAtomic);
            if (auto *g = dyn_cast<GetElementPtrInst>(I)) {
                if (g->getType()->isVectorTy()) reject("vector");
                Value *o = B.getInt32(0); auto gti = gep_type_begin(g);
                for (auto k = g->idx_begin(); k != g->idx_end(); ++k, ++gti) {
                    if (StructType *st = gti.getStructTypeOrNull()) o = B.CreateAdd(o, B.getInt32((u32)DL.getStructLayout(st)->getElementOffset(cast<ConstantInt>(*k)->getZExtValue())));
                    else o = B.CreateAdd(o, B.CreateMul(B.CreateSExtOrTrunc(*k, I32), B.getInt32((u32)gti.getSequentialElementStride(DL))));
                }
                Value *n = B.CreateGEP(B.getInt8Ty(), g->getPointerOperand(), o); g->replaceAllUsesWith(n); g->eraseFromParent();
            } else if (auto *l = dyn_cast<LoadInst>(I); l && l->getPointerOperand()->getName().starts_with("impcell_")) {
                Constant *t = import(strtoul(l->getPointerOperand()->getName().substr(8).str().c_str(), 0, 16));
                if (l->getType()->isPointerTy()) l->replaceAllUsesWith(t);
                else if (l->getType() == I32) l->replaceAllUsesWith(B.CreatePtrToInt(t, I32));
                else reject("import cell as data");
                l->eraseFromParent();
            } else if (auto *l = dyn_cast<LoadInst>(I)) {
                if (l->getType()->isPointerTy()) { Value *n = ptr(B, B.CreateAlignedLoad(I32, l->getPointerOperand(), Align(1), l->isVolatile())); l->replaceAllUsesWith(n); l->eraseFromParent(); }
                else if (l->getType()->isAggregateType() || l->getType()->isVectorTy()) reject("aggregate load");
                else l->setAlignment(Align(1));
            } else if (auto *s = dyn_cast<StoreInst>(I)) {
                Type *t = s->getValueOperand()->getType();
                if (t->isPointerTy()) { B.CreateAlignedStore(B.CreatePtrToInt(s->getValueOperand(), I32), s->getPointerOperand(), Align(1), s->isVolatile()); s->eraseFromParent(); }
                else if (t->isAggregateType() || t->isVectorTy()) reject("aggregate store");
                else s->setAlignment(Align(1));
            } else if (auto *mi = dyn_cast<MemIntrinsic>(I)) {
                mi->setDestAlignment(Align(1)); if (auto *mt = dyn_cast<MemTransferInst>(mi)) mt->setSourceAlignment(Align(1));
            } else if (isa<AtomicRMWInst>(I) || isa<AtomicCmpXchgInst>(I) || isa<VAArgInst>(I)) reject("atomic or va_arg");
            }
        for (auto &I : instructions(F)) { I.dropPoisonGeneratingFlags(); I.dropUnknownNonDebugMetadata(); }
    }
};

static void clean(Module &M) {  // what VC6 code may not promise: non-null this, no overflow, no aliasing
    for (auto &F : M) {
        AttributeList o = F.getAttributes();
        auto keep = [&](AttributeSet s) { AttrBuilder b(M.getContext()); for (auto a : s) if (a.hasAttribute(Attribute::ByVal) || a.hasAttribute(Attribute::InAlloca) || a.hasAttribute(Attribute::StructRet) || a.hasAttribute(Attribute::InReg)) b.addAttribute(a); return AttributeSet::get(M.getContext(), b); };
        auto strip = [&](AttributeList l, unsigned n) { std::vector<AttributeSet> p; for (unsigned i = 0; i < n; i++) p.push_back(keep(l.getParamAttrs(i))); return AttributeList::get(M.getContext(), AttributeSet(), AttributeSet(), p); };
        if (!F.isIntrinsic()) {
            bool ai = F.hasFnAttribute(Attribute::AlwaysInline), ni = F.hasFnAttribute(Attribute::NoInline);
            F.setAttributes(strip(o, F.arg_size())); F.addFnAttr(Attribute::NullPointerIsValid); F.addFnAttr(Attribute::NoUnwind);
            if (ai) F.addFnAttr(Attribute::AlwaysInline);
            if (ni) F.addFnAttr(Attribute::NoInline);
        }
        for (auto &I : instructions(F)) {
            I.dropUnknownNonDebugMetadata(); I.dropPoisonGeneratingFlags();
            if (auto *c = dyn_cast<CallBase>(&I); c && !isa<IntrinsicInst>(c)) c->setAttributes(strip(c->getAttributes(), c->arg_size()));
        }
    }
}

static void optimize(Module &M, OptimizationLevel lv) {
    LoopAnalysisManager L; FunctionAnalysisManager F; CGSCCAnalysisManager G; ModuleAnalysisManager A;
    PipelineTuningOptions t; t.LoopVectorization = t.SLPVectorization = false; t.LoopUnrolling = false;
    PassBuilder pb(nullptr, t);
    TargetLibraryInfoImpl tl(Triple(M.getTargetTriple())); tl.disableAllFunctions();
    F.registerPass([&] { return TargetLibraryAnalysis(tl); });
    pb.registerModuleAnalyses(A); pb.registerCGSCCAnalyses(G); pb.registerFunctionAnalyses(F); pb.registerLoopAnalyses(L);
    pb.crossRegisterProxies(L, F, G, A);
    pb.buildPerModuleDefaultPipeline(lv).run(M, A);
}

// Source that matches the bytes by relying on what C++ leaves undefined: a missing return (eax as
// it was), a variable never set, stepping from one parameter to the next. clang may do anything there.
static void check_defined(Module &M) {
    const DataLayout &DL = M.getDataLayout();
    for (auto &F : M) if (!F.getReturnType()->isVoidTy()) for (auto &bb : F) if (auto *un = dyn_cast<UnreachableInst>(bb.getTerminator())) {
        // Without a return the caller gets the eax of the last call.
        if (auto *sw = bb.getSinglePredecessor() ? dyn_cast<SwitchInst>(bb.getSinglePredecessor()->getTerminator()) : nullptr) {
            // clang's own switch over where a scope was left to: the default is never taken.
            auto *l = dyn_cast<LoadInst>(sw->getCondition()); auto *al = l ? dyn_cast<AllocaInst>(l->getPointerOperand()) : nullptr; bool own = al;
            if (al) for (User *u : al->users()) own &= isa<LoadInst>(u) || (isa<StoreInst>(u) && isa<ConstantInt>(cast<StoreInst>(u)->getValueOperand()));
            if (own) continue;
        }
        auto *c = dyn_cast_or_null<CallInst>(un->getPrevNode()); Type *rt = F.getReturnType(), *ct = c ? c->getType() : nullptr;
        auto word = [](Type *t) { return t->isPointerTy() || (t->isIntegerTy() && t->getIntegerBitWidth() <= 32); };
        if (!c || isa<IntrinsicInst>(c) || c->isInlineAsm() || !(ct == rt || (word(ct) && word(rt)))) reject("no return value");
        IRBuilder<> B(un); Value *v = c;
        if (ct != rt) {
            if (ct->isPointerTy()) v = B.CreatePtrToInt(v, B.getInt32Ty()); else v = B.CreateZExtOrTrunc(v, B.getInt32Ty());
            if (rt->isPointerTy()) v = B.CreateIntToPtr(v, rt);
            else if (rt->isIntegerTy(1)) v = B.CreateICmpNE(B.CreateTrunc(v, B.getInt8Ty()), B.getInt8(0));
            else v = B.CreateTruncOrBitCast(v, rt);
        }
        B.CreateRet(v); un->eraseFromParent();
    }
    FunctionAnalysisManager FA; LoopAnalysisManager LA; CGSCCAnalysisManager GA; ModuleAnalysisManager MA; PassBuilder pb;
    pb.registerModuleAnalyses(MA); pb.registerCGSCCAnalyses(GA); pb.registerFunctionAnalyses(FA); pb.registerLoopAnalyses(LA); pb.crossRegisterProxies(LA, FA, GA, MA);
    for (auto &F : M) {
        if (F.isDeclaration()) continue;
        SROAPass(SROAOptions::PreserveCFG).run(F, FA);
        for (auto &I : instructions(F)) {  // f(int a, ...) spelt f(int a, int b) with &b, or three floats passed on as &x
            auto *st = dyn_cast<StoreInst>(&I); auto *ar = st ? dyn_cast<Argument>(st->getValueOperand()) : nullptr;
            auto *al = ar ? dyn_cast<AllocaInst>(st->getPointerOperand()) : nullptr;
            if (!al || (ar->getArgNo() + 1 == F.arg_size() && F.getCallingConv() != CallingConv::C)) continue;
            for (User *u : al->users())
                if (!isa<LoadInst>(u) && !(isa<StoreInst>(u) && cast<StoreInst>(u)->getValueOperand() != al) && !(isa<IntrinsicInst>(u) && cast<IntrinsicInst>(u)->isLifetimeStartOrEnd())) reject("address of a parameter");
        }
        for (auto &I : instructions(F)) {
            if (!isa<PHINode>(I) && !isa<InsertValueInst>(I) && !isa<InsertElementInst>(I))
                for (auto &o : I.operands()) if (isa<UndefValue>(o)) reject("uninitialised value");
            Value *p = isa<LoadInst>(I) ? cast<LoadInst>(I).getPointerOperand() : isa<StoreInst>(I) ? cast<StoreInst>(I).getPointerOperand() : nullptr;
            if (!p) continue;
            Type *t = isa<LoadInst>(I) ? I.getType() : cast<StoreInst>(I).getValueOperand()->getType();
            APInt off(DL.getIndexTypeSizeInBits(p->getType()), 0);
            auto *a = dyn_cast<AllocaInst>(p->stripAndAccumulateConstantOffsets(DL, off, true));
            auto *n = a ? dyn_cast<ConstantInt>(a->getArraySize()) : nullptr;
            if (!n) continue;
            int64_t sz = DL.getTypeAllocSize(a->getAllocatedType()) * n->getZExtValue(), o = off.getSExtValue();
            if (o < 0 || o + (int64_t)DL.getTypeStoreSize(t) > sz) reject("outside a variable");
        }
    }
}

// Vampire!1003BB56..1003BB71 compares a float timestamp against an
// unrounded curtime - 1. The SR ARM version uses vadd.f64 and vcmp.f64.
// The decompilation uses float throughout and can skip a different tick.
static void server_timestamp(Function &F) {
    FCmpInst *cmp = nullptr;
    for (auto &I : instructions(F)) if (auto *c = dyn_cast<FCmpInst>(&I)) {
        if (cmp) reject("unexpected second server time check");
        cmp = c;
    }
    auto *sub = cmp ? dyn_cast<BinaryOperator>(cmp->getOperand(1)) : nullptr;
    auto *one = sub ? dyn_cast<ConstantFP>(sub->getOperand(1)) : nullptr;
    if (!one || !one->getType()->isFloatTy() || !one->isExactlyValue(1.0) ||
        sub->getOpcode() != Instruction::FSub || !sub->hasOneUse() ||
        cmp->getPredicate() != FCmpInst::FCMP_OGT) reject("unexpected server time check");
    IRBuilder<> B(cmp);
    auto extend = [&](Value *v) { return B.CreateFPExt(v, B.getDoubleTy()); };
    auto *limit = B.CreateFSub(extend(sub->getOperand(0)), extend(one));
    cmp->replaceAllUsesWith(B.CreateFCmpOGT(extend(cmp->getOperand(0)), limit));
    cmp->eraseFromParent();
    sub->eraseFromParent();
}

static bool block(Module &M, u32 a, const std::string &want) {
    std::set<u32> callees; for (u32 x : calls[a]) callees.insert(real_fn(x));
    clean(M);
    Function *T = nullptr;
    for (auto &F : M) if (!F.isDeclaration()) { u32 x; if (symname(F) == want) T = &F; else if (!T && addr_of(F, x) && real_fn(x) == a) T = &F; }
    if (!T) reject("block without its function");
    if (server_pair && a == 0x1003bad0) server_timestamp(*T);
    if (T->isVarArg()) reject("variadic");
    if (!M.getModuleInlineAsm().empty()) reject("inline asm");
    if (auto *ct = M.getGlobalVariable("llvm.global_ctors")) ct->eraseFromParent();
    for (const char *n : {"llvm.used", "llvm.compiler.used"}) if (auto *u = M.getGlobalVariable(n)) u->eraseFromParent();
    for (auto &F : M) { F.setComdat(nullptr); if (!F.isDeclaration()) F.setLinkage(&F == T ? GlobalValue::ExternalLinkage : GlobalValue::InternalLinkage); F.setDLLStorageClass(GlobalValue::DefaultStorageClass); }
    for (auto &g : M.globals()) {
        u32 x; g.setComdat(nullptr); g.setDLLStorageClass(GlobalValue::DefaultStorageClass);
        // `static T *g_105fc318;` is the game's variable all the same.
        if (std::string n = symname(g); g.hasLocalLinkage() && !g.isConstant() && !sym.count(n) && n.size() > 9 && n[0] == '_' &&
            n[n.size() - 9] == '_' && n.find_first_not_of("0123456789abcdef", n.size() - 8) == std::string::npos)
            sym[n] = strtoul(n.c_str() + n.size() - 8, 0, 16);
        if (g.hasInitializer() && addr_of(g, x)) { g.setInitializer(nullptr); g.setLinkage(GlobalValue::ExternalLinkage); g.setConstant(false); }
        else if (g.hasInitializer() && !g.hasLocalLinkage()) g.setLinkage(GlobalValue::InternalLinkage);
    }
    for (auto &al : make_early_inc_range(M.aliases())) {  // vftables: the game's own
        if (al.use_empty()) { al.eraseFromParent(); continue; }
        std::string n = al.getName().str(); al.setName("");
        if (n.find("__global_delete@@YAXPAX@Z") != std::string::npos) {  // clang's name for the program's operator delete
            al.replaceAllUsesWith(M.getOrInsertFunction("\01??3@YAXPAX@Z", cast<FunctionType>(al.getValueType())).getCallee()); al.eraseFromParent(); continue;
        }
        auto *g = new GlobalVariable(M, Type::getInt8Ty(M.getContext()), false, GlobalValue::ExternalLinkage, nullptr, n);
        al.replaceAllUsesWith(g); al.eraseFromParent();
    }
    // A neighbour defined here only to get the call's bytes may have a made-up body: the real one is called.
    for (auto &F : M) {
        u32 x; if (&F == T || F.isDeclaration()) continue;
        if (!addr_of(F, x)) { if (F.hasFnAttribute(Attribute::NoInline) && !F.use_empty()) reject("neighbour without an address"); continue; }
        x = real_fn(x);
        if (x == a) reject("two definitions");
        if (F.hasFnAttribute(Attribute::NoInline) || callees.count(x)) { F.deleteBody(); F.setLinkage(GlobalValue::ExternalLinkage); }
    }
    std::string tn = T->getName().str();
    {   // A variable of its own would be another one than the game's (and, never written here, a constant).
        std::set<const Value *> seen; std::vector<const Value *> todo{T};
        while (!todo.empty()) {
            auto *v = todo.back(); todo.pop_back(); if (!seen.insert(v).second) continue;
            if (auto *g = dyn_cast<GlobalVariable>(v); g && g->hasInitializer() && !g->isConstant()) reject("static variable without an address");
            if (auto *f = dyn_cast<Function>(v)) for (auto &b : *f) for (auto &i : b) for (auto &o : i.operands()) if (isa<Constant>(o)) todo.push_back(o);
            if (auto *u = dyn_cast<Constant>(v)) for (auto &o : u->operands()) todo.push_back(o);
        }
    }
    check_defined(M);
    optimize(M, OptimizationLevel::O2);
    T = M.getFunction(tn); if (!T) reject("lost");
    clean(M);

    Lower L(M, hex(a));
    std::vector<Function *> fs; for (auto &F : M) if (!F.isDeclaration()) fs.push_back(&F);
    FunctionType *tft = T->getFunctionType(); auto tcc = T->getCallingConv(); AttributeList tat = T->getAttributes();
    for (unsigned i = 0; i < tft->getNumParams(); i++) if (tat.hasParamAttr(i, Attribute::ByVal) || tat.hasParamAttr(i, Attribute::InAlloca)) bymem.insert(a);  // takes a struct: no direct calls
    L.sig(tft, tcc, tat, tft->getNumParams(), [&](unsigned i) { return tft->getParamType(i); }); L.check_ret(tft->getReturnType());
    L.check_regs(a, L.sig(tft, tcc, tat, tft->getNumParams(), [&](unsigned i) { return tft->getParamType(i); }));
    if (tft->getReturnType()->isVoidTy() && !tat.hasParamAttr(0, Attribute::StructRet) && !tat.hasParamAttr(1, Attribute::StructRet) && used.count(a)) reject("void, but its result is used");
    for (Function *F : fs) {
        if (F->isVarArg()) reject("variadic");
        Function *n = Function::Create(L.native_type(F->getFunctionType(), L.P), F == T ? GlobalValue::ExternalLinkage : GlobalValue::InternalLinkage, "", M);
        n->addFnAttr(Attribute::NullPointerIsValid); n->addFnAttr(Attribute::NoUnwind);
        L.nf[F] = n;
    }
    for (Function *F : fs) {
        Function *n = L.nf[F]; n->splice(n->begin(), F);
        for (unsigned i = 0; i < F->arg_size(); i++) F->getArg(i)->replaceAllUsesWith(n->getArg(i + 1));
    }
    for (Function *F : fs) L.body(L.nf[F], L.nf[F]->getArg(0));
    int k = 0;
    for (Function *F : fs) {
        if (!F->use_empty()) reject("address of a local function");
        Function *n = L.nf[F]; F->eraseFromParent();
        n->setName(F == T ? "nat_" + gmod + "_" + hex(a) : "nat_" + gmod + "_" + hex(a) + "_l" + std::to_string(k++));
    }
    L.thunk(M.getFunction("nat_" + gmod + "_" + hex(a)), a, tft, tcc, tat);
    for (auto &F : make_early_inc_range(M)) if (F.isDeclaration() && F.use_empty()) F.eraseFromParent();
    for (auto &g : make_early_inc_range(M.globals())) { g.setComdat(nullptr); if (g.use_empty()) g.eraseFromParent(); else if (g.hasInitializer()) { g.setLinkage(GlobalValue::PrivateLinkage); g.setSection(""); } }
    M.getComdatSymbolTable().clear();
    for (auto &g : M.globals()) if (g.getName().starts_with("impcell_")) reject("import cell as data");
    std::string e; raw_string_ostream os(e);
    if (verifyModule(M, &os)) reject("verifier: " + os.str().substr(0, 60));
    return true;
}

int main(int argc, char **argv) {
    if (argc < 6) return 2;
    gmod = argv[1]; std::string dir = argv[2]; std::ifstream tf(argv[3]); std::string line;
    while (std::getline(tf, line)) {
        std::istringstream s(line); std::string k, n, x, y; s >> k;
        auto h = [](std::string v) { return (u32)strtoul(v.c_str(), 0, 16); };
        if (k == "sec") { s >> n >> x >> y; secs.push_back({n, h(x), h(y)}); }
        else if (k == "sym") { s >> n >> x; sym[n] = h(x); }
        else if (k == "blk") { s >> x >> n; blk[h(x)] = n; }
        else if (k == "stub") { s >> x >> y; stub[h(x)] = h(y); }
        else if (k == "proc") { s >> x; procs.insert(h(x)); }
        else if (k == "imp") { s >> x >> n >> y; imp[h(x)] = n; if (y[0] != '-') impn[h(x)] = atoi(y.c_str()); }
        else if (k == "live") { s >> x >> y; live[h(x)] = atoi(y.c_str()); }
        else if (k == "lea") { s >> x; auto &c = leas[h(x)]; while (s >> y) c.insert(atoi(y.c_str())); }
        else if (k == "cal") { s >> x; auto &c = calls[h(x)]; while (s >> y) c.insert(h(y)); }
        else if (k == "stk") { s >> x >> y; stk[h(x)] = atoi(y.c_str()); }
        else if (k == "pop") { s >> x >> y; pops[h(x)] = atoi(y.c_str()); }
        else if (k == "used") { s >> x; used.insert(h(x)); }
        else if (k == "amb") { s >> x; amb.insert(h(x)); }
        else if (k == "deny") { s >> x; deny.insert(h(x)); }
    }
    server_pair = server_inputs(dir, argv[3]);
    LLVMContext C;
    auto Out = std::make_unique<Module>(gmod + "_native", C);
    Linker Lk(*Out);
    int ok = 0, all = 0; std::set<u32> done; std::string only = argc > 6 ? argv[6] : "";
    std::ofstream rj(std::string(argv[5]) + ".rejected");
    { auto u = used; for (u32 a : u) used.insert(real_fn(a)); }
    for (auto &b : blk) {
        if (!only.empty() && only.find(hex(b.first)) == std::string::npos) continue;
        all++;
        std::string why1;
        if (deny.count(b.first)) why1 = "patched in the game or hooked";
        else if (amb.count(b.first)) why1 = "nested calls that read two ways";
        else if (!procs.count(b.first)) why1 = "not a recompiled proc";
        else {
            char p[32]; snprintf(p, sizeof p, "/%08x.bc", b.first);
            SMDiagnostic e; std::unique_ptr<Module> M = parseIRFile(dir + p, e, C);
            if (!M) why1 = "did not compile";
            else try {
                block(*M, b.first, b.second);
                M->setTargetTriple(Out->getTargetTriple()); M->setDataLayout(DataLayout("e-p:32:32-f64:32:64-n32"));
                for (auto &md : make_early_inc_range(M->named_metadata())) md.eraseFromParent();
                if (all == 1 || ok == 0) Out->setDataLayout(M->getDataLayout());
                if (Lk.linkInModule(std::move(M))) why1 = "link"; else { ok++; done.insert(b.first); }
            } catch (Reject &r) { why1 = r.r; }
        }
        if (!why1.empty()) { rj << hex(b.first) << " " << why1 << "\n"; why[why1.substr(0, 34)]++; }
    }
    // Direct calls between native functions; the rest go through the recompiled proc.
    int direct = 0, viaguest = 0; auto *I32 = Type::getInt32Ty(C); auto *P = PointerType::get(C, 0);
    for (auto &F : make_early_inc_range(*Out)) {
        if (!F.getName().starts_with("maybe_")) continue;
        std::string n = F.getName().str(); u32 a = strtoul(n.substr(6, 8).c_str(), 0, 16);
        std::string outn = n.substr(n.rfind('|') + 1);
        Function *t = Out->getFunction("nat_" + gmod + "_" + hex(a));
        bool same = t && !t->isDeclaration() && !bymem.count(a) && t->getFunctionType() == F.getFunctionType();
        if (same && !getenv("BRIDGE_NODIRECT")) {
            // A void source that ends in a call returns that call's eax to a guest caller.
            Type *rt = t->getReturnType();
            for (User *u : F.users()) if (auto *ci = dyn_cast<CallInst>(u); ci && ci->use_empty() && ci->getFunction()->getReturnType()->isVoidTy() && (rt->isIntegerTy() || rt->isPointerTy())) {
                IRBuilder<> B(ci->getNextNode());
                Value *v = rt->isPointerTy() ? B.CreatePtrToInt(ci, I32) : B.CreateZExtOrTrunc(ci, I32);
                B.CreateAlignedStore(v, ci->getFunction()->getArg(0), Align(4));
            }
            direct += F.getNumUses(), F.replaceAllUsesWith(t);
        }
        else {
            Function *o = Out->getFunction(outn);
            Constant *g = cast<Constant>(Out->getOrInsertFunction(gmod + "_fn_" + hex(a), FunctionType::get(Type::getVoidTy(C), {P}, false)).getCallee());
            for (User *u : make_early_inc_range(F.users())) {
                auto *ci = cast<CallInst>(u); IRBuilder<> B(ci);
                std::vector<Value *> av(ci->arg_begin(), ci->arg_end()); av.insert(av.begin() + 1, B.CreatePtrToInt(g, I32));
                Value *r = B.CreateCall(o, av); viaguest++;
                if (!ci->getType()->isVoidTy()) ci->replaceAllUsesWith(r); ci->eraseFromParent();
            }
        }
        F.eraseFromParent();
    }
    for (auto &F : make_early_inc_range(*Out))
        if (F.getName().starts_with("out_")) { if (F.use_empty()) F.eraseFromParent(); else F.setLinkage(GlobalValue::InternalLinkage); }
    std::string e; raw_string_ostream os(e);
    if (verifyModule(*Out, &os)) { errs() << os.str().substr(0, 2000) << "\n"; return 1; }
    std::error_code ec; raw_fd_ostream o(argv[4], ec); WriteBitcodeToFile(*Out, o);
    std::ofstream hk(argv[5]); for (u32 a : done) hk << hex(a) << "\n";
    // Procs other than the hooks whose address the native code needs.
    std::ofstream fnl(std::string(argv[5]) + ".fns");
    for (auto &F : *Out) if (F.getName().starts_with(gmod + "_fn_")) fnl << F.getName().substr(gmod.size() + 4).str() << "\n";
    outs() << gmod << ": " << ok << " of " << all << " native; direct calls " << direct << ", through the guest " << viaguest << "\n";
    outs() << "  frames laid out as the original " << laid << ", not " << notlaid << "\n";
    std::vector<std::pair<int, std::string>> w; for (auto &x : why) w.push_back({x.second, x.first}); std::sort(w.rbegin(), w.rend());
    for (size_t i = 0; i < w.size() && i < 25; i++) outs() << "  " << w[i].first << "  " << w[i].second << "\n";
}
