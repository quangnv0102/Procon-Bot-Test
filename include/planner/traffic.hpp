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
#include "fields.hpp"

namespace hexplanner {
namespace detail {

// Dự đoán trạng thái đường NGÀY MAI theo đúng công thức mục 4 của thể lệ:
//   lưu lượng(D+1) = (tải(D-1) + tải(D)) / số đội, so với ngưỡng đông đúc/ùn tắc
// (riêng D+1 là Ngày 2 thì chỉ tính tải Ngày 1 — công thức tự thoả vì chưa có D-1).
// Ta biết CHÍNH XÁC tải quá khứ trong loadHistory và tải mình sắp tạo hôm nay
// (từ kế hoạch đã chốt: mỗi lệnh Move cộng số bước vào Ô NGUỒN, mỗi Wait cộng
// vào ô đứng — đúng cách simulator/thể lệ đếm "số bước dừng lại"). Tải hôm nay
// của đối thủ không quan sát được -> ước lượng đối xứng: đội trung bình tạo tải
// như mình, tức flow ≈ tải_quá_khứ/số_đội + tải_kế_hoạch_của_mình.
inline hexpath::Grid predictTomorrowGrid(
    const hexsim::Match& match,
    const std::vector<std::pair<int, const std::vector<hexsim::Action>*>>& agentPlans) {
    hexpath::Grid g = match.grid;
    const int n = g.width * g.height;
    std::vector<long long> planned(n, 0);
    for (const auto& [startCell, actions] : agentPlans) {
        int cell = startCell;
        for (const auto& action : *actions) {
            if (action.type == hexsim::ActionType::Wait) {
                planned[cell] += action.waitSteps;
            } else {
                planned[cell] += hexpath::moveCostOf(g.cells[cell]).steps;
                cell = hex::offsetToIndex(action.target, g.width);
            }
        }
    }
    const int teams = std::max<int>(1, static_cast<int>(match.teams.size()));
    const int day = match.currentDay;
    // Trường "others" (mục 4: lưu lượng tính theo TẤT CẢ các đội) — server cho
    // vị trí THẬT của tác nhân đội khác đầu ngày; trước đây bị bỏ qua hoàn
    // toàn. Không biết kế hoạch của họ hôm nay, nên chỉ cộng thêm tín hiệu
    // NHỎ, THẬN TRỌNG dựa trên dữ liệu quan sát được thật (không suy đoán lộ
    // trình): agent đang đứng ngay trên ô đường thì ô đó chắc chắn có ít nhất
    // 1 lượt qua lại hôm nay — cộng dồn vào ước lượng đối xứng đã có, không
    // thay thế nó.
    std::vector<int> otherOnRoad(n, 0);
    for (int cell : match.otherAgentCells)
        if (cell >= 0 && cell < n && g.cells[cell].terrain == hexpath::Terrain::Road)
            ++otherOnRoad[cell];
    for (int i = 0; i < n; ++i) {
        if (g.cells[i].terrain != hexpath::Terrain::Road) continue;
        double flow = static_cast<double>(planned[i]);
        if (day >= 1 && day - 1 < static_cast<int>(match.loadHistory.size()))
            flow += static_cast<double>(match.loadHistory[day - 1][i]) / teams;
        flow += static_cast<double>(otherOnRoad[i]) / teams;
        g.cells[i].roadState = flow >= match.jamThreshold    ? hexpath::RoadState::Jammed
                               : flow >= match.busyThreshold ? hexpath::RoadState::Busy
                                                             : hexpath::RoadState::Clear;
    }
    return g;
}

}  // namespace detail

}  // namespace hexplanner
