#pragma once
#include <cstdlib>
#include <stdexcept>
#include <unweave/run.hpp>

// Skip only an unconfigured cook. A partial configuration is a test failure.
inline std::optional<unweave::asset::Inputs> cook_inputs() {
    if (!std::getenv("UNWEAVE_CONTAINERS"))
        return {};
    auto request = unweave::arguments(1, nullptr);
    if (!request)
        throw std::runtime_error(request.error());
    return request->inputs;
}
