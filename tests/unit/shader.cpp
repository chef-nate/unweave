#include "executable.hpp"
#include "shader_fixture.hpp"
#include <iostream>
#include <llvm/AsmParser/Parser.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/SourceMgr.h>
#include <unweave/shader.hpp>

using namespace fixture;
using namespace unweave::shader;
Bytes fixture::assemble(std::string source, std::string layout) {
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

namespace {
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
void reject(const Bytes& bytes, Failure kind = Failure::malformed) {
    auto result = analyse(bytes);
    check(!result && result.error().kind == kind, "Unexpected decode outcome");
}
void import() {
    auto bitcode = assemble(pixel);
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
std::string replace(std::string source, std::string_view from, std::string_view to) {
    return source.replace(source.find(from), from.size(), to);
}

constexpr auto descriptors = R"(
%dx.types.Handle = type { ptr }
%dx.types.ResBind = type { i32, i32, i32, i8 }
%dx.types.ResourceProperties = type { i32, i32 }
declare %dx.types.Handle @dx.op.createHandleFromBinding(i32, %dx.types.ResBind, i32, i1)
declare %dx.types.Handle @dx.op.createHandleFromHeap(i32, i32, i1, i1)
declare %dx.types.Handle @dx.op.annotateHandle(i32, %dx.types.Handle, %dx.types.ResourceProperties)
declare i32 @runtime() nounwind willreturn memory(none)
define void @Main() "fp32-denorm-mode"="preserve" {
  %index = call i32 @runtime()
  %zero = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind zeroinitializer, i32 0, i1 false)
  %tex = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind {i32 8, i32 11, i32 3, i8 0}, i32 10, i1 false)
  %annotated = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %tex, %dx.types.ResourceProperties {i32 2, i32 1033})
  %dynamic = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind {i32 8, i32 11, i32 3, i8 0}, i32 %index, i1 true)
  %heap = call %dx.types.Handle @dx.op.createHandleFromHeap(i32 218, i32 %index, i1 true, i1 true)
  %other = call %dx.types.Handle @dx.op.createHandleFromHeap(i32 218, i32 9, i1 false, i1 false)
  %v = fadd float 1.0, 2.0, !dx.precise !9
  ret void
}
!dx.version = !{!0}
!dx.shaderModel = !{!1}
!dx.entryPoints = !{!2}
!dx.resources = !{!3}
!0 = !{i32 1, i32 6}
!1 = !{!"ps", i32 6, i32 6}
!2 = !{ptr @Main, !"Main", null, !3, !8}
!3 = !{!4, null, null, null}
!4 = !{!5, !6}
!5 = !{i32 0, ptr undef, !"", i32 0, i32 0, i32 1, i32 2, i32 0, !7}
!6 = !{i32 1, ptr undef, !"", i32 3, i32 8, i32 4, i32 2, i32 0, !7}
!7 = !{i32 0, i32 9}
!8 = !{i32 0, i64 2, i32 99, i32 3}
!9 = !{i32 1}
)";

void ranges() {
    auto code = program(assemble(descriptors));
    auto result = analyse(container({{"DXIL", code}}));
    if (!result)
        throw std::runtime_error(result.error().message);
    auto& p = *result->program;
    auto& h = p.handles;
    check(!result->reflection && !result->diagnostics.empty() && p.issues.size() == 1,
          "Stripped reflection");
    check(h.size() == 6 && h[0].resource == 0 && h[1].resource == 1 && h[1].array_offset == 2 &&
              h[2].source == 1 && h[2].properties->components == 4 &&
              h[2].properties->component == 9 && p.resources.at(1).binding.space == 3 &&
              p.resources.at(1).binding.upper() == 11,
          "Absolute descriptor index");
    check(h[3].dynamic_index && h[3].nonuniform && !h[3].array_offset &&
              h[4].origin == Handle::Origin::sampler_heap &&
              h[4].dynamic_index == h[3].dynamic_index && h[4].nonuniform && !h[4].resource &&
              h[5].origin == Handle::Origin::resource_heap && h[5].index == 9,
          "Symbolic heap or dynamic descriptor");
    auto& g = p.graph;
    check(g.operands(h[2].node).front() == h[1].node &&
              g.operands(h[3].node).front() == g.operands(h[4].node).front() &&
              !g.slice(h[3].node).complete() && g.slice(h[5].node).complete(),
          "Dynamic handle dependencies");
    check(p.flags == 2 && p.other_properties.at(0) == 99 && p.precision.at(0).marked &&
              p.precision.at(0).precise && p.attributes.at(0).contains("fp32-denorm-mode"),
          "Precision metadata");

    auto invalid = [](std::string_view from, std::string_view to) {
        reject(container({{"DXIL", program(assemble(replace(descriptors, from, to)))}}));
    };
    invalid("i32 10, i1 false", "i32 7, i1 false");
    invalid("i32 10, i1 false", "i32 12, i1 false");
    invalid("i32 11, i32 3", "i32 11, i32 0");
    invalid("i32 217", "i32 218");
    invalid("i32 8, i32 4", "i32 -2, i32 4");
    invalid("null, !3, !8", "null, null, !8");
    invalid("i32 99, i32 3", "i32 99");
    invalid("!\"ps\"", "!\"vs\"");

    auto stat = replace(descriptors, "!\"\", i32 0", "!\"original\", i32 0");
    stat = replace(stat, "!\"\", i32 3", "!\"array\", i32 3");
    auto reflect = [&](const Bytes& data) {
        auto a = analyse(container({{"STAT", data}, {"DXIL", code}})).value();
        check(a.program->resources[1].name.empty() && a.program->handles[1].array_offset == 2,
              "STAT changed executable");
        return a;
    };
    auto match = reflect(program(assemble(stat)));
    check(match.diagnostics.empty() && match.reflection->names.at(1).name == "array",
          "Consistent names");
    auto conflict =
        reflect(program(assemble(replace(stat, "!\"array\", i32 3", "!\"array\", i32 2"))));
    check(!conflict.diagnostics.empty() && conflict.reflection->names.size() == 1 &&
              conflict.reflection->names[0].name == "original",
          "Cross-space reflection join");
    set(code, 16, UINT32_MAX);
    auto broken = analyse(container({{"DXIL", program(assemble(pixel))}, {"STAT", code}})).value();
    check(!broken.reflection && !broken.diagnostics.empty(), "Malformed STAT");
}

