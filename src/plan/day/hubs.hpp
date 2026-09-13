#pragma once
// Pha 1: đặt điểm hẹn cho xe tiếp liệu (1-median trọng số kho, thưởng phủ U/2, tầng ưu tiên cứu xe kẹt)
// và lập lộ trình xe tiếp liệu tới đó.

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "plan/day/context.hpp"

namespace hexplanner {
namespace detail {

    struct FuelPoor {
        int cell;
        int fuel;
        std::vector<int> minFuel;
    };

inline std::vector<HubWindow> computeHubs(DayContext& c, bool useBestRoutes) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const hexpath::Grid& g = c.g;
    const PlannerOptions& opts = c.opts;
    const int stepsToday = c.stepsToday;
    const int fuelCap = c.fuelCap;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const std::vector<int>& refuelIdx = c.refuelIdx;
    std::vector<std::vector<hexsim::Action>>& plans = c.plans;
    PassResult& best = c.best;

    std::vector<HubWindow> new_hubs;
    std::vector<double> spotWeight(spotCell.size());
    for (size_t s = 0; s < spotCell.size(); ++s) {
        double w = std::max(0, team.stock[s]);
        if (!team.distinctTypesEver.count(match.destinations[s].franchiseId)) w += 2.0;
        spotWeight[s] = w;
    }
    
    std::vector<FuelPoor> fuelPoor;
    std::vector<FuelPoor> xeCanCuu;
    for (int pi : patrolIdx) {
        const auto& a = team.agents[pi];
        int cell = hex::offsetToIndex(a.pos, g.width);
        std::vector<int> minFuel = minFuelDijkstra(match, cell);
        bool canReachSpot = false;
        for (size_t s = 0; s < spotCell.size() && !canReachSpot; ++s)
            if (team.stock[s] > 0 && minFuel[spotCell[s]] > 0 &&
                minFuel[spotCell[s]] <= a.fuel)
                canReachSpot = true;
        xeCanCuu.push_back({cell, a.fuel, minFuel});
        if (!canReachSpot) fuelPoor.push_back({cell, a.fuel, std::move(minFuel)});
    }

