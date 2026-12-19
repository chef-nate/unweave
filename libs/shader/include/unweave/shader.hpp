#pragma once
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace unweave::shader {
enum class Stage { pixel, vertex };
struct Version {
    uint32_t major, minor;
    bool operator==(const Version&) const = default;
};
struct Options {
    std::optional<Stage> stage;
    std::optional<Version> model;
};
enum class Failure { malformed, unsupported, mismatch };
struct Error {
    Failure kind;
    std::string message;
};

struct Range {
    size_t offset, size; // Relative to the DXBC container.
};
struct SignatureRow {
    std::string name;
    uint32_t index, stream, reg, system_value, component_type, min_precision;
    uint8_t mask, exclusive_mask; // Read on input, never written on output.
};
struct Program {
    Stage stage;
    Version model, dxil;
    std::string layout;
    bool legacy_override{};
};
struct Analysis {
    std::shared_ptr<const Program> program;
    Range bitcode;
    std::optional<Range> psv;
    std::vector<SignatureRow> inputs, outputs;
    std::vector<std::string> diagnostics;
};

std::expected<Analysis, Error> analyse(std::span<const uint8_t> container, Options options = {});
} // namespace unweave::shader
