#include <charconv>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <unweave/shader.hpp>

int main(int argc, char** argv) {
    using namespace unweave::shader;
    std::vector<Component> selected;
    std::optional<Site> site;
    auto usage = [] {
        std::cerr << "Usage: unweave-shader FILE [--output ELEMENT ROW COLUMN]... [--site N]\n";
        return 1;
    };
    if (argc < 2)
        return usage();
    for (int i = 2; i < argc;) {
        auto option = std::string_view(argv[i++]);
        auto parse = [&](uint32_t& part) {
            if (i == argc)
                return false;
            std::string_view arg = argv[i++];
            auto [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), part);
            return error == std::errc{} && end == arg.data() + arg.size();
        };
        if (option == "--site" && !site) {
            if (!parse(site.emplace()))
                return usage();
        } else if (option == "--output") {
            auto& c = selected.emplace_back();
            if (!parse(c.element) || !parse(c.row) || !parse(c.column))
                return usage();
        } else
            return usage();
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
                                  {Requirements::invalid_access, "invalid-access"},
                                  {Requirements::convergence, "convergence"}})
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
        std::cout << "Partial · no observable effects\n";
    bool matched = false;
    auto include = [&](Site ordinal) {
        if (site && *site != ordinal)
            return false;
        matched = true;
        return true;
    };
    for (auto& e : g.streams) {
        auto id = e.node;
        if (!include(g[id].site))
            continue;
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
        if (!include(access.site))
            continue;
        auto slice = g.slice(id);
        std::cout << std::format("{} #{} opcode {} guard %{} mask {} alignment {} {} operands",
                                 g[id].kind == Kind::atomic ? "Atomic" : "Store", access.site,
                                 g[id].dxil, uint32_t(g.guard(id)), access.mask, access.alignment,
                                 status(slice));
        for (auto child : g.operands(id))
            std::cout << " %" << uint32_t(child);
        for (auto i : slice.issues)
            std::cout << " gap #" << p.issues[i].site;
        std::cout << "\n";
    }
    if (p.compute) {
        for (auto& event : g.events()) {
            using Type = Event::Type;
            std::string_view name;
            switch (event.type) {
            case Type::wave:
                name = "Wave";
                break;
            case Type::shared_atomic:
                name = "Shared atomic add";
                break;
            case Type::shared_load:
                name = "Shared load";
                break;
            case Type::shared_store:
                name = "Shared store";
                break;
            case Type::barrier:
                name = "Barrier";
                break;
            default:
                continue;
            }
            if (!include(event.site))
                continue;
            auto id = NodeId(event.index);
            std::cout << std::format("{} #{} guard %{}", name, event.site, uint32_t(g.guard(id)));
            if (event.type == Type::barrier)
                std::cout << " mode " << g[g.operands(id).front()].bits;
            else if (event.type == Type::wave)
                std::cout << " opcode " << g[id].dxil;
            else
                std::cout << " object %" << g[id].index << " index %"
                          << uint32_t(g.operands(id).front());
            std::cout << " " << status(g.slice(id)) << "\n";
        }
    }
    if (site && !matched) {
        std::cerr << "No such effect or group operation site\n";
        return 1;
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
    bool empty = (p.geometry || p.compute) && g.streams.empty() && g.stores.empty();
    return result->diagnostics.empty() && p.issues.empty() && !empty ? 0 : 2;
}
