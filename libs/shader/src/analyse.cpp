#include "DxilConstants.h"
#include "dxbc.hpp"
#include "executable.hpp"
#include "trace.hpp"
#include <algorithm>
#include <chrono>
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DiagnosticInfo.h>
#include <llvm/IR/DiagnosticPrinter.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Object/DXContainer.h>
#include <unweave/shader.hpp>
#include <utility>

namespace unweave::shader {
void inventory(const llvm::Module&, ImportStats::Storage&);
namespace {
using Clock = std::chrono::steady_clock;
namespace dx = hlsl::DXIL;
// DXC serializes component types and system values in the container's
// D3D numbering, independently of the DXIL metadata enums.
void reconcile(Analysis& out, bool input) {
    auto& p = *out.program;
    auto& rows = input ? out.inputs : out.outputs;
    auto& signature = input ? p.inputs : p.outputs;
    constexpr uint32_t components[] = {0, 1, 5, 4, 2, 1, 8, 7, 6, 3, 9};
    constexpr uint32_t precision[] = {0, 0, 4, 5, 0, 0, 0, 0, 1, 0, 0};
    // Indexed by DXIL::SemanticKind through CullPrimitive. Unmapped kinds
    // have no VS/PS system value in this container format.
    constexpr int system[] = {0,  6,  8,  1,  4,  5,  2,  3,  -1, -1, 7,  -1, 10, 9,  66, 70,
                              64, 65, 68, 67, 69, -1, -1, -1, -1, -1, -1, -1, 23, 24, 25};
    for (auto& e : signature) {
        unsigned shift = std::max(e.start_column, 0);
        unsigned mask = ((1u << e.columns) - 1) << shift;
        for (unsigned i = 0; i < e.rows; ++i) {
            auto reg = e.start_row < 0 ? UINT32_MAX : uint32_t(e.start_row) + i;
            auto it = std::ranges::find_if(rows, [&](auto& r) {
                return r.name == e.name && r.index == e.indices[i] && r.stream == e.stream &&
                       r.reg == reg && r.mask == mask;
            });
            if (it == rows.end()) {
                out.diagnostics.push_back("Missing packed signature row for " + e.name +
                                          std::to_string(e.indices[i]));
                continue;
            }
            auto used = input ? it->exclusive_mask : (~it->exclusive_mask & 15);
            bool compatible =
                !it->element && e.component < std::size(components) &&
                (it->component_type == components[e.component] ||
                 (e.component == uint32_t(dx::ComponentType::I1) && !it->component_type)) &&
                (!it->min_precision || it->min_precision == precision[e.component]) &&
                (e.semantic >= std::size(system) || system[e.semantic] < 0 ||
                 it->system_value == uint32_t(system[e.semantic])) &&
                (!e.usage || (*e.usage << shift) == (used & mask));
            require(compatible, "Conflicting DXIL and container signature fields");
            it->element = e.id;
        }
    }
    for (auto& row : rows)
        if (!row.element)
            out.diagnostics.push_back("Unmatched container signature row for " + row.name);
}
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
            data[row.NameOffset] == 0)
            throw std::runtime_error("Invalid signature name or component mask");
        rows.push_back({sig.getName(row.NameOffset).str(), row.Index, row.Stream, row.Register,
                        uint32_t(row.SystemValue), uint32_t(row.CompType),
                        uint32_t(row.MinPrecision), row.Mask, uint8_t(row.ExclusiveMask & 15)});
    }
}

constexpr auto legacy =
    "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64";
constexpr auto native =
    "e-m:e-p:32:32-i1:32-i8:8-i16:16-i32:32-i64:64-f16:16-f32:32-f64:64-n8:16:32:64";

