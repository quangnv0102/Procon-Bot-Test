#pragma once
// Gặt tham lam từ một trạng thái (rolloutNode/harvestTour) và dựng lại tuyến từ một DÃY hoặc một TẬP quán.

#include <algorithm>
#include <limits>
#include <vector>

#include "plan/route/beam.hpp"

namespace hexplanner {
namespace detail {

inline RouteResult rolloutNode(const BeamContext& ctx, const std::vector<int>& ledger, BeamNode node) {
    const size_t spotCount = std::min<size_t>(ctx.spotCell.size(), 128);
    const bool xetDuTru = ctx.hubReserve != nullptr && !ctx.lastDay;

    auto stepToNext = [&](bool onlyNewBrand) -> bool {
        if (std::chrono::steady_clock::now() >= ctx.deadline) return false;
        uint32_t mask = ctx.router.activeMask(node.t);
        int bestSpot = -1;
        double bestSteps = kInf;
        bool bestAnToan = false;
        PathOption bestOpt;  // BẢN SAO — không giữ tham chiếu/con trỏ vào cache
        bool haveOpt = false;

        for (size_t s = 0; s < spotCount; ++s) {
            if (node.visited.test(s)) continue;
            if (ledger[s] <= 0) continue;
            int brand = ctx.match.destinations[s].franchiseId;
            if (onlyNewBrand && (ctx.todayBrands.count(brand) || node.routeBrands.count(brand))) continue;
            if (std::chrono::steady_clock::now() >= ctx.deadline) break;

            // ---- GIU KHOAN DU TRU NGAY TRONG LUC GAT ----
            const auto& options = ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[s], ctx.budgetSteps);
            const PathOption* chon = nullptr;
            bool chonAnToan = false;
            for (const auto& opt : options) {
                if (node.t + opt.steps > ctx.budgetSteps) continue;
                const bool anToan =
                    !xetDuTru || opt.endFuel >= requiredFuelReserve(ctx, ctx.spotCell[s]);
                if (!chon || (anToan && !chonAnToan)) {
                    chon = &opt;
                    chonAnToan = anToan;
                }
                if (chonAnToan) break;  // options xep theo buoc tang dan
            }
            if (chon) {
                double score = chon->steps - ledger[s] * 2.0;
                if ((chonAnToan && !bestAnToan) || (chonAnToan == bestAnToan && score < bestSteps)) {
                    bestSteps = score;
                    bestSpot = static_cast<int>(s);
                    bestOpt = *chon;
                    bestAnToan = chonAnToan;
                    haveOpt = true;
                }
            }
        }

        if (bestSpot >= 0 && haveOpt) {
            collectAlongPath(ctx, ledger, node, bestOpt);
            return true;
        }
        return false;
    };

    auto tryRefill = [&]() -> bool {
        if (std::chrono::steady_clock::now() >= ctx.deadline) return false;
        uint32_t mask = ctx.router.activeMask(node.t);
        int bestHubWait = -1;
        for (const auto& hub : ctx.router.hubs()) {
            if (hub.cell < 0 || hub.from > ctx.budgetSteps) continue;
            for (const auto& option : ctx.router.routes(node.cell, node.fuel, mask, hub.cell, ctx.budgetSteps)) {
                int arrive = node.t + option.steps;
                int refillAt = std::max(arrive, hub.from);
                if (refillAt <= ctx.budgetSteps) {
                    if (bestHubWait < 0 || refillAt - node.t < bestHubWait) {
                        bestHubWait = refillAt - node.t;
                        BeamNode temp = node;
                        collectAlongPath(ctx, ledger, temp, option);
                        if (refillAt > arrive) {
                            temp.actions.push_back(makeWait(refillAt - arrive));
                            temp.t = refillAt;
                        }
                        node = temp;
                    }
                    break;
                }
            }
        }
        if (bestHubWait > 0) {
            node.fuel = ctx.match.fuelCapacity;
            return true;
        }
        return false;
    };

