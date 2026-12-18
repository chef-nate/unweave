#pragma once
#include <dashboard/explorer.hpp>
#include <array>

namespace dashboard::sample {
Explorer issues();
inline constexpr const char* scope = "Ascent  /  13.11.00";
inline constexpr int workers = 8, warnings = 12, errors = 0, material_warnings = 5;
inline constexpr int levels = 12, actors = 3420, instances = 8627;
inline constexpr double elapsed[] = {12.21, 4.82, 3.16, 2.74, 1.49};
struct Phase {
    const char* name;
    double seconds;
};
inline constexpr std::array<Phase, 4> extraction = {{{"Provider", 0.84},
                                                     {"World & scene", 1.48},
                                                     {"Mesh & textures", 2.06},
                                                     {"Shader archives", 0.44}}};
inline constexpr std::array<Phase, 4> materials = {{{"Shader selection", 0.42},
                                                    {"Preshaders", 0.81},
                                                    {"Resource binding", 1.06},
                                                    {"Outputs", 0.45}}};
struct Coverage {
    const char* label;
    int done, total;
    constexpr int missing() const { return total - done; }
};
inline constexpr Coverage meshes{"Meshes", 1212, 1212}, textures{"Textures", 922, 928},
    archives{"Shader archives", 14, 14}, shaders{"Shader associations", 6400, 6485},
    bindings{"Material bindings", 6176, 6485}, surfaces{"Packaged surfaces", 7500, 7812};
inline constexpr Coverage unresolved[] = {{"Shader selection", 85, 309},
                                          {"Resource binding", 173, 309},
                                          {"Unsupported expression", 51, 309}};
struct Event {
    const char *time, *message;
    bool warning = false;
};
inline const std::vector<Event> events[] = {
    {{"00:04.82", "Assets: 1,212 meshes, 922 textures"},
     {"00:07.98", "Shader analysis completed"},
     {"00:10.72", "309 material inputs unresolved", true},
     {"00:12.21", "312 surfaces omitted"}},
    {{"00:00.84", "Provider indexed"},
     {"00:02.32", "World and levels extracted"},
     {"00:04.38", "Mesh and textures extracted"},
     {"00:04.82", "Shader archives extracted"}},
    {{"00:07.98", "Shader analysis completed"},
     {"00:07.98", "Inspect request and shader record issues"}},
    {{"00:09.21", "Preshader evaluation finished"},
     {"00:10.27", "173 resource bindings unresolved", true},
     {"00:10.72", "309 inputs unresolved"}},
    {{"00:12.21", "Packaging completed with 312 surfaces omitted"}}};
inline constexpr const char* totals[] = {"12 warnings", "6 warnings", "97 records",
                                         "309 unresolved", "Partial"};
} // namespace dashboard::sample
