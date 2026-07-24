#include <iostream>

#include "../include/simulator.hpp"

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

static Grid makeLineGrid(std::vector<CellType> cells) {
    Grid g;
    g.width = static_cast<int>(cells.size());
    g.height = 1;
    g.cells = std::move(cells);
    return g;
}

// Test 1: trạng thái đường Ngày 1 luôn Thông thoáng bất kể gì; Ngày 2 chỉ theo
// lưu lượng Ngày 1; Ngày 3 theo tổng lưu lượng Ngày 1 + Ngày 2 (mục 4).
static void testRoadStateTiming() {
    Match m;
    m.grid = makeLineGrid({{Terrain::Plains, {}}, {Terrain::Road, RoadState::Jammed}});
    m.destinations = {};
    m.teams.assign(2, TeamState{});  // 2 đội "giả" chỉ để có mẫu số chia lưu lượng
    m.stepsPerDay = {5, 5, 5};
    m.fuelCapacity = 10;
    m.busyThreshold = 3;
    m.jamThreshold = 6;

    m.startDay();  // Ngày 1 (currentDay=0)
    expect(m.grid.cells[1].roadState == RoadState::Clear,
           "Ngay1 phai Clear du grid khoi tao la Jammed");

    m.loadHistory[0][1] = 10;  // lưu lượng Ngày 1 tại ô đường
    m.startDay();              // Ngày 2 (currentDay=1) -> dùng loadHistory[0]
    // flow = 10 / 2 doi = 5 -> nam giua [busy=3, jam=6) => Busy
    expect(m.grid.cells[1].roadState == RoadState::Busy,
           "Ngay2: flow=5 (giua nguong) phai la Busy");

    m.loadHistory[1][1] = 20;  // lưu lượng Ngày 2
    m.startDay();              // Ngày 3 (currentDay=2) -> dùng loadHistory[0]+loadHistory[1] = 30
    // flow = 30 / 2 doi = 15 >= jam=6 => Jammed
    expect(m.grid.cells[1].roadState == RoadState::Jammed,
           "Ngay3: flow=15 (>=nguong un tac) phai la Jammed");
}

// Test 2: thiếu nhiên liệu -> lệnh di chuyển không hợp lệ, agent đứng yên,
// nhiên liệu không bị trừ oan. Chi phí tính theo Ô NGUỒN (mục 3), nên phải đặt
// agent xuất phát TRÊN Núi (tốn 2 fuel) chứ không phải đặt Núi ở ô đích.
static void testInsufficientFuelRejectsMove() {
    Match m;
    m.grid = makeLineGrid({{Terrain::Mountain, {}}, {Terrain::Plains, {}}});  // xuat phat tren Nui
    m.destinations = {};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, /*fuel=*/1}};
    m.teams = {team};
    m.stepsPerDay = {10};
    m.fuelCapacity = 10;
    m.busyThreshold = 3;
    m.jamThreshold = 6;

    m.startDay();
    m.teams[0].agents[0].fuel = 1;  // ép lại sau startDay() (Ngày 1 vốn nạp đầy); Nui can 2 fuel
    m.queueActions(0, 0, {{ActionType::Move, Offset{1, 0}, 0}});
    m.executeDay();

    expect(m.teams[0].agents[0].pos == Offset{0, 0}, "thieu fuel: agent khong duoc di chuyen");
    expect(m.teams[0].agents[0].fuel == 1, "thieu fuel: fuel khong bi tru khi lenh khong hop le");
}

// Test 3: xe tiếp liệu cùng ô >=1 bước với xe tuần tra -> nạp đầy nhiên liệu.
static void testRefuelTopsUpPatrol() {
    Match m;
    m.grid = makeLineGrid({{Terrain::Plains, {}}});
    m.destinations = {};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 0},
                   {1, VehicleType::Refuel, Offset{0, 0}, 0}};
    m.teams = {team};
    m.stepsPerDay = {5};
    m.fuelCapacity = 8;
    m.busyThreshold = 3;
    m.jamThreshold = 6;

    m.startDay();
    m.teams[0].agents[0].fuel = 0;  // ép patrol về 0 fuel sau khi startDay() nạp đầy
    m.executeDay();                 // ca hai deu khong co lenh -> dung yen cung o

    expect(m.teams[0].agents[0].fuel == 8, "refuel: patrol phai duoc nap day khi dung chung o voi refuel truck");
}

// Test 4a: 1 agent ghé cùng 1 điểm 2 lần trong ngày -> chỉ thu udon lần đầu.
static void testSameAgentRevisitDoesNotDoubleCollect() {
    Match m;
    m.grid = makeLineGrid({{Terrain::Plains, {}}, {Terrain::Plains, {}}});
    m.destinations = {{Offset{1, 0}, /*franchiseId=*/5, /*maxStock=*/5}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 0}};
    m.teams = {team};
    m.stepsPerDay = {20};
    m.fuelCapacity = 20;
    m.busyThreshold = 3;
    m.jamThreshold = 6;

    m.startDay();
    m.queueActions(0, 0,
                    {{ActionType::Move, Offset{1, 0}, 0},
                     {ActionType::Move, Offset{0, 0}, 0},
                     {ActionType::Move, Offset{1, 0}, 0}});
    m.executeDay();

    expect(m.teams[0].totalPortionsCollected == 1,
           "revisit cung ngay: chi duoc tinh 1 lan thu, got " +
               std::to_string(m.teams[0].totalPortionsCollected));
    expect(m.teams[0].stock[0] == 4, "revisit cung ngay: kho chi giam 1, got " +
                                          std::to_string(m.teams[0].stock[0]));
}

