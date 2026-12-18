#include <iomanip>
#include <iostream>
#include <unweave/asset.hpp>

using namespace unweave::asset;

int main(int argc, char** argv) {
    if (argc != 5 && argc != 6) {
        std::cerr << "Usage: unweave-extract CONTAINERS KEY_FILE USMAP OODLE [ZLIB]\n";
        return 2;
    }
    auto session = Session::open({argv[1], argv[2], argv[3], argv[4], argc == 6 ? argv[5] : ""});
    if (!session) {
        std::cerr << "Open failed: " << session.error().message << '\n';
        return 1;
    }
    auto result = (*session)->discover();
    if (!result) {
        std::cerr << "Discovery failed: " << result.error().message << '\n';
        return 1;
    }
    for (auto& container : result->containers)
        std::cout << container.name << " " << container.packages.size() << " packages\n";
    for (auto& map : result->maps)
        std::cout << map << '\n';
    const auto& t = result->elapsed;
    auto ms = [](auto time) { return std::chrono::duration<double, std::milli>(time).count(); };
    std::cout << result->containers.size() << " mounted containers, " << result->package_count
              << " packages, " << result->maps.size() << " game map packages\n"
              << std::fixed << std::setprecision(2) << "Host " << ms(t.hosting)
              << " ms, initialize " << ms(t.initialization) << " ms, mount " << ms(t.mounting)
              << " ms, discover " << ms(t.discovery) << " ms\n";
}
