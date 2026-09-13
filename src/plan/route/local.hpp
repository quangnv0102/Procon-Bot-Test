#pragma once
// Tìm kiếm cục bộ trên thứ tự ghé quán (2-opt / Or-opt) và replay tiền tố của một tuyến đã có.

#include <algorithm>
#include <random>
#include <vector>

#include "plan/route/rollout.hpp"

namespace hexplanner {
namespace detail {

inline RouteResult localSearchSpotOrder(const BeamContext& ctx,
                                        const hexsim::AgentState& agent,
                                        const RouteResult& start,
                                        const std::vector<int>& ledger, std::mt19937& rng) {
    RouteResult best = start;
    if (best.collected.size() < 3) return best;  // dưới 3 quán thì không có gì để sắp lại
    std::vector<int> order = best.collected;

    const int kTries = 12;
    for (int t = 0; t < kTries; ++t) {
        if (std::chrono::steady_clock::now() >= ctx.deadline) break;
        std::vector<int> cand = order;
        size_t n = cand.size();
        if (n < 3) break;
        size_t i = rng() % n, j = rng() % n;
        if (i > j) std::swap(i, j);
        if (i == j) continue;
        if (rng() % 2 == 0) {
            std::reverse(cand.begin() + i, cand.begin() + j + 1);  // 2-opt
        } else {
            int moved = cand[j];                                   // Or-opt
            cand.erase(cand.begin() + j);
            cand.insert(cand.begin() + i, moved);
        }
        RouteResult built = buildRouteFromSpotOrder(ctx, agent, cand, ledger);
        if (built.score > best.score) {
            best = built;
            order = built.collected;  // nhận cải thiện rồi tiếp tục từ tuyến mới
        }
    }
    return best;
}

inline BeamNode replayPrefix(const BeamContext& ctx, const hexsim::AgentState& agent,
                             const RouteResult& route, size_t keepCollected,
                             const std::vector<int>& ledger) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    auto hubFromAt = [&](int c) {
        int from = kInf;
        for (const auto& h : ctx.router.hubs())
            if (h.cell == c) from = std::min(from, h.from);
        return from;
    };
    for (const auto& action : route.actions) {
        if (node.collected.size() >= keepCollected) break;
        if (action.type == hexsim::ActionType::Wait) {
            node.t += action.waitSteps;
            if (hubFromAt(node.cell) <= node.t) node.fuel = ctx.match.fuelCapacity;
            node.actions.push_back(action);
            continue;
        }
        int target = hex::offsetToIndex(action.target, ctx.match.grid.width);
        hexpath::MoveCost mc = hexpath::moveCostOf(ctx.match.grid.cells[node.cell]);
        if (hubFromAt(node.cell) <= node.t) node.fuel = ctx.match.fuelCapacity;
        node.fuel -= mc.fuel;
        node.t += mc.steps;
        node.cell = target;
        if (hubFromAt(node.cell) <= node.t) node.fuel = ctx.match.fuelCapacity;
        node.actions.push_back(action);
        int spot = ctx.spotAt[node.cell];
        if (spot >= 0 && spot < 128 && !node.visited.test(spot) && ledger[spot] > 0) {
            node.visited.set(spot);
            node.collected.push_back(spot);
            ++node.pieces;
            int brand = ctx.match.destinations[spot].franchiseId;
            if (!node.routeBrands.count(brand)) {
                if (!ctx.everBrands.count(brand)) ++node.newMatch;
                if (!ctx.todayBrands.count(brand)) ++node.newDaily;
                node.routeBrands.insert(brand);
            }
        }
    }
    return node;
}

}  // namespace detail
}  // namespace hexplanner
