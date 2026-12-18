#include "host.hpp"
#include <algorithm>
#include <array>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

#include <unweave/asset.hpp>

namespace unweave::asset {
namespace {
using Clock = std::chrono::steady_clock;
std::mutex provider_mutex;
using Buffer = std::array<char, 2048>;
static_assert(sizeof(Row) == 16 && sizeof(int) == 4);

int receive(void* context, const char* bytes, int size, const Row* rows, int count) noexcept {
    try {
        if (!bytes || !rows || size < 0 || count < 1)
            return -1;
        auto& result = *static_cast<Inventory*>(context);
        for (int i = 0; i < count; ++i) {
            auto [id, length, kind] = rows[i];
            if (length <= 0 || length > size)
                return -1;
            std::string path(bytes, length);
            bytes += length;
            size -= length;
            if (kind == RowKind::container) {
                result.containers.emplace_back().name = std::move(path);
                continue;
            }
            if (result.containers.empty() || (kind != RowKind::pak && kind != RowKind::io_store))
                return -1;
            if (path.starts_with("ShooterGame/Content/Maps/") && path.ends_with(".umap"))
                result.maps.push_back(path);
            result.containers.back().packages.push_back(
                {std::move(path), kind == RowKind::io_store ? std::optional(id) : std::nullopt});
            ++result.package_count;
        }
        return size == 0 ? 0 : -1;
    } catch (...) {
        return -1;
    }
}

std::string copy_text(PathView view) {
    return {reinterpret_cast<const char*>(view.data), static_cast<size_t>(view.length)};
}

int receive_read(void* context, const ReadResult* row) noexcept {
    try {
        auto& result = *static_cast<PackageInfo*>(context);
        result.package.path = copy_text(row->file);
        if (row->has_id)
            result.package.id = row->id;
        result.name = copy_text(row->name);
        result.container = copy_text(row->container);
        result.export_count = row->exports;
        result.import_count = row->imports;
        if (row->index >= 0) {
            auto& selected = result.selected.emplace();
            selected.identity = {copy_text(row->object), copy_text(row->type), result.container,
                                 row->index};
            selected.property_count = row->properties;
            if (row->target_index >= 0)
                selected.reference =
                    Reference{copy_text(row->field),
                              {copy_text(row->target), copy_text(row->target_type),
                               copy_text(row->target_container), row->target_index}};
        }
        return 0;
    } catch (...) {
        return -1;
    }
}

int receive_scene(void* context, const char* bytes, int size, const SceneRow* rows,
                  int count) noexcept {
    try {
        auto& level = *static_cast<Level*>(context);
        auto take = [&](int length) {
            if (length < 0 || length > size)
                throw std::runtime_error("Invalid scene row");
            std::string result(bytes, length);
            bytes += length;
            size -= length;
            return result;
        };
        for (int i = 0; i < count; ++i) {
            const auto& row = rows[i];
            auto path = take(row.path_size);
            auto type = take(row.type_size);
            auto extra = take(row.extra_size);
            if (row.kind == SceneKind::issue) {
                level.issues.push_back(std::move(path));
                continue;
            }
            ObjectIdentity id{std::move(path), std::move(type),
                              row.kind == SceneKind::world ? extra : level.world.container,
                              row.index};
            auto link = row.link < 0 ? std::nullopt : std::optional(row.link);
            switch (row.kind) {
            case SceneKind::world:
                level.world = std::move(id);
                break;
            case SceneKind::level:
                level.persistent_level = std::move(id);
                break;
            case SceneKind::stream:
                level.streams.push_back(
                    {std::move(id), row.slot, std::move(extra), row.relative, row.world, {}});
                break;
            case SceneKind::actor:
                level.actors.push_back({std::move(id), row.slot, link});
                break;
            case SceneKind::component:
                level.components.push_back(
                    {std::move(id), row.slot < 0 ? std::nullopt : std::optional(row.slot), link,
                     std::move(extra), bool(row.flags & 1), bool(row.flags & 2),
                     bool(row.flags & 4),
                     row.flags & 8 ? std::optional(row.relative) : std::nullopt,
                     row.flags & 16 ? std::optional(row.world) : std::nullopt});
                break;
            default:
                return -1;
            }
        }
        return size == 0 ? 0 : -1;
    } catch (...) {
        return -1;
    }
}
} // namespace

std::expected<std::unique_ptr<Session>, Error> Session::open(const Inputs& inputs) {
    std::lock_guard guard(provider_mutex);
    auto stage = Stage::hosting;
    try {
        auto session = std::unique_ptr<Session>(new Session);
        auto start = Clock::now();
        auto& api = bridge();
        session->elapsed_.hosting = Clock::now() - start;
        stage = Stage::initialization;
        start = Clock::now();
        std::array paths{inputs.containers, inputs.key, inputs.mappings, inputs.oodle, inputs.zlib};
        constexpr std::array labels{"container directory", "AES key file", "usmap", "Oodle library",
                                    "zlib library"};
        std::array<std::u8string, 5> storage;
        std::array<PathView, 5> views{};
        for (size_t i = 0; i < paths.size(); ++i) {
            if (i == 4 && paths[i].empty())
                continue;
            if (paths[i].empty())
                return std::unexpected(Error{stage, std::string("Missing ") + labels[i]});
            storage[i] = std::filesystem::absolute(paths[i]).u8string();
            if (storage[i].size() > INT32_MAX || storage[i].contains(u8'\0') ||
                !(i == 0 ? std::filesystem::is_directory(paths[i])
                         : std::filesystem::is_regular_file(paths[i])))
                return std::unexpected(
                    Error{stage, std::string("Invalid ") + labels[i] + ": " + paths[i].string()});
            views[i] = {storage[i].data(), static_cast<int>(storage[i].size())};
        }
        Buffer error{};
        std::int64_t ticks = -1;
        session->handle_ =
            api.open(views.data(), sizeof(PathView), &ticks, error.data(), error.size());
        if (!session->handle_)
            return std::unexpected(Error{ticks >= 0 ? Stage::mounting : stage, error.data()});
        session->elapsed_.mounting = std::chrono::nanoseconds(ticks * 100);
        session->elapsed_.initialization = Clock::now() - start - session->elapsed_.mounting;
        return session;
    } catch (const std::exception& ex) {
        return std::unexpected(Error{stage, ex.what()});
    }
}

Session::~Session() {
    if (handle_) {
        std::lock_guard guard(provider_mutex);
        bridge().close(handle_);
    }
}

std::expected<Inventory, Error> Session::discover() {
    auto start = Clock::now();
    Inventory result;
    Buffer error{};
    {
        std::lock_guard guard(provider_mutex);
        if (bridge().discover(handle_, sizeof(Row), &result, receive, error.data(), error.size()))
            return std::unexpected(Error{Stage::discovery, error.data()});
    }
    if (!result.package_count)
        return std::unexpected(Error{Stage::discovery, "Mounted containers have no UE packages"});
    for (auto& container : result.containers)
        std::ranges::sort(container.packages, {}, &Package::path);
    std::ranges::sort(result.maps);
    result.maps.erase(std::unique(result.maps.begin(), result.maps.end()), result.maps.end());
    result.elapsed = elapsed_;
    result.elapsed.discovery = Clock::now() - start;
    return result;
}

std::expected<PackageInfo, Error> Session::read(std::string_view path) {
    if (path.empty() || path.size() > INT32_MAX || path.contains('\0'))
        return std::unexpected(Error{Stage::reading, "Invalid package or object path"});
    PathView view{reinterpret_cast<const char8_t*>(path.data()), static_cast<int>(path.size())};
    PackageInfo result{};
    Buffer error{};
    std::lock_guard guard(provider_mutex);
    if (bridge().read(handle_, &view, sizeof(ReadResult), &result, receive_read, error.data(),
                      error.size()))
        return std::unexpected(Error{Stage::reading, error.data()});
    return result;
}

std::expected<Scene, Error> Session::read_scene(std::string_view world, Scope scope,
                                                std::stop_token stop,
                                                const std::function<void(const Level&)>& progress) {
    Scene scene;
    const Error cancelled{Stage::reading, "Cancelled"};
    std::vector<std::size_t> ancestry;
    std::unordered_map<std::string, std::size_t> leaves;
    auto visit = [&](auto&& self, std::string_view path,
                     Transform placement) -> std::expected<std::size_t, Error> {
        if (stop.stop_requested())
            return std::unexpected(cancelled);
        if (path.empty() || path.size() > INT32_MAX || path.contains('\0'))
            return std::unexpected(Error{Stage::reading, "Invalid world path"});
        PathView view{reinterpret_cast<const char8_t*>(path.data()), static_cast<int>(path.size())};
        Level level{};
        level.placement = placement;
        Buffer error{};
        {
            std::lock_guard guard(provider_mutex);
            if (bridge().level(handle_, &view, &placement, sizeof(SceneRow), &level.coverage,
                               sizeof(Coverage), &level, receive_scene, error.data(), error.size()))
                return std::unexpected(Error{Stage::reading, error.data()});
        }
        if (std::ranges::any_of(
                ancestry, [&](auto i) { return scene.levels[i].world.path == level.world.path; }))
            return std::unexpected(Error{Stage::reading, "Streaming cycle at " + level.world.path});
        const auto index = scene.levels.size();
        scene.levels.push_back(std::move(level));
        if (progress)
            progress(scene.levels.back());
        if (scope == Scope::referenced) {
            if (scene.levels[index].streams.empty() && scene.levels[index].issues.empty())
                leaves.emplace(scene.levels[index].world.path, index);
            ancestry.push_back(index);
            // Child visits may move the levels vector. Retain only indices across visits.
            for (size_t i = 0; i < scene.levels[index].streams.size(); ++i) {
                if (stop.stop_requested())
                    return std::unexpected(cancelled);
                const auto& stream = scene.levels[index].streams[i];
                // Reuse a detached leaf only at the exact same placement. Each stream
                // still gets its own occurrence and no managed packages are retained.
                auto prior = leaves.find(stream.world);
                if (prior != leaves.end() &&
                    scene.levels[prior->second].placement == stream.world_transform) {
                    const auto next = scene.levels.size();
                    scene.levels.push_back(scene.levels[prior->second]);
                    if (progress)
                        progress(scene.levels.back());
                    scene.levels[index].streams[i].level = next;
                    continue;
                }
                auto child = self(self, stream.world, stream.world_transform);
                if (child)
                    scene.levels[index].streams[i].level = *child;
                else
                    scene.levels[index].issues.push_back(child.error().message);
            }
            ancestry.pop_back();
        }
        return index;
    };
    auto root = visit(visit, world, Transform{});
    if (stop.stop_requested())
        return std::unexpected(cancelled);
    if (!root)
        return std::unexpected(root.error());
    return scene;
}
} // namespace unweave::asset
