#pragma once
// Pha 2: sinh lộ trình cho cả đội bằng các lượt pass beam, rồi bổ sung hồ lộ trình bằng bể tuyến theo vùng và gặt dày.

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
#include "plan/day/hubs.hpp"

namespace hexplanner {
namespace detail {

inline PassResult runPass(DayContext& c, const std::vector<int>& order, int limitPieces,
                          std::chrono::steady_clock::time_point phaseDeadline) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const PlannerOptions& opts = c.opts;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int protectFuture = c.protectFuture;
    const int bienAnToanXang = c.bienAnToanXang;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& spotAt = c.spotAt;
    RouteTable& router = c.router;
    const BangGiaTriMai* giaTriMaiPtr = c.giaTriMaiPtr;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    std::vector<std::vector<RouteResult>>& routePool = c.routePool;

    PassResult result;
    result.routes.assign(team.agents.size(), RouteResult{});
    std::vector<int> ledger = team.stock;
    std::set<int> everPlus = team.distinctTypesEver;
    std::set<int> todayPlus = team.distinctTypesToday;
    long long pieces = 0, fuelSum = 0;
    std::set<int> passBrands;
    int readyCount = 0;
    bool leader = true;
    for (size_t k = 0; k < order.size(); ++k) {
        int pi = order[k];
        auto nowTime = std::chrono::steady_clock::now();
        size_t remainingAgents = order.size() - k;
        auto perAgentDeadline =
            phaseDeadline > nowTime
                ? nowTime + (phaseDeadline - nowTime) /
                                static_cast<long long>(remainingAgents)
                : nowTime;
        BeamContext ctx{match,
                        router,
                        spotCell,
                        spotAt,
                        everPlus,
                        todayPlus,
                        stepsToday,
                        c.agentFuelFloor(team.agents[pi].fuel),
                        lastDay,
                        c.agentProtectFuture(team.agents[pi].fuel),
                        perAgentDeadline,
                        c.reservePtr(),
                        giaTriMaiPtr,
                        bienAnToanXang,
                        truongQuanPtr};
        int agentLimit = leader ? limitPieces : -1;
        RouteResult route = beamSearchPatrol(ctx, team.agents[pi], ledger, opts, agentLimit);
        if (!c.routeValidForAgent(pi, route.actions)) route = RouteResult{};
        leader = false;
        for (int s : route.collected) --ledger[s];
        for (int b : route.brands) {
            everPlus.insert(b);
            todayPlus.insert(b);
            passBrands.insert(b);
        }
        pieces += route.pieces;
        readyCount += route.ready ? 1 : 0;
        fuelSum += route.endFuel;
        routePool[pi].push_back(route);  // góp vào hồ cho bước tái tổ hợp
        result.routes[pi] = std::move(route);
    }
    int newMatchTotal = 0, newDailyTotal = 0;
    for (int b : passBrands) {
        if (!team.distinctTypesEver.count(b)) ++newMatchTotal;
        if (!team.distinctTypesToday.count(b)) ++newDailyTotal;
    }
    result.teamScore = composeScore(newMatchTotal, newDailyTotal, pieces, readyCount, fuelSum,
                                    lastDay, protectFuture);
    return result;
}

// Pha 2: các lượt pass (mỗi lượt một xe dẫn đầu), có nạp nghiệm khởi đầu (1b) nếu cùng ngày.
inline void phasePasses(DayContext& c, const DayIncumbent* khoiDau) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const PlannerOptions& opts = c.opts;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const size_t dayRotation = c.dayRotation;
    const auto planStart = c.planStart;
    auto& deadlinePasses = c.deadlinePasses;
    auto& deadlineRepair = c.deadlineRepair;
    std::vector<HubWindow>& hubs = c.hubs;
    PassResult& best = c.best;

    int passes = opts.maxPasses > 0 ? opts.maxPasses
                                    : std::max<int>(1, static_cast<int>(patrolIdx.size()));
    passes = std::min<int>(passes, std::max<int>(1, static_cast<int>(patrolIdx.size())));