    for (int ri : refuelIdx) {
        plans[ri].clear();
        int startCell = hex::offsetToIndex(team.agents[ri].pos, g.width);
        StepField fromRefuel = stepDijkstra(g, startCell, stepsToday);
        std::vector<int> candidates = spotCell;
        candidates.push_back(startCell);
        for (const auto& fp : fuelPoor) candidates.push_back(fp.cell);
        
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

        std::vector<bool> alreadyU2Covered(spotCell.size(), false);
        for (const auto& hub : new_hubs) {
            StepField fromHub = stepDijkstra(g, hub.cell, fuelCap / 2 + 1);
            for (size_t s = 0; s < spotCell.size(); ++s)
                if (fromHub.dist[spotCell[s]] <= fuelCap / 2) alreadyU2Covered[s] = true;
        }

        // TRONG TAM NHIEN LIEU CUA DOI: xang moi xe phai tieu de bo toi
        // tung o ung vien. Tinh mot lan cho moi xe (khong phai moi ung vien).
        std::vector<std::vector<int>> xangXeToi;
        if (opts.hubNearFleet) {
            xangXeToi.reserve(patrolIdx.size());
            for (int pi : patrolIdx) {
                int o = hex::offsetToIndex(team.agents[pi].pos, g.width);
                if (useBestRoutes && best.routes.size() > static_cast<size_t>(pi) &&
                    best.routes[pi].endCell >= 0)
                    o = best.routes[pi].endCell;
                xangXeToi.push_back(minFuelDijkstra(match, o));
            }
        }

        auto soXeKetKhongCuuDuoc = [&](int c) {
            int n = 0;
            for (const auto& fp : fuelPoor)
                if (fp.minFuel[c] > fp.fuel) ++n;
            for (const auto& x : xeCanCuu)
                if (x.minFuel[startCell] > x.fuel && x.minFuel[c] > x.fuel) ++n;
            return n;
        };

        int bestCell = startCell;
        double bestScore = std::numeric_limits<double>::max();
        int bestKet = std::numeric_limits<int>::max();
        for (int c : candidates) {
            if (fromRefuel.dist[c] >= kInf) continue;
            const int ket = soXeKetKhongCuuDuoc(c);
            if (ket > bestKet) continue;  // đã có ứng viên cứu được nhiều hơn
            if (opts.hubNearFleet) {
                double sc = 0.001 * static_cast<double>(fromRefuel.dist[c]);
                for (const auto& f : xangXeToi)
                    sc += f[c] >= kInf ? static_cast<double>(fuelCap) * 2.0
                                       : static_cast<double>(f[c]);
                for (const auto& fp : fuelPoor)
                    if (fp.minFuel[c] > fp.fuel)
                        sc += (fp.minFuel[c] >= kInf ? g.width * 8 : fp.minFuel[c]) * 10.0;
                if (ket < bestKet || (ket == bestKet && sc < bestScore)) {
                    bestKet = ket; bestScore = sc; bestCell = c;
                }
                continue;
            }
            StepField fromC = stepDijkstra(g, c, g.width * g.height * 4);
            double score = static_cast<double>(fromRefuel.dist[c]);
            for (size_t s = 0; s < spotCell.size(); ++s) {
                int d = fromC.dist[spotCell[s]];
                score += spotWeight[s] * (d >= kInf ? g.width * 8 : d);
            }

            for (size_t s = 0; s < spotCell.size(); ++s) {
                if (team.stock[s] <= 0 || alreadyU2Covered[s]) continue;
                int d = fromC.dist[spotCell[s]];
                if (d >= kInf || d > fuelCap / 2) continue;
                score -= spotWeight[s] * 500.0;
            }

            for (int pi : patrolIdx) {
                int targetCell = hex::offsetToIndex(team.agents[pi].pos, g.width);
                if (useBestRoutes && best.routes.size() > static_cast<size_t>(pi)) {
                    if (best.routes[pi].endCell >= 0) targetCell = best.routes[pi].endCell;
                }
                int d = fromC.dist[targetCell];
                score += (d >= kInf ? g.width * 8 : d) * 3.0;
            }

            for (const auto& fp : fuelPoor) {
                if (fp.minFuel[c] > fp.fuel) {
                    double dist = fp.minFuel[c];
                    if (dist >= kInf) dist = g.width * 8;
                    score += dist * 1000.0;
                }
            }

            if (ket < bestKet || (ket == bestKet && score < bestScore)) {
                bestKet = ket;
                bestScore = score;
                bestCell = c;
            }
        }
        const int toiBest = fromRefuel.dist[bestCell] >= kInf ? 0 : fromRefuel.dist[bestCell];

        std::vector<int> pathCells = reconstructCells(fromRefuel, bestCell);
        for (int cell : pathCells) plans[ri].push_back(makeMove(cell, g.width));
        new_hubs.push_back({bestCell, toiBest});
        
        StepField fromHub = stepDijkstra(g, bestCell, g.width * g.height * 4);
        for (size_t s = 0; s < spotCell.size(); ++s)
            if (fromHub.dist[spotCell[s]] < g.width * 2) spotWeight[s] /= 4.0;
        fuelPoor.clear();
    }
    return new_hubs;
}

// Dựng trạm nạp lần đầu, bảng tra và dự trữ. Gọi ngay sau khi tạo DayContext.
inline void initRouting(DayContext& c) {
    c.hubs = computeHubs(c, false);
    c.resetRouter();
    c.refreshHubReserve();
    if (c.dbg.vong && !c.spotCell.empty() && (int)c.spotCell.size() <= 128) {
        c.truongQuan.reserve(c.spotCell.size());
        for (int cell : c.spotCell) c.truongQuan.push_back(stepDijkstra(c.g, cell, c.stepsToday));
    }
    c.truongQuanPtr = c.truongQuan.empty() ? nullptr : &c.truongQuan;
}

}  // namespace detail
}  // namespace hexplanner
