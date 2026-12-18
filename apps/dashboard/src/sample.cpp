#include <dashboard/sample.hpp>
#include <algorithm>
#include <format>

namespace dashboard::sample {
Explorer issues() {
    Explorer data;
    struct Example {
        int count;
        const char *cause, *reason, *missing;
    };
    constexpr Example examples[] = {
        {42, "Ambiguous variant",
         "Both candidates match known material and vertex-factory constraints.",
         "Variant discriminator not recovered."},
        {28, "LOD request missing", "No shader request recorded for this mesh LOD.",
         "LOD-specific request."},
        {15, "Binding metadata", "Texture slot has no parameter mapping.", "Parameter metadata."},
        {9, "Unsupported opcode", "The instruction has no analysis handler.", "Opcode support."},
        {3, "Decode failure", "The program ends before its declared size.",
         "Complete program bytes."}};
    // Requests in the initial filtered view, in source order for tied counts.
    struct Request {
        int kind, id, mesh, lod, uses;
    };
    constexpr Request requests[] = {
        {0, 0xa1, 14, 2, 24}, {1, 0xb7, 87, 1, 16}, {0, 0xa2, 22, 0, 13}, {0, 0xa3, 34, 2, 8},
        {1, 0xb9, 92, 3, 7},  {1, 0xb3, 21, 2, 6},  {0, 0xa4, 57, 0, 6},  {1, 0xba, 145, 1, 5},
        {0, 0xa5, 5, 0, 5},   {0, 0xa6, 125, 2, 5}, {1, 0xb8, 145, 2, 4}, {0, 0xab, 6, 1, 4},
        {1, 0xbc, 76, 0, 4},  {0, 0xac, 85, 0, 3},  {1, 0xbd, 11, 1, 3},  {0, 0xad, 29, 0, 3},
        {1, 0xbe, 71, 1, 3},  {0, 0xae, 102, 3, 3}, {1, 0xbf, 115, 2, 2}, {0, 0xc0, 12, 0, 2},
        {1, 0xc1, 42, 1, 2},  {0, 0xc2, 28, 2, 2},  {0, 0xc3, 41, 0, 2},  {1, 0xc4, 103, 2, 2},
        {0, 0xc5, 64, 0, 2},  {1, 0xc6, 126, 1, 2}, {0, 0xc7, 72, 0, 2},  {0, 0xc8, 83, 3, 2},
    };
    auto add = [&](int kind, int id, int mesh, int lod, int count) {
        auto& ex = examples[kind];
        bool shader = kind >= 3;
        auto context = shader ? std::format("DXIL / PS / {}", mesh)
                              : std::format("Mesh_{:03} / LOD {}", mesh, lod);
        data.records.push_back(
            {std::format("{}-{:04X}", shader ? "SHD" : "REQ", id), shader ? "Shaders" : "Materials",
             ex.cause, context, count,
             shader ? context : std::format("Mesh_{:03} / section 0 / LOD {} / PS", mesh, lod),
             kind == 0 ? std::format("SHD-{:04X}, SHD-{:04X}", 0x3600 + id, 0x8d81 + id) : "—",
             ex.reason, ex.missing,
             shader      ? "analysis"
             : kind == 2 ? "resource binding"
                         : "shader selection",
             std::format("{} placements / {} assets", count, (count + 3) / 4)});
    };
    for (auto request : requests)
        add(request.kind, request.id, request.mesh, request.lod, request.uses);
    for (int k = 0; k < 5; k++) {
        auto left =
            examples[k].count - std::ranges::count(data.records, examples[k].cause, &Issue::cause);
        for (int i = 0; i < left; i++)
            add(k, 0x100 + data.records.size(), 200 + i, i % 4, k < 2 ? 1 : i % 12 + 1);
    }
    data.rules = {{Field::cause, 0, {examples[0].cause, examples[1].cause}},
                  {Field::origin, 0, {"Materials"}},
                  {Field::uses, 0, {}, "2"}};
    data.refresh();
    return data;
}
} // namespace dashboard::sample
