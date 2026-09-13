#pragma once
// Dự đoán trạng thái đường ngày mai từ tải đã biết và kế hoạch hôm nay.

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <queue>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "game/hex_grid.hpp"
#include "game/pathfinding.hpp"
#include "plan/route/route_table.hpp"
#include "game/simulator.hpp"
#include "plan/common/fields.hpp"

namespace hexplanner {
namespace detail {

inline hexpath::Grid predictTomorrowGrid(
    const hexsim::Match& match,
    const std::vector<std::pair<int, const std::vector<hexsim::Action>*>>& agentPlans) {
    hexpath::Grid g = match.grid;
    const int n = g.width * g.height;
    std::vector<long long> planned(n, 0);
    for (const auto& [startCell, actions] : agentPlans) {
        int cell = startCell;
        for (const auto& action : *actions) {
            if (action.type == hexsim::ActionType::Wait) {
                planned[cell] += action.waitSteps;
            } else {
                planned[cell] += hexpath::moveCostOf(g.cells[cell]).steps;
                cell = hex::offsetToIndex(action.target, g.width);
            }
        }
    }
    const int teams = std::max<int>(1, static_cast<int>(match.teams.size()));
    const int day = match.currentDay;
    std::vector<int> otherOnRoad(n, 0);
    for (int cell : match.otherAgentCells)
        if (cell >= 0 && cell < n && g.cells[cell].terrain == hexpath::Terrain::Road)
            ++otherOnRoad[cell];
    for (int i = 0; i < n; ++i) {
        if (g.cells[i].terrain != hexpath::Terrain::Road) continue;
        double flow = static_cast<double>(planned[i]);
        if (day >= 1 && day - 1 < static_cast<int>(match.loadHistory.size()))
            flow += static_cast<double>(match.loadHistory[day - 1][i]) / teams;
        flow += static_cast<double>(otherOnRoad[i]) / teams;
        g.cells[i].roadState = flow >= match.jamThreshold    ? hexpath::RoadState::Jammed
                               : flow >= match.busyThreshold ? hexpath::RoadState::Busy
                                                             : hexpath::RoadState::Clear;
    }
    return g;
}

}  // namespace detail

}  // namespace hexplanner
