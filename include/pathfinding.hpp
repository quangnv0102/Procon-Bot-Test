#pragma once

#include <algorithm>
#include <limits>
#include <queue>
#include <vector>

#include "hex_grid.hpp"

// Dijkstra/A* trên lưới lục giác HEXUDON, với quy tắc chi phí đúng đề bài:
// "Chi phí tính theo ô hiện tại (ô nguồn) khi nhận lệnh di chuyển" — tức chi
// phí của cạnh (u -> v) phụ thuộc địa hình của u, KHÔNG phải của v. Đây là
// điểm dễ code sai nhất nếu chỉ nhớ mang máng "Dijkstra trên lưới có trọng số".
namespace hexpath {

enum class Terrain { Plains, Mountain, Pond, Road };
enum class RoadState { Clear, Busy, Jammed };  // Thông thoáng, Đông đúc, Ùn tắc

struct CellType {
    Terrain terrain = Terrain::Plains;
    RoadState roadState = RoadState::Clear;  // chỉ có ý nghĩa khi terrain == Road
};

struct MoveCost {
    int steps = 0;
    int fuel = 0;
    bool passable = true;
};

// Chi phí nhiên liệu/bước LỚN NHẤT có thể trong Bảng 1 dưới đây (Mountain=2,
// Road mọi trạng thái=2) — dùng để tính trần nhiên liệu THẬT SỰ CẦN THIẾT cho
// một truy vấn có ngân sách bước giới hạn (ParetoRouter::runDijkstra): không
// route nào trong đúng N bước có thể tốn quá N*kMaxFuelPerStep nhiên liệu, bất
// kể fuelCapacity cấu hình trận lớn tới đâu. Giữ cùng file với Bảng 1 để không
// lệch nhau nếu bảng chi phí đổi.
constexpr int kMaxFuelPerStep = 2;

// Số BƯỚC nhiều nhất mua được bằng MỘT đơn vị nhiên liệu, theo Bảng 1 dưới
// đây: đồng bằng cho 2 bước/1 xăng (tốt nhất), đường ùn tắc cũng 4 bước/2 xăng
// = 2 bước/xăng. Dùng để trả lời "một xe có fuelCap xăng thì đi được xa nhất
// bao nhiêu bước" mà KHÔNG cần mô phỏng — xem chooseAssignment.
constexpr int kMaxStepsPerFuel = 2;

// Bảng 1 (chính thức BTC). Ngưỡng đông đúc/ùn tắc đổi theo từng trận nên trạng
// thái Road phải được cập nhật từ máy chủ mỗi ngày trước khi gọi pathfinding.
inline MoveCost moveCostOf(const CellType& c) {
    switch (c.terrain) {
        case Terrain::Plains:
            return {2, 1, true};
        case Terrain::Mountain:
            return {3, 2, true};
        case Terrain::Pond:
            return {0, 0, false};
        case Terrain::Road:
            switch (c.roadState) {
                case RoadState::Clear:
                    return {1, 2, true};
                case RoadState::Busy:
                    return {2, 2, true};
                case RoadState::Jammed:
                    return {4, 2, true};
            }
    }
    return {0, 0, false};
}

struct Grid {
    int width = 0, height = 0;
    std::vector<CellType> cells;  // width*height phần tử, index theo hex::offsetToIndex

