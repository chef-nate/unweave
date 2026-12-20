#pragma once
#include "dxbc.hpp"
#include <unweave/shader.hpp>

// Internal split for batch callers. A decoded executable can serve many
// containers. Only share it with containers having the same profile and bytes.
namespace unweave::shader {
struct ImportStats {
    double import{}, trace{};
    bool parsed{}, verified{}, verification_failed{}, legacy{};
    std::string layout;
    struct Storage {
        bool loads{}, stores{}, allocations{}, globals{}, geps{}, aggregates{}, expressions{},
            atomics{}, other_pointer{}, byte_argument{}, byte_storage{};
    } storage;
};
struct Executable {
    std::shared_ptr<Program> program;
    std::vector<std::string> diagnostics;
    // Keep only declarations required to check subsequent containers.
    void release_computation();
};
std::expected<Executable, Error> import_program(const dxbc::Program&, Options, ImportStats&,
                                                bool audit = false);
std::expected<Analysis, Error> inspect(const dxbc::Container&, const Executable&);
} // namespace unweave::shader
