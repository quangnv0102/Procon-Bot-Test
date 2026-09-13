#pragma once
// Thước đo toàn đội theo thứ tự tiêu chí thắng (composeScore), sàn nhiên liệu graduated, hàm tạo Action.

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
#include "plan/common/options.hpp"

namespace hexplanner {
namespace detail {

using Score = std::array<long long, 6>;

inline constexpr int kProtectOn = 1;
inline constexpr int kProtectReadyHard = 4;

inline Score composeScore(long long newMatch, long long newDaily, long long pieces,
                          long long ready, long long fuel, bool lastDay, int protectFuture) {
    if (lastDay) return {newMatch, newDaily, pieces, fuel, 0, 0};
    if (!(protectFuture & kProtectOn)) return {newMatch, newDaily, pieces, ready, fuel, 0};
    return {newMatch, newDaily, ready, pieces, fuel, 0};
}

inline int graduatedFuelFloor(int fuelCap, long long remainingSteps, int protectFuture) {
    if (!protectFuture) return 0;
    const double target = 3.0 / 5.0;
    const double r =
        remainingSteps > 0 ? static_cast<double>(fuelCap) / static_cast<double>(remainingSteps) : 0.0;
    return std::max(2, static_cast<int>(fuelCap * (target - r) / target));
}

inline hexsim::Action makeMove(int cell, int width) {
    return {hexsim::ActionType::Move, hex::indexToOffset(cell, width), 0};
}

inline hexsim::Action makeWait(int steps) {
    return {hexsim::ActionType::Wait, {}, steps};
}

using PathOption = hexplanner::PathOption;

}  // namespace detail

}  // namespace hexplanner
