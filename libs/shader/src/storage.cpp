#include "executable.hpp"
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>

namespace unweave::shader {
// Only scalar i8 storage (including nested fields and array elements)
// depends on the changed ABI alignment. A GEP describes its source type
// even with opaque pointers. Check constant GEPs in initializers too.
void inventory(const llvm::Module& module, ImportStats::Storage& s) {
    llvm::SmallPtrSet<llvm::Type*, 16> types;
    auto storage = [&](this auto&& visit, llvm::Type* t) -> void {
        if (!types.insert(t).second)
            return;
        s.byte_storage |= t->isIntegerTy(8);
        if (t->isAggregateType()) {
            s.aggregates = true;
            for (auto* child : t->subtypes())
                visit(child);
        }
    };
    llvm::SmallPtrSet<const llvm::Constant*, 32> seen;
    auto operands = [&](this auto&& visit, const llvm::User& u) -> void {
        if (auto* gep = llvm::dyn_cast<llvm::GEPOperator>(&u)) {
            s.geps = true;
            storage(gep->getSourceElementType());
        }
        for (auto& op : u.operands())
            if (auto* c = llvm::dyn_cast<llvm::Constant>(op.get());
                c && !llvm::isa<llvm::GlobalValue>(c) && c->getNumOperands() &&
                seen.insert(c).second) {
                s.expressions |= llvm::isa<llvm::ConstantExpr>(c);
                visit(*c);
            }
    };
    for (auto& g : module.globals()) {
        s.globals = true;
        storage(g.getValueType());
        operands(g);
    }
    for (auto& alias : module.aliases())
        operands(alias);
    for (auto& f : module)
        for (auto& i : llvm::instructions(f)) {
            operands(i);
            if (auto* load = llvm::dyn_cast<llvm::LoadInst>(&i)) {
                s.loads = true;
                storage(i.getType());
                s.atomics |= load->isAtomic();
            } else if (auto* store = llvm::dyn_cast<llvm::StoreInst>(&i)) {
                s.stores = true;
                storage(store->getValueOperand()->getType());
                s.atomics |= store->isAtomic();
            } else if (auto* a = llvm::dyn_cast<llvm::AllocaInst>(&i)) {
                s.allocations = true;
                storage(a->getAllocatedType());
            } else if (auto* a = llvm::dyn_cast<llvm::AtomicRMWInst>(&i)) {
                s.atomics = true;
                storage(a->getValOperand()->getType());
            } else if (auto* a = llvm::dyn_cast<llvm::AtomicCmpXchgInst>(&i)) {
                s.atomics = true;
                storage(a->getCompareOperand()->getType());
            } else if (!llvm::isa<llvm::GetElementPtrInst>(i)) {
                s.other_pointer |= i.getType()->isPtrOrPtrVectorTy();
                for (auto& op : i.operands()) {
                    if (auto* call = llvm::dyn_cast<llvm::CallBase>(&i)) {
                        if (call->isCallee(&op))
                            continue;
                        s.byte_argument |= op->getType()->isIntegerTy(8);
                    }
                    s.other_pointer |= op->getType()->isPtrOrPtrVectorTy();
                }
            }
        }
}
} // namespace unweave::shader