    while (true) {
        if (stepToNext(true)) continue;
        if (stepToNext(false)) continue;
        if (node.fuel < ctx.match.fuelCapacity) {
            if (tryRefill()) continue;
        }
        break;
    }
    return finalizeNode(ctx, ledger, node);
}

inline RouteResult harvestTour(const BeamContext& ctx, const hexsim::AgentState& agent,
                               const std::vector<int>& ledger, const PlannerOptions& opts) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    node.visited.reset();
    node.newMatch = 0;
    node.newDaily = 0;
    node.pieces = 0;

    return rolloutNode(ctx, ledger, node);
}

inline RouteResult buildRouteFromSpotOrder(const BeamContext& ctx,
                                           const hexsim::AgentState& agent,
                                           const std::vector<int>& order,
                                           const std::vector<int>& ledger) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    for (int spot : order) {
        if (spot < 0 || spot >= static_cast<int>(ctx.spotCell.size())) continue;
        if (spot < 128 && node.visited.test(spot)) continue;  // đã ăn ké dọc đường
        if (ledger[spot] <= 0) continue;
        uint32_t mask = ctx.router.activeMask(node.t);
        const auto& options =
            ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[spot], ctx.budgetSteps);
        const PathOption* pick = nullptr;
        for (const auto& opt : options) {
            if (node.t + opt.steps > ctx.budgetSteps) continue;
            pick = &opt;  // options sắp theo số bước tăng dần -> lấy cái đầu tiên vừa
            break;
        }
        if (!pick) continue;
        PathOption chosen = *pick;  // SAO CHÉP: routes() sau đó có thể làm hỏng tham chiếu
        collectAlongPath(ctx, ledger, node, chosen);
    }
    return rolloutNode(ctx, ledger, node);  // vét nốt ngân sách thừa
}

inline RouteResult buildRouteFromSpotSet(const BeamContext& ctx,
                                         const hexsim::AgentState& agent,
                                         const std::vector<int>& want,
                                         const std::vector<int>& ledger) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    constexpr int kUngVienMoiBuoc = 3;
    std::vector<char> xong(want.size(), 0);
    const int W = ctx.match.grid.width;
    for (;;) {
        const uint32_t mask = ctx.router.activeMask(node.t);
        const auto oHienTai = hex::indexToOffset(node.cell, W);
        std::vector<std::pair<int, int>> gan;  // (khoảng cách lục giác, index)
        for (size_t i = 0; i < want.size(); ++i) {
            if (xong[i]) continue;
            const int spot = want[i];
            if (spot < 0 || spot >= static_cast<int>(ctx.spotCell.size())) { xong[i] = 1; continue; }
            if (spot < 128 && node.visited.test(spot)) { xong[i] = 1; continue; }
            if (ledger[spot] <= 0) { xong[i] = 1; continue; }
            gan.emplace_back(
                hex::hexDistance(oHienTai, hex::indexToOffset(ctx.spotCell[spot], W)),
                static_cast<int>(i));
        }
        if (gan.empty()) break;
        if (gan.size() > static_cast<size_t>(kUngVienMoiBuoc))
            std::partial_sort(gan.begin(), gan.begin() + kUngVienMoiBuoc, gan.end());
        else
            std::sort(gan.begin(), gan.end());

        int chonIdx = -1, chonSteps = std::numeric_limits<int>::max();
        PathOption chonOpt;
        const size_t thu = std::min<size_t>(gan.size(), kUngVienMoiBuoc);
        for (size_t j = 0; j < thu; ++j) {
            const int i = gan[j].second;
            const auto& options = ctx.router.routes(node.cell, node.fuel, mask,
                                                    ctx.spotCell[want[i]], ctx.budgetSteps);
            for (const auto& opt : options) {  // xếp theo bước tăng dần
                if (node.t + opt.steps > ctx.budgetSteps) continue;
                if (opt.steps < chonSteps) {
                    chonSteps = opt.steps;
                    chonIdx = i;
                    chonOpt = opt;
                }
                break;
            }
        }
        if (chonIdx < 0) {
            for (size_t j = 0; j < thu; ++j) xong[gan[j].second] = 1;
            continue;
        }
        xong[chonIdx] = 1;
        collectAlongPath(ctx, ledger, node, chonOpt);
    }
    return rolloutNode(ctx, ledger, node);  // vét nốt ngân sách thừa
}

}  // namespace detail
}  // namespace hexplanner