void legacy_handle() {
    auto source = replace(pixel, "i32 1, i32 6", "i32 1, i32 5");
    source = replace(source, "i32 6, i32 6", "i32 6, i32 5");
    source = replace(source, "null, null, null", "null, !3, null");
    source = replace(source, "ret void", R"(
        %h = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 3, i32 0, i32 13, i1 false)
        ret void
    )");
    source += R"(
%dx.types.Handle = type { ptr }
declare %dx.types.Handle @dx.op.createHandle(i32,i8,i32,i32,i1)
!dx.resources = !{!3}
!3 = !{null, null, null, !4}
!4 = !{!5}
!5 = !{i32 0, ptr undef, !"linear", i32 5, i32 10, i32 -1, i32 0, null}
)";
    auto a = analyse(container({{"DXIL", program(assemble(source), 0x65)}})).value();
    auto& b = a.program->resources.at(0).binding;
    check(b.space == 5 && b.upper() == UINT32_MAX && b.category == ResourceClass::sampler &&
              a.program->handles.at(0).array_offset == 3,
          "Legacy unbounded range");
}

void inventory() {
    auto audit = [](std::string source) {
        auto bytes = container({{"DXIL", program(assemble(source))}});
        ImportStats stats;
        auto result = import_program(unweave::dxbc::read(bytes).executable, {}, stats, true);
        check(result && stats.verified, "Expected a verified module");
        return stats.storage;
    };
    auto args = audit(replace(pixel, "ret void", "call void @f(i8 4)\nret void") +
                      "\ndeclare void @f(i8)\n");
    check(args.byte_argument && !args.byte_storage && !args.other_pointer,
          "Scalar arguments are not memory");
    auto memory = audit(replace(pixel, "ret void", R"(
      %a = alloca [2 x { i8, i32 }]
      %b = getelementptr [2 x { i8, i32 }], ptr %a, i32 0, i32 1, i32 0
      %v = load i8, ptr %b
      store i8 %v, ptr %b
      ret void
    )"));
    check(memory.allocations && memory.geps && memory.aggregates && memory.loads && memory.stores &&
              memory.byte_storage,
          "Missing nested i8 storage");
    auto globals = audit(std::string(pixel) + R"(
      @words = global [4 x i32] zeroinitializer
      @address = global ptr getelementptr (i8, ptr @words, i32 2)
    )");
    check(globals.globals && globals.expressions && globals.geps && globals.byte_storage,
          "Missing constant GEP");
}
void signatures() {
    auto source = replace(pixel, "null, null, null", "!3, null, null");
    source += R"(
!3 = !{null, !4, null}
!4 = !{!5}
!5 = !{i32 0, !"SV_Target", i8 9, i8 16, !6, i8 0, i32 1, i8 4, i32 0, i8 0, !7}
!6 = !{i32 0}
!7 = !{i32 3, i32 7}
)";
    auto code = program(assemble(source));
    Bytes output(52);
    set(output, 0, 1);
    set(output, 4, 8);
    set(output, 12, 40);
    set(output, 20, 64);
    set(output, 24, 3);
    set(output, 32, 0x080f);
    std::string_view name = "SV_Target";
    std::copy(name.begin(), name.end(), output.begin() + 40);
    auto bytes = container({{"OSG1", output}, {"DXIL", code}});
    bytes.insert(bytes.begin(), 0);
    auto a = analyse(std::span(bytes).subspan(1)).value();
    check(a.outputs.at(0).element == 0 && a.outputs[0].exclusive_mask == 8 &&
              a.program->outputs.at(0).usage == 7,
          "Output never-written mask");
    set(output, 32, 0x070f);
    reject(container({{"OSG1", output}, {"DXIL", code}}));
    auto bad = replace(pixel, "ret void", "%a = add i32 %b, 1\n%b = add i32 1, 2\nret void");
    auto invalid = analyse(container({{"DXIL", program(assemble(bad))}}));
    check(!invalid && invalid.error().message.contains("verification"),
          "Expected verifier failure");
}
} // namespace
int main() try {
    import();
    ranges();
    legacy_handle();
    inventory();
    signatures();
    trace_tests();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
