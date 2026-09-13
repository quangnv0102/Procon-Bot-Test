#pragma once
// DayContext: toàn bộ trạng thái chung của một lượt planTeamDay, để mỗi pha là một hàm nhận
// DayContext& thay vì lambda bắt biến ngầm. Kèm các hàm tiện ích mọi pha dùng chung
// (thước đo toàn đội, kiểm một tuyến, sàn xăng, dự trữ về trạm).

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <set>
#include <vector>

#include "game/hex_grid.hpp"
#include "game/pathfinding.hpp"
#include "game/simulator.hpp"
#include "plan/common/options.hpp"
#include "plan/common/score.hpp"
#include "plan/common/fields.hpp"
#include "plan/route/route_table.hpp"
#include "plan/route/local.hpp"
#include "plan/day/recombine.hpp"
#include "plan/common/validate.hpp"

namespace hexplanner {

// Trần nhãn bảng tra riêng cho pha cứu xe tê liệt (bảng chính dùng 8).
inline constexpr int kNhanCuuTeLiet = 24;

// Số lượt pha 2e'' thực sự cứu được một xe (bộ đếm cơ chế, chỉ để đo).
inline long long& soLanCuuTeLiet() {
    static long long n = 0;
    return n;
}

// Nghiệm của một ngày, để lần gọi sau trong CÙNG ngày nối tiếp thay vì lập lại từ đầu.
struct DayIncumbent {
    std::vector<detail::RouteResult> routes;
    int day = -1;        // chỉ dùng lại khi đúng ngày
    size_t agents = 0;   // và đúng số xe
    int chiPhiPassMs = 0;  // chi phí vòng pass lần trước: ms, số lượt chạy xong, số lượt định chạy
    int passDaChay = 0;
    int passTong = 0;
};

namespace detail {

struct PassResult {
    std::vector<RouteResult> routes;
    Score teamScore = {-1, -1, -1, -1, -1, -1};
};

struct DayContext {
    using Clock = std::chrono::steady_clock;

    // ---- đầu vào, cố định trong ngày ----
    const hexsim::Match& match;
    const int teamIdx;
    const hexsim::TeamState& team;
    const hexpath::Grid& g;
    const PlannerOptions& opts;
    const DebugFlags& dbg;
    const int stepsToday;
    const int fuelCap;
    const bool lastDay;
    long long remainingSteps = 0;   // tổng bước từ hôm nay tới hết trận
    int protectFuture = 0;          // bitmask giữ sức mức đội (composeScore)
    int fuelFloor = 0;              // sàn nhiên liệu graduated mức đội
    int bienAnToanXang = 0;         // biên cộng vào dự trữ khi chốt tuyến
    std::vector<int> spotCell;      // index quán -> ô
    std::vector<int> spotAt;        // ô -> index quán, -1 nếu không có
    std::set<int> moiLoai;          // mọi loại udon có trên bản đồ
    std::vector<int> patrolIdx, refuelIdx;
    size_t dayRotation = 0;         // xe dẫn đầu xoay theo ngày

    // ---- mốc thời gian ----
    Clock::time_point planStart, deadlinePasses, deadlineRepair, deadline;

    // ---- trạm nạp, định tuyến, dự trữ ----
    std::vector<HubWindow> hubs;
    RouteTable router;
    std::vector<int> hubReserve;                       // xăng tối thiểu từ mỗi ô về trạm gần nhất
    std::vector<std::vector<hexsim::Action>> plans;    // lộ trình xe tiếp liệu, theo index agent
    BangGiaTriMai bangMai;
    const BangGiaTriMai* giaTriMaiPtr = nullptr;
    std::vector<StepField> truongQuan;                 // chỉ khi HEX_DBG_VONG
    const std::vector<StepField>* truongQuanPtr = nullptr;

    // ---- nghiệm đang giữ ----
    PassResult best;
    std::vector<std::vector<RouteResult>> routePool;   // hồ ứng viên cho B&B
    std::set<int> everSauKH, todaySauKH;               // loại đã phủ sau khi chốt (pha 2e trở đi)

    // ---- thống kê ----
    int chiPhiPassMs = 0, passDaChay = 0, totalPasses = 0;
    long long lnsIterations = 0;
    std::vector<int> demXeGhe;                         // bộ đệm cho phanChanKho

    DayContext(const hexsim::Match& m, int ti, const PlannerOptions& o)
        : match(m),
          teamIdx(ti),
          team(m.teams[ti]),
          g(m.grid),
          opts(o),
          dbg(DebugFlags::get()),
          stepsToday(m.stepsPerDay[m.currentDay]),
          fuelCap(m.fuelCapacity),
          lastDay(m.currentDay + 1 >= static_cast<int>(m.stepsPerDay.size())),
          router(m, std::vector<HubWindow>{}, m.stepsPerDay[m.currentDay]) {
        for (size_t d = static_cast<size_t>(match.currentDay); d < match.stepsPerDay.size(); ++d)
            remainingSteps += match.stepsPerDay[d];
        for (size_t i = 0; i < team.agents.size(); ++i)
            if (team.agents[i].type == hexsim::VehicleType::Patrol)
                protectFuture |= agentProtectFuture(team.agents[i].fuel);
        fuelFloor = graduatedFuelFloor(fuelCap, remainingSteps, protectFuture);

        planStart = Clock::now();
        deadlinePasses = planStart + std::chrono::milliseconds(opts.timeBudgetMs * opts.passTimeShare / 100);
        deadlineRepair = planStart + std::chrono::milliseconds(opts.timeBudgetMs * opts.repairTimeShare / 100);
        deadline = planStart + std::chrono::milliseconds(opts.timeBudgetMs);

        spotAt.assign(g.width * g.height, -1);
        for (size_t i = 0; i < match.destinations.size(); ++i) {
            int cell = hex::offsetToIndex(match.destinations[i].pos, g.width);
            spotCell.push_back(cell);
            if (i < 128) spotAt[cell] = static_cast<int>(i);
        }
        for (const auto& d : match.destinations) moiLoai.insert(d.franchiseId);
        for (size_t i = 0; i < team.agents.size(); ++i)
            (team.agents[i].type == hexsim::VehicleType::Patrol ? patrolIdx : refuelIdx)
                .push_back(static_cast<int>(i));
        dayRotation = dayLeaderRotation(match.currentDay, patrolIdx.size());

        plans.assign(team.agents.size(), {});
        if (opts.tomorrowValue && !lastDay) bangMai = dungBangGiaTriMai(match);
        giaTriMaiPtr = (opts.tomorrowValue && !lastDay && !bangMai.soLoai.empty()) ? &bangMai : nullptr;
        bienAnToanXang = dbg.bien >= 0 ? dbg.bien : std::max(0, opts.bienAnToanXang);
        routePool.assign(team.agents.size(), {});
        demXeGhe.assign(spotCell.size(), 0);
    }

