#pragma once
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unweave/shader.hpp>
#include <unweave/shader_resources.hpp>
#include <vector>

namespace unweave {
// Counts of static effects, independent of VS/PS signature components.
struct EffectCounts {
    uint32_t stores{}, partial_stores{}, emits{}, cuts{}, partial_streams{}, emitted{},
        partial_emitted{};
    uint32_t atomics{}, partial_atomics{}, waves{}, barriers{}, shared_loads{}, shared_stores{},
        shared_atomics{};
    uint32_t runtime{}, conditional{}, empty{}, incomplete{}, mixed{}, all_partial{},
        cross_invocation{};
    EffectCounts& operator+=(const EffectCounts&);
    bool operator==(const EffectCounts&) const = default;
    size_t sites() const { return stores + atomics + emits + cuts; }
    size_t partial() const { return partial_stores + partial_atomics + partial_streams; }
};
struct TraceCounts {
    EffectCounts effects;
    // Component requirements overlap both each other and dependency gaps.
    size_t runtime{}, conditional{}, bounds{}, termination{};
};
struct ShaderProgress {
    TraceCounts traces;
    size_t memberships{}, selected{}, processed{}, groups{}, unique{}, finished{}, decoded{},
        unsupported{}, malformed{}, failed_entries{}, complete{}, partial{}, discards{}, issues{},
        affected{}, parsed{}, verified{}, legacy{}, reflected{}, missing{}, invalid_stat{},
        graph_bytes{}, retained_bytes{}, reused{}, unchecked_stat{}, verification_failures{};
    size_t association_warnings{}, no_outputs{}, partial_discards{}, unresolved_discard{},
        entry_warnings{};
    bool limited() const {
        return association_warnings || unsupported || malformed || partial ||
               traces.effects.incomplete || failed_entries || entry_warnings || issues;
    }
    double selection{}, reading{}, imports{}, tracing{}, reflection{}, elapsed{};
};
struct ShaderResults {
    // The hierarchy remains in Run::materials. Indices address the unmodified
    // resource and archive tables. Membership order is the frozen resource index.
    struct Slot {
        std::optional<size_t> mesh, pipeline;
        size_t slot;
        bool operator==(const Slot&) const = default;
    };
    struct Member {
        size_t entry;
        std::vector<Slot> slots;
        bool operator==(const Member&) const = default;
    };
    struct Map {
        std::string owner;
        size_t resource, archive, map;
        std::vector<Member> members;
        bool operator==(const Map&) const = default;
    };
    struct State {
        size_t cache, state, stage;
        bool operator==(const State&) const = default;
    };
    struct Entry {
        size_t archive, index;
        bool processed{};
        std::vector<State> states;
        std::string container;
        std::optional<size_t> program;
        std::string error;
        std::vector<std::string> diagnostics;
        std::unique_ptr<asset::ShaderWrapper> wrapper;
        enum class Stat { absent, unchecked, available, failed } stat{};
        std::shared_ptr<const shader::Analysis> analysis;
    };
    struct Program {
        size_t first;
        std::shared_ptr<const shader::Program> computation;
        uint32_t stage, model;
        std::string error;
        bool unsupported{}, finished{};
        size_t complete{}, partial{}, discards{}, bytes{};
        TraceCounts traces;
        size_t partial_discards{};
        bool unresolved_discard{};
        struct Gap {
            size_t sites{};
            bool discard{};
            size_t effects{};
            std::vector<shader::Component> components;
        };
        std::map<std::string, Gap> gaps;
    };
    struct Count {
        size_t occurrences{}, programs{}, entries{}, outputs{}, effects{}, example{};
    };
    std::vector<Map> maps;
    std::vector<Entry> entries;
    std::vector<Program> programs;
    std::map<std::string, Count> causes;
    struct Profile {
        size_t entries{}, programs{}, decoded{}, unsupported{}, malformed{}, complete{}, partial{},
            affected{};
        EffectCounts effects;
        bool operator==(const Profile&) const = default;
    };
    std::map<std::string, Profile> profiles;
    std::map<std::string, size_t> layouts, storage;
};
std::string profile(uint32_t stage, uint32_t model);
} // namespace unweave
