#include "DxilConstants.h"
#include "dxbc.hpp"
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Object/DXContainer.h>
#include <unweave/shader.hpp>
#include <utility>

namespace unweave::shader {
namespace {
namespace dx = hlsl::DXIL;
llvm::StringRef view(dxbc::Bytes bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
void signature(const dxbc::Part& part, std::vector<SignatureRow>& rows) {
    auto bytes = part.bytes;
    auto count = dxbc::word(bytes, 0), start = dxbc::word(bytes, 4);
    auto names = start + 32ULL * count;
    if (start < 8 || names > bytes.size())
        throw std::runtime_error("Invalid signature table");
    auto data = view(bytes);
    llvm::object::DirectX::Signature sig;
    if (auto error = sig.initialize(data))
        throw std::runtime_error(llvm::toString(std::move(error)));
    for (auto row : sig) {
        if (row.NameOffset < names || row.NameOffset >= data.size() ||
            data.find('\0', row.NameOffset) == data.npos || !row.Mask || row.Mask > 15 ||
            row.ExclusiveMask > 15)
            throw std::runtime_error("Invalid signature name or component mask");
        rows.push_back({sig.getName(row.NameOffset).str(), row.Index, row.Stream, row.Register,
                        uint32_t(row.SystemValue), uint32_t(row.CompType),
                        uint32_t(row.MinPrecision), row.Mask, row.ExclusiveMask});
    }
}

constexpr auto legacy =
    "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64";
constexpr auto native =
    "e-m:e-p:32:32-i1:32-i8:8-i16:16-i32:32-i64:64-f16:16-f32:32-f64:64-n8:16:32:64";

void decode(const dxbc::Program& header, Program& p) {
    llvm::LLVMContext context;
    bool unsupported = false;
    llvm::ParserCallbacks callbacks(
        [&](llvm::StringRef triple, llvm::StringRef layout) -> std::optional<std::string> {
            p.layout = layout.str();
            unsupported = triple != "dxil-ms-dx" || (layout != legacy && layout != native);
            if (unsupported || layout != legacy)
                return std::nullopt;
            // Import only. LLVM's resulting i8 strides, padding and implied memory
            // alignments cannot be used to reconstruct original pointer accesses.
            p.legacy_override = true;
            return layout.str().replace(layout.find("i8:32"), 5, "i8:8");
        });
    auto module = llvm::parseBitcodeFile({view(header.bitcode), "DXIL"}, context, callbacks);
    if (!module) {
        auto reason = llvm::toString(module.takeError());
        if (unsupported)
            throw dxbc::Unsupported("Unsupported DXIL triple or layout: " + reason);
        throw std::runtime_error("DXIL import: " + reason);
    }
    if (unsupported || p.layout.empty())
        throw dxbc::Unsupported("Unsupported DXIL triple or layout");
    std::string reason;
    llvm::raw_string_ostream log(reason);
    if (llvm::verifyModule(**module, &log))
        throw std::runtime_error("DXIL verification: " + reason);
}
} // namespace

std::expected<Analysis, Error> analyse(dxbc::Bytes bytes, Options options) try {
    auto container = dxbc::read(bytes);
    auto& code = container.executable;
    auto program = std::make_shared<Program>();
    auto& p = *program;
    p.model = {code.model >> 4, code.model & 15};
    p.dxil = {dx::GetDxilVersionMajor(code.version), dx::GetDxilVersionMinor(code.version)};
    if (code.stage > 1 || p.model.major != 6 || p.model.minor > dx::kDxilReleasedMinor ||
        p.dxil.major != 1 || p.dxil.minor > dx::kDxilReleasedMinor)
        throw dxbc::Unsupported("Expected a DXIL 1.x SM6 vertex or pixel shader");
    if (code.version != dx::MakeDxilVersion(1, p.model.minor))
        throw std::runtime_error("DXIL version disagrees with shader model");
    p.stage = code.stage == 1 ? Stage::vertex : Stage::pixel;
    if ((options.stage && *options.stage != p.stage) ||
        (options.model && *options.model != p.model))
        return std::unexpected(Error{Failure::mismatch, "Unexpected shader stage or model"});

    Analysis result{program, {code.offset, code.bitcode.size()}};
    bool input = false, output = false;
    for (auto& part : container.parts) {
        if (part.tag == "ISG1" || part.tag == "OSG1") {
            bool in = part.tag == "ISG1";
            if (std::exchange(in ? input : output, true))
                throw std::runtime_error("Duplicate signature");
            signature(part, in ? result.inputs : result.outputs);
        } else if (part.tag == "PSV0") {
            if (result.psv)
                throw std::runtime_error("Duplicate PSV0");
            result.psv = {part.offset, part.bytes.size()};
        }
    }
    decode(code, p);
    return result;
} catch (const dxbc::Unsupported& e) {
    return std::unexpected(Error{Failure::unsupported, e.what()});
} catch (const std::runtime_error& e) {
    return std::unexpected(Error{Failure::malformed, e.what()});
}
} // namespace unweave::shader
