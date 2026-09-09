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
#include "score.hpp"

namespace hexplanner {
namespace detail {

// Dijkstra thuần theo bước (cho xe tiếp liệu / chọn điểm hẹn / dự đoán mai).
struct StepField {
    std::vector<int> dist;
    std::vector<int> parent;
};

inline StepField stepDijkstra(const hexpath::Grid& g, int start, int maxSteps) {
    const int n = g.width * g.height;
    StepField field{std::vector<int>(n, kInf), std::vector<int>(n, -1)};
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    field.dist[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != field.dist[cell]) continue;
        hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
        if (!mc.passable || d + mc.steps > maxSteps) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int next = hex::offsetToIndex(no, g.width);
            if (!hexpath::moveCostOf(g.cells[next]).passable) continue;
            int d2 = d + mc.steps;
            if (d2 < field.dist[next]) {
                field.dist[next] = d2;
                field.parent[next] = cell;
                pq.push({d2, next});
            }
        }
    }
    return field;
}

inline std::vector<int> reconstructCells(const StepField& field, int target) {
    std::vector<int> cells;
    for (int cur = target; cur >= 0 && field.parent[cur] >= 0; cur = field.parent[cur])
        cells.push_back(cur);
    std::reverse(cells.begin(), cells.end());
    return cells;
}

// Dijkstra tối thiểu hoá NHIÊN LIỆU (không hub) — dùng để biết một xe tuần tra
// với lượng xăng hiện tại có tự lực tới được ô nào.
// Với MỖI ô: cần ít nhất bao nhiêu nhiên liệu để đi TỪ ô đó TỚI một hub bất
// kỳ. Dùng làm "khoản dự trữ tối thiểu" thay cho sàn tích trữ cả trận —
// xem chỗ gọi trong finalizeNode để biết vì sao.
//
// Chi phí đi được tính theo Ô NGUỒN (mục 4 thể lệ), nên bài toán KHÔNG đối
// xứng: không thể chạy Dijkstra xuôi từ hub rồi lấy khoảng cách. Ở đây chạy
// Dijkstra NGƯỢC nhiều nguồn: xuất phát từ mọi hub, khi nới cạnh sang ô kề u
// thì cộng nhiên liệu của CHÍNH u (vì theo chiều xuôi, nước đi u -> v tốn
// nhiên liệu của u). Kết quả dist[u] = xăng tối thiểu để từ u về tới hub.
inline std::vector<int> minFuelToNearestHub(const hexsim::Match& match,
                                            const std::vector<HubWindow>& hubs) {
    const auto& g = match.grid;
    const int n = g.width * g.height;
    std::vector<int> dist(n, kInf);
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    for (const auto& h : hubs) {
        if (h.cell < 0 || h.cell >= n) continue;
        if (!hexpath::moveCostOf(g.cells[h.cell]).passable) continue;
        if (dist[h.cell] != 0) {
            dist[h.cell] = 0;
            pq.push({0, h.cell});
        }
    }
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != dist[cell]) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int u = hex::offsetToIndex(no, g.width);
            hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[u]);
            if (!mc.passable) continue;
            // Theo chiều xuôi: u -> cell, tốn nhiên liệu của u.
            if (d + mc.fuel < dist[u]) {
                dist[u] = d + mc.fuel;
                pq.push({dist[u], u});
            }
        }
    }
    return dist;
}

// ---- GIÁ TRỊ NGÀY MAI CỦA MỘT CHỖ ĐỨNG (Đ4) ----
//
// Thước đo hiện tại chấm một ngày bằng "hôm nay được gì", còn cả tương lai gói
// trong ĐÚNG MỘT BIT: `ready` = "còn đủ xăng về tới điểm hẹn". Đó là xấp xỉ hàm
// giá trị thô nhất có thể — nhị phân, và không phân biệt nổi một xe kết thúc
// giữa vùng dày quán với một xe kết thúc ở góc bản đồ, miễn cả hai cùng về được.
//
// `fuel` (khoá kế tiếp) là proxy cho "mai làm được bao nhiêu", nhưng nó bỏ qua
// VỊ TRÍ. Bảng dưới thay proxy đó bằng thứ nó muốn xấp xỉ: **số LOẠI mà xe đứng
// ở ô `c` với `f` xăng còn với tới được**. Cùng đơn vị với tiêu chí #2.
//
// Cách tính: mỗi loại một lượt Dijkstra NGƯỢC đa nguồn (nguồn = mọi quán của
// loại đó), cho `xangToiLoai[b][c]` = xăng ít nhất để từ `c` tới một quán của
// `b`. Chi phí tính theo Ô NGUỒN (thể lệ mục 3) nên phải đi ngược, y hệt
// `minFuelToNearestHub`. Rồi đếm theo từng mức xăng.
//
// Chi phí: |loại| lượt Dijkstra + |ô| × |mức| phép đếm — đo được ~12 ms/ngày ở
// 32 loại trên lưới 32x32, tính MỘT LẦN mỗi ngày (không nằm trong vòng nóng).
struct BangGiaTriMai {
    static constexpr int kMuc = 9;  // 0, cap/8, 2cap/8, ... cap
    int fuelCap = 0;
    std::vector<std::vector<uint8_t>> soLoai;  // [mức][ô]

