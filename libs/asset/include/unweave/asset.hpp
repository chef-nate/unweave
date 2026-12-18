#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace unweave::asset {
// Paths to the local cook and supporting files. Only zlib may be empty.
struct Inputs {
    std::filesystem::path containers, key, mappings, oodle, zlib;
};

enum class Stage : std::uint8_t { hosting, initialization, mounting, discovery, reading };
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

struct ObjectIdentity {
    std::string path, class_name, container;
    int export_index; // Zero-based within the owning package.
};

struct Reference {
    std::string field;
    ObjectIdentity target;
};

struct ExportInfo {
    ObjectIdentity identity;
    int property_count;
    // One direct Parent, PersistentLevel or StaticMesh link when present.
    std::optional<Reference> reference;
};

struct PackageInfo {
    Package package;
    std::string name, container;
    int export_count, import_count;
    std::optional<ExportInfo> selected;
};

class Session {
  public:
    static std::expected<std::unique_ptr<Session>, Error> open(const Inputs&);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    // All returned paths and IDs remain valid after the session closes.
    std::expected<Inventory, Error> discover();
    // Physical package filename or /Root/Package[.Export[:Child.Nested]] in UTF-8.
    // Package-only reads leave selected empty. Discovery is independent.
    std::expected<PackageInfo, Error> read(std::string_view path);

  private:
    Session() = default;
    void* handle_ = nullptr;
    Timings elapsed_{};
};
} // namespace unweave::asset
