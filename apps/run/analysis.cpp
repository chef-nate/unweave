#include "analysis.hpp"
#include "executable.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <format>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/task_arena.h>
#include <tuple>
#include <unordered_map>

namespace unweave {
std::string profile(uint32_t stage, uint32_t model) {
    constexpr std::array names{"ps",       "vs",     "gs",           "hs",     "ds",         "cs",
                               "lib",      "raygen", "intersection", "anyhit", "closesthit", "miss",
                               "callable", "ms",     "as",           "node"};
    return std::format("{}_{}_{}", names.at(stage), model >> 4, model & 15);
}
EffectCounts& EffectCounts::operator+=(const EffectCounts& other) {
    stores += other.stores;
    partial_stores += other.partial_stores;
    atomics += other.atomics;
    partial_atomics += other.partial_atomics;
    waves += other.waves;
    barriers += other.barriers;
    shared_loads += other.shared_loads;
    shared_stores += other.shared_stores;
    shared_atomics += other.shared_atomics;
    cross_invocation += other.cross_invocation;
    emits += other.emits;
    cuts += other.cuts;
    partial_streams += other.partial_streams;
    emitted += other.emitted;
    partial_emitted += other.partial_emitted;
    runtime += other.runtime;
    conditional += other.conditional;
    empty += other.empty;
    incomplete += other.incomplete;
    mixed += other.mixed;
    all_partial += other.all_partial;
    return *this;
}
namespace {
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

void select(Run& run, const Request& request, std::stop_token stop) {
    auto& out = run.analysis;
    auto& catalog = *run.shaders;
    auto& stats = run.progress.analysis;
    auto warn = [&](std::string detail) {
        run.diagnostics.push_back({Phase::analysis, std::move(detail)});
        ++run.progress.warnings;
        ++stats.association_warnings;
    };
    std::map<std::pair<size_t, size_t>, size_t> selected;
    auto add = [&](size_t archive, size_t index) {
        auto [it, fresh] = selected.try_emplace({archive, index}, out.entries.size());
        if (fresh)
            out.entries.push_back({archive, index});
        return it->second;
    };
    std::ranges::sort(out.maps, {},
                      [](auto& m) { return std::tie(m.owner, m.resource, m.archive, m.map); });
    for (auto& use : out.maps) {
        if (stop.stop_requested())
            return;
        auto& a = catalog.archives[use.archive];
        auto& map = a.maps[use.map];
        for (size_t j = 0; j < map.count; ++j)
            use.members.push_back({add(use.archive, a.indices[map.first + j])});
        stats.memberships += map.count;
        auto& md = run.materials.at(use.owner)->resources[use.resource]->metadata;
        if (!md)
            continue;
        auto slots = [&](const asset::FrozenMap& group, std::optional<size_t> mesh) {
            auto attach = [&](const auto& rows, std::optional<size_t> pipeline) {
                for (size_t i = 0; i < rows.size(); ++i)
                    if (auto& slot = rows[i].shader) {
                        if (size_t(slot->resource) >= use.members.size()) {
                            warn("Frozen ordinal outside map · " + use.owner);
                            continue;
                        }
                        auto& member = use.members[slot->resource];
                        auto& entry = a.shaders[out.entries[member.entry].index];
                        // FShader copies the first four output hash bytes into SortKey.
                        if (entry.frequency != uint32_t(slot->frequency) ||
                            !entry.hash.starts_with(
                                std::format("{:08X}", std::byteswap(slot->sort_key)))) {
                            warn("Frozen shader identity mismatch · " + entry.hash + " · " +
                                 use.owner);
                            continue;
                        }
                        member.slots.push_back({mesh, pipeline, i});
                    }
            };
            attach(group.standalone, {});
            for (size_t i = 0; i < group.pipelines.size(); ++i)
                attach(group.pipelines[i].stages, i);
        };
        slots(md->root, {});
        for (size_t i = 0; i < md->meshes.size(); ++i)
            slots(md->meshes[i], i);
    }
    if (run.progress.scope != ShaderScope::materials) {
        auto hash = request.member;
        for (auto& c : hash)
            if (c >= 'a' && c <= 'f')
                c -= 'a' - 'A';
        for (size_t a = 0; a < catalog.archives.size(); ++a) {
            if (stop.stop_requested())
                return;
            auto& archive = catalog.archives[a];
            if (!archive.path.contains("PCD3D_SM6"))
                continue;
            for (size_t i = 0; i < archive.shaders.size(); ++i)
                if (run.progress.scope == ShaderScope::audit || archive.shaders[i].hash == hash)
                    out.entries.push_back({a, i});
        }
        if (out.entries.empty())
            run.error = asset::Error{asset::Stage::reading, "No matching SM6 shader entries"};
    }
    stats.selected = out.entries.size();
    std::unordered_multimap<std::string_view, size_t> hashes;
    for (size_t i = 0; i < out.entries.size(); ++i) {
        if (stop.stop_requested())
            return;
        auto& e = out.entries[i];
        hashes.emplace(catalog.archives[e.archive].shaders[e.index].hash, i);
    }
    for (size_t c = 0; c < catalog.pipelines.size(); ++c) {
        auto& cache = catalog.pipelines[c];
        if (cache.platform != 49)
            continue;
        for (size_t i = 0; i < cache.states.size(); ++i) {
            auto& stages = cache.states[i].stages;
            for (size_t j = 0; j < stages.size(); ++j) {
                // UE graphics descriptor order is VS, PS, GS, MS, AS.
                constexpr uint32_t graphics[]{0, 3, 4, 1, 2};
                auto frequency = stages.size() == 1 ? 5u : graphics[j];
                if (stages[j].find_first_not_of('0') == std::string::npos)
                    continue;
                auto [it, end] = hashes.equal_range(stages[j]);
                for (; it != end; ++it) {
                    auto& e = out.entries[it->second];
                    if (catalog.archives[e.archive].shaders[e.index].frequency == frequency)
                        e.states.push_back({c, i, j});
                    else
                        warn("Pipeline frequency mismatch · " + stages[j]);
                }
            }
        }
    }
}

void summarize(ShaderResults::Program& result, const shader::Program& p) {
    auto& g = p.graph;
    auto bytes = [](auto& v) { return sizeof(v.front()) * v.capacity(); };
    result.bytes = sizeof(g) + bytes(g.nodes) + bytes(g.children) + bytes(g.types) +
                   bytes(g.instructions) + bytes(g.blocks) + bytes(g.edges) + bytes(g.loops) +
                   bytes(g.reads) + bytes(g.definitions) + bytes(g.stores) + bytes(g.streams) +
                   bytes(g.writes) + bytes(g.discards) + bytes(g.outputs);
    result.discards = g.discards.size();
    result.complete = g.outputs.size();
    auto& counts = result.traces;
    auto& effects = counts.effects;
    for (auto& issue : p.issues)
        ++result.gaps[issue.message].sites;
    // An unknown effect can influence discard without an explicit discard
    // site, even in programs with no output signature.
    auto killed = g.slice(g.discarded);
    result.unresolved_discard = !killed.complete();
    for (auto i : killed.issues)
        result.gaps.at(p.issues[i].message).discard = true;
    if (result.unresolved_discard)
        for (auto& d : g.discards)
            result.partial_discards += !g.slice(d.effective).complete();
    using shader::Kind;
    if (p.compute)
        for (auto& n : g.nodes) {
            effects.waves += n.kind == Kind::wave;
            effects.barriers += n.kind == Kind::barrier;
            effects.shared_loads += n.kind == Kind::shared_load;
            effects.shared_stores += n.kind == Kind::shared_store;
            effects.shared_atomics += n.kind == Kind::shared_atomic;
        }
    std::vector<ShaderResults::Program::Gap*> affected;
    auto effect = [&](shader::NodeId id) {
        auto slice = g.slice(id);
        effects.runtime += slice.requirements.inputs != 0;
        effects.conditional += slice.requirements.conditions != 0;
        affected.clear();
        bool cross = false;
        for (auto i : slice.issues) {
            auto& issue = p.issues[i];
            cross |= issue.cross_invocation;
            auto* gap = &result.gaps.at(issue.message);
            if (!std::ranges::contains(affected, gap)) {
                ++gap->effects;
                affected.push_back(gap);
            }
        }
        effects.cross_invocation += cross;
        return !slice.complete();
    };
    for (auto& access : g.stores) {
        if (g[access.node].kind == Kind::atomic) {
            ++effects.atomics;
            effects.partial_atomics += effect(access.node);
        } else {
            ++effects.stores;
            effects.partial_stores += effect(access.node);
        }
    }
    for (auto& event : g.streams) {
        result.bytes += bytes(event.components);
        if (g[event.node].kind == shader::Kind::emit)
            ++effects.emits;
        else
            ++effects.cuts;
        effects.partial_streams += effect(event.node);
        for (auto& o : event.components) {
            ++effects.emitted;
            effects.partial_emitted += !g.slice(o).complete();
        }
    }
    if (p.compute || p.geometry) {
        effects.empty = !effects.sites();
        effects.mixed = effects.partial() && effects.partial() < effects.sites();
        effects.all_partial = !effects.empty && effects.partial() == effects.sites();
        effects.incomplete = effects.empty || effects.partial() || !g.slice(g.returned).complete();
    } else
        effects.incomplete = effects.partial() != 0;
    auto record = [&](shader::Requirements req) {
        counts.runtime += req.inputs != 0;
        counts.conditional += req.conditions != 0;
        counts.bounds += bool(req.conditions & shader::Requirements::bounds);
        counts.termination += bool(req.conditions & shader::Requirements::termination);
    };
    if (p.issues.empty()) {
        for (auto req : g.output_requirements())
            record(req);
        return;
    }
    for (auto& o : g.outputs) {
        auto slice = g.slice(o);
        record(slice.requirements);
        if (slice.complete())
            continue;
        --result.complete;
        ++result.partial;
        for (auto i : slice.issues) {
            auto& components = result.gaps.at(p.issues[i].message).components;
            if (components.empty() || components.back() != o.component)
                components.push_back(o.component);
        }
    }
}

struct Key {
    uint32_t stage, model, version;
    std::string bytes;
    bool operator==(const Key&) const = default;
    struct Hash {
        size_t operator()(const Key& k) const noexcept { return std::hash<std::string>{}(k.bytes); }
    };
};
struct Work {
    size_t entry;
    std::optional<dxbc::Container> code;
    shader::ImportStats stats;
    double reflection{};
    std::optional<size_t> duplicate;
};
void record(ShaderResults& out, ShaderProgress& p, const Work& w, bool audit) {
    auto& entry = out.entries[w.entry];
    auto cause = [&](const std::string& message) -> ShaderResults::Count& {
        auto& c = out.causes[message];
        if (!c.occurrences)
            c.example = w.entry;
        return c;
    };
    auto count = [&](const std::string& message, size_t sites = 1, size_t outputs = 0) {
        auto& c = cause(message);
        c.occurrences += sites;
        ++c.programs;
        c.outputs += outputs;
    };
    entry.processed = true;
    ++p.processed;
    if (!entry.error.empty()) {
        ++p.failed_entries;
        auto& c = cause(entry.error);
        ++c.occurrences;
        ++c.entries;
    }
    if (!entry.program)
        return;
    auto& program = out.programs[*entry.program];
    auto name = profile(program.stage, program.model);
    auto& distribution = out.profiles[name];
    ++distribution.entries;
    using Stat = ShaderResults::Entry::Stat;
    p.unchecked_stat += entry.stat == Stat::unchecked;
    p.reflection += w.reflection;
    if (program.error.empty() && entry.error.empty()) {
        if (entry.stat == Stat::available)
            ++p.reflected;
        else if (entry.stat == Stat::failed)
            ++p.invalid_stat;
        else
            ++p.missing;
        p.entry_warnings += !entry.diagnostics.empty();
        for (auto it = entry.diagnostics.begin(); it != entry.diagnostics.end(); ++it) {
            auto& c = cause(*it);
            ++c.occurrences;
            if (std::find(entry.diagnostics.begin(), it, *it) == it)
                ++c.entries;
        }
    }
    if (program.first != w.entry)
        return;
    ++p.finished;
    program.finished = true;
    ++distribution.programs;
    auto& stats = w.stats;
    p.imports += stats.import;
    p.tracing += stats.trace;
    p.parsed += stats.parsed;
    p.verified += stats.verified;
    p.legacy += stats.legacy;
    if (!stats.layout.empty())
        ++out.layouts[stats.layout];
    if (audit && stats.verified) {
        auto& s = stats.storage;
        for (auto [name, present] : {std::pair{"load", s.loads},
                                     {"store", s.stores},
                                     {"alloca", s.allocations},
                                     {"global", s.globals},
                                     {"gep", s.geps},
                                     {"aggregate", s.aggregates},
                                     {"constant expression", s.expressions},
                                     {"atomic", s.atomics},
                                     {"other pointer", s.other_pointer},
                                     {"i8 argument", s.byte_argument},
                                     {"i8 storage", s.byte_storage},
                                     {"legacy i8 storage", s.byte_storage && stats.legacy}})
            out.storage[name] += present;
        if (s.byte_storage)
            count("Potential i8 layout dependency", 1, program.partial);
    }
    if (!program.error.empty()) {
        p.verification_failures += stats.verification_failed;
        if (program.unsupported) {
            ++p.unsupported;
            ++distribution.unsupported;
        } else {
            ++p.malformed;
            ++distribution.malformed;
        }
        count(name + " · " + program.error);
        return;
    }
    ++distribution.decoded;
    distribution.partial += program.partial;
    distribution.complete += program.complete;
    distribution.affected += program.partial != 0;
    ++p.decoded;
    p.graph_bytes += program.bytes;
    auto& t = program.traces;
    p.traces.runtime += t.runtime;
    p.traces.conditional += t.conditional;
    p.traces.bounds += t.bounds;
    p.traces.termination += t.termination;
    p.traces.effects += t.effects;
    distribution.effects += t.effects;
    p.complete += program.complete;
    p.partial += program.partial;
    p.no_outputs += program.stage <= 1 && !program.complete && !program.partial;
    p.discards += program.discards;
    p.partial_discards += program.partial_discards;
    p.unresolved_discard += program.unresolved_discard;
    p.affected += program.partial != 0;
    for (auto& [message, gap] : program.gaps) {
        count(message, gap.sites, gap.components.size());
        out.causes.at(message).effects += gap.effects;
        p.issues += gap.sites;
    }
}
} // namespace

void analyse_entries(Run& run, asset::Session& session, const Request& request,
                     std::stop_token stop, const std::function<void()>& update) {
    auto& out = run.analysis;
    auto& p = run.progress.analysis;
    bool audit = run.progress.scope == ShaderScope::audit;
    auto start = Clock::now();
    select(run, request, stop);
    if (stop.stop_requested() || run.error)
        return;
    // UE hashes are hints only. Keep a bounded comparison copy for hashes
    // with further uses, and require byte equality for container reuse.
    struct Candidate {
        size_t remaining{}, entry{};
        std::vector<uint8_t> bytes;
    };
    std::unordered_map<std::string_view, Candidate> candidates;
    size_t comparison_bytes = 0;
    std::map<std::pair<size_t, uint32_t>, std::vector<size_t>> groups;
    for (size_t i = 0; i < out.entries.size(); ++i) {
        if (stop.stop_requested())
            return;
        auto& e = out.entries[i];
        auto& row = run.shaders->archives[e.archive].shaders[e.index];
        ++candidates[row.hash].remaining;
        groups[{e.archive, row.group}].push_back(i);
    }
    p.selection = elapsed(start);
    update();
    std::unordered_map<Key, size_t, Key::Hash> keys;
    std::vector<shader::Executable> executables;

    std::vector<Work> batch;
    std::vector<asset::ShaderPayload> payloads;
    size_t bytes = 0;
    oneapi::tbb::task_arena arena(run.progress.workers);
    auto flush = [&] {
        if (batch.empty() || stop.stop_requested())
            return;
        auto process = [&](size_t i) {
            auto& w = batch[i];
            auto& entry = out.entries[w.entry];
            if (!entry.program)
                return;
            auto& program = out.programs[*entry.program];
            if (program.first != w.entry)
                return;
            auto before = Clock::now();
            auto exe = shader::import_program(w.code->executable, {}, w.stats, audit);
            if (!exe) {
                w.stats.import = elapsed(before);
                program.error = exe.error().message;
                program.unsupported = exe.error().kind == shader::Failure::unsupported;
                return;
            }
            summarize(program, *exe->program);
            w.stats.trace = elapsed(before) - w.stats.import;
            if (request.retain)
                program.computation = exe->program;
            else
                exe->release_computation();
            executables[*entry.program] = std::move(*exe);
        };
        auto inspect = [&](size_t i) {
            auto& w = batch[i];
            auto& e = out.entries[w.entry];
            if (w.duplicate || !e.program || !out.programs[*e.program].error.empty())
                return;
            auto before = Clock::now();
            auto result = shader::inspect(*w.code, executables[*e.program]);
            w.reflection = elapsed(before);
            if (!result) {
                e.error = result.error().message;
                return;
            }
            using Stat = ShaderResults::Entry::Stat;
            if (result->reflection)
                e.stat = Stat::available;
            else if (e.stat == Stat::unchecked)
                e.stat = Stat::failed;
            e.diagnostics = result->diagnostics;
            if (request.retain)
                e.analysis = std::make_shared<const shader::Analysis>(std::move(*result));
        };
        arena.execute([&] {
            oneapi::tbb::parallel_for(size_t(0), batch.size(), process);
            oneapi::tbb::parallel_for(size_t(0), batch.size(), inspect);
        });
        for (auto& w : batch) {
            if (w.duplicate) {
                auto& source = out.entries[*w.duplicate];
                auto& e = out.entries[w.entry];
                e.analysis = source.analysis;
                e.stat = source.stat;
                e.error = source.error;
                e.diagnostics = source.diagnostics;
                ++p.reused;
            }
            record(out, p, w, audit);
        }
        if (request.retain)
            p.retained_bytes = p.graph_bytes;
        batch.clear();
        payloads.clear();
        bytes = 0;
        update();
    };
    for (auto& [key, entries] : groups) {
        if (stop.stop_requested())
            return;
        auto [a, g] = key;
        auto& archive = run.shaders->archives[a];
        if (bytes + archive.groups[g].unpacked > 32 * 1024 * 1024) {
            flush();
            if (stop.stop_requested())
                return;
        }
        auto before = Clock::now();
        auto payload = session.read_group(archive, g);
        p.reading += elapsed(before);
        ++p.groups;
        for (auto i : entries) {
            if (batch.size() == 256) {
                flush();
            }
            if (stop.stop_requested())
                return;
            auto& e = out.entries[i];
            auto& work = batch.emplace_back(i);
            if (!payload) {
                e.error = payload.error().message;
                continue;
            }
            e.container = payload->container;
            auto member = payload->member(archive, e.index);
            auto wrapper = asset::read_wrapper(member);
            if (!wrapper) {
                e.error = wrapper.error();
                continue;
            }
            auto data = member.subspan(wrapper->code_offset, wrapper->code_size);
            auto& code = work.code.emplace(dxbc::read(data));
            if (std::ranges::any_of(code.parts, [](auto& part) { return part.tag == "STAT"; }))
                e.stat = ShaderResults::Entry::Stat::unchecked;
            auto& h = code.executable;
            auto freq = archive.shaders[e.index].frequency;
            constexpr uint32_t frequency[]{3, 0, 4, 1, 2, 5};
            if ((h.stage < std::size(frequency) || freq < std::size(frequency)) &&
                (h.stage >= std::size(frequency) || frequency[h.stage] != freq)) {
                e.error = "Archive frequency disagrees with DXIL stage";
                continue;
            }
            if (request.retain)
                e.wrapper = std::make_unique<asset::ShaderWrapper>(std::move(*wrapper));
            auto& candidate = candidates.at(archive.shaders[e.index].hash);
            if (!candidate.bytes.empty() && std::ranges::equal(candidate.bytes, data)) {
                work.duplicate = candidate.entry;
                e.program = out.entries[candidate.entry].program;
            }
            if (!--candidate.remaining) {
                comparison_bytes -= candidate.bytes.size();
                candidates.erase(archive.shaders[e.index].hash);
            } else if (candidate.bytes.empty() &&
                       comparison_bytes + data.size() <= 96 * 1024 * 1024) {
                candidate.bytes.assign(data.begin(), data.end());
                comparison_bytes += data.size();
                candidate.entry = i;
            }
            if (work.duplicate)
                continue;
            auto [it, fresh] = keys.try_emplace(
                Key{h.stage,
                    h.model,
                    h.version,
                    {reinterpret_cast<const char*>(h.bitcode.data()), h.bitcode.size()}},
                out.programs.size());
            if (fresh) {
                out.programs.push_back({i, {}, h.stage, h.model});
                executables.emplace_back();
                ++p.unique;
            }
            e.program = it->second;
        }
        if (payload) {
            bytes += payload->bytes.size();
            payloads.push_back(std::move(*payload));
        }
        if (batch.size() == 256)
            flush();
    }
    flush();
}
} // namespace unweave
