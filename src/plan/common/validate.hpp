#pragma once
// Kiểm kế hoạch cả đội theo luật (kề ô, ao, xăng lúc ra lệnh, tổng bước); mốc nạp lấy từ chính lộ trình xe tiếp liệu.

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
#include "plan/day/recombine.hpp"

namespace hexplanner {

// ---- Kiểm tra kế hoạch trước khi nạp vào simulator (phòng bug planner) ----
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

    // ---- XE TIẾP LIỆU THẬT SỰ Ở ĐÂU, TRONG KHOẢNG BƯỚC NÀO ----
    struct KhoangNap { int cell; int tu; int den; };
    std::vector<KhoangNap> khoangNap;
    bool coXeTiepLieu = false;
    for (size_t ri = 0; ri < plans.size(); ++ri) {
        if (team.agents[ri].type != hexsim::VehicleType::Refuel) continue;
        coXeTiepLieu = true;
        int c = hex::offsetToIndex(team.agents[ri].pos, g.width);
        int tu = 0, tt = 0;
        for (const auto& a : plans[ri]) {
            if (a.type == hexsim::ActionType::Wait) { tt += a.waitSteps; continue; }
            // Xe tiếp liệu không tốn nhiên liệu (mục 6) nhưng vẫn tốn bước, và
            // trong lúc di chuyển nó vẫn nằm ở Ô NGUỒN.
            tt += hexpath::moveCostOf(g.cells[c]).steps;
            khoangNap.push_back({c, tu, tt});
            c = hex::offsetToIndex(a.target, g.width);
            tu = tt;
        }
        khoangNap.push_back({c, tu, stepsToday});  // ô cuối: ở đó tới hết ngày
    }

    for (size_t ai = 0; ai < plans.size(); ++ai) {
        const auto& agent = team.agents[ai];
        bool patrol = agent.type == hexsim::VehicleType::Patrol;
        int cell = hex::offsetToIndex(agent.pos, g.width);
        int fuel = agent.fuel;
        int t = 0;
        auto duocNap = [&](int c, int a, int b) {
            if (!coXeTiepLieu) {
                for (const auto& h : hubs)
                    if (h.cell == c && h.from <= b) return true;
                return false;
            }
            for (const auto& k : khoangNap)
                if (k.cell == c && k.tu <= b && a < k.den) return true;
            return false;
        };
        for (const auto& action : plans[ai]) {
            if (action.type == hexsim::ActionType::Wait) {
                if (action.waitSteps <= 0) return fail("wait <= 0");
                t += action.waitSteps;
                if (patrol && duocNap(cell, t - action.waitSteps, t))
                    fuel = match.fuelCapacity;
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
                if (duocNap(cell, t, t)) fuel = match.fuelCapacity;  // nạp trước khi rời
                if (fuel < mc.fuel) return fail("not enough fuel");
                fuel -= mc.fuel;
            }
            t += mc.steps;
            cell = target;
            if (patrol && duocNap(cell, t, t)) fuel = match.fuelCapacity;
        }
        if (t > stepsToday) return fail("agent exceeds day steps");
    }
    return true;
}

}  // namespace hexplanner
