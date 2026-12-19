#include <fstream>
#include <iostream>
#include <unweave/shader.hpp>

int main(int argc, char** argv) {
    using namespace unweave::shader;
    if (argc != 2) {
        std::cerr << "Usage: unweave-shader FILE\n";
        return 1;
    }
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    auto size = input.tellg();
    if (size < 0 || size > UINT32_MAX) {
        std::cerr << "Cannot open shader or invalid file size\n";
        return 1;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size)) {
        std::cerr << "Cannot read shader\n";
        return 1;
    }
    auto result = analyse(bytes);
    if (!result) {
        std::cerr << result.error().message << '\n';
        return 1;
    }
    auto& p = *result->program;
    std::cout << (p.stage == Stage::vertex ? "vs" : "ps") << '_' << p.model.major << '_'
              << p.model.minor << " DXIL " << p.dxil.major << '.' << p.dxil.minor << ' ' << p.entry
              << " inputs " << p.inputs.size() << " outputs " << p.outputs.size() << " resources "
              << p.resources.size() << " samples " << p.samples.size() << '\n';
    for (auto& issue : p.issues)
        std::cerr << "Instruction " << issue.site << " " << issue.message << '\n';
    for (auto& message : result->diagnostics)
        std::cerr << message << '\n';
    return result->diagnostics.empty() && p.issues.empty() ? 0 : 2;
}
