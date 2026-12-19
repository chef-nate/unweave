#include "shader_fixture.hpp"
#include <iostream>
#include <llvm/AsmParser/Parser.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/SourceMgr.h>
#include <unweave/shader.hpp>

using namespace fixture;
using namespace unweave::shader;
namespace {
// Authored test source only. The public API receives an in-memory binary container.
constexpr auto native =
    "e-m:e-p:32:32-i1:32-i8:8-i16:16-i32:32-i64:64-f16:16-f32:32-f64:64-n8:16:32:64";
constexpr auto pixel = R"(
define void @Main() {
  ret void
}
!dx.version = !{!0}
!dx.valver = !{!0}
!dx.shaderModel = !{!1}
!dx.entryPoints = !{!2}
!0 = !{i32 1, i32 6}
!1 = !{!"ps", i32 6, i32 6}
!2 = !{ptr @Main, !"Main", null, null, null}
)";
Bytes assemble(std::string source = pixel, std::string layout = native) {
    llvm::LLVMContext context;
    llvm::SMDiagnostic error;
    auto module = llvm::parseAssemblyString("target datalayout = \"" + layout +
                                                "\"\ntarget triple = \"dxil-ms-dx\"\n" + source,
                                            error, context);
    if (!module)
        throw std::runtime_error(error.getMessage().str());
    llvm::SmallVector<char> buffer;
    llvm::raw_svector_ostream stream(buffer);
    llvm::WriteBitcodeToFile(*module, stream);
    return Bytes(buffer.begin(), buffer.end());
}

void reject(const Bytes& bytes, Failure kind = Failure::malformed) {
    auto result = analyse(bytes);
    check(!result && result.error().kind == kind, "Unexpected decode outcome");
}
void import() {
    auto bitcode = assemble();
    auto code = program(bitcode);
    auto bytes = container({{"DXIL", code}});
    auto result = analyse(bytes);
    if (!result)
        throw std::runtime_error(result.error().message);
    check(result->program->layout == native && !result->program->legacy_override,
          "Changed native layout");
    check(analyse(bytes, {Stage::vertex}).error().kind == Failure::mismatch,
          "Missed stage mismatch");
    for (int i = 1; i <= 3; ++i) {
        bytes.insert(bytes.begin(), 0);
        check(analyse(std::span(bytes).subspan(i)).has_value(), "Unaligned import");
    }
    reject(container({{"DXIL", program(bitcode, 0x50066)}}), Failure::unsupported);
    reject(container({{"DXIL", program(assemble(pixel, "e-p:32:32"))}}), Failure::unsupported);
    reject(container({{"DXIL", program(Bytes{0x42, 0x43, 0xc0, 0xde, 0, 0, 0, 0})}}));
    Bytes sig(44);
    set(sig, 0, 1);
    set(sig, 4, 8);
    set(sig, 12, 44);
    set(sig, 32, 1);
    reject(container({{"DXIL", code}, {"OSG1", sig}}));
    set(sig, 12, 40);
    set(sig, 40, UINT32_MAX);
    reject(container({{"DXIL", code}, {"ISG1", sig}}));
    set(sig, 0, UINT32_MAX);
    reject(container({{"DXIL", code}, {"ISG1", sig}}));
    Bytes empty(8);
    set(empty, 4, 8);
    reject(container({{"DXIL", code}, {"ISG1", empty}, {"ISG1", empty}}));
}
} // namespace
int main() try { import(); } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
