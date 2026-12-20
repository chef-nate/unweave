#include <charconv>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <unweave/shader.hpp>

int main(int argc, char** argv) {
    using namespace unweave::shader;
    std::vector<Component> selected;
    auto usage = [] {
        std::cerr << "Usage: unweave-shader FILE [--output ELEMENT ROW COLUMN]...\n";
        return 1;
    };
    if (argc < 2)
        return usage();
    for (int i = 2; i < argc;) {
        if (argc - i < 4 || std::string_view(argv[i++]) != "--output")
            return usage();
        auto& c = selected.emplace_back();
        for (auto* part : {&c.element, &c.row, &c.column}) {
            std::string_view arg = argv[i++];
            auto [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), *part);
            if (error != std::errc{} || end != arg.data() + arg.size())
                return usage();
        }
    }
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    auto size = input.tellg();
    if (size < 0 || size > UINT32_MAX) {
        std::cerr << "Cannot open shader or invalid file size\n";
        return 1;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size)) {
        std::cerr << "Cannot read shader\n";
        return 1;
    }
    auto result = analyse(bytes, {.outputs = selected});
    if (!result) {
        std::cerr << result.error().message << '\n';
        return 1;
    }
    auto& p = *result->program;
    std::cout << stage_name(p.stage) << '_' << p.model.major << '_' << p.model.minor << " DXIL "
              << p.dxil.major << '.' << p.dxil.minor << ' ' << p.entry << " inputs "
              << p.inputs.size() << " outputs " << p.outputs.size() << " resources "
              << p.resources.size() << " samples " << p.samples.size() << '\n';
    auto& g = p.graph;
    for (auto& input : p.inputs)
        std::cout << std::format("Input {} {} rows {} columns {}\n", input.id, input.name,
                                 input.rows, input.columns);
    auto status = [](const Slice& s) {
        std::string result = s.complete() ? "complete" : "partial";
        auto req = s.requirements;
        if (req.inputs)
            result += " runtime";
        for (auto [flag, name] : {std::pair{Requirements::bounds, "bounds"},
                                  {Requirements::termination, "termination"},
                                  {Requirements::undefined, "undef"},
                                  {Requirements::poison, "poison"},
                                  {Requirements::unwritten, "unwritten"},
                                  {Requirements::arithmetic, "arithmetic"},
                                  {Requirements::invalid_access, "invalid-access"}})
            if (req.conditions & flag)
                result += std::string(" ") + name;
        return result;
    };
    if (p.geometry) {
        auto& gs = *p.geometry;
        std::cout << std::format(
            "Primitive {} topology {} streams {} max vertices {} instances {}\n", gs.primitive,
            gs.topology, gs.streams, gs.max_vertices, gs.instances);
    }
    if (p.compute) {
        auto [x, y, z] = p.compute->threads;
        std::cout << std::format("Group {}x{}x{} wave size {}\n", x, y, z, p.compute->wave_size);
    }
    if ((p.geometry || p.compute) && g.streams.empty() && g.stores.empty())
        std::cout << "No observable effects\n";
    for (auto& e : g.streams) {
        auto id = e.node;
        std::cout << std::format("{} #{} stream {} guard %{} {}\n",
                                 g[id].kind == Kind::emit ? "Emit" : "Cut", g[id].site, e.stream,
                                 uint32_t(g.guard(id)), status(g.slice(id)));
        for (auto& o : e.components)
            std::cout << std::format("  {}[{}].{} value %{} written %{} {}\n", o.component.element,
                                     o.component.row, o.component.column, uint32_t(o.value),
                                     uint32_t(o.written), status(g.slice(o)));
    }
    for (auto& access : g.stores) {
        auto id = access.node;
        std::cout << std::format("Resource write #{} opcode {} guard %{} {}\n", g[id].site,
                                 g[id].dxil, uint32_t(g.guard(id)), status(g.slice(id)));
    }
    for (auto& d : g.discards)
        std::cout << std::format("Discard #{} predicate %{} guard %{} effective %{} {}\n", d.site,
                                 uint32_t(d.predicate), uint32_t(d.guard), uint32_t(d.effective),
                                 status(g.slice(d.effective)));
    if (!g.slice(g.discarded).complete())
        std::cout << "Combined discard partial\n";
    for (auto& o : g.outputs) {
        auto c = o.component;
        auto slice = g.slice(o);
        std::set<uint32_t> inputs;
        for (auto child : slice.nodes)
            if (g[child].kind == Kind::input)
                inputs.insert(g[child].index);
        std::cout << std::format("Output {}[{}].{} value %{} written %{} visible %{} {} inputs",
                                 c.element, c.row, c.column, uint32_t(o.value), uint32_t(o.written),
                                 uint32_t(o.visible), status(slice));
        for (auto id : inputs)
            std::cout << " " << id;
        for (auto id : slice.issues)
            std::cout << " gap #" << p.issues[id].site;
        std::cout << "\n";
    }
    for (auto& issue : p.issues)
        std::cerr << "Instruction " << issue.site << " " << issue.message << '\n';
    for (auto& message : result->diagnostics)
        std::cerr << message << '\n';
    return result->diagnostics.empty() && p.issues.empty() ? 0 : 2;
}
