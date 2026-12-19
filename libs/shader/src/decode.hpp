#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/IR/Module.h>
#include <stdexcept>
#include <unweave/shader.hpp>

namespace unweave::shader {
struct SelectionError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
inline void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
using Pointees = llvm::DenseMap<llvm::Metadata*, llvm::Type*>;
std::string type_name(llvm::Type*);
llvm::Function* metadata(llvm::Module&, const Pointees&, Program&, const Options*);
void reflect(Analysis&, Program);
} // namespace unweave::shader