    // ---- 1b. Nạp nghiệm khởi đầu (nếu lần gọi trước trong CÙNG ngày đã có) ----
    bool coKhoiDau = false;
    bool boQuaPass = false;
    if (khoiDau && khoiDau->day == match.currentDay &&
        khoiDau->agents == team.agents.size() &&
        khoiDau->routes.size() == team.agents.size() && !patrolIdx.empty()) {
        bool honLe = true;
        for (int pi : patrolIdx)
            if (!c.routeValidForAgent(pi, khoiDau->routes[pi].actions)) { honLe = false; break; }
        if (honLe) {
            best.routes = khoiDau->routes;
            best.teamScore = c.teamScoreOf(best.routes);
            coKhoiDau = true;
        }
    }

    if (coKhoiDau && khoiDau->passDaChay > 0) {
        // Chi phí một vòng pass ĐẦY ĐỦ, quy đổi từ lần trước (bản nhanh chỉ có
        // <=200ms nên vòng pass của nó gần như luôn bị cắt giữa chừng).
        const int khoangPassMs = opts.timeBudgetMs * opts.passTimeShare / 100;
        const int canDeChayDu = static_cast<int>(
            static_cast<long long>(khoiDau->chiPhiPassMs) * khoiDau->passTong /
            khoiDau->passDaChay);
        if (khoangPassMs < canDeChayDu) {
            boQuaPass = true;
            deadlinePasses = planStart;
            deadlineRepair =
                planStart + std::chrono::milliseconds(opts.timeBudgetMs * 20 / 100);
        }
    }

    if (boQuaPass) {
        // Không ai chạy pass nữa, nên đặt lại điểm hẹn ngay tại đây — đúng việc
        // mà pass 1 vẫn làm (computeHubs(c, true)).
        hubs = computeHubs(c, true);
        c.resetRouter();
        c.refreshHubReserve();
        for (int pi : patrolIdx)
            if (!c.routeValidForAgent(pi, best.routes[pi].actions)) {
                best.routes.assign(team.agents.size(), RouteResult{});
                best.teamScore = {-1, -1, -1, -1, -1, -1};
                coKhoiDau = false;
                boQuaPass = false;
                deadlinePasses =
                    planStart + std::chrono::milliseconds(opts.timeBudgetMs *
                                                          opts.passTimeShare / 100);
                deadlineRepair =
                    planStart + std::chrono::milliseconds(opts.timeBudgetMs *
                                                          opts.repairTimeShare / 100);
                break;
            }
    }

    const auto tPassStart = std::chrono::steady_clock::now();
    c.totalPasses = boQuaPass ? 0 : passes * 2;
    c.passDaChay = 0;
    for (int pass = 0; pass < c.totalPasses; ++pass) {
        if (pass == 1 && !best.routes.empty()) {
            hubs = computeHubs(c, true);
            c.resetRouter();
            c.refreshHubReserve();  // hub vừa dời -> dự trữ phải tính lại
            bool stillValid = true;
            for (int pi : patrolIdx)
                if (!c.routeValidForAgent(pi, best.routes[pi].actions)) { stillValid = false; break; }
            if (!stillValid) {
                // Giữ đúng kích thước (không xoá hẳn vector) — code phía sau
                // giả định best.routes luôn có team.agents.size() phần tử.
                best.teamScore = {-1, -1, -1, -1, -1, -1};
                best.routes.assign(team.agents.size(), RouteResult{});
            }
        }
        if (pass > 0 && std::chrono::steady_clock::now() >= deadlinePasses) break;
        std::vector<int> order = patrolIdx;
        std::rotate(order.begin(),
                    order.begin() + (dayRotation + pass) % std::max<size_t>(1, order.size()),
                    order.end());
        int limitPieces = (pass >= passes) ? 2 : -1;
        PassResult result = runPass(c, order, limitPieces, deadlinePasses);
        if (result.teamScore > best.teamScore) best = std::move(result);
        ++c.passDaChay;
    }

    c.chiPhiPassMs = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - tPassStart)
            .count());
}