    const CellType& at(const hex::Offset& o) const { return cells[hex::offsetToIndex(o, width)]; }
};

struct PathResult {
    bool reachable = false;
    int totalSteps = 0;
    int totalFuel = 0;
    std::vector<hex::Offset> path;  // gồm cả ô xuất phát và ô đích
};

namespace detail {

inline PathResult reconstruct(const Grid& grid, const std::vector<int>& prev,
                               const std::vector<long long>& dist, int goalIdx,
                               bool isRefuelTruck) {
    PathResult result;
    if (dist[goalIdx] == std::numeric_limits<long long>::max()) return result;
    result.reachable = true;

    std::vector<int> revPath;
    for (int cur = goalIdx; cur != -1; cur = prev[cur]) revPath.push_back(cur);
    std::reverse(revPath.begin(), revPath.end());
    for (int idx : revPath) result.path.push_back(hex::indexToOffset(idx, grid.width));

    // Cộng dồn steps/fuel THỰC (theo Bảng 1), tách biệt khỏi trọng số dùng để
    // tìm đường (weightOf) — vì Dijkstra theo fuel vẫn cần báo cáo đúng steps thật và ngược lại.
    // Chi phí tính theo Ô NGUỒN (ô đang đứng khi ra lệnh) — xem quy tắc đầu file.
    for (size_t i = 0; i + 1 < result.path.size(); ++i) {
        MoveCost mc = moveCostOf(grid.at(result.path[i]));  // Source cell
        result.totalSteps += mc.steps;
        result.totalFuel += isRefuelTruck ? 0 : mc.fuel;
    }
    return result;
}

}  // namespace detail

// weightOf(cell) chọn đại lượng muốn tối ưu (steps hoặc fuel) khi tìm đường.
// isRefuelTruck = true: xe tiếp nhiên liệu di chuyển không tốn nhiên liệu.
template <typename WeightFn>
PathResult dijkstra(const Grid& grid, hex::Offset start, hex::Offset goal, bool isRefuelTruck,
                     WeightFn weightOf) {
    auto index = [&](const hex::Offset& o) { return hex::offsetToIndex(o, grid.width); };
    const int n = grid.width * grid.height;
    std::vector<long long> dist(n, std::numeric_limits<long long>::max());
    std::vector<int> prev(n, -1);
    std::vector<bool> visited(n, false);

    using QueueItem = std::pair<long long, int>;
    std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<>> pq;

    int startIdx = index(start);
    int goalIdx = index(goal);
    dist[startIdx] = 0;
    pq.push({0, startIdx});

    while (!pq.empty()) {
        auto [d, u] = pq.top();
        pq.pop();
        if (visited[u]) continue;
        visited[u] = true;
        if (u == goalIdx) break;  // Dijkstra: khoảng cách đã tối ưu ngay khi vừa pop.

        hex::Offset uo = hex::indexToOffset(u, grid.width);
        MoveCost mcCurrent = moveCostOf(grid.at(uo));
        if (!mcCurrent.passable) continue;  // không thể xuất phát di chuyển từ ô không đi được (ao)

        for (auto& vo : hex::neighbors(uo, grid.width, grid.height)) {
            if (!moveCostOf(grid.at(vo)).passable) continue;  // không thể đi vào ao
            long long w = weightOf(mcCurrent, isRefuelTruck);  // chi phí theo ô nguồn (u)
            int v = index(vo);
            if (dist[u] + w < dist[v]) {
                dist[v] = dist[u] + w;
                prev[v] = u;
                pq.push({dist[v], v});
            }
        }
    }

    return detail::reconstruct(grid, prev, dist, goalIdx, isRefuelTruck);
}

inline PathResult shortestBySteps(const Grid& grid, hex::Offset start, hex::Offset goal,
                                   bool isRefuelTruck) {
    return dijkstra(grid, start, goal, isRefuelTruck,
                     [](const MoveCost& mc, bool) { return mc.steps; });
}

inline PathResult shortestByFuel(const Grid& grid, hex::Offset start, hex::Offset goal,
                                  bool isRefuelTruck) {
    return dijkstra(grid, start, goal, isRefuelTruck,
                     [](const MoveCost& mc, bool refuel) { return refuel ? 0 : mc.fuel; });
}

// A* tối ưu theo steps. Heuristic = hexDistance * chi phí bước rẻ nhất có thể
// (đường thông thoáng = 1 bước/ô) nên không bao giờ overestimate (admissible).
inline PathResult aStarBySteps(const Grid& grid, hex::Offset start, hex::Offset goal,
                                bool isRefuelTruck) {
    constexpr int kMinStepCost = 1;
    auto index = [&](const hex::Offset& o) { return hex::offsetToIndex(o, grid.width); };
    const int n = grid.width * grid.height;
    std::vector<long long> dist(n, std::numeric_limits<long long>::max());
    std::vector<int> prev(n, -1);
    std::vector<bool> visited(n, false);

    using QueueItem = std::pair<long long, int>;  // (f = g + h, index)
    std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<>> pq;

    int startIdx = index(start);
    int goalIdx = index(goal);
    dist[startIdx] = 0;
    pq.push({static_cast<long long>(hex::hexDistance(start, goal)) * kMinStepCost, startIdx});

    while (!pq.empty()) {
        auto [f, u] = pq.top();
        pq.pop();
        if (visited[u]) continue;
        visited[u] = true;
        if (u == goalIdx) break;

        hex::Offset uo = hex::indexToOffset(u, grid.width);
        MoveCost mcCurrent = moveCostOf(grid.at(uo));
        if (!mcCurrent.passable) continue;

        for (auto& vo : hex::neighbors(uo, grid.width, grid.height)) {
            if (!moveCostOf(grid.at(vo)).passable) continue;  // không thể đi vào ao
            int v = index(vo);
            long long g = dist[u] + mcCurrent.steps;  // chi phí theo ô nguồn (u)
            if (g < dist[v]) {
                dist[v] = g;
                prev[v] = u;
                pq.push({g + static_cast<long long>(hex::hexDistance(vo, goal)) * kMinStepCost, v});
            }
        }
    }

    return detail::reconstruct(grid, prev, dist, goalIdx, isRefuelTruck);
}

}  // namespace hexpath
