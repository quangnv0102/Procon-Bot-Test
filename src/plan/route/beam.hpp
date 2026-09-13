#pragma once
// Beam search lộ trình nhiều chặng cho một xe tuần tra: RouteResult, BeamContext, BeamNode,
// chấm điểm (routeScore), chốt lộ trình (finalizeNode), beamSearchPatrol.

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cstdint>
#include <limits>
#include <random>
#include <set>
#include <vector>

#include "game/hex_grid.hpp"
#include "game/pathfinding.hpp"
#include "game/simulator.hpp"
#include "plan/route/route_table.hpp"
#include "plan/common/fields.hpp"
#include "plan/common/traffic.hpp"

namespace hexplanner {
namespace detail {

// ---- Beam search lộ trình nhiều chặng cho một xe tuần tra ----

struct RouteResult {
    std::vector<hexsim::Action> actions;
    std::vector<int> collected;  // index điểm đến, theo thứ tự thu
    std::set<int> brands;
    int pieces = 0;
    int endCell = -1;
    int endFuel = 0;
    int usedSteps = 0;
    bool ready = false;
    Score score{};
};

struct BeamContext {
    const hexsim::Match& match;
    RouteTable& router;
    const std::vector<int>& spotCell;   // cell index của mỗi điểm đến
    const std::vector<int>& spotAt;     // cell -> index điểm đến (-1 nếu không)
    const std::set<int>& everBrands;    // đã thu cả trận + đã lên kế hoạch hôm nay
    const std::set<int>& todayBrands;   // đã thu/lên kế hoạch hôm nay
    int budgetSteps;
    int fuelFloor;
    bool lastDay;
    int protectFuture;  // 0/1/2 — xem composeScore
    std::chrono::steady_clock::time_point deadline;
    const std::vector<int>* hubReserve = nullptr;
    const BangGiaTriMai* giaTriMai = nullptr;
    int bienAnToan = 0;
    const std::vector<StepField>* truongQuan = nullptr;
};

inline int requiredFuelReserve(const BeamContext& ctx, int cell) {
    if (ctx.hubReserve && cell >= 0 && cell < static_cast<int>(ctx.hubReserve->size())) {
        int need = (*ctx.hubReserve)[cell];
        if (need < kInf) return need;
    }
    return ctx.fuelFloor;
}

struct BeamNode {
    int cell, fuel, t;
    std::bitset<128> visited;
    std::vector<int> collected;
    std::set<int> routeBrands;
    std::vector<hexsim::Action> actions;
    int newMatch = 0, newDaily = 0, pieces = 0;

