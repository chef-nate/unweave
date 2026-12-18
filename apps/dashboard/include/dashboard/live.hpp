#pragma once
#include <dashboard/data.hpp>
#include <unweave/run.hpp>
namespace dashboard {
Report report(const unweave::Progress&, const std::string& map, const unweave::Run* run = nullptr);
}
