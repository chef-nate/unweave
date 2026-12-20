#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <format>
#include <set>
#include <unweave/run.hpp>

namespace unweave {
std::string world_path(std::string map) {
    for (auto [prefix, root] : {std::pair{std::string_view("ShooterGame/Content/"), "/Game/"},
                                std::pair{std::string_view("Engine/Content/"), "/Engine/"}})
        if (map.starts_with(prefix))
            map.replace(0, prefix.size(), root);
    if (map.ends_with(".umap"))
        map.resize(map.size() - 5);
    if (!map.empty() && map.find('.') == map.npos)
        map += "." + map.substr(map.rfind('/') + 1);
    return map;
}

WorldKind classify_world(std::string_view path) {
    using enum WorldKind;
    if (!path.starts_with("/Game/Maps/") || path == "/Game/Maps/Duality/Duality_Mode_Alt4")
        return auxiliary;
    auto slash = path.rfind('/');
    auto stem = path.substr(slash + 1);
    auto parent = path.substr(0, slash);
    parent.remove_prefix(parent.rfind('/') + 1);
    auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : int(c); };
    if ((std::ranges::equal(parent, stem, {}, fold, fold) && stem != "AuxiliaryZones") ||
        (path.starts_with("/Game/Maps/Duel/") && stem.starts_with("Skirmish_") &&
         stem.size() == 10) ||
        path == "/Game/Maps/Poveglia/Range" || path == "/Game/Maps/PovegliaV2/RangeV2" ||
        path == "/Game/Maps/Menu/MainMenuV2" ||
        path == "/Game/Maps/PregameV2/CharacterSelectPersistentLevel")
        return primary;
    return sublevel;
}

std::vector<std::string> worlds(const asset::Inventory& inventory) {
    std::vector<std::string> paths;
    for (auto& container : inventory.containers)
        for (auto& package : container.packages)
            if (package.path.ends_with(".umap")) {
                auto path = world_path(package.path);
                path.resize(path.rfind('.'));
                paths.push_back(std::move(path));
            }
    std::ranges::sort(paths);
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    std::ranges::stable_sort(paths, {}, classify_world);
    return paths;
}

std::expected<Plan, std::string> resolve(const Request& r) {
    int choices =
        int(!r.world.empty()) + r.all_maps + !r.texture.empty() + !r.member.empty() + r.audit;
    if (choices > 1)
        return std::unexpected("Choose one workload");
    if (r.mip && r.texture.empty())
        return std::unexpected("--mip requires --texture");
    if (!r.member.empty() &&
        (r.member.size() != 40 ||
         r.member.find_first_not_of("0123456789abcdefABCDEF") != r.member.npos))
        return std::unexpected("Expected a 40-digit SM6 shader hash");
    bool standalone = r.audit || !r.member.empty();
    if (standalone && r.until == Endpoint::extract)
        return std::unexpected("Shader workloads require shader analysis");
    if (!r.texture.empty() && r.until == Endpoint::shader)
        return std::unexpected("Texture inspection ends at extraction");
    if (!shader_available && (standalone || r.until == Endpoint::shader || r.retain))
        return std::unexpected("Shader analysis is disabled in this build");
    bool analyse = standalone || (shader_available && r.texture.empty() && choices &&
                                  r.until != Endpoint::extract);
    if (r.retain && !analyse)
        return std::unexpected("--retain requires shader analysis");
    if (!choices && r.until != Endpoint::automatic)
        return std::unexpected("--until requires a workload");
    if (r.workers < 0 || r.workers > asset::mesh_batch_size)
        return std::unexpected(std::format("Expected 1 to {} workers", asset::mesh_batch_size));
    return Plan{!analyse     ? ShaderScope::none
                : r.audit    ? ShaderScope::audit
                : standalone ? ShaderScope::member
                             : ShaderScope::materials,
                r.workers ? r.workers
                : analyse ? 8
                          : 1};
}

std::expected<Request, std::string> arguments(int argc, char** argv, bool dashboard) {
    Request r;
    std::set<std::string_view> seen;
    int i = 1;
    while (i < argc && std::string_view(argv[i]).starts_with("--")) {
        std::string_view option = argv[i++];
        if (!seen.insert(option).second)
            return std::unexpected("Repeated option " + std::string(option));
        if (option == "--retain")
            r.retain = true;
        else if (option == "--audit-sm6")
            r.audit = true;
        else if (option == "--all-maps")
            r.all_maps = true;
        else {
            if (option != "--until" && option != "--workers" && option != "--mip" &&
                option != "--shader" && option != "--map" && option != "--texture")
                return std::unexpected("Unknown option " + std::string(option) + " (see --help)");
            if (i == argc || !*argv[i] || std::string_view(argv[i]).starts_with("--"))
                return std::unexpected("Missing value for " + std::string(option));
            std::string_view value = argv[i++];
            if (option == "--map") {
                r.world = world_path(std::string(value));
                if (r.world.empty())
                    return std::unexpected("Empty map");
            } else if (option == "--texture")
                r.texture = value;
            else if (option == "--shader")
                r.member = value;
            else if (option == "--until") {
                if (value == "extract")
                    r.until = Endpoint::extract;
                else if (value == "shader")
                    r.until = Endpoint::shader;
                else
                    return std::unexpected("Expected --until extract or shader");
            } else {
                size_t number{};
                auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
                if (ec != std::errc{} || end != value.data() + value.size())
                    return std::unexpected("Invalid number for " + std::string(option));
                if (option == "--mip")
                    r.mip = number;
                else if (!number || number > asset::mesh_batch_size)
                    return std::unexpected(
                        std::format("Expected 1 to {} workers", asset::mesh_batch_size));
                else
                    r.workers = int(number);
            }
        }
    }
    auto check = r;
    if (dashboard && r.discovery())
        check.all_maps = true; // Validate map settings without launching.
    if (auto plan = resolve(check); !plan)
        return std::unexpected(plan.error());
    auto env = [](const char* name) {
        auto s = std::getenv(name);
        return s ? s : "";
    };
    if (i == argc)
        r.inputs = {env("UNWEAVE_CONTAINERS"), env("UNWEAVE_KEY"), env("UNWEAVE_MAPPINGS"),
                    env("UNWEAVE_OODLE"), env("UNWEAVE_ZLIB")};
    else if (argc - i == 4 || argc - i == 5)
        r.inputs = {argv[i], argv[i + 1], argv[i + 2], argv[i + 3],
                    argc - i == 5 ? argv[i + 4] : ""};
    else
        return std::unexpected(usage);
    if (r.inputs.containers.empty() || r.inputs.key.empty() || r.inputs.mappings.empty() ||
        r.inputs.oodle.empty())
        return std::unexpected("Set UNWEAVE_CONTAINERS, UNWEAVE_KEY, UNWEAVE_MAPPINGS and "
                               "UNWEAVE_OODLE or supply positional paths");
    return r;
}
} // namespace unweave