void decode(const dxbc::Program& header, Program& p, std::vector<std::string>& diagnostics,
            const Options* options = nullptr, ImportStats* stats = nullptr, bool audit = false) {
    struct Log {
        std::vector<std::string>& diagnostics;
        bool reflection;
        std::string error;
    } messages{diagnostics, !options};
    llvm::LLVMContext context;
    context.setDiagnosticHandlerCallBack(
        [](const llvm::DiagnosticInfo* info, void* ctx) {
            auto& messages = *static_cast<Log*>(ctx);
            std::string message = messages.reflection ? "STAT: " : "DXIL: ";
            llvm::raw_string_ostream stream(message);
            llvm::DiagnosticPrinterRawOStream printer(stream);
            info->print(printer);
            if (info->getSeverity() == llvm::DS_Error)
                messages.error += message;
            else
                messages.diagnostics.push_back(std::move(message));
        },
        &messages);
    bool unsupported = false;
    llvm::ParserCallbacks callbacks(
        [&](llvm::StringRef triple, llvm::StringRef layout) -> std::optional<std::string> {
            p.layout = layout.str();
            if (stats)
                stats->layout = p.layout;
            unsupported = triple != "dxil-ms-dx" || (layout != legacy && layout != native);
            if (unsupported || layout != legacy)
                return std::nullopt;
            // Import only. LLVM's resulting i8 strides, padding and implied memory
            // alignments cannot be used to reconstruct original pointer accesses.
            p.legacy_override = true;
            if (stats)
                stats->legacy = true;
            return layout.str().replace(layout.find("i8:32"), 5, "i8:8");
        });
    Pointees pointees;
    callbacks.MDType = [&](llvm::Metadata** md, unsigned id, auto get, auto child) {
        auto* symbol = llvm::dyn_cast<llvm::ValueAsMetadata>(*md);
        if (!symbol || !symbol->getValue()->getType()->isPointerTy() ||
            !llvm::isa<llvm::UndefValue>(symbol->getValue()))
            return;
        if (auto* type = get(child(id, 0)); type && (type->isStructTy() || type->isArrayTy())) {
            // BitReader uniques distinct typed placeholders into the same ptr undef.
            // Tag just the metadata reference, keeping its value and all IR intact.
            *md = llvm::MDTuple::getDistinct(context, {*md});
            pointees[*md] = type;
        }
    };
    auto module = llvm::parseBitcodeFile({view(header.bitcode), "DXIL"}, context, callbacks);
    if (!module) {
        auto reason = llvm::toString(module.takeError());
        if (unsupported)
            throw dxbc::Unsupported("Unsupported DXIL triple or layout: " + reason);
        throw std::runtime_error("DXIL import: " + reason);
    }
    if (stats)
        stats->parsed = true;
    if (unsupported || p.layout.empty())
        throw dxbc::Unsupported("Unsupported DXIL triple or layout");
    if (!messages.error.empty())
        throw std::runtime_error(messages.error);
    std::string reason;
    llvm::raw_string_ostream log(reason);
    if (llvm::verifyModule(**module, &log)) {
        if (stats)
            stats->verification_failed = true;
        throw std::runtime_error("DXIL verification: " + reason);
    }
    if (stats)
        stats->verified = true;
    if (audit)
        inventory(**module, stats->storage);
    if (header.stage > 1)
        throw dxbc::Unsupported("Unsupported shader stage");
    if (auto* entry = metadata(**module, pointees, p, options)) {
        auto start = Clock::now();
        Trace(*entry, p, options->outputs);
        stats->trace = std::chrono::duration<double>(Clock::now() - start).count();
    }
}
} // namespace

