#pragma once
// Chọn loại tác nhân đầu trận: số xe tiếp liệu theo xăng/bước và tầm phủ, vị trí theo k-median tham lam.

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
#include "plan/day_plan.hpp"

namespace hexplanner {

// Chọn `refuels` xe làm xe tiếp liệu bằng k-median tham lam: mỗi lượt lấy xe làm giảm nhiều nhất
// tổng khoảng cách từ mỗi quán tới điểm hẹn gần nhất. Dùng chung cho chooseAssignment, client
// (--refuel-count) và tools/selfplay_setup — chỉ có MỘT bản luật này.
inline std::vector<hexsim::VehicleType> chonXeTiepLieuKMedian(
    const std::vector<hex::Offset>& starts, const std::vector<hexsim::Destination>& destinations,
    int refuels) {
    const int agents = static_cast<int>(starts.size());
    std::vector<hexsim::VehicleType> kinds(agents, hexsim::VehicleType::Patrol);
    const int maxPick = std::min(refuels, std::max(0, agents - 1));
    std::vector<long long> nearest(destinations.size(), std::numeric_limits<long long>::max() / 4);
    for (int r = 0; r < maxPick; ++r) {
        int pick = -1;
        long long pickSum = std::numeric_limits<long long>::max();
        for (int i = 0; i < agents; ++i) {
            if (kinds[i] == hexsim::VehicleType::Refuel) continue;
            long long sum = 0;
            for (size_t d = 0; d < destinations.size(); ++d)
                sum += std::min(nearest[d], static_cast<long long>(
                                                hex::hexDistance(starts[i], destinations[d].pos)));
            if (sum < pickSum) {
                pickSum = sum;
                pick = i;
            }
        }
        if (pick < 0) break;
        kinds[pick] = hexsim::VehicleType::Refuel;
        for (size_t d = 0; d < destinations.size(); ++d)
            nearest[d] = std::min(nearest[d], static_cast<long long>(hex::hexDistance(
                                                  starts[pick], destinations[d].pos)));
    }
    return kinds;
}

// ---- Phân loại tác nhân đầu trận (mục 7: chọn 1 lần, không đổi) ----
inline std::vector<hexsim::VehicleType> chooseAssignment(
    const hexpath::Grid& grid, const std::vector<hexsim::Destination>& destinations,
    const std::vector<hex::Offset>& starts, const std::vector<int>& stepsPerDay,
    int fuelCapacity, int simBudgetMsPerDay = 60, int players = 1,
    int busyThreshold = std::numeric_limits<int>::max() / 2,
    int jamThreshold = std::numeric_limits<int>::max() / 2) {
    const int agents = static_cast<int>(starts.size());
    std::vector<std::pair<long long, int>> central;
    for (int i = 0; i < agents; ++i) {
        long long sum = 0;
        for (const auto& d : destinations) sum += hex::hexDistance(starts[i], d.pos);
        central.push_back({sum, i});
    }
    std::sort(central.begin(), central.end());

    auto kindsFor = [&](int refuels) { return chonXeTiepLieuKMedian(starts, destinations, refuels); };
    (void)central;  // giữ lại bảng để dễ đối chiếu khi gỡ lỗi; k-median ở trên không dùng
    const PlannerOptions refOpts = deriveOptions(grid, stepsPerDay, fuelCapacity, agents);
    auto simulate = [&](const std::vector<hexsim::VehicleType>& kinds) {
        hexsim::Match m;
        m.grid = grid;
        m.destinations = destinations;
        m.stepsPerDay = stepsPerDay;
        m.fuelCapacity = fuelCapacity;
        m.busyThreshold = busyThreshold;
        m.jamThreshold = jamThreshold;
        hexsim::TeamState team;
        for (int i = 0; i < agents; ++i) team.agents.push_back({i, kinds[i], starts[i], 0});
        m.teams.push_back(team);
        for (int p = 1; p < std::max(1, players); ++p) {
            hexsim::TeamState ghost;
            ghost.agents.push_back({0, hexsim::VehicleType::Patrol, starts[0], 0});
            m.teams.push_back(ghost);
        }
        int patrolCount = 0;
        for (auto k : kinds) patrolCount += k == hexsim::VehicleType::Patrol ? 1 : 0;
        PlannerOptions opts = refOpts;
        opts.timeBudgetMs = simBudgetMsPerDay;
        for (size_t day = 0; day < m.stepsPerDay.size(); ++day) {
            m.startDay();
            DayPlan plan = planTeamDay(m, 0, opts);
            for (size_t ai = 0; ai < plan.actions.size(); ++ai)
                m.queueActions(0, static_cast<int>(ai), plan.actions[ai]);
            m.executeDay();
        }
        return std::array<long long, 3>{
            static_cast<long long>(m.teams[0].distinctTypesEver.size()),
            m.teams[0].cumulativeDistinctTypesPerDay, m.teams[0].totalPortionsCollected};
    };

    const long long totalSteps =
        std::accumulate(stepsPerDay.begin(), stepsPerDay.end(), 0LL);

    const long long reachableSteps =
        static_cast<long long>(std::max(0, fuelCapacity)) * hexpath::kMaxStepsPerFuel;
    int minRefuels = reachableSteps >= totalSteps ? 0 : 1;

    if (minRefuels == 1 && agents >= 8 && !destinations.empty()) {
        const int banKinh = std::max(0, fuelCapacity) / 2;
        std::map<int, std::vector<int>> quanTheoLoai;
        for (const auto& d : destinations)
            quanTheoLoai[d.franchiseId].push_back(hex::offsetToIndex(d.pos, grid.width));
        int itNhat = std::numeric_limits<int>::max();
        for (const auto& d : destinations) {
            const int c = hex::offsetToIndex(d.pos, grid.width);
            detail::StepField f = detail::stepDijkstra(grid, c, banKinh + 1);
            int ngoai = 0;
            for (const auto& [loai, quan] : quanTheoLoai) {
                (void)loai;
                bool trong = false;
                for (int q : quan)
                    if (f.dist[q] <= banKinh) { trong = true; break; }
                if (!trong) ++ngoai;
            }
            itNhat = std::min(itNhat, ngoai);
            if (itNhat == 0) break;
        }
        // Ngưỡng 3 nằm giữa khoảng trống 2..4 của dữ liệu; mọi trận kịch trần
        // đều có 0, mọi trận thiếu loại đều có >= 4.
        if (itNhat >= 3) minRefuels = 2;
    }

    (void)simulate;
    return kindsFor(std::min(minRefuels, std::max(0, agents - 1)));
}

}  // namespace hexplanner