    int muc(int fuel) const {
        if (fuelCap <= 0) return 0;
        int m = static_cast<int>(static_cast<long long>(std::max(0, fuel)) * (kMuc - 1) / fuelCap);
        return std::max(0, std::min(kMuc - 1, m));
    }
    // Số loại xe đứng ở `cell` với `fuel` xăng còn với tới được.
    int giaTri(int cell, int fuel) const {
        if (soLoai.empty() || cell < 0) return 0;
        const auto& v = soLoai[muc(fuel)];
        return cell < static_cast<int>(v.size()) ? v[cell] : 0;
    }
};

inline BangGiaTriMai dungBangGiaTriMai(const hexsim::Match& match) {
    const auto& g = match.grid;
    const int n = g.width * g.height;
    BangGiaTriMai bang;
    bang.fuelCap = std::max(1, match.fuelCapacity);
    std::map<int, std::vector<int>> quanTheoLoai;
    for (size_t i = 0; i < match.destinations.size(); ++i)
        quanTheoLoai[match.destinations[i].franchiseId].push_back(
            hex::offsetToIndex(match.destinations[i].pos, g.width));
    bang.soLoai.assign(BangGiaTriMai::kMuc, std::vector<uint8_t>(n, 0));

    std::vector<int> dist(n);
    for (const auto& [loai, quan] : quanTheoLoai) {
        (void)loai;
        std::fill(dist.begin(), dist.end(), kInf);
        std::priority_queue<std::pair<int, int>, std::vector<std::pair<int, int>>,
                            std::greater<>> pq;
        for (int c : quan) {
            if (c < 0 || c >= n || !hexpath::moveCostOf(g.cells[c]).passable) continue;
            if (dist[c] != 0) { dist[c] = 0; pq.push({0, c}); }
        }
        while (!pq.empty()) {
            auto [d, cell] = pq.top();
            pq.pop();
            if (d != dist[cell]) continue;
            for (const auto& no : hex::neighbors(hex::indexToOffset(cell, g.width), g.width,
                                                 g.height)) {
                const int u = hex::offsetToIndex(no, g.width);
                hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[u]);
                if (!mc.passable) continue;
                // Chiều xuôi là u -> cell, tốn nhiên liệu của u.
                if (d + mc.fuel < dist[u]) {
                    dist[u] = d + mc.fuel;
                    pq.push({dist[u], u});
                }
            }
        }
        for (int m = 0; m < BangGiaTriMai::kMuc; ++m) {
            const int xang = static_cast<int>(static_cast<long long>(bang.fuelCap) * m /
                                              (BangGiaTriMai::kMuc - 1));
            for (int c = 0; c < n; ++c)
                if (dist[c] <= xang && bang.soLoai[m][c] < 255) ++bang.soLoai[m][c];
        }
    }
    return bang;
}

inline std::vector<int> minFuelDijkstra(const hexsim::Match& match, int start) {
    const auto& g = match.grid;
    const int n = g.width * g.height;
    std::vector<int> dist(n, kInf);
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    dist[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != dist[cell]) continue;
        hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
        if (!mc.passable) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int next = hex::offsetToIndex(no, g.width);
            if (!hexpath::moveCostOf(g.cells[next]).passable) continue;
            if (d + mc.fuel < dist[next]) {
                dist[next] = d + mc.fuel;
                pq.push({dist[next], next});
            }
        }
    }
    return dist;
}

}  // namespace detail

}  // namespace hexplanner
