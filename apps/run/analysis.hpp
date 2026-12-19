#pragma once
#include <unweave/run.hpp>

namespace unweave {
void analyse_entries(Run&, asset::Session&, const Request&, std::stop_token,
                     const std::function<void()>&);
}
