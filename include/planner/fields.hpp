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
