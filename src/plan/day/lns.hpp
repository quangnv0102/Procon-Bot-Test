#pragma once
// Pha 2d: Large Neighborhood Search dùng phần ngân sách còn lại để cải thiện nghiệm toàn đội.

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

// Pha 2d: LNS tháo-lắp với chấp nhận kiểu SA (chỉ khi hoà #1/#2), thoát sớm khi hội tụ.
inline void phaseLns(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const PlannerOptions& opts = c.opts;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int bienAnToanXang = c.bienAnToanXang;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& spotAt = c.spotAt;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const auto planStart = c.planStart;
    RouteTable& router = c.router;
    const BangGiaTriMai* giaTriMaiPtr = c.giaTriMaiPtr;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    PassResult& best = c.best;

    // ---- 2d. Large Neighborhood Search: dùng hết ngân sách còn lại để cải thiện ----
    long long nsBeamSpent = 0, nsLnsSpent = 0;
    if (!patrolIdx.empty()) {

        const auto lnsDeadline =
            planStart + std::chrono::milliseconds(opts.timeBudgetMs * opts.lnsEndShare / 100);
        const auto kienNhanLns = std::chrono::milliseconds(
            std::max<long long>(20, static_cast<long long>(opts.timeBudgetMs) *
                                        opts.kienNhanLnsPhanTram / 100));
        auto lanCuoiCaiThien = std::chrono::steady_clock::now();
        std::mt19937 rng(opts.lnsSeed != 0 ? opts.lnsSeed : std::random_device{}());
        std::uniform_int_distribution<size_t> pickCount(
            1, std::max<size_t>(1, std::min<size_t>(static_cast<size_t>(opts.ruinMax), patrolIdx.size())));
        std::uniform_real_distribution<double> coin(0.0, 1.0);

        long long usedRandom = 0, wonRandom = 0, usedWorst = 0, wonWorst = 0;

        PassResult current;
        current.routes = best.routes;
        current.teamScore = best.teamScore;
        long long initPieces = 0;
        for (int pi : patrolIdx) initPieces += best.routes[pi].pieces;

        const double mu = 0.08;   // % tệ hơn chấp nhận ~50% lúc khởi đầu — chưa tinh chỉnh, an toàn vì chỉ ảnh hưởng `current`, không ảnh hưởng `best`
        const double t0 = mu * static_cast<double>(std::max<long long>(1, initPieces)) / 0.6931471805599453;
        const double tEnd = 0.05;

        const auto lnsStart = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() < lnsDeadline) {
            ++c.lnsIterations;
            // Mẫu số của bộ điều khiển phần-thời-gian-beam: tổng thời gian LNS
            // đã trôi qua tính tới đầu vòng lặp này.
            nsLnsSpent = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::steady_clock::now() - lnsStart)
                             .count();

            size_t ruinCount = std::min(pickCount(rng), patrolIdx.size());
            double scoreWorst = (wonWorst + 1.0) / (usedWorst + 2.0);
            double scoreRandom = (wonRandom + 1.0) / (usedRandom + 2.0);
            bool useWorst = coin(rng) < scoreWorst / (scoreWorst + scoreRandom);
            std::vector<int> pool = patrolIdx;
            if (useWorst) {
                ++usedWorst;
            } else {
                ++usedRandom;
            }
            if (useWorst && patrolIdx.size() > 1) {
                std::sort(pool.begin(), pool.end(), [&](int a, int b) {
                    return current.routes[a].pieces < current.routes[b].pieces;
                });
                size_t worstHalf = std::max<size_t>(ruinCount, pool.size() / 2 + 1);
                pool.resize(std::min(worstHalf, pool.size()));
            }
            std::shuffle(pool.begin(), pool.end(), rng);
            ruinCount = std::min(ruinCount, pool.size());
            std::vector<int> ruinList(pool.begin(), pool.begin() + ruinCount);
            std::set<int> ruinSet(ruinList.begin(), ruinList.end());

            std::vector<int> ledger = team.stock;
            std::set<int> everPlus = team.distinctTypesEver;
            std::set<int> todayPlus = team.distinctTypesToday;
            for (int pi : patrolIdx) {
                if (ruinSet.count(pi)) continue;
                for (int s : current.routes[pi].collected) --ledger[s];
                for (int b : current.routes[pi].brands) {
                    everPlus.insert(b);
                    todayPlus.insert(b);
                }
            }

            std::vector<RouteResult> candidate = current.routes;
            bool candidateOk = true;
            for (size_t k = 0; k < ruinList.size(); ++k) {
                auto nowTime = std::chrono::steady_clock::now();
                if (nowTime >= lnsDeadline) {
                    candidateOk = false;
                    break;
                }
                int pi = ruinList[k];
                size_t remainingAgents = ruinList.size() - k;
                auto agentDeadline =
                    nowTime + (lnsDeadline - nowTime) / static_cast<long long>(remainingAgents);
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
                                agentDeadline,
                            c.reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
                const bool runBeam = opts.lnsBeamTimeShare >= 100 ||
                                     nsBeamSpent * 100 <= nsLnsSpent * opts.lnsBeamTimeShare;
                const auto tBeamStart = std::chrono::steady_clock::now();
                RouteResult route;
                if (runBeam) route = beamSearchPatrol(ctx, team.agents[pi], ledger, opts);
                const auto tBeamEnd = std::chrono::steady_clock::now();
                if (runBeam)
                    nsBeamSpent +=
                        std::chrono::duration_cast<std::chrono::nanoseconds>(tBeamEnd - tBeamStart)
                            .count();
                RouteResult harvested = harvestTour(ctx, team.agents[pi], ledger, opts);
                if (!runBeam || harvested.score > route.score) route = harvested;
                if (!current.routes[pi].collected.empty()) {
                    size_t total = current.routes[pi].collected.size();
                    size_t keep = static_cast<size_t>(rng() % (total + 1));
                    BeamNode checkpoint =
                        replayPrefix(ctx, team.agents[pi], current.routes[pi], keep, ledger);
                    RouteResult segRoute = rolloutNode(ctx, ledger, checkpoint);
                    if (segRoute.score > route.score) route = segRoute;
                }
                {
                    RouteResult improved = localSearchSpotOrder(ctx, team.agents[pi], route,
                                                                ledger, rng);
                    if (improved.score > route.score) route = improved;
                }
                if (!c.routeValidForAgent(pi, route.actions)) {
                    candidateOk = false;
                    break;
                }
                for (int s : route.collected) --ledger[s];
                for (int b : route.brands) {
                    everPlus.insert(b);
                    todayPlus.insert(b);
                }
                candidate[pi] = std::move(route);
            }
            if (!candidateOk) continue;

            Score candidateScore = c.teamScoreOf(candidate);
            bool accept = false;
            if (candidateScore > current.teamScore) {
                accept = true;  // tốt hơn hẳn current -> luôn nhận
            } else if (candidateScore[0] == current.teamScore[0] &&
                       candidateScore[1] == current.teamScore[1]) {
                long long candidatePieces = 0, currentPieces = 0;
                for (int pi : patrolIdx) {
                    candidatePieces += candidate[pi].pieces;
                    currentPieces += current.routes[pi].pieces;
                }
                auto elapsed = std::chrono::duration_cast<std::chrono::duration<double>>(
                                   std::chrono::steady_clock::now() - planStart)
                                   .count();
                auto total = std::chrono::duration_cast<std::chrono::duration<double>>(
                                 lnsDeadline - planStart)
                                 .count();
                double frac = total > 0 ? std::min(1.0, std::max(0.0, elapsed / total)) : 1.0;
                double temperature = t0 * std::pow(tEnd / t0, frac);
                double diff = static_cast<double>(candidatePieces - currentPieces);
                accept = diff >= 0 || coin(rng) < std::exp(diff / std::max(1e-6, temperature));
            }
            if (accept) {
                current.routes = candidate;
                current.teamScore = candidateScore;
                if (useWorst) ++wonWorst; else ++wonRandom;
                if (candidateScore > best.teamScore) {
                    best.routes = std::move(candidate);
                    best.teamScore = candidateScore;
                    lanCuoiCaiThien = std::chrono::steady_clock::now();
                }
            }
            const auto bayGio = std::chrono::steady_clock::now();
            if (bayGio - lanCuoiCaiThien > kienNhanLns) break;
        }
    }
}

}  // namespace detail
}  // namespace hexplanner