    Score beamScore(int fuelFloor) const {
        return {newMatch, newDaily, fuel >= fuelFloor ? 1 : 0, pieces, fuel, -t};
    }
};

inline void collectAlongPath(const BeamContext& ctx, const std::vector<int>& ledger,
                             BeamNode& node, const PathOption& option) {
    for (int cell : option.cells) {
        node.actions.push_back(makeMove(cell, ctx.match.grid.width));
        int spot = ctx.spotAt[cell];
        if (spot < 0 || spot >= 128) continue;
        if (node.visited.test(spot)) continue;
        if (ledger[spot] <= 0) continue;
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
    node.cell = option.cells.empty() ? node.cell : option.cells.back();
    node.fuel = option.endFuel;
    node.t += option.steps;
}

inline Score routeScore(const BeamContext& ctx, int newMatch, int newDaily, int pieces, bool ready,
                        int fuel, int t, int endCell = -1) {
    if (ctx.lastDay) return {newMatch, newDaily, pieces, -t, 0, 0};
    if (ctx.giaTriMai && endCell >= 0) fuel = ctx.giaTriMai->giaTri(endCell, fuel);
    if (!(ctx.protectFuture & kProtectOn))
        return {newMatch, newDaily, pieces, ready ? 1 : 0, fuel, -t};

    if (ctx.protectFuture & kProtectReadyHard) {
        return {ready ? 1 : 0, newMatch, newDaily, pieces, fuel, -t};
    }
    return {newMatch, newDaily, ready ? 1 : 0, pieces, fuel, -t};
}

// Đánh giá một node như một lộ trình hoàn chỉnh: hoặc dừng tại chỗ, hoặc (nếu
// nhiên liệu dưới sàn) nối thêm chặng quay về hub để được nạp đầy cho ngày sau.
inline RouteResult finalizeNode(const BeamContext& ctx, const std::vector<int>& ledger,
                                const BeamNode& node) {
    uint32_t mask = ctx.router.activeMask(node.t);
    bool atHub = ctx.router.isHubCell(node.cell, mask);
    bool readyHere = atHub || node.fuel >= requiredFuelReserve(ctx, node.cell) + ctx.bienAnToan;
    RouteResult best;
    best.actions = node.actions;
    best.collected = node.collected;
    best.brands = node.routeBrands;
    best.pieces = node.pieces;
    best.endCell = node.cell;
    best.endFuel = atHub ? ctx.match.fuelCapacity : node.fuel;
    best.usedSteps = node.t;
    best.ready = readyHere;
    best.score = routeScore(ctx, node.newMatch, node.newDaily, node.pieces, readyHere, best.endFuel,
                            node.t, node.cell);

    if (!ctx.lastDay && !readyHere) {
        // Thử chặng "về hub": chọn phương án ít bước nhất tới một hub active.
        for (const auto& hub : ctx.router.hubs()) {
            if (hub.cell < 0 || hub.from > node.t) continue;
            for (const auto& option :
                 ctx.router.routes(node.cell, node.fuel, mask, hub.cell, ctx.budgetSteps)) {
                if (node.t + option.steps > ctx.budgetSteps) continue;
                BeamNode extended = node;
                collectAlongPath(ctx, ledger, extended, option);  // đường về vẫn thu ké được
                RouteResult candidate;
                candidate.actions = extended.actions;
                candidate.collected = extended.collected;
                candidate.brands = extended.routeBrands;
                candidate.pieces = extended.pieces;
                candidate.endCell = extended.cell;
                candidate.endFuel = ctx.match.fuelCapacity;  // kết thúc tại hub -> nạp đầy
                candidate.usedSteps = extended.t;
                candidate.ready = true;
                candidate.score = routeScore(ctx, extended.newMatch, extended.newDaily,
                                             extended.pieces, true, candidate.endFuel, extended.t);
                if (candidate.score > best.score) best = candidate;
            }
        }
    }
    return best;
}

inline RouteResult beamSearchPatrol(const BeamContext& ctx, const hexsim::AgentState& agent,
                                    const std::vector<int>& ledger, const PlannerOptions& opts, int limitPieces = -1) {
    BeamNode root;
    root.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    root.fuel = agent.fuel;
    root.t = 0;

    RouteResult best = finalizeNode(ctx, ledger, root);
    std::vector<BeamNode> frontier{root};
    const size_t spotCount = std::min<size_t>(ctx.spotCell.size(), 128);

    for (int depth = 0; depth < opts.maxLegs && !frontier.empty(); ++depth) {
        if (std::chrono::steady_clock::now() >= ctx.deadline) break;
        std::vector<BeamNode> children;
        for (const auto& node : frontier) {
            if (std::chrono::steady_clock::now() >= ctx.deadline) break;
            uint32_t mask = ctx.router.activeMask(node.t);
            for (size_t s = 0; s < spotCount; ++s) {
                if (node.visited.test(s)) continue;
                if (ledger[s] <= 0) continue;
                if (limitPieces >= 0 && node.pieces >= limitPieces) continue;
                const auto& options = ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[s],
                                                        ctx.budgetSteps);
                int branch = 0;
                for (const auto& option : options) {
                    if (node.t + option.steps > ctx.budgetSteps) continue;
                    if (++branch > opts.pathBranch) break;
                    BeamNode child = node;
                    collectAlongPath(ctx, ledger, child, option);
                    children.push_back(std::move(child));
                }
            }
            if (node.fuel < ctx.match.fuelCapacity) {
                for (const auto& hub : ctx.router.hubs()) {
                    if (hub.cell < 0) continue;
                    if (node.cell == hub.cell) {
                        // Đứng sẵn tại điểm hẹn nhưng xe tiếp liệu chưa tới:
                        // đợi tại chỗ tới lúc nó đến là được nạp.
                        if (hub.from > node.t && hub.from <= ctx.budgetSteps) {
                            BeamNode child = node;
                            child.actions.push_back(makeWait(hub.from - node.t));
                            child.t = hub.from;
                            child.fuel = ctx.match.fuelCapacity;
                            children.push_back(std::move(child));
                        }
                        continue;
                    }
                    for (const auto& option : ctx.router.routes(node.cell, node.fuel, mask, hub.cell,
                                                                ctx.budgetSteps)) {
                        int arrive = node.t + option.steps;
                        int refillAt = std::max(arrive, hub.from);
                        if (refillAt > ctx.budgetSteps) continue;
                        BeamNode child = node;
                        collectAlongPath(ctx, ledger, child, option);  // dọc đường vẫn thu ké
                        if (refillAt > arrive) child.actions.push_back(makeWait(refillAt - arrive));
                        child.t = refillAt;
                        child.fuel = ctx.match.fuelCapacity;
                        children.push_back(std::move(child));
                        break;  // một phương án tới hub là đủ (đường ít bước nhất)
                    }
                }
            }
        }
        if (children.empty()) break;
        if (static_cast<int>(children.size()) > opts.beamWidth) children.resize(opts.beamWidth);
        for (const auto& child : children) {
            RouteResult candidate = finalizeNode(ctx, ledger, child);
            if (candidate.score > best.score) best = candidate;
        }
        frontier = std::move(children);
    }
    return best;
}

}  // namespace detail
}  // namespace hexplanner
