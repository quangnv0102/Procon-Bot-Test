#pragma once
// Các pha sửa nghiệm sau pass: vá phủ loại (2b), tái tổ hợp B&B (2b'), dàn quân cuối ngày (2c).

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

// Pha 2b: vá phủ loại — chèn quán của loại còn thiếu vào tuyến gần nhất, nhận nếu điểm đội tăng.
inline void phaseBrandRepair(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const hexpath::Grid& g = c.g;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int bienAnToanXang = c.bienAnToanXang;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& spotAt = c.spotAt;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    auto& deadlineRepair = c.deadlineRepair;
    RouteTable& router = c.router;
    const BangGiaTriMai* giaTriMaiPtr = c.giaTriMaiPtr;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    PassResult& best = c.best;

    // ---- 2b. Vá phủ loại bằng CHÈN ĐIỂM ----
    if (!patrolIdx.empty()) {
        std::set<int> daThu;
        while (std::chrono::steady_clock::now() < deadlineRepair) {
            std::set<int> covered = team.distinctTypesToday;
            for (int pi : patrolIdx)
                for (int b : best.routes[pi].brands) covered.insert(b);

            int target = -1;
            std::vector<int> targetSpots;
            for (size_t sIdx = 0; sIdx < spotCell.size() && target < 0; ++sIdx) {
                int b = match.destinations[sIdx].franchiseId;
                if (covered.count(b) || daThu.count(b)) continue;
                for (size_t s2 = 0; s2 < spotCell.size(); ++s2)
                    if (match.destinations[s2].franchiseId == b && team.stock[s2] > 0)
                        targetSpots.push_back(static_cast<int>(s2));
                if (!targetSpots.empty()) target = b;
            }
            if (target < 0) break;
            daThu.insert(target);
            if (c.dbg.va)
                std::fprintf(stderr, "[VA] ngay=%d thu loai=%d (%zu quan ung vien) daPhu=%zu/%zu\n",
                             match.currentDay, target, targetSpots.size(), covered.size(),
                             spotCell.size());

            bool nhan = false;
            for (int spot : targetSpots) {
                if (nhan || std::chrono::steady_clock::now() >= deadlineRepair) break;
                std::vector<int> byNear = patrolIdx;
                std::sort(byNear.begin(), byNear.end(), [&](int a, int b) {
                    auto dist = [&](int pj) {
                        int endCell = best.routes[pj].endCell >= 0
                                          ? best.routes[pj].endCell
                                          : hex::offsetToIndex(team.agents[pj].pos, g.width);
                        return hex::hexDistance(hex::indexToOffset(endCell, g.width),
                                                match.destinations[spot].pos);
                    };
                    return dist(a) < dist(b);
                });
                for (int pi : byNear) {
                    if (nhan || std::chrono::steady_clock::now() >= deadlineRepair) break;
                    // Sổ kho theo góc nhìn xe pi: trừ phần các xe KHÁC đã lấy.
                    std::vector<int> ledger = team.stock;
                    for (int pj : patrolIdx)
                        if (pj != pi)
                            for (int s2 : best.routes[pj].collected) --ledger[s2];

                    BeamContext ctx{match,
                                    router,
                                    spotCell,
                                    spotAt,
                                    team.distinctTypesEver,
                                    team.distinctTypesToday,
                                    stepsToday,
                                    c.agentFuelFloor(team.agents[pi].fuel),
                                    lastDay,
                                    c.agentProtectFuture(team.agents[pi].fuel),
                                    deadlineRepair,
                                    c.reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
                    const std::vector<int>& base = best.routes[pi].collected;
                    {
                        std::vector<int> want = base;
                        want.push_back(spot);
                        RouteResult cand =
                            buildRouteFromSpotSet(ctx, team.agents[pi], want, ledger);
                        if (!c.routeValidForAgent(pi, cand.actions)) continue;
                        std::vector<RouteResult> thu = best.routes;
                        thu[pi] = cand;
                        Score sc = c.teamScoreOf(thu);
                        if (sc > best.teamScore) {
                            best.routes = std::move(thu);
                            best.teamScore = sc;
                            nhan = true;
                            break;
                        }
                    }
                }
            }
        }
    }
}

// Pha 2b': tái tổ hợp hồ lộ trình bằng B&B, chỉ nhận khi hai thành phần đầu (loại) tốt hơn.
inline void phaseRecombine(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const PlannerOptions& opts = c.opts;
    const bool lastDay = c.lastDay;
    const int protectFuture = c.protectFuture;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const auto deadline = c.deadline;
    PassResult& best = c.best;
    std::vector<std::vector<RouteResult>>& routePool = c.routePool;

    // ---- 2b'. Tái tổ hợp hồ lộ trình (B&B trên route pool) ----
    if (!patrolIdx.empty()) {
        std::vector<std::vector<const RouteResult*>> dedupPerAgent(team.agents.size());
        for (int pi : patrolIdx) {
            std::map<std::vector<int>, const RouteResult*> byKey;
            for (const auto& r : routePool[pi]) {
                std::vector<int> key = r.collected;
                std::sort(key.begin(), key.end());
                auto it = byKey.find(key);
                if (it == byKey.end() || r.score > it->second->score) byKey[key] = &r;
            }
            std::vector<const RouteResult*> list;
            for (const auto& [key, ptr] : byKey) list.push_back(ptr);
            std::sort(list.begin(), list.end(),
                      [](const RouteResult* a, const RouteResult* b) { return a->score > b->score; });
            // trần co giãn theo quy mô trận (deriveOptions) thay vì 24 cố định
            if (static_cast<int>(list.size()) > opts.poolCap) list.resize(opts.poolCap);
            dedupPerAgent[pi] = std::move(list);
        }
        // Xe ít lựa chọn đi trước -> cây tìm kiếm hẹp ở gốc, cắt tỉa sớm.
        std::vector<int> order = patrolIdx;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return dedupPerAgent[a].size() < dedupPerAgent[b].size();
        });
        std::vector<std::vector<const RouteResult*>> pools;
        for (int pi : order) pools.push_back(dedupPerAgent[pi]);

        RecombineContext rctx{match.destinations,     team.stock, team.distinctTypesEver,
                              team.distinctTypesToday, lastDay,   protectFuture,
                              deadline};
        if (auto combo = recombineRoutePools(rctx, pools, best.teamScore)) {
            const int prefix = 2;
            bool materiallyBetter = false;
            for (int i = 0; i < prefix; ++i) {
                if (combo->score[i] != best.teamScore[i]) {
                    materiallyBetter = combo->score[i] > best.teamScore[i];
                    break;
                }
            }
            if (materiallyBetter) {
                for (size_t k = 0; k < order.size(); ++k)
                    best.routes[order[k]] = *pools[k][combo->choice[k]];
                best.teamScore = combo->score;
            }
        }
    }
}

