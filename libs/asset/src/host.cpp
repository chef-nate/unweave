#include "host.hpp"
#include <coreclr_delegates.h>
#include <filesystem>
#include <hostfxr.h>
#include <nethost.h>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace unweave::asset {
namespace {
using namespace std::filesystem;

void check(int rc, const char* operation) {
    if (rc < 0)
        throw std::runtime_error(std::string(operation) + " failed (" + std::to_string(rc) +
                                 "). Check the .NET 10 runtime and bridge installation.");
}

auto load_host() {
    size_t size = 0;
    get_hostfxr_path(nullptr, &size, nullptr);
    std::vector<char_t> name(size);
    check(get_hostfxr_path(name.data(), &size, nullptr), "Locate hostfxr");
#ifdef _WIN32
    auto module = LoadLibraryW(name.data());
#else
    auto module = dlopen(name.data(), RTLD_NOW | RTLD_LOCAL);
#endif
    if (!module)
        throw std::runtime_error("Cannot load hostfxr from the installed .NET runtime");
    return module;
}

auto symbol(const char* name) {
    // Runtime delegates remain live for the process lifetime.
    static const auto module = load_host();
#ifdef _WIN32
    auto address = GetProcAddress(module, name);
#else
    auto address = dlsym(module, name);
#endif
    if (!address)
        throw std::runtime_error(std::string("Missing hostfxr symbol ") + name);
    return address;
}

Bridge initialize() {
    auto init = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(
        symbol("hostfxr_initialize_for_runtime_config"));
    auto delegate =
        reinterpret_cast<hostfxr_get_runtime_delegate_fn>(symbol("hostfxr_get_runtime_delegate"));
    auto close = reinterpret_cast<hostfxr_close_fn>(symbol("hostfxr_close"));

    const path dir = path(u8"" UNWEAVE_BRIDGE_DIR);
    const auto config = dir / "Unweave.Cue4ParseBridge.runtimeconfig.json";
    const auto dll = dir / "Unweave.Cue4ParseBridge.dll";
    hostfxr_handle context = nullptr;
    check(init(config.c_str(), nullptr, &context), "Initialize bridge runtime");
    void* loader = nullptr;
    int rc = delegate(context, hdt_load_assembly_and_get_function_pointer, &loader);
    close(context);
    check(rc, "Resolve assembly loader");
    auto load = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(loader);
    auto resolve = [&](const char* method) {
        void* entry = nullptr;
        check(load(dll.c_str(), path("Unweave.Bridge, Unweave.Cue4ParseBridge").c_str(),
                   path(method).c_str(), UNMANAGEDCALLERSONLY_METHOD, nullptr, &entry),
              method);
        return entry;
    };
    return {reinterpret_cast<decltype(Bridge::open)>(resolve("Open")),
            reinterpret_cast<decltype(Bridge::discover)>(resolve("Discover")),
            reinterpret_cast<decltype(Bridge::read)>(resolve("Read")),
            reinterpret_cast<decltype(Bridge::level)>(resolve("ReadLevel")),
            reinterpret_cast<decltype(Bridge::mesh)>(resolve("ReadMesh")),
            reinterpret_cast<decltype(Bridge::texture)>(resolve("ReadTexture")),
            reinterpret_cast<decltype(Bridge::decode_blocks)>(resolve("DecodeBlocks")),
            reinterpret_cast<decltype(Bridge::material)>(resolve("ReadMaterial")),
            reinterpret_cast<decltype(Bridge::catalog)>(resolve("ShaderCatalog")),
            reinterpret_cast<decltype(Bridge::group)>(resolve("ShaderGroup")),
            reinterpret_cast<decltype(Bridge::close)>(resolve("Close"))};
}
} // namespace
const Bridge& bridge() {
    static const Bridge instance = initialize();
    return instance;
}
} // namespace unweave::asset