// Pha 2a'': bể tuyến đa dạng theo vùng (che sổ kho quanh hạt giống rải xa nhau rồi cho beam chạy).
inline void phaseTerritoryPool(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const PlannerOptions& opts = c.opts;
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
    std::vector<std::vector<RouteResult>>& routePool = c.routePool;

    const long long conLaiVaMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     deadlineRepair - std::chrono::steady_clock::now())
                                     .count();
    if (!patrolIdx.empty() && spotCell.size() >= 8 && conLaiVaMs >= 200) {
        // HẠT GIỐNG rải đều bằng lấy mẫu điểm-xa-nhất (farthest-point sampling).
        const int soHat = std::min<int>(static_cast<int>(patrolIdx.size()), 4);
        std::vector<int> hat;
        hat.push_back(0);
        while (static_cast<int>(hat.size()) < soHat) {
            int xa = -1, xaNhat = -1;
            for (size_t s = 0; s < spotCell.size(); ++s) {
                int gan = INT_MAX;
                for (int h : hat)
                    gan = std::min(gan, hex::hexDistance(match.destinations[s].pos,
                                                         match.destinations[h].pos));
                if (gan > xaNhat) { xaNhat = gan; xa = static_cast<int>(s); }
            }
            if (xa < 0) break;
            hat.push_back(xa);
        }
        const size_t coVung = std::max<size_t>(
            4, (spotCell.size() * 3) / (2 * std::max<size_t>(1, patrolIdx.size())));
        for (int h : hat) {
            if (std::chrono::steady_clock::now() >= deadlineRepair) break;
            std::vector<std::pair<int, int>> theoGan;
            for (size_t s = 0; s < spotCell.size(); ++s)
                theoGan.emplace_back(
                    hex::hexDistance(match.destinations[s].pos, match.destinations[h].pos),
                    static_cast<int>(s));
            std::sort(theoGan.begin(), theoGan.end());
            std::vector<int> cheKho(spotCell.size(), 0);
            for (size_t i = 0; i < theoGan.size() && i < coVung; ++i)
                cheKho[theoGan[i].second] = team.stock[theoGan[i].second];
            for (int pi : patrolIdx) {
                if (std::chrono::steady_clock::now() >= deadlineRepair) break;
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
                RouteResult r = beamSearchPatrol(ctx, team.agents[pi], cheKho, opts);
                if (r.pieces > 0 && c.routeValidForAgent(pi, r.actions))
                    routePool[pi].push_back(std::move(r));
            }
        }
    }
}

// Pha 2a': lượt gặt dày, chỉ bổ sung vào hồ lộ trình.
inline void phaseHarvestPool(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const PlannerOptions& opts = c.opts;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int bienAnToanXang = c.bienAnToanXang;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& spotAt = c.spotAt;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const size_t dayRotation = c.dayRotation;
    auto& deadlineRepair = c.deadlineRepair;
    RouteTable& router = c.router;
    const BangGiaTriMai* giaTriMaiPtr = c.giaTriMaiPtr;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    std::vector<std::vector<RouteResult>>& routePool = c.routePool;

    // ---- 2a'. Lượt "gặt dày" (harvest tour) — bổ sung THUẦN vào route pool ----
    if (!patrolIdx.empty()) {
        std::vector<int> ledger = team.stock;
        std::set<int> everPlus = team.distinctTypesEver;
        std::set<int> todayPlus = team.distinctTypesToday;
        std::vector<int> order = patrolIdx;
        std::rotate(order.begin(),
                    order.begin() + dayRotation % std::max<size_t>(1, order.size()), order.end());
        for (size_t k = 0; k < order.size(); ++k) {
            if (std::chrono::steady_clock::now() >= deadlineRepair) break;
            int pi = order[k];
            auto nowTime = std::chrono::steady_clock::now();
            size_t remainingAgents = order.size() - k;
            auto perAgentDeadline =
                deadlineRepair > nowTime
                    ? nowTime + (deadlineRepair - nowTime) / static_cast<long long>(remainingAgents)
                    : nowTime;
            BeamContext ctx{match,
                            router,
                            spotCell,
                            spotAt,
                            everPlus,
                            todayPlus,
                            stepsToday,
                            c.agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            c.agentProtectFuture(team.agents[pi].fuel),
                            perAgentDeadline,
                            c.reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
            RouteResult route = harvestTour(ctx, team.agents[pi], ledger, opts);
            if (!c.routeValidForAgent(pi, route.actions)) continue;
            for (int s : route.collected) --ledger[s];
            for (int b : route.brands) {
                everPlus.insert(b);
                todayPlus.insert(b);
            }
            routePool[pi].push_back(std::move(route));
        }
    }
}

}  // namespace detail
}  // namespace hexplanner
