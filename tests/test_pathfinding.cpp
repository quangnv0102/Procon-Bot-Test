#include <iostream>

#include "../include/pathfinding.hpp"

using hex::Offset;
using namespace hexpath;

static int failures = 0;

static void expect(bool cond, const std::string& msg) {
    if (!cond) {
        std::cout << "FAIL: " << msg << "\n";
        ++failures;
    }
}

// Test A/B: hành lang thẳng 1 hàng (5 ô) — chỉ có đúng 1 đường đi khả dĩ, nên có
// thể tính tay chính xác tổng steps/fuel và đối chiếu. Cố tình chọn địa hình sao
// cho "chi phí theo ô nguồn" và "chi phí theo ô đích" ra kết quả KHÁC NHAU
// (8/6 vs 9/7) để bắt lỗi nếu lỡ code nhầm sang tính theo ô đích.
static void testCorridorSourceCellCost() {
    Grid g;
    g.width = 5;
    g.height = 1;
    g.cells = {
        {Terrain::Plains, {}},    // col0 (start)
        {Terrain::Mountain, {}},  // col1
        {Terrain::Road, RoadState::Clear},  // col2
        {Terrain::Plains, {}},   // col3
        {Terrain::Mountain, {}},  // col4 (goal)
    };
    Offset start{0, 0}, goal{4, 0};

    auto r = shortestBySteps(g, start, goal, /*isRefuelTruck=*/false);
    expect(r.reachable, "corridor: goal reachable");
    expect(r.totalSteps == 8, "corridor: totalSteps == 8 (source-cell cost), got " +
                                   std::to_string(r.totalSteps));
    expect(r.totalFuel == 6, "corridor: totalFuel == 6 (source-cell cost), got " +
                                  std::to_string(r.totalFuel));
    expect(r.path.size() == 5, "corridor: path visits all 5 cells");

    auto rf = shortestByFuel(g, start, goal, /*isRefuelTruck=*/false);
    expect(rf.totalFuel == 6, "corridor (by-fuel objective): totalFuel == 6, got " +
                                   std::to_string(rf.totalFuel));
    expect(rf.totalSteps == 8, "corridor (by-fuel objective): totalSteps still 8 (only 1 path), got " +
                                    std::to_string(rf.totalSteps));
}

// Test E: xe tiếp nhiên liệu di chuyển không tốn nhiên liệu (luật rõ ràng ghi vậy),
// nhưng số bước (thời gian) thì vẫn tính như bình thường.
static void testRefuelTruckNoFuelCost() {
    Grid g;
    g.width = 5;
    g.height = 1;
    g.cells = {
        {Terrain::Plains, {}},
        {Terrain::Mountain, {}},
        {Terrain::Road, RoadState::Clear},
        {Terrain::Plains, {}},
        {Terrain::Mountain, {}},
    };
    auto r = shortestBySteps(g, {0, 0}, {4, 0}, /*isRefuelTruck=*/true);
    expect(r.totalFuel == 0, "refuel truck: totalFuel == 0, got " + std::to_string(r.totalFuel));
    expect(r.totalSteps == 8, "refuel truck: totalSteps unaffected, got " +
                                   std::to_string(r.totalSteps));
}

// Grid 3x3 dùng chung cho test ao (pond) và test đối chiếu A* vs Dijkstra.
// Toạ độ (col,row), index = row*3+col. idx3=(0,1), idx4=(1,1) là Ao.
static Grid makeDetourGrid() {
    Grid g;
    g.width = 3;
    g.height = 3;
    g.cells.assign(9, CellType{Terrain::Plains, {}});
    g.cells[3].terrain = Terrain::Pond;  // (0,1)
    g.cells[4].terrain = Terrain::Pond;  // (1,1)
    return g;
}

// Test C: chặn (0,1) và (1,1) bằng Ao buộc xe phải vòng qua 4 chặng thay vì
// đường ngắn 2 chặng (0,0)->(0,1)->(0,2) hoặc (0,0)->(1,1)->(0,2) vốn đã bị chặn.
static void testPondForcesDetour() {
    Grid g = makeDetourGrid();
    auto r = shortestBySteps(g, {0, 0}, {0, 2}, /*isRefuelTruck=*/false);
    expect(r.reachable, "pond detour: goal still reachable");
    expect(r.path.size() == 5, "pond detour: forced 4-hop route (5 cells), got " +
                                    std::to_string(r.path.size()));
    expect(r.totalSteps == 8, "pond detour: totalSteps == 8 (4 hops * Plains cost 2), got " +
                                   std::to_string(r.totalSteps));
    for (auto& cell : r.path) {
        expect(!(cell == Offset{0, 1}) && !(cell == Offset{1, 1}),
               "pond detour: path must not step through a pond cell");
    }
}

// Test C2: vây kín toàn bộ ô kề của điểm xuất phát bằng Ao -> không thể đến đích.
static void testFullyBlockedUnreachable() {
    Grid g;
    g.width = 3;
    g.height = 3;
    g.cells.assign(9, CellType{Terrain::Plains, {}});
    for (auto idx : {1, 3, 4}) g.cells[idx].terrain = Terrain::Pond;  // 3 láng giềng của (0,0)
    auto r = shortestBySteps(g, {0, 0}, {0, 2}, /*isRefuelTruck=*/false);
    expect(!r.reachable, "fully blocked: goal must be unreachable");
}

// Test D: A* và Dijkstra phải cho cùng tổng steps/fuel tối ưu (heuristic admissible).
static void testAStarMatchesDijkstra() {
    Grid g = makeDetourGrid();
    auto viaDijkstra = shortestBySteps(g, {0, 0}, {0, 2}, false);
    auto viaAStar = aStarBySteps(g, {0, 0}, {0, 2}, false);
    expect(viaDijkstra.reachable == viaAStar.reachable, "A*/Dijkstra: reachable agree");
    expect(viaDijkstra.totalSteps == viaAStar.totalSteps,
           "A*/Dijkstra: totalSteps agree, got " + std::to_string(viaDijkstra.totalSteps) +
               " vs " + std::to_string(viaAStar.totalSteps));
    expect(viaDijkstra.totalFuel == viaAStar.totalFuel, "A*/Dijkstra: totalFuel agree");
}

int main() {
    testCorridorSourceCellCost();
    testRefuelTruckNoFuelCost();
    testPondForcesDetour();
    testFullyBlockedUnreachable();
    testAStarMatchesDijkstra();

    if (failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << failures << " TEST(S) FAILED\n";
    return 1;
}
