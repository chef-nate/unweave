#include "reader.hpp"
#include <algorithm>
#include <set>
#include <unordered_set>

namespace unweave::asset {
namespace {
using Bytes = std::span<const uint8_t>;
void require(bool ok, const char* reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
Reader at(Bytes bytes, size_t offset) {
    require(offset <= bytes.size(), "Offset outside buffer");
    return Reader{bytes.subspan(offset)};
}
std::string hash(Reader& r) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(40);
    for (auto b : r.take(20)) {
        result += digits[b >> 4];
        result += digits[b & 15];
    }
    return result;
}
void package_store(ShaderCatalog& out, const std::string& owner, Reader r) {
    require(r.word() == 0x496f436e && r.word() == 3, "Expected package store v3");
    r.wide();
    auto n = r.word();
    Reader ids{r.take(uint64_t(n) * 8)};
    auto store = r.take(r.word());
    require(uint64_t(n) * 16 <= store.size(), "Truncated package store");
    std::unordered_set<uint64_t> seen;
    for (size_t i = 0; i < n; ++i) {
        auto id = ids.wide();
        auto offset = i * 16 + 8;
        auto view = at(store, offset);
        auto count = view.word();
        if (!count)
            continue;
        require(seen.insert(id).second, "Repeated package shader view");
        auto start = offset + view.word();
        require(start >= n * 16ULL, "Overlapping shader map view");
        auto data = at(store, start);
        require(count <= data.input.size() / 20, "Truncated shader map view");
        PackageMaps row{id, owner, {}};
        for (size_t j = 0; j < count; ++j)
            row.hashes.push_back(hash(data));
        out.packages.push_back(std::move(row));
    }
}
ShaderArchive archive(std::string owner, std::string path, Reader r) {
    ShaderArchive a{std::move(owner), std::move(path)};
    require(r.word() == 1, "Expected shader archive v1");
    auto table = [&](size_t stride) { return Reader{r.take(stride * r.word())}; };
    auto maps = table(20), shaders = table(20), chunks = table(12);
    auto map_rows = table(8), entries = table(8), groups = table(16), indices = table(4);
    require(r.input.empty(), "Trailing archive bytes");
    require(maps.input.size() / 20 == map_rows.input.size() / 8 &&
                shaders.input.size() / 20 == entries.input.size() / 8 &&
                chunks.input.size() / 12 == groups.input.size() / 16,
            "Mismatched archive arrays");
    while (!indices.input.empty()) {
        auto index = indices.word();
        require(index < shaders.input.size() / 20, "Invalid shader index");
        a.indices.push_back(index);
    }
    while (!maps.input.empty()) {
        auto& m = a.maps.emplace_back(hash(maps), 0, 0);
        m.first = map_rows.word();
        m.count = map_rows.word();
        require(uint64_t(m.first) + m.count <= a.indices.size(), "Invalid map slice");
    }
    while (!entries.input.empty()) {
        auto packed = entries.wide();
        a.shaders.push_back({hash(shaders), uint32_t(packed & 15),
                             uint32_t(packed >> 4 & 0x3fffffff), uint32_t(packed >> 34), 0});
    }
    while (!groups.input.empty()) {
        ShaderGroup g{{}, groups.word(), groups.word(), groups.word(), groups.word()};
        std::ranges::copy(chunks.take(12), g.chunk.begin());
        require(g.chunk.back() == 9 && g.packed && g.packed <= g.unpacked &&
                    g.unpacked <= 64 * 1024 * 1024,
                "Invalid group chunk or lengths");
        require(uint64_t(g.first) + g.count <= a.indices.size(), "Invalid group slice");
        auto slice = std::span(a.indices).subspan(g.first, g.count);
        std::vector<uint32_t> offsets;
        for (auto i : slice) {
            auto& s = a.shaders[i];
            require(s.group == a.groups.size() && s.offset < g.unpacked,
                    "Inconsistent shader group membership");
            offsets.push_back(s.offset);
        }
        offsets.push_back(g.unpacked);
        std::ranges::sort(offsets);
        for (auto i : slice) {
            auto& s = a.shaders[i];
            s.size = *std::ranges::upper_bound(offsets, s.offset) - s.offset;
        }
        a.groups.push_back(g);
    }
    for (auto& s : a.shaders)
        require(s.size > 0, "Unassigned shader");
    return a;
}
PipelineCache pipeline(std::string owner, std::string path, Reader r) {
    PipelineCache cache{std::move(owner), std::move(path), r.word(), r.word(), r.wide()};
    std::vector<std::set<std::string>> expected;
    cache.states = r.rows([&] {
        PipelineState p{r.word(), r.word(), r.word(), r.number()};
        auto hashes = r.rows([&] { return r.text(); });
        expected.emplace_back(hashes.begin(), hashes.end());
        return p;
    });
    cache.bytes = r.bytes();
    require(r.input.empty() && cache.toc <= cache.bytes.size(), "Bad pipeline cache length");
    for (size_t i = 0; i < cache.states.size(); ++i) {
        auto& p = cache.states[i];
        require(uint64_t(p.offset) + p.size <= cache.toc, "Bad PSO span");
        Reader desc{at(cache.bytes, p.offset).take(p.size)};
        p.kind = desc.word();
        require(p.kind <= 1, "Unsupported pipeline descriptor kind");
        std::set<std::string> found;
        for (int j = 0; j < (p.kind ? 5 : 1); ++j) {
            auto& h = p.stages.emplace_back(hash(desc));
            if (h.find_first_not_of('0') != h.npos)
                found.insert(h);
        }
        require(found == expected[i], "Pipeline stage hashes disagree with TOC");
    }
    return cache;
}
struct CatalogRead {
    ShaderCatalog out;
    std::stop_token stop;
};
int receive(void* context, int kind, const PathView* owner, const PathView* file,
            const uint8_t* data, int length) noexcept {
    try {
        auto& job = *static_cast<CatalogRead*>(context);
        if (job.stop.stop_requested())
            return 1;
        auto& out = job.out;
        auto path = copy_text(*file);
        const auto package_count = out.packages.size();
        Reader r{{data, size_t(length)}};
        try {
            switch (kind) {
            case 0:
                package_store(out, copy_text(*owner), r);
                break;
            case 1:
                out.archives.push_back(archive(copy_text(*owner), path, r));
                break;
            case 2:
                out.pipelines.push_back(pipeline(copy_text(*owner), path, r));
                break;
            default:
                out.issues.push_back(path + ": " +
                                     std::string(reinterpret_cast<const char*>(data), length));
            }
        } catch (const std::exception& e) {
            out.packages.resize(package_count);
            out.issues.push_back(path + ": " + e.what());
        }
        return 0;
    } catch (...) {
        return -1;
    }
}
int payload(void* context, const PathView* owner, const uint8_t* data, int length) noexcept {
    try {
        auto& out = *static_cast<ShaderPayload*>(context);
        out.container = copy_text(*owner);
        out.bytes.assign(data, data + length);
        return 0;
    } catch (...) {
        return -1;
    }
}
} // namespace
std::expected<std::shared_ptr<const ShaderCatalog>, Error>
Session::shader_catalog(std::stop_token stop) {
    CatalogRead job{{}, stop};
    std::array<char, 2048> error{};
    std::lock_guard guard(provider_mutex);
    if (stop.stop_requested())
        return std::unexpected(Error{Stage::reading, "Shader inventory cancelled"});
    if (catalog_)
        return catalog_;
    if (bridge().catalog(handle_, &job, receive, error.data(), error.size()))
        return std::unexpected(Error{Stage::reading, error.data()});
    if (stop.stop_requested())
        return std::unexpected(Error{Stage::reading, "Shader inventory cancelled"});
    auto result = std::make_shared<const ShaderCatalog>(std::move(job.out));
    if (result->issues.empty())
        catalog_ = result;
    return result;
}
std::expected<ShaderPayload, Error> Session::read_group(const ShaderArchive& a, size_t index) {
    if (index >= a.groups.size() || a.container.size() > INT32_MAX)
        return std::unexpected(Error{Stage::reading, "Invalid shader group request"});
    auto& g = a.groups[index];
    ShaderPayload result{.chunk = g.chunk};
    PathView owner{reinterpret_cast<const char8_t*>(a.container.data()), int(a.container.size())};
    std::array<char, 2048> error{};
    std::lock_guard guard(provider_mutex);
    if (bridge().group(handle_, &owner, g.chunk.data(), int(g.packed), int(g.unpacked), &result,
                       payload, error.data(), error.size()))
        return std::unexpected(Error{Stage::reading, a.path + " group " + std::to_string(index) +
                                                         ": " + error.data()});
    return result;
}
Bytes ShaderPayload::member(const ShaderArchive& archive, size_t index) const {
    auto& s = archive.shaders.at(index);
    auto& g = archive.groups.at(s.group);
    require(g.chunk == chunk && bytes.size() == g.unpacked && s.size &&
                uint64_t(s.offset) + s.size <= bytes.size(),
            "Wrong shader group or invalid member bounds");
    return Bytes(bytes).subspan(s.offset, s.size);
}
std::expected<ShaderWrapper, std::string> read_wrapper(Bytes member) try {
    ShaderWrapper w{};
    require(member.size() >= 60, "Short shader wrapper");
    size_t optional = at(member, member.size() - 4).word();
    require(optional >= 4 && optional <= member.size() - 56, "Invalid optional footer size");
    Reader extra{member.last(optional).first(optional - 4)};
    std::array<bool, 256> seen{};
    while (!extra.input.empty()) {
        auto key = extra.byte();
        require(!seen[key], "Duplicate optional field");
        seen[key] = true;
        auto size = extra.word();
        w.optional.push_back({key, member.size() - 4 - extra.input.size(), size});
        Reader value{extra.take(size)};
        if (key == 'p') {
            require(size == 5, "Expected five packed counts");
            std::ranges::copy(value.input, w.counts.begin());
        }
        if (key == 'u') {
            w.names = value.rows([&] {
                auto n = value.number();
                require(n >= 0, "Unsupported wide buffer name");
                auto s = value.take(n);
                if (!n)
                    return std::string{};
                require(!s.back() && std::ranges::count(s, 0) == 1, "Invalid buffer name");
                return std::string(reinterpret_cast<const char*>(s.data()), n - 1);
            });
            require(value.input.empty(), "Trailing uniform names");
        }
    }
    require(seen['p'] && seen['u'], "Missing D3D12 resource records");
    Reader r{member.first(member.size() - optional)};
    w.table_bits = r.word();
    for (auto& table : w.tables) {
        auto n = r.word();
        require(n <= r.input.size() / 4, "Resource table exceeds wrapper");
        table.reserve(n);
        while (n--)
            table.push_back(r.word());
    }
    size_t width = std::bit_width(w.table_bits);
    require(width <= w.tables[3].size() && width <= w.names.size(),
            "Missing layout hash or buffer name");
    uint32_t covered = 0;
    for (uint32_t t : {0, 1, 2, 4}) {
        auto& table = w.tables[t];
        if (!width && table.empty())
            continue;
        require(table.size() > width && table.back() == UINT32_MAX,
                "Invalid resource token terminator");
        std::array<uint32_t, 32> offsets{};
        for (size_t i = width; i + 1 < table.size(); ++i) {
            auto token = table[i], slot = token >> 24;
            require(slot < width && (w.table_bits & (1u << slot)) &&
                        (i == width || token >= table[i - 1]),
                    "Invalid resource token");
            if (!offsets[slot])
                offsets[slot] = uint32_t(i);
            covered |= 1u << slot;
            w.bindings.push_back({t, slot, (token >> 8) & 65535, token & 255});
        }
        require(std::equal(table.begin(), table.begin() + width, offsets.begin()),
                "Invalid token offsets");
    }
    require(covered == w.table_bits, "Incomplete resource table");
    auto code = r.input;
    w.code_size = code.size();
    w.code_offset = member.size() - optional - code.size();
    require(r.word() == 0x43425844, "Expected DXBC after resource tables");
    r.take(20);
    require(r.word() == code.size(), "DXBC length mismatch");
    auto count = r.word();
    require(count <= r.input.size() / 4, "Truncated DXBC part table");
    size_t end = 32 + 4ULL * count;
    std::vector<uint32_t> offsets;
    while (count--)
        offsets.push_back(r.word());
    std::ranges::sort(offsets);
    for (auto off : offsets) {
        require(off == end, "DXBC part overlap or gap");
        auto part = at(code, off);
        auto tag = part.word(), length = part.word();
        Reader data{part.take(length)};
        end += 8ULL + length;
        require(tag != 0x52444853 && tag != 0x58454853, "Legacy program in DXIL wrapper");
        if (tag != 0x4c495844)
            continue;
        require(!w.dxil_size, "Repeated DXIL part");
        w.stage = data.word() >> 16;
        require(w.stage <= 15 && data.word() * 4ULL == length && data.word() == tag,
                "Invalid DXIL program header");
        data.word();
        auto start = data.word(), size = data.word();
        require(start >= 16 && size >= 4 && 8ULL + start + size <= length,
                "Invalid DXIL bitcode range");
        w.dxil_offset = w.code_offset + off + 16ULL + start;
        w.dxil_size = size;
        require(at(member, w.dxil_offset).word() == 0xdec04342, "Missing bitcode header");
    }
    require(end == code.size() && w.dxil_size, "Missing DXIL or trailing bytes");
    return w;
} catch (const std::exception& e) {
    return std::unexpected(e.what());
}
} // namespace unweave::asset
