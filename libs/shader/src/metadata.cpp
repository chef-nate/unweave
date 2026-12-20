#include "DxilConstants.h"
#include "decode.hpp"
#include "dxbc.hpp"
#include <algorithm>
#include <bit>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Metadata.h>

namespace unweave::shader {
std::string type_name(llvm::Type* type) {
    if (auto* s = llvm::dyn_cast<llvm::StructType>(type); s && s->hasName())
        return s->getName().str();
    std::string result;
    llvm::raw_string_ostream out(result);
    type->print(out, false, true);
    return result;
}

namespace {
namespace dx = hlsl::DXIL;
using MD = llvm::Metadata;
using Fields = llvm::ArrayRef<llvm::MDOperand>;

MD* named(llvm::Module& module, llvm::StringRef name, bool optional = false) {
    auto* node = module.getNamedMetadata(name);
    if (!node && optional)
        return nullptr;
    if (!node || node->getNumOperands() != 1)
        throw std::runtime_error("Missing or repeated " + name.str());
    return node->getOperand(0);
}
Fields tuple(MD* md, std::optional<size_t> count = {}) {
    auto* node = llvm::dyn_cast_if_present<llvm::MDTuple>(md);
    require(node && (!count || node->getNumOperands() == *count), "Invalid DXIL metadata tuple");
    return node->operands();
}
llvm::Value* value(MD* md) {
    auto* v = llvm::dyn_cast_if_present<llvm::ValueAsMetadata>(md);
    require(v, "Expected DXIL metadata value");
    return v->getValue();
}
uint64_t integer(MD* md, unsigned bits) {
    auto* v = llvm::dyn_cast<llvm::ConstantInt>(value(md));
    require(v && v->getBitWidth() == bits, "Invalid DXIL integer field");
    return v->getZExtValue();
}
uint32_t number(MD* md) { return uint32_t(integer(md, 32)); }
uint32_t byte(MD* md) { return uint32_t(integer(md, 8)); }
std::string text(MD* md) {
    auto* s = llvm::dyn_cast_if_present<llvm::MDString>(md);
    require(s, "Expected DXIL metadata string");
    return s->getString().str();
}
Version version(MD* md) {
    auto v = tuple(md, 2);
    return {number(v[0]), number(v[1])};
}
void properties(MD* md, auto read) {
    if (!md)
        return;
    auto props = tuple(md);
    require(props.size() % 2 == 0, "Unpaired DXIL property");
    llvm::SmallVector<uint32_t> seen;
    for (size_t i = 0; i < props.size(); i += 2) {
        auto tag = number(props[i]);
        require(!llvm::is_contained(seen, tag) && props[i + 1],
                "Invalid or repeated DXIL property");
        seen.push_back(tag);
        read(tag, props[i + 1].get());
    }
}

void elements(MD* list, std::vector<SignatureElement>& result) {
    if (!list)
        return;
    for (auto& item : tuple(list)) {
        auto row = tuple(item, 11);
        SignatureElement e{number(row[0]), text(row[1]), byte(row[2]), byte(row[3]), byte(row[5])};
        for (auto& index : tuple(row[4]))
            e.indices.push_back(number(index));
        e.rows = number(row[6]);
        e.columns = byte(row[7]);
        e.start_row = int32_t(number(row[8]));
        e.start_column = int8_t(byte(row[9]));
        require(!e.name.empty() && e.rows && e.indices.size() == e.rows && e.columns &&
                    e.columns <= 4 && e.component &&
                    e.component <= uint32_t(dx::ComponentType::F64) &&
                    e.semantic < uint32_t(dx::SemanticKind::Invalid) &&
                    e.interpolation < uint32_t(dx::InterpolationMode::Invalid) &&
                    ((e.start_row == -1 && e.start_column == -1) ||
                     (e.start_row >= 0 && e.start_column >= 0 && e.start_column + e.columns <= 4 &&
                      uint64_t(e.start_row) + e.rows <= dx::kMaxSignatureTotalVectors)) &&
                    std::ranges::find(result, e.id, &SignatureElement::id) == result.end(),
                "Invalid DXIL signature element");
        properties(row[10], [&](uint32_t tag, MD* v) {
            if (tag == 0)
                e.stream = number(v);
            if (tag == 2)
                e.dynamic_mask = number(v);
            if (tag == 3)
                e.usage = number(v);
        });
        require(e.stream == 0 &&
                    (e.usage.value_or(0) | e.dynamic_mask.value_or(0)) < (1u << e.columns),
                "Invalid DXIL signature stream or mask");
        result.push_back(std::move(e));
    }
}

void resources(MD* list, const Pointees& pointees, Program& p) {
    if (!list)
        return;
    using Kind = dx::ResourceKind;
    auto classes = tuple(list, 4);
    for (unsigned i = 0; i < classes.size(); ++i) {
        if (!classes[i])
            continue;
        constexpr unsigned widths[] = {9, 11, 8, 8};
        for (auto& item : tuple(classes[i])) {
            auto row = tuple(item, widths[i]);
            Resource r{};
            auto& b = r.binding;
            b = {ResourceClass(i), number(row[0]), number(row[3]), number(row[4]), number(row[5])};
            require(b.count &&
                        (b.count == UINT32_MAX || uint64_t(b.lower) + b.count - 1 <= UINT32_MAX),
                    "Invalid resource register range");
            for (auto& previous : p.resources) {
                auto& a = previous.binding;
                if (a.category == b.category)
                    require(a.id != b.id &&
                                (a.space != b.space || a.upper() < b.lower || b.upper() < a.lower),
                            "Duplicate resource ID or overlapping register range");
            }
            r.name = text(row[2]);
            if (auto* ty = pointees.lookup(row[1]))
                r.type = type_name(ty);
            else {
                auto* symbol = value(row[1]);
                require(symbol->getType()->isPointerTy(), "Expected resource symbol");
                if (auto* global = llvm::dyn_cast<llvm::GlobalVariable>(symbol))
                    r.type = type_name(global->getValueType());
            }
            if (b.category == ResourceClass::cbuffer) {
                b.kind = uint32_t(Kind::CBuffer);
                r.bytes = number(row[6]);
            } else if (b.category == ResourceClass::sampler) {
                b.kind = uint32_t(Kind::Sampler);
                r.sampler_kind = number(row[6]);
                require(*r.sampler_kind < uint32_t(dx::SamplerKind::Invalid),
                        "Invalid sampler kind");
            } else {
                b.kind = number(row[6]);
                require(b.kind && b.kind < uint32_t(Kind::NumEntries) &&
                            Kind(b.kind) != Kind::Sampler && Kind(b.kind) != Kind::CBuffer,
                        "Invalid resource kind");
                if (b.category == ResourceClass::srv)
                    r.samples = number(row[7]);
                else {
                    r.coherent = integer(row[7], 1);
                    r.counter = integer(row[8], 1);
                    r.raster_ordered = integer(row[9], 1);
                }
                properties(row.back(), [&](uint32_t tag, MD* v) {
                    switch (tag) {
                    case 0:
                        r.component = number(v);
                        break;
                    case 1:
                        r.stride = number(v);
                        break;
                    case 2:
                        r.feedback = number(v);
                        break;
                    case 3:
                        r.atomic64 = number(v);
                        break;
                    case 4:
                        r.reorder_coherent = integer(v, 1);
                        break;
                    }
                });
            }
            p.resources.push_back(std::move(r));
        }
    }
}

void annotations(llvm::Module& module, Program& p) {
    auto* types = module.getNamedMetadata("dx.typeAnnotations");
    if (!types)
        return;
    for (auto* group : types->operands()) {
        auto list = tuple(group);
        require(list.size() % 2 == 1, "Invalid type annotation list");
        if (number(list[0]) != 0)
            continue; // Struct annotations only.
        for (size_t i = 1; i < list.size(); i += 2) {
            auto* type = llvm::dyn_cast<llvm::StructType>(value(list[i])->getType());
            auto info = tuple(list[i + 1]);
            require(type && !type->isOpaque() && info.size() >= type->getNumElements() + 1 &&
                        info.size() <= type->getNumElements() + 2,
                    "Invalid struct annotations");
            TypeAnnotation a{type_name(type), number(info[0])};
            for (unsigned j = 0; j < type->getNumElements(); ++j) {
                auto& f = a.fields.emplace_back();
                f.type = type_name(type->getElementType(j));
                properties(info[j + 1], [&](uint32_t tag, MD* v) {
                    switch (tag) {
                    case 2: {
                        auto matrix = tuple(v, 3);
                        f.matrix = {number(matrix[0]), number(matrix[1]), number(matrix[2])};
                        break;
                    }
                    case 3:
                        f.offset = number(v);
                        break;
                    case 6:
                        f.name = text(v);
                        break;
                    case 7:
                        f.component = number(v);
                        break;
                    case 8:
                        f.precise = integer(v, 1);
                        break;
                    case 13:
                        f.vector_size = number(v);
                        break;
                    }
                });
            }
            p.types.push_back(std::move(a));
        }
    }
}
} // namespace

llvm::Function* metadata(llvm::Module& module, const Pointees& pointees, Program& p,
                         const Options* options) {
    auto model = tuple(named(module, "dx.shaderModel"), 3);
    require(version(named(module, "dx.version")) == p.dxil &&
                text(model[0]) == stage_name(p.stage) &&
                Version{number(model[1]), number(model[2])} == p.model,
            "DXIL metadata disagrees with program header");
    if (auto* validator = named(module, "dx.valver", true))
        p.validator = version(validator);
    auto* list = named(module, "dx.resources", true);
    llvm::Function* function = nullptr;
    if (options) {
        auto entry = tuple(named(module, "dx.entryPoints"), 5);
        function = llvm::dyn_cast<llvm::Function>(value(entry[0]));
        p.entry = text(entry[1]);
        require(function && !function->isDeclaration() && !p.entry.empty() &&
                    function->getReturnType()->isVoidTy() && function->arg_empty() &&
                    !function->isVarArg(),
                "Invalid shader entry");
        for (auto attr : function->getAttributes().getFnAttrs())
            p.attributes.push_back(attr.getAsString());
        if (entry[2]) {
            auto signatures = tuple(entry[2], 3);
            require(!signatures[2], "Unexpected patch signature");
            elements(signatures[0], p.inputs);
            elements(signatures[1], p.outputs);
        }
        require(list == entry[3].get(), "Module and entry resources disagree");
        uint32_t wave = 0;
        properties(entry[4], [&](uint32_t tag, MD* v) {
            if (!tag)
                p.flags = integer(v, 64);
            else if (tag == 1 && p.stage == Stage::geometry) {
                auto fields = tuple(v, 5);
                auto& gs =
                    p.geometry.emplace(number(fields[0]), number(fields[1]), number(fields[2]),
                                       number(fields[3]), number(fields[4]));
                if (gs.primitive != uint32_t(dx::InputPrimitive::Triangle) ||
                    gs.topology != uint32_t(dx::PrimitiveTopology::TriangleStrip) ||
                    gs.streams != 1)
                    throw dxbc::Unsupported(
                        "Expected triangle input and one triangle strip stream");
                require(gs.max_vertices && gs.max_vertices <= dx::kMaxGSOutputVertexCount &&
                            gs.instances && gs.instances <= dx::kMaxGSInstanceCount,
                        "Invalid geometry limits");
            } else if (tag == 4 && p.stage == Stage::compute) {
                auto fields = tuple(v, 3);
                auto x = number(fields[0]), y = number(fields[1]), z = number(fields[2]);
                require(x && y && z && x <= dx::kMaxCSThreadGroupX && y <= dx::kMaxCSThreadGroupY &&
                            z <= dx::kMaxCSThreadGroupZ && x * y * z <= dx::kMaxCSThreadsPerGroup,
                        "Invalid compute group size");
                p.compute = Compute{{x, y, z}};
            } else if (tag == 11 && p.stage == Stage::compute) {
                wave = number(tuple(v, 1)[0]);
                require(p.model.minor >= 6 && std::has_single_bit(wave) &&
                            wave >= dx::kMinWaveSize && wave <= dx::kMaxWaveSize,
                        "Invalid wave size");
            } else
                p.other_properties.push_back(tag);
        });
        if (p.stage == Stage::compute) {
            require(p.compute && p.inputs.empty() && p.outputs.empty(), "Invalid compute entry");
            p.compute->wave_size = wave;
        }
        if (p.stage == Stage::geometry)
            require(p.geometry.has_value(), "Missing geometry properties");
    }
    resources(list, pointees, p);
    annotations(module, p);
    return function;
}

void reflect(Analysis& out, Program stat) {
    const auto& resources = out.program->resources;
    auto& reflection = out.reflection.emplace();
    reflection.types = std::move(stat.types);
    for (auto& row : stat.resources) {
        auto it = std::ranges::find(resources, row.binding, &Resource::binding);
        if (it == resources.end() || (!it->name.empty() && it->name != row.name) ||
            (!it->type.empty() && !row.type.empty() && it->type != row.type) ||
            it->samples != row.samples || it->bytes != row.bytes ||
            it->component != row.component || it->stride != row.stride ||
            it->sampler_kind != row.sampler_kind || it->feedback != row.feedback ||
            it->coherent != row.coherent || it->counter != row.counter ||
            it->raster_ordered != row.raster_ordered ||
            it->reorder_coherent != row.reorder_coherent) {
            out.diagnostics.push_back("Conflicting STAT resource " + row.name);
            continue;
        }
        if (row.name.empty())
            out.diagnostics.emplace_back("Unnamed STAT resource");
        reflection.names.push_back(
            {size_t(it - resources.begin()), std::move(row.name), std::move(row.type)});
    }
    if (reflection.names.size() != resources.size())
        out.diagnostics.push_back("Incomplete STAT resource information");
}
} // namespace unweave::shader
