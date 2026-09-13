#pragma once
// Các pha kết thúc ngày: vét (2e), cắt an toàn (2e'), cứu xe tê liệt (2e''), về nạp đầy (2e'''), lưới an toàn (2f).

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

// Chốt tập loại đã phủ sau LNS; các pha vét/cắt dùng tập này.
inline void phaseFreezeBrands(DayContext& c) {
    const hexsim::TeamState& team = c.team;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    PassResult& best = c.best;
    std::set<int>& everSauKH = c.everSauKH;
    std::set<int>& todaySauKH = c.todaySauKH;

    everSauKH = team.distinctTypesEver;
    todaySauKH = team.distinctTypesToday;
    if (!patrolIdx.empty())
        for (int pi : patrolIdx)
            for (int b : best.routes[pi].brands) {
                everSauKH.insert(b);
                todaySauKH.insert(b);
            }
}

// Pha 2e: vét cuối ngày — nối thêm quán gần nhất còn kho cho xe còn thừa bước.
inline void phaseTopUp(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int bienAnToanXang = c.bienAnToanXang;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& spotAt = c.spotAt;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const auto deadline = c.deadline;
    RouteTable& router = c.router;
    const BangGiaTriMai* giaTriMaiPtr = c.giaTriMaiPtr;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    PassResult& best = c.best;
    std::set<int>& everSauKH = c.everSauKH;
    std::set<int>& todaySauKH = c.todaySauKH;

    if (!patrolIdx.empty()) {
        std::vector<int> ledgerAll = team.stock;
        for (int pi : patrolIdx)
            for (int s : best.routes[pi].collected) --ledgerAll[s];

        std::vector<int> order = patrolIdx;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            int leftA = stepsToday - best.routes[a].usedSteps;
            int leftB = stepsToday - best.routes[b].usedSteps;
            return leftA > leftB;
        });
        for (size_t k = 0; k < order.size(); ++k) {
            if (std::chrono::steady_clock::now() >= deadline) break;
            int pi = order[k];
            const RouteResult& cur = best.routes[pi];
            std::vector<int> ledger = ledgerAll;
            for (int s : cur.collected) ++ledger[s];

            auto nowTime = std::chrono::steady_clock::now();
            size_t remainingAgents = order.size() - k;
            auto perAgentDeadline =
                deadline > nowTime
                    ? nowTime + (deadline - nowTime) / static_cast<long long>(remainingAgents)
                    : nowTime;
            BeamContext ctx{match,
                            router,
                            spotCell,
                            spotAt,
                            everSauKH,
                            todaySauKH,
                            stepsToday,
                            c.agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            c.agentProtectFuture(team.agents[pi].fuel),
                            perAgentDeadline,
                            c.reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
            BeamNode tail =
                replayPrefix(ctx, team.agents[pi], cur, cur.collected.size(), ledger);
            RouteResult extended = rolloutNode(ctx, ledger, tail);
            if (extended.pieces > cur.pieces &&
                extended.endFuel >= requiredFuelReserve(ctx, extended.endCell) &&
                c.routeValidForAgent(pi, extended.actions))
                best.routes[pi] = std::move(extended);

            for (int s : best.routes[pi].collected) --ledger[s];
            ledgerAll = std::move(ledger);
        }
    }
}