// Test 4b: 2 agent CÙNG đội ghé cùng 1 điểm, maxStock=1 -> chỉ agent đầu tiên thu được.
static void testStockCapWithinTeam() {
    Match m;
    m.grid = makeLineGrid({{Terrain::Plains, {}}, {Terrain::Plains, {}}});
    m.destinations = {{Offset{1, 0}, 5, /*maxStock=*/1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 0},
                   {1, VehicleType::Patrol, Offset{0, 0}, 0}};
    m.teams = {team};
    m.stepsPerDay = {10};
    m.fuelCapacity = 10;
    m.busyThreshold = 3;
    m.jamThreshold = 6;

    m.startDay();
    m.queueActions(0, 0, {{ActionType::Move, Offset{1, 0}, 0}});
    m.queueActions(0, 1, {{ActionType::Move, Offset{1, 0}, 0}});
    m.executeDay();

    expect(m.teams[0].totalPortionsCollected == 1,
           "maxStock=1: chi 1 trong 2 agent cung doi thu duoc, got " +
               std::to_string(m.teams[0].totalPortionsCollected));
}

// Test 4c: 2 đội khác nhau cùng ghé 1 điểm, maxStock=1 mỗi đội -> mỗi đội đều
// thu được (kho độc lập theo đội).
static void testStockIndependentAcrossTeams() {
    Match m;
    m.grid = makeLineGrid({{Terrain::Plains, {}}, {Terrain::Plains, {}}});
    m.destinations = {{Offset{1, 0}, 5, /*maxStock=*/1}};
    TeamState t0, t1;
    t0.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 0}};
    t1.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 0}};
    m.teams = {t0, t1};
    m.stepsPerDay = {10};
    m.fuelCapacity = 10;
    m.busyThreshold = 3;
    m.jamThreshold = 6;

    m.startDay();
    m.queueActions(0, 0, {{ActionType::Move, Offset{1, 0}, 0}});
    m.queueActions(1, 0, {{ActionType::Move, Offset{1, 0}, 0}});
    m.executeDay();

    expect(m.teams[0].totalPortionsCollected == 1, "doi 0 phai thu duoc rieng");
    expect(m.teams[1].totalPortionsCollected == 1, "doi 1 phai thu duoc rieng, khong bi doi 0 lam can kho");
}

// Test 5: xác định người thắng theo đúng thứ tự ưu tiên mục 9 (bỏ tiêu chí #4
// vì đó là thời gian phản hồi mạng, không áp dụng cho mô phỏng local).
static void testDetermineWinnerPriority() {
    {
        Match m;
        TeamState a, b;
        a.distinctTypesEver = {1, 2, 3};
        b.distinctTypesEver = {1, 2};
        m.teams = {a, b};
        expect(m.determineWinner() == 0, "tieu chi #1: nhieu loai udon khac nhau hon thang");
    }
    {
        Match m;
        TeamState a, b;
        a.distinctTypesEver = {1, 2};
        b.distinctTypesEver = {1, 2};
        a.cumulativeDistinctTypesPerDay = 10;
        b.cumulativeDistinctTypesPerDay = 5;
        m.teams = {a, b};
        expect(m.determineWinner() == 0, "hoa tieu chi #1 -> xet tieu chi #2");
    }
    {
        Match m;
        TeamState a, b;
        a.distinctTypesEver = {1, 2};
        b.distinctTypesEver = {1, 2};
        a.cumulativeDistinctTypesPerDay = 5;
        b.cumulativeDistinctTypesPerDay = 5;
        a.totalPortionsCollected = 100;
        b.totalPortionsCollected = 99;
        m.teams = {a, b};
        expect(m.determineWinner() == 0, "hoa tieu chi #1,#2 -> xet tieu chi #3");
    }
    {
        Match m;
        TeamState a, b;
        a.distinctTypesEver = {1, 2};
        b.distinctTypesEver = {1, 2};
        a.cumulativeDistinctTypesPerDay = 5;
        b.cumulativeDistinctTypesPerDay = 5;
        a.totalPortionsCollected = 100;
        b.totalPortionsCollected = 100;
        m.teams = {a, b};
        expect(m.determineWinner() == -1, "hoa het ca 3 tieu chi -> tra ve -1 (hoa)");
    }
}

int main() {
    testRoadStateTiming();
    testInsufficientFuelRejectsMove();
    testRefuelTopsUpPatrol();
    testSameAgentRevisitDoesNotDoubleCollect();
    testStockCapWithinTeam();
    testStockIndependentAcrossTeams();
    testDetermineWinnerPriority();

    if (failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << failures << " TEST(S) FAILED\n";
    return 1;
}