void Executable::release_computation() {
    auto& p = *program;
    Program declarations{p.stage, p.model, p.dxil, std::move(p.layout)};
    declarations.inputs = std::move(p.inputs);
    declarations.outputs = std::move(p.outputs);
    declarations.resources = std::move(p.resources);
    p = std::move(declarations);
}
std::expected<Executable, Error> import_program(const dxbc::Program& code, Options options,
                                                ImportStats& stats, bool audit) try {
    auto program = std::make_shared<Program>();
    auto& p = *program;
    p.model = {code.model >> 4, code.model & 15};
    p.dxil = {dx::GetDxilVersionMajor(code.version), dx::GetDxilVersionMinor(code.version)};
    if ((code.stage > 1 && !audit) || p.model.major != 6 ||
        p.model.minor > dx::kDxilReleasedMinor || p.dxil.major != 1 ||
        p.dxil.minor > dx::kDxilReleasedMinor)
        throw dxbc::Unsupported("Expected a DXIL 1.x SM6 vertex or pixel shader");
    if (code.version != dx::MakeDxilVersion(1, p.model.minor))
        throw std::runtime_error("DXIL version disagrees with shader model");
    p.stage = code.stage == 1 ? Stage::vertex : Stage::pixel;
    if ((options.stage && *options.stage != p.stage) ||
        (options.model && *options.model != p.model))
        return std::unexpected(Error{Failure::mismatch, "Unexpected shader stage or model"});

    Executable executable{program};
    auto start = Clock::now();
    decode(code, p, executable.diagnostics, &options, &stats, audit);
    stats.import = std::chrono::duration<double>(Clock::now() - start).count() - stats.trace;
    return executable;
} catch (const SelectionError& e) {
    return std::unexpected(Error{Failure::mismatch, e.what()});
} catch (const dxbc::Unsupported& e) {
    return std::unexpected(Error{Failure::unsupported, e.what()});
} catch (const std::runtime_error& e) {
    return std::unexpected(Error{Failure::malformed, e.what()});
}

std::expected<Analysis, Error> inspect(const dxbc::Container& container,
                                       const Executable& executable) try {
    auto& code = container.executable;
    auto& program = executable.program;
    auto& p = *program;
    Analysis result{program, {code.offset, code.bitcode.size()}};
    bool input = false, output = false;
    const dxbc::Part* stat = nullptr;
    bool duplicate = false;
    for (auto& part : container.parts) {
        if (part.tag == "ISG1" || part.tag == "OSG1") {
            bool in = part.tag == "ISG1";
            if (std::exchange(in ? input : output, true))
                throw std::runtime_error("Duplicate signature");
            signature(part, in ? result.inputs : result.outputs);
        } else if (part.tag == "STAT") {
            duplicate |= stat != nullptr;
            stat = &part;
        } else if (part.tag == "SFI0") {
            require(!result.features && part.bytes.size() == 8, "Invalid or repeated SFI0");
            result.features =
                dxbc::word(part.bytes, 0) | (uint64_t(dxbc::word(part.bytes, 4)) << 32);
        } else if (part.tag == "PSV0") {
            if (result.psv)
                throw std::runtime_error("Duplicate PSV0");
            result.psv = {part.offset, part.bytes.size()};
        }
    }
    result.diagnostics = executable.diagnostics;
    reconcile(result, true);
    reconcile(result, false);
    if (!stat || duplicate)
        result.diagnostics.emplace_back(duplicate ? "Ambiguous STAT reflection"
                                                  : "Missing STAT reflection");
    else
        try {
            auto header = dxbc::program(*stat);
            require(header.stage == code.stage && header.model == code.model &&
                        header.version == code.version,
                    "STAT profile mismatch");
            Program info{p.stage, p.model, p.dxil};
            decode(header, info, result.diagnostics);
            require(info.layout == p.layout, "STAT layout mismatch");
            reflect(result, std::move(info));
        } catch (const std::runtime_error& e) {
            result.diagnostics.push_back(std::string("Unavailable STAT reflection: ") + e.what());
        }
    return result;
} catch (const std::runtime_error& e) {
    return std::unexpected(Error{Failure::malformed, e.what()});
}

std::expected<Analysis, Error> analyse(dxbc::Bytes bytes, Options options) try {
    auto container = dxbc::read(bytes);
    ImportStats stats;
    auto executable = import_program(container.executable, options, stats);
    if (!executable)
        return std::unexpected(executable.error());
    return inspect(container, *executable);
} catch (const dxbc::Unsupported& e) {
    return std::unexpected(Error{Failure::unsupported, e.what()});
} catch (const std::runtime_error& e) {
    return std::unexpected(Error{Failure::malformed, e.what()});
}
} // namespace unweave::shader