// Pha 2e': cắt đuôi tuyến không an toàn về điểm còn đủ xăng về trạm.
inline void phaseCutToSafe(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int bienAnToanXang = c.bienAnToanXang;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& spotAt = c.spotAt;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const auto deadline = c.deadline;
    RouteTable& router = c.router;
    const BangGiaTriMai* giaTriMaiPtr = c.giaTriMaiPtr;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    PassResult& best = c.best;
    std::set<int>& everSauKH = c.everSauKH;
    std::set<int>& todaySauKH = c.todaySauKH;

    // ---- 2e'. CẮT VỀ ĐIỂM AN TOÀN CUỐI CÙNG ----
    if (!patrolIdx.empty() && !lastDay) {
        std::vector<int> ledgerAll = team.stock;
        for (int pi : patrolIdx)
            for (int s : best.routes[pi].collected) --ledgerAll[s];
        for (int pi : patrolIdx) {
            RouteResult& cur = best.routes[pi];
            if (cur.ready) continue;
            if (!c.agentProtectFuture(team.agents[pi].fuel)) continue;
            if (cur.collected.empty()) continue;
            std::vector<int> ledger = ledgerAll;
            for (int s : cur.collected) ++ledger[s];
            BeamContext ctx{match,
                            router,
                            spotCell,
                            spotAt,
                            everSauKH,
                            todaySauKH,
                            stepsToday,
                            c.agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            true,
                            deadline,
                            c.reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
            // Thử các độ dài giảm dần: giữ được càng nhiều phần càng tốt.
            for (size_t giu = cur.collected.size(); giu-- > 0;) {
                if (std::chrono::steady_clock::now() >= deadline) break;
                BeamNode nut = replayPrefix(ctx, team.agents[pi], cur, giu, ledger);
                RouteResult ngan = finalizeNode(ctx, ledger, nut);
                if (!ngan.ready) continue;
                if (!c.routeValidForAgent(pi, ngan.actions)) continue;
                cur = std::move(ngan);
                break;
            }
            for (int s : cur.collected) --ledger[s];
            ledgerAll = std::move(ledger);
        }
    }
}

// Pha 2e'': xe tê liệt (thu 0 phần, xăng sát dự trữ) thì đi về trạm nạp bằng bảng tra độ phân giải cao.
inline void phaseRescueParalyzed(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const hexpath::Grid& g = c.g;
    const int stepsToday = c.stepsToday;
    const int fuelCap = c.fuelCap;
    const bool lastDay = c.lastDay;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const auto deadline = c.deadline;
    std::vector<HubWindow>& hubs = c.hubs;
    std::vector<int>& hubReserve = c.hubReserve;
    PassResult& best = c.best;

    // ---- 2e''. XE TÊ LIỆT THÌ ĐI NẠP XĂNG ----
    std::unique_ptr<RouteTable> routerCuu;
    auto bangCuu = [&]() -> RouteTable& {
        if (!routerCuu) routerCuu.reset(new RouteTable(match, hubs, stepsToday, kNhanCuuTeLiet));
        return *routerCuu;
    };
    if (!patrolIdx.empty() && !lastDay) {
        for (int pi : patrolIdx) {
            RouteResult& cur = best.routes[pi];
            if (cur.pieces > 0) continue;                     // đang làm việc -> để yên
            if (team.agents[pi].fuel >= fuelCap) continue;      // đã đầy -> nạp vô nghĩa
            if (std::chrono::steady_clock::now() >= deadline) break;
            const int startCell = hex::offsetToIndex(team.agents[pi].pos, g.width);
            if (!hubReserve.empty() && startCell >= 0 &&
                startCell < static_cast<int>(hubReserve.size())) {
                const int duTru = hubReserve[startCell];
                if (duTru < kInf && team.agents[pi].fuel > duTru + 3) continue;
            }
            const uint32_t mask = bangCuu().activeMask(0);
            RouteResult tot = cur;
            for (const auto& hub : hubs) {
                if (hub.cell < 0 || hub.cell == startCell) continue;
                const auto phuongAn =
                    bangCuu().routes(startCell, team.agents[pi].fuel, mask, hub.cell, stepsToday);
                for (const auto& opt : phuongAn) {
                    if (opt.steps > stepsToday) continue;
                    RouteResult ung;
                    ung.actions.reserve(opt.cells.size());
                    for (int c : opt.cells) ung.actions.push_back(makeMove(c, g.width));
                    ung.endCell = opt.cells.empty() ? startCell : opt.cells.back();
                    ung.endFuel = fuelCap;  // kết thúc tại trạm -> nạp đầy
                    ung.usedSteps = opt.steps;
                    ung.ready = true;
                    if (!c.routeValidForAgent(pi, ung.actions)) continue;
                    tot = std::move(ung);
                    break;  // phương án ít bước nhất, router trả theo thứ tự tăng dần
                }
                if (tot.ready && tot.endFuel == fuelCap) break;
            }
            if (tot.endFuel > cur.endFuel) {
                cur = std::move(tot);
                ++soLanCuuTeLiet();
            }
        }
    }
}

// Pha 2e''': dùng bước thừa cuối tuyến để về trạm nạp đầy.
inline void phaseSpareStepsRefill(DayContext& c) {
    const hexpath::Grid& g = c.g;
    const int stepsToday = c.stepsToday;
    const int fuelCap = c.fuelCap;
    const bool lastDay = c.lastDay;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const auto deadline = c.deadline;
    std::vector<HubWindow>& hubs = c.hubs;
    RouteTable& router = c.router;
    PassResult& best = c.best;

    // ---- 2e'''. DÙNG BƯỚC THỪA ĐỂ VỀ NẠP ĐẦY ----
    if (!patrolIdx.empty() && !lastDay) {
        for (int pi : patrolIdx) {
            RouteResult& cur = best.routes[pi];
            if (cur.endFuel >= fuelCap) continue;              // đã đầy
            if (cur.usedSteps >= stepsToday) continue;         // hết bước
            if (cur.endCell < 0) continue;
            if (std::chrono::steady_clock::now() >= deadline) break;
            const int conBuoc = stepsToday - cur.usedSteps;
            const uint32_t mask = router.activeMask(cur.usedSteps);
            for (const auto& hub : hubs) {
                if (hub.cell < 0 || hub.cell == cur.endCell) continue;
                if (hub.from > stepsToday) continue;
                bool xong = false;
                for (const auto& opt :
                     router.routes(cur.endCell, cur.endFuel, mask, hub.cell, conBuoc)) {
                    if (opt.steps > conBuoc) continue;
                    if (cur.usedSteps + opt.steps < hub.from) continue;  // tới trước khi trạm mở
                    if (opt.endFuel < 2) continue;
                    RouteResult noiThem = cur;
                    for (int c : opt.cells) noiThem.actions.push_back(makeMove(c, g.width));
                    noiThem.endCell = opt.cells.empty() ? cur.endCell : opt.cells.back();
                    noiThem.endFuel = fuelCap;  // kết thúc tại trạm -> nạp đầy
                    noiThem.usedSteps = cur.usedSteps + opt.steps;
                    noiThem.ready = true;
                    if (!c.routeValidForAgent(pi, noiThem.actions)) continue;
                    cur = std::move(noiThem);
                    xong = true;
                    break;  // router trả theo thứ tự ít bước dần
                }
                if (xong) break;
            }
        }
    }
}

// Pha 2f: lưới an toàn — xe không có tuyến nào thì được một tuyến tham lam trong 2% ngân sách.
inline void phaseSafetyNet(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const PlannerOptions& opts = c.opts;
    const int stepsToday = c.stepsToday;
    const bool lastDay = c.lastDay;
    const int bienAnToanXang = c.bienAnToanXang;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& spotAt = c.spotAt;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    RouteTable& router = c.router;
    const BangGiaTriMai* giaTriMaiPtr = c.giaTriMaiPtr;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    PassResult& best = c.best;

    // ---- 2f. LƯỚI AN TOÀN: xe không có tuyến nào thì luôn được một tuyến tham lam ----
    if (!patrolIdx.empty()) {
        const auto netDeadline =
            std::chrono::steady_clock::now() +
            std::chrono::milliseconds(std::max(5, opts.timeBudgetMs / 50));

        std::vector<int> ledgerNet = team.stock;
        for (int pi : patrolIdx)
            for (int s : best.routes[pi].collected) --ledgerNet[s];

        for (int pi : patrolIdx) {
            if (!best.routes[pi].actions.empty()) continue;  // đã có việc rồi
            if (std::chrono::steady_clock::now() >= netDeadline) break;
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
                            netDeadline,
                            c.reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
            RouteResult saved = harvestTour(ctx, team.agents[pi], ledgerNet, opts);
            if (saved.pieces > 0 &&
                saved.endFuel >= requiredFuelReserve(ctx, saved.endCell) &&
                c.routeValidForAgent(pi, saved.actions)) {
                for (int s : saved.collected) --ledgerNet[s];
                best.routes[pi] = std::move(saved);
            }
        }
    }
}

}  // namespace detail
}  // namespace hexplanner
