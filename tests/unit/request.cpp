#include <stdexcept>
#include <unweave/run.hpp>

using namespace unweave;
int main() {
    auto check = [](bool ok) {
        if (!ok)
            throw std::runtime_error("Unexpected workload resolution");
    };
    Request map{.world = "/Game/Maps/Ascent/Ascent.Ascent"};
    auto automatic = resolve(map).value();
    check(automatic.workers == (shader_available ? 8 : 1) &&
          automatic.scope == (shader_available ? ShaderScope::materials : ShaderScope::none));
    map.until = Endpoint::extract;
    check(resolve(map)->scope == ShaderScope::none && resolve(map)->workers == 1);
    map.until = Endpoint::shader;
    check(resolve(map).has_value() == shader_available);
    check(!resolve({.world = "world", .audit = true}) &&
          !resolve({.all_maps = true, .member = "bad"}) &&
          !resolve({.texture = "path", .until = Endpoint::shader}) &&
          !resolve({.audit = true, .member = "bad"}) &&
          !resolve({.until = Endpoint::extract, .audit = true}) && !resolve({.mip = 0}) &&
          !resolve({.workers = asset::mesh_batch_size + 1}) &&
          !resolve({.world = "world", .until = Endpoint::extract, .retain = true}));
    check(resolve({.texture = "path", .mip = 0})->scope == ShaderScope::none &&
          resolve({})->scope == ShaderScope::none);
    auto parse = [](std::vector<std::string> args, bool dashboard = false) {
        args.insert(args.begin(), "test");
        args.insert(args.end(), {"paks", "key", "mappings", "oodle"});
        std::vector<char*> argv;
        for (auto& arg : args)
            argv.push_back(arg.data());
        return arguments(int(argv.size()), argv.data(), dashboard);
    };
    check(!parse({"--shaders"}) && !parse({"--map", "a", "--all-maps"}) &&
          !parse({"--workers", "0"}) && !parse({"--workers", "4x"}) &&
          !parse({"--map", "a", "--map", "b"}) && !parse({"--until", "extract"}) &&
          !parse({"--until", "package"}) && !parse({"--map", "--all-maps"}));
    auto options = parse({"--until", "extract", "--workers", "2"}, true).value();
    check(options.discovery() && options.workers == 2 && options.until == Endpoint::extract);
    auto bulk = parse({"--all-maps", "--workers", "4"}).value();
    check(bulk.all_maps && resolve(bulk)->scope == automatic.scope && resolve(bulk)->workers == 4);
    check(parse({"--audit-sm6"}).has_value() == shader_available &&
          parse({"--map", "m", "--until", "shader"}).has_value() == shader_available);
    asset::Inventory inv;
    inv.containers.push_back(
        {"a",
         {{"Engine/Content/Maps/Entry.umap"},
          {"ShooterGame/Content/Maps/FoxTrot/Foxtrot.umap"},
          {"ShooterGame/Content/Maps/SharedSubLevels/AuxiliaryZones/AuxiliaryZones.umap"},
          {"ShooterGame/Content/Maps/FoxTrot/Foxtrot.umap"}}});
    auto list = worlds(inv);
    check(list.size() == 3 && classify_world(list[0]) == WorldKind::primary &&
          classify_world(list[1]) == WorldKind::sublevel &&
          classify_world(list[2]) == WorldKind::auxiliary &&
          world_path(list[0]) == "/Game/Maps/FoxTrot/Foxtrot.Foxtrot");
}
