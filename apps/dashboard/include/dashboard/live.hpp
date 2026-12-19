#pragma once
#include <dashboard/data.hpp>
#include <dashboard/explorer.hpp>
#include <unweave/run.hpp>
namespace dashboard {
Explorer results(const unweave::Run&);
Explorer shader_results(const unweave::Run&);
Report report(const unweave::Progress&, const std::string& map, const unweave::Run* run = nullptr);
} // namespace dashboard