    // Mức giữ sức của MỘT xe theo xăng nó đang có so với hành trình còn lại (bitmask).
    int agentProtectFuture(int agentFuel) const {
        if (dbg.tatGiuSuc) return 0;
        const bool on = !lastDay && static_cast<long long>(agentFuel) * opts.protectDen <
                                        remainingSteps * opts.protectNum;
        if (!on) return 0;
        int lv = kProtectOn;
        if (opts.hardFuelFeasible) lv |= kProtectReadyHard;
        return lv;
    }

    // Sàn nhiên liệu graduated tính trên xăng hiện có của chính xe đó.
    int agentFuelFloor(int agentFuel) const {
        if (dbg.tatSan) return 0;
        return graduatedFuelFloor(agentFuel, remainingSteps, agentProtectFuture(agentFuel));
    }

    const std::vector<int>* reservePtr() const { return hubReserve.empty() ? nullptr : &hubReserve; }

    // Nới tập "chỗ về được" ra mọi ô xe tiếp liệu với tới trong reserveSlackSteps bước (0 = đúng ô nó đậu).
    std::vector<HubWindow> moRongTamVoi(const std::vector<HubWindow>& goc) const {
        if (opts.reserveSlackSteps <= 0) return goc;
        std::vector<HubWindow> rong;
        for (const auto& h : goc) {
            if (h.cell < 0) continue;
            StepField f = stepDijkstra(g, h.cell, opts.reserveSlackSteps);
            for (int c = 0; c < g.width * g.height; ++c)
                if (f.dist[c] <= opts.reserveSlackSteps) rong.push_back({c, h.from});
        }
        return rong.empty() ? goc : rong;
    }

    // Dự trữ theo từng ô: xăng tối thiểu để về trạm gần nhất. Rỗng khi đội không có xe tiếp liệu.
    void refreshHubReserve() {
        if (refuelIdx.empty()) { hubReserve.clear(); return; }
        hubReserve = minFuelToNearestHub(match, moRongTamVoi(hubs));
    }

    // Dựng lại bảng tra sau khi trạm nạp đổi.
    void resetRouter() { router = RouteTable(match, hubs, stepsToday); }

    // Tổng phần TOÀN ĐỘI chặn theo kho: mỗi quán = min(kho, số xe khác nhau ghé).
    long long phanChanKho(const std::vector<RouteResult>& routes) {
        std::fill(demXeGhe.begin(), demXeGhe.end(), 0);
        for (int pi : patrolIdx)
            for (int s : routes[pi].collected)
                if (s >= 0 && s < static_cast<int>(demXeGhe.size())) ++demXeGhe[s];
        long long tong = 0;
        for (size_t s = 0; s < demXeGhe.size(); ++s)
            tong += std::min(demXeGhe[s], std::max(0, team.stock[s]));
        return tong;
    }

    // Thước đo toàn đội duy nhất; mọi pha so sánh nghiệm bằng hàm này.
    Score teamScoreOf(const std::vector<RouteResult>& routes) {
        long long pieces = phanChanKho(routes);

        long long fuelSum = 0, readyCount = 0;
        std::set<int> seenBrands;
        for (int pi : patrolIdx) {
            const RouteResult& r = routes[pi];
            fuelSum += giaTriMaiPtr ? giaTriMaiPtr->giaTri(r.endCell, r.endFuel) : r.endFuel;
            readyCount += r.ready ? 1 : 0;
            for (int b : r.brands) seenBrands.insert(b);
        }
        int newMatchTotal = 0, newDailyTotal = 0;
        for (int b : seenBrands) {
            if (!team.distinctTypesEver.count(b)) ++newMatchTotal;
            if (!team.distinctTypesToday.count(b)) ++newDailyTotal;
        }
        return composeScore(newMatchTotal, newDailyTotal, pieces, readyCount, fuelSum, lastDay,
                            protectFuture);
    }

    // Kiểm MỘT tuyến bằng validatePlan, kèm lộ trình xe tiếp liệu để mốc nạp là thật.
    bool routeValidForAgent(int pi, const std::vector<hexsim::Action>& actions) const {
        std::vector<std::vector<hexsim::Action>> checkPlans(team.agents.size());
        checkPlans[pi] = actions;
        for (int ri : refuelIdx) checkPlans[ri] = plans[ri];
        return validatePlan(match, teamIdx, checkPlans, hubs);
    }
};

}  // namespace detail
}  // namespace hexplanner