// Pha 2c: dàn quân cuối ngày — xe thừa bước tiến về loại mà ngày mai không ai với tới.
inline void phaseReposition(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const hexpath::Grid& g = c.g;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int fuelFloor = c.fuelFloor;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const std::vector<int>& refuelIdx = c.refuelIdx;
    const auto deadline = c.deadline;
    std::vector<std::vector<hexsim::Action>>& plans = c.plans;
    PassResult& best = c.best;

    // ---- 2c. Dàn quân cuối ngày (positioning repair) ----
    if (!lastDay && !patrolIdx.empty()) {
        const int stepsTomorrow = match.stepsPerDay[match.currentDay + 1];
        std::vector<std::pair<int, const std::vector<hexsim::Action>*>> agentPlans;
        for (int pi : patrolIdx)
            agentPlans.push_back(
                {hex::offsetToIndex(team.agents[pi].pos, g.width), &best.routes[pi].actions});
        for (int ri : refuelIdx)
            agentPlans.push_back({hex::offsetToIndex(team.agents[ri].pos, g.width), &plans[ri]});
        const hexpath::Grid tomorrowGrid = predictTomorrowGrid(match, agentPlans);

        std::set<int> repositioned;
        std::set<int> allSpotBrands2;
        for (const auto& d : match.destinations) allSpotBrands2.insert(d.franchiseId);
        for (int brand : allSpotBrands2) {
            if (std::chrono::steady_clock::now() >= deadline) break;
            // Loại này ngày mai có ai với tới không?
            int bestReach = kInf;
            for (int pi : patrolIdx) {
                int endCell = best.routes[pi].endCell >= 0
                                  ? best.routes[pi].endCell
                                  : hex::offsetToIndex(team.agents[pi].pos, g.width);
                StepField field = stepDijkstra(tomorrowGrid, endCell, stepsTomorrow + 1);
                for (size_t s = 0; s < spotCell.size(); ++s)
                    if (match.destinations[s].franchiseId == brand)
                        bestReach = std::min(bestReach, field.dist[spotCell[s]]);
            }
            if (bestReach <= stepsTomorrow) continue;

            // Chọn xe thừa bước nhiều nhất (chưa được điều đi dàn quân) tiến về
            // điểm gần nhất của loại đó.
            int bestPatrol = -1, bestLeftover = 0;
            for (int pi : patrolIdx) {
                if (repositioned.count(pi)) continue;
                int leftover = stepsToday - best.routes[pi].usedSteps;
                if (leftover > bestLeftover) {
                    bestLeftover = leftover;
                    bestPatrol = pi;
                }
            }
            if (bestPatrol < 0) continue;
            RouteResult& route = best.routes[bestPatrol];
            int endCell = route.endCell >= 0
                              ? route.endCell
                              : hex::offsetToIndex(team.agents[bestPatrol].pos, g.width);
            // Chọn ĐÍCH theo khoảng cách dự đoán ngày mai; còn đường ĐI BỘ tối
            // nay thì tính bằng chi phí hôm nay (bước đi xảy ra hôm nay).
            StepField fieldTomorrow = stepDijkstra(tomorrowGrid, endCell, g.width * g.height * 4);
            int targetSpot = -1, targetDist = kInf;
            for (size_t s = 0; s < spotCell.size(); ++s)
                if (match.destinations[s].franchiseId == brand &&
                    fieldTomorrow.dist[spotCell[s]] < targetDist) {
                    targetDist = fieldTomorrow.dist[spotCell[s]];
                    targetSpot = static_cast<int>(s);
                }
            if (targetSpot < 0 || targetDist >= kInf) continue;
            StepField fieldToday = stepDijkstra(g, endCell, g.width * g.height * 4);
            if (fieldToday.dist[spotCell[targetSpot]] >= kInf) continue;
            std::vector<int> path = reconstructCells(fieldToday, spotCell[targetSpot]);
            
            std::set<int> covered = team.distinctTypesToday;
            for (int pi : patrolIdx)
                for (int b : best.routes[pi].brands) covered.insert(b);
            bool needToday = !covered.count(brand);
            
            if (!path.empty() && !needToday) path.pop_back();  // dừng cách điểm 1 ô nếu đã có loại này rồi

            int walkCell = endCell, walkFuel = route.endFuel, walkSteps = 0;
            std::vector<hexsim::Action> walkActions;
            for (int cell : path) {
                hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[walkCell]);
                if (walkSteps + mc.steps > bestLeftover) break;
                if (walkFuel - mc.fuel < fuelFloor) break;  // không phá sàn nhiên liệu
                walkFuel -= mc.fuel;
                walkSteps += mc.steps;
                walkActions.push_back(makeMove(cell, g.width));
                walkCell = cell;
            }
            if (walkActions.empty()) continue;
            std::vector<hexsim::Action> extendedActions = route.actions;
            extendedActions.insert(extendedActions.end(), walkActions.begin(), walkActions.end());
            if (!c.routeValidForAgent(bestPatrol, extendedActions)) continue;
            route.actions = std::move(extendedActions);
            route.endCell = walkCell;
            route.endFuel = walkFuel;
            route.usedSteps += walkSteps;
            repositioned.insert(bestPatrol);
        }
    }
}

}  // namespace detail
}  // namespace hexplanner
