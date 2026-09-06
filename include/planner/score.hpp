#pragma once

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

#include "../hex_grid.hpp"
#include "../pathfinding.hpp"
#include "../route_table.hpp"
#include "../simulator.hpp"
#include "options.hpp"

namespace hexplanner {
namespace detail {



using Score = std::array<long long, 6>;

// Thước đo toàn đội DUY NHẤT, đúng thứ tự tiêu chí mục 9 (mọi nơi — pass,
// recombine, bound — phải chấm cùng một thước để so sánh có nghĩa).
// `protectFuture` la BITMASK, khong phai muc:
//   kProtectOn        (1) — bat che do giu suc (xang mong so voi hanh trinh con lai)
//   kProtectReadyHard (4) — `ready` xep DAU BANG   [NK-07], chi ap o routeScore
// (bit 2 tung la kProtectFuelFirst [NK-06] — da do ra hai o tran kich tran va
//  bi xoa 2026-09-07; giu trong so de khong doc nham log/chan doan cu.)
inline constexpr int kProtectOn = 1;
inline constexpr int kProtectReadyHard = 4;

inline Score composeScore(long long newMatch, long long newDaily, long long pieces,
                          long long ready, long long fuel, bool lastDay, int protectFuture) {
    if (lastDay) return {newMatch, newDaily, pieces, fuel, 0, 0};
    if (!(protectFuture & kProtectOn)) return {newMatch, newDaily, pieces, ready, fuel, 0};
    return {newMatch, newDaily, ready, pieces, fuel, 0};
}

// Sàn nhiên liệu GRADUATED thay vì bậc thang cố định (BTC, 2026-07-28, đối
// chiếu trận thật m-0638: sàn CỐ ĐỊNH fuelCap*2/5 không phân biệt "hơi thiếu
// xăng" với "rất thiếu xăng" — 1 xe cạn còn fuel=8/100 giữa trận dù
// protectFuture lẽ ra phải kích hoạt). Giữ NGUYÊN ngưỡng 3/5 đã kiểm chứng an
// toàn bằng bug thật m-0305 (`protectFuture` do nơi gọi tính, cùng ngưỡng
// này), nhưng biến sàn thành hàm LIÊN TỤC theo đúng tỉ lệ fuelCap/remainingSteps
// thay vì hằng số bất kể còn cách ngưỡng bao xa: càng thiếu xăng so với hành
// trình còn lại thì sàn càng cao, liên tục về 0 đúng tại ngưỡng 3/5 (không
// nhảy bậc). remainingSteps tự co lại mỗi ngày trôi qua -> tỉ lệ tự tăng dần
// -> sàn tự nới lỏng về cuối trận mà không cần thêm state lịch sử nhiên liệu
// đã tiêu ngày trước. Tách hàm riêng để test được trực tiếp (không cần dựng
// cả Match/planTeamDay).
inline int graduatedFuelFloor(int fuelCap, long long remainingSteps, int protectFuture) {
    if (!protectFuture) return 0;
    const double target = 3.0 / 5.0;
    const double r =
        remainingSteps > 0 ? static_cast<double>(fuelCap) / static_cast<double>(remainingSteps) : 0.0;
    return std::max(2, static_cast<int>(fuelCap * (target - r) / target));
}

inline hexsim::Action makeMove(int cell, int width) {
    return {hexsim::ActionType::Move, hex::indexToOffset(cell, width), 0};
}

inline hexsim::Action makeWait(int steps) {
    return {hexsim::ActionType::Wait, {}, steps};
}

// PathOption chuyển sang route_table.hpp để ParetoRouter (cũ) và RouteTable
// (mới) trả về CÙNG MỘT KIỂU — nhờ vậy đổi qua lại được mà 7 nơi gọi không
// phải sửa dòng nào.
using PathOption = hexplanner::PathOption;

}  // namespace detail

}  // namespace hexplanner
