#pragma once
// Tham số planner (PlannerOptions), suy tham số theo quy mô trận (deriveOptions), kết quả một ngày (DayPlan).

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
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

namespace hexplanner {

constexpr int kInf = std::numeric_limits<int>::max() / 4;

struct PlannerOptions {
    int beamWidth = 96;    // số node giữ lại mỗi tầng beam
    int pathBranch = 3;    // số phương án Pareto mỗi cặp (xuất phát, đích) — cũng
    int maxLegs = 12;      // số chặng tối đa của một lộ trình trong ngày
    int timeBudgetMs = 200;  // ngân sách thời gian lập kế hoạch mỗi ngày
    int maxPasses = 0;     // 0 = bằng số xe tuần tra (mỗi xe được dẫn đầu 1 lượt)
    unsigned lnsSeed = 0;  // 0 = ngẫu nhiên thật (std::random_device); khác 0 = cố định (test)
    int poolCap = 24;      // trần số route/xe giữ lại cho B&B tái tổ hợp
    int ruinMax = 3;       // số xe tối đa bị "tháo" mỗi vòng lặp LNS
    int lnsBeamTimeShare = 50;

    int passTimeShare = 30;
    int repairTimeShare = 50;
    int lnsEndShare = 88;

    int protectNum = 3;
    int protectDen = 5;

    bool hubNearFleet = false;

    bool tomorrowValue = false;

    int reserveSlackSteps = 0;

    int bienAnToanXang = 6;

    int kienNhanLnsPhanTram = 20;

    bool hardFuelFeasible = true;

};

inline PlannerOptions deriveOptions(const hexpath::Grid& grid, const std::vector<int>& stepsPerDay,
                                    int fuelCapacity, int patrolCount) {
    PlannerOptions opts;
    const long long cells = static_cast<long long>(grid.width) * grid.height;
    int maxStepsPerDay = 0;
    for (int s : stepsPerDay) maxStepsPerDay = std::max(maxStepsPerDay, s);
    const long long effectiveFuelCap = std::min<long long>(
        std::max(0, fuelCapacity), static_cast<long long>(maxStepsPerDay) * hexpath::kMaxFuelPerStep);
    const long long stateSize =
        std::max<long long>(1, cells * std::max<long long>(1, effectiveFuelCap));
    constexpr long long kRefStateSize = 1024LL * 100;
    const double scale = static_cast<double>(kRefStateSize) / static_cast<double>(stateSize);

    auto clampd = [](double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); };
    opts.beamWidth = static_cast<int>(std::lround(clampd(96.0 * scale, 24.0, 256.0)));
    opts.pathBranch = static_cast<int>(std::lround(clampd(3.0 * std::sqrt(scale), 2.0, 6.0)));
    opts.poolCap = static_cast<int>(std::lround(clampd(24.0 * scale, 8.0, 48.0)));
    opts.ruinMax = patrolCount >= 2
                       ? std::max(2, static_cast<int>(std::lround(patrolCount / 3.0)))
                       : 1;
    return opts;
}

// Cờ gỡ lỗi/đo đạc đọc từ biến môi trường ĐÚNG MỘT LẦN cho cả tiến trình.
//   HEX_TAT_GIUSUC  tắt chế độ giữ sức       HEX_TAT_SAN   tắt sàn nhiên liệu
//   HEX_BIEN=n      ghi đè biên an toàn xăng  HEX_DBG_PHA   in vết điểm sau từng pha
//   HEX_DBG_VONG / HEX_DBG_VA / HEX_DBG_BOSOT / HEX_DBG_CHON  các đèn đo trong day/diagnostics.hpp
struct DebugFlags {
    bool tatGiuSuc = false, tatSan = false;
    bool vong = false, va = false, bosot = false, chon = false, pha = false;
    int bien = -1;  // -1 = không ghi đè

    static const DebugFlags& get() {
        static const DebugFlags f = read();
        return f;
    }

private:
    static DebugFlags read() {
        DebugFlags f;
        f.tatGiuSuc = std::getenv("HEX_TAT_GIUSUC") != nullptr;
        f.tatSan = std::getenv("HEX_TAT_SAN") != nullptr;
        f.vong = std::getenv("HEX_DBG_VONG") != nullptr;
        f.va = std::getenv("HEX_DBG_VA") != nullptr;
        f.bosot = std::getenv("HEX_DBG_BOSOT") != nullptr;
        f.chon = std::getenv("HEX_DBG_CHON") != nullptr;
        f.pha = std::getenv("HEX_DBG_PHA") != nullptr;
        if (const char* e = std::getenv("HEX_BIEN")) {
            int v = std::atoi(e);
            if (v >= 0) f.bien = v;
        }
        return f;
    }
};

struct DayPlan {
    std::vector<std::vector<hexsim::Action>> actions;  // theo index agent trong đội
    long long plannedPieces = 0;
    int plannedNewMatchBrands = 0;
    int plannedDailyBrands = 0;
    int readyPatrols = 0;
    bool valid = true;
    std::string note;
    long long lnsIterations = 0;
};

}  // namespace hexplanner
