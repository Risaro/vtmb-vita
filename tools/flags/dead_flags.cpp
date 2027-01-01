// Run on x87opt output before llvm-split. Keep every flag bit observable
// by calls, exits, reads, and volatile/atomic operations. Restrict changes
// to the translator's explicit EFLAGS slot (i32 at CPU byte offset 32).
#include "llvm/Analysis/AliasAnalysis.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/Bitcode/BitcodeWriter.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Verifier.h"
#include "llvm/IRReader/IRReader.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"
using namespace llvm;

static bool flags(StoreInst &s, Argument *cpu) {
    if (!s.isSimple() || !s.getValueOperand()->getType()->isIntegerTy(32)) return false;
    int64_t off;
    return GetPointerBaseWithConstantOffset(s.getPointerOperand(), off, s.getDataLayout()) == cpu && off == 32;
}

// Return 1 on a full overwrite, -1 if observable, 0 at block end.
// Bail on cycles or an unusually large search. An unknown path is live.
static int scan(Instruction *i, StoreInst &s, AAResults &aa, unsigned &budget, unsigned depth) {
    if (!budget || depth > 16) return -1;
    --budget;
    for (; i; i = i->getNextNode()) {
        if (isa<CallBase>(i)) return -1;
        if (!i->mayReadOrWriteMemory()) continue;
        if (auto *w = dyn_cast<StoreInst>(i)) {
            if (flags(*w, s.getFunction()->getArg(0))) return 1;
            if (!w->isSimple()) return -1;
        } else if (auto *r = dyn_cast<LoadInst>(i)) {
            if (!r->isSimple()) return -1;
        } else return -1;
        if (!aa.isNoAlias(MemoryLocation::get(i), MemoryLocation::get(&s))) return -1;
    }
    return 0;
}

static bool killed(BasicBlock *b, StoreInst &s, AAResults &aa, unsigned &budget, unsigned depth) {
    int result = scan(&b->front(), s, aa, budget, depth);
    if (result) return result > 0;
    if (!isa<BranchInst>(b->getTerminator())) return false;
    for (auto *next : successors(b))
        if (!killed(next, s, aa, budget, depth + 1)) return false;
    return true;
}

int main(int argc, char **argv) {
    bool sink = argc == 4 && StringRef(argv[3]) == "--sink";
    if (argc != 3 && !sink) { errs() << "usage: dead_flags input.bc output.bc [--sink]\n"; return 2; }
    LLVMContext ctx;
    SMDiagnostic diag;
    auto module = parseIRFile(argv[1], diag, ctx);
    if (!module) { diag.print(argv[0], errs()); return 1; }
    if (verifyModule(*module, &errs())) return 1;
    FunctionAnalysisManager fa;
    LoopAnalysisManager la;
    CGSCCAnalysisManager ga;
    ModuleAnalysisManager ma;
    PassBuilder pb;
    pb.registerModuleAnalyses(ma); pb.registerCGSCCAnalyses(ga);
    pb.registerFunctionAnalyses(fa); pb.registerLoopAnalyses(la);
    pb.crossRegisterProxies(la, fa, ga, ma);
    unsigned total = 0, dead = 0, sunk = 0;
    for (Function &f : *module) {
        if (f.isDeclaration() || f.arg_size() != 1 || f.getArg(0)->getName() != "cpu") continue;
        SmallVector<StoreInst *> stores;
        for (auto &i : instructions(f))
            if (auto *s = dyn_cast<StoreInst>(&i); s && flags(*s, f.getArg(0))) stores.push_back(s);
        if (stores.empty()) continue;
        total += stores.size();
        auto &aa = fa.getResult<AAManager>(f);
        for (auto *s : stores) {
            unsigned budget = 64;
            BasicBlock *b = s->getParent();
            int result = scan(s->getNextNode(), *s, aa, budget, 0);
            if (result < 0 || (!result && !isa<BranchInst>(b->getTerminator()))) continue;
            SmallVector<BasicBlock *, 2> live;
            if (!result) for (auto *next : successors(b))
                if (!killed(next, *s, aa, budget, 1)) live.push_back(next);
            if (live.empty()) {
                s->eraseFromParent();
                ++dead;
            } else if (sink && live.size() == 1 && succ_size(b) == 2 && live[0] != b &&
                       live[0]->getSinglePredecessor() == b && !live[0]->isEHPad()) {
                s->moveBefore(*live[0], live[0]->getFirstInsertionPt());
                ++sunk;
            }
        }
        fa.clear(f, f.getName());
    }
    if (verifyModule(*module, &errs())) return 1;
    std::error_code ec;
    raw_fd_ostream out(argv[2], ec);
    if (ec) { errs() << ec.message() << "\n"; return 1; }
    WriteBitcodeToFile(*module, out);
    out.close();
    if (out.has_error()) return 1;
    outs() << "EFLAGS stores " << total << ", removed " << dead << ", sunk " << sunk << "\n";
}
