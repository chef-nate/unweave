#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace unweave::asset {
// Paths to the local cook and supporting files. Only zlib may be empty.
struct Inputs {
    std::filesystem::path containers, key, mappings, oodle, zlib;
};

enum class Stage : std::uint8_t { hosting, initialization, mounting, discovery };
struct Error {
    Stage stage;
    std::string message;
};

struct Package {
    std::string path;
    std::optional<std::uint64_t> id; // IoStore package ID, absent for PAK entries.
};

struct Container {
    std::string name;
    std::vector<Package> packages;
};

struct Timings {
    std::chrono::nanoseconds hosting, initialization, mounting, discovery;
};

struct Inventory {
    std::vector<Container> containers;
    std::size_t package_count = 0;
    std::vector<std::string> maps; // Unique game .umap paths, including sublevels.
    Timings elapsed{};
};

class Session {
  public:
    static std::expected<std::unique_ptr<Session>, Error> open(const Inputs&);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    // All returned paths and IDs remain valid after the session closes.
    std::expected<Inventory, Error> discover();

  private:
    Session() = default;
    void* handle_ = nullptr;
    Timings elapsed_{};
};
} // namespace unweave::asset
