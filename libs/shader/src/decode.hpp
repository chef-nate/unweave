#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/IR/Module.h>
#include <stdexcept>
#include <unweave/shader.hpp>

namespace unweave::shader {
inline void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
using Pointees = llvm::DenseMap<llvm::Metadata*, llvm::Type*>;
void metadata(llvm::Module&, const Pointees&, Program&, bool reflection);
void operations(llvm::Function&, Program&);
void reflect(Analysis&, Program);
} // namespace unweave::shader
