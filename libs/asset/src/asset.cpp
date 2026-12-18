#include "host.hpp"
#include <algorithm>
#include <array>
#include <mutex>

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
} // namespace unweave::asset
