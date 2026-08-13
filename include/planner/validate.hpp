#pragma once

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

#include "../hex_grid.hpp"
#include "../pathfinding.hpp"
#include "../route_table.hpp"
#include "../simulator.hpp"
#include "recombine.hpp"

namespace hexplanner {

// ---- Kiểm tra kế hoạch trước khi nạp vào simulator (phòng bug planner) ----
//
// Mô phỏng khô đúng luật: kề 6 hướng, không vào ao, đủ nhiên liệu lúc ra lệnh,
// tổng bước không vượt số bước của ngày. Nạp nhiên liệu tính CONSERVATIVE theo
// cửa sổ hub (xe tiếp liệu phải đã đến nơi mới nạp được).
inline bool validatePlan(const hexsim::Match& match, int teamIdx,
                         const std::vector<std::vector<hexsim::Action>>& plans,
                         const std::vector<HubWindow>& hubs, std::string* reason = nullptr) {
    const auto& team = match.teams[teamIdx];
    const auto& g = match.grid;
    const int stepsToday = match.stepsPerDay[match.currentDay];
    auto fail = [&](const std::string& why) {
        if (reason) *reason = why;
        return false;
    };
    if (plans.size() != team.agents.size()) return fail("plan/agent count mismatch");

    for (size_t ai = 0; ai < plans.size(); ++ai) {
        const auto& agent = team.agents[ai];
        bool patrol = agent.type == hexsim::VehicleType::Patrol;
        int cell = hex::offsetToIndex(agent.pos, g.width);
        int fuel = agent.fuel;
        int t = 0;
        auto hubFromAt = [&](int c) {
            int from = kInf;
            for (const auto& h : hubs)
                if (h.cell == c) from = std::min(from, h.from);
            return from;
        };
        for (const auto& action : plans[ai]) {
            if (action.type == hexsim::ActionType::Wait) {
                if (action.waitSteps <= 0) return fail("wait <= 0");
                t += action.waitSteps;
                if (patrol && hubFromAt(cell) <= t) fuel = match.fuelCapacity;
                continue;
            }
            int target = hex::offsetToIndex(action.target, g.width);
            auto nbs = hex::neighbors(hex::indexToOffset(cell, g.width), g.width, g.height);
            bool adjacent = std::any_of(nbs.begin(), nbs.end(), [&](const hex::Offset& o) {
                return hex::offsetToIndex(o, g.width) == target;
            });
            if (!adjacent) return fail("move to non-adjacent cell");
            hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
            if (!mc.passable) return fail("move from pond");
            if (!hexpath::moveCostOf(g.cells[target]).passable) return fail("move into pond");
            if (patrol) {
                if (hubFromAt(cell) <= t) fuel = match.fuelCapacity;  // nạp trước khi rời hub
                if (fuel < mc.fuel) return fail("not enough fuel");
                fuel -= mc.fuel;
                // Cùng ô với hub >= 1 checkpoint trong lúc rời (lệnh >= 2 bước).
                if (mc.steps >= 2 && hubFromAt(cell) <= t + mc.steps - 1) fuel = match.fuelCapacity;
            }
            t += mc.steps;
            cell = target;
            if (patrol && hubFromAt(cell) <= t) fuel = match.fuelCapacity;
        }
        if (t > stepsToday) return fail("agent exceeds day steps");
    }
    return true;
}

}  // namespace hexplanner
