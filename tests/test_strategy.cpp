#include <iostream>

#include "../include/strategy.hpp"

using hex::Offset;
using namespace hexsim;
using namespace hexpath;

static int failures = 0;
static void expect(bool cond, const std::string& msg) {
    if (!cond) {
        std::cout << "FAIL: " << msg << "\n";
        ++failures;
    }
}

static Match makeThreeDestMatch(int days) {
    Match m;
    m.grid.width = 5;
    m.grid.height = 3;
    m.grid.cells.assign(15, CellType{Terrain::Plains, {}});
    // A gan agent0(0,0), B gan agent1(4,0), C xa hon o giua-duoi ban do.
    m.destinations = {{Offset{1, 0}, /*type=*/1, /*maxStock=*/2},
                       {Offset{3, 0}, /*type=*/2, /*maxStock=*/2},
                       {Offset{2, 2}, /*type=*/3, /*maxStock=*/2}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 0},
                   {1, VehicleType::Patrol, Offset{4, 0}, 0},
                   {2, VehicleType::Refuel, Offset{2, 0}, 0}};
    m.teams = {team};
    m.stepsPerDay.assign(days, 30);
    m.fuelCapacity = 50;
    m.busyThreshold = 3;
    m.jamThreshold = 6;
    return m;
}

// Test A: Ngày 1, cả 3 điểm đều là loại udon "hoàn toàn mới" (value bằng
// nhau) nên greedy phải chọn theo bước đi RẺ NHẤT trước — agent0 (cách A đúng
// 1 ô) ăn A, agent1 (cách B đúng 1 ô) ăn B; C (cách xa hơn, 3 ô) không được
// gán vì hết agent tuần tra rảnh. Kết quả tính tay, so khớp với engine.
static void testGreedyPicksNearestNewTypeFirst() {
    Match m = makeThreeDestMatch(1);
    m.startDay();

    auto plan = hexstrategy::planDay(m, 0);
    expect(plan.size() == 2, "Ngay1: phai gan duoc dung 2 agent (chi co 2 xe tuan tra), got " +
                                  std::to_string(plan.size()));
    if (plan.size() == 2) {
        expect(plan[0].agentIdx == 0 && plan[0].destIndex == 0,
               "cap dau tien phai la (agent0 -> diem A), gan nhat va value ngang nhau");
        expect(plan[1].agentIdx == 1 && plan[1].destIndex == 1,
               "cap thu hai phai la (agent1 -> diem B)");
    }

    for (auto& a : plan) m.queueActions(0, a.agentIdx, hexstrategy::pathToActions(a.path));
    m.executeDay();

    expect(m.teams[0].agents[0].pos == Offset{1, 0}, "agent0 phai toi duoc diem A");
    expect(m.teams[0].agents[1].pos == Offset{3, 0}, "agent1 phai toi duoc diem B");
    expect(m.teams[0].distinctTypesEver.count(1) && m.teams[0].distinctTypesEver.count(2),
           "da thu duoc ca 2 loai udon (A va B)");
    expect(m.teams[0].totalPortionsCollected == 2, "tong so phan thu duoc = 2, got " +
                                                         std::to_string(m.teams[0].totalPortionsCollected));
}

// Test B: chạy nhiều ngày liên tiếp (planDay -> queueActions -> executeDay),
// kiểm tra toàn bộ pipeline (hex_grid + pathfinding + simulator + strategy)
// chạy được với nhau và cuối cùng thu đủ cả 3 loại udon (kể cả điểm C xa hơn,
// vốn không kịp gán trong Ngày 1) mà không crash.
static void testMultiDayPipelineConverges() {
    Match m = makeThreeDestMatch(5);
    for (int day = 0; day < 5; ++day) {
        m.startDay();
        auto plan = hexstrategy::planDay(m, 0);
        for (auto& a : plan) m.queueActions(0, a.agentIdx, hexstrategy::pathToActions(a.path));
        m.executeDay();
    }
    expect(m.teams[0].distinctTypesEver.size() == 3,
           "sau 5 ngay phai thu du 3 loai udon, got " +
               std::to_string(m.teams[0].distinctTypesEver.size()));
    expect(m.teams[0].totalPortionsCollected >= 3, "tong so phan thu duoc phai >= 3, got " +
                                                         std::to_string(m.teams[0].totalPortionsCollected));
}

int main() {
    testGreedyPicksNearestNewTypeFirst();
    testMultiDayPipelineConverges();

    if (failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << failures << " TEST(S) FAILED\n";
    return 1;
}
