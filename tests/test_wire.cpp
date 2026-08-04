#include <iostream>
#include <set>
#include <string>

#include "../include/wire.hpp"

using namespace hexwire;

static int failures = 0;
static void expect(bool cond, const std::string& msg) {
    if (!cond) {
        std::cout << "FAIL: " << msg << "\n";
        ++failures;
    }
}

// Test 1: json.hpp — parse ví dụ chính thức + roundtrip dump/parse.
static void testJsonRoundtrip() {
    auto v = json::parse(R"({"a":[1,-2,3.5],"b":{"c":"x\ny"},"d":true,"e":null})");
    expect(v["a"][1].asInt() == -2, "json: số nguyên âm");
    expect(v["a"][2].asDouble() == 3.5, "json: số thực");
    expect(v["b"]["c"].asString() == "x\ny", "json: escape chuỗi");
    expect(v["d"].asBool(), "json: bool");
    expect(v["e"].isNull(), "json: null");
    auto v2 = json::parse(v.dump());
    expect(v2.dump() == v.dump(), "json: dump/parse roundtrip ổn định");
    bool ok = true;
    json::tryParse("{invalid", &ok);
    expect(!ok, "json: tryParse báo lỗi input rác");
}

// Test 2: bảng hướng 0..5 phải khớp CHÍNH XÁC hình học even-r của hex_grid.hpp
// (đã được test độc lập bằng bảng parity): mọi ô, tập 6 ô kề sinh từ
// applyDirection == tập hex::neighbors; và directionBetween đảo ngược đúng.
static void testDirectionTablesMatchHexGrid() {
    const int width = 8, height = 8;
    for (int cell = 0; cell < width * height; ++cell) {
        std::set<int> viaWire;
        for (int dir = 0; dir < 6; ++dir) {
            auto next = applyDirection(cell, dir, width, height);
            if (next) {
                viaWire.insert(*next);
                auto back = directionBetween(cell, *next, width, height);
                expect(back && *back == dir,
                       "wire: directionBetween đảo ngược applyDirection tại ô " +
                           std::to_string(cell) + " dir " + std::to_string(dir));
            }
        }
        std::set<int> viaHex;
        for (const auto& o :
             hex::neighbors(hex::indexToOffset(cell, width), width, height))
            viaHex.insert(hex::offsetToIndex(o, width));
        expect(viaWire == viaHex, "wire: tập ô kề khớp hex_grid tại ô " + std::to_string(cell));
    }
    // Ngữ nghĩa "0 = trên-trái" trên hàng chẵn (lệch phải): từ (1,2) đi hướng 0
    // phải tới (1,1); hàng lẻ: từ (1,1) đi hướng 0 phải tới (0,0).
    expect(applyDirection(2 * 8 + 1, 0, 8, 8) == 1 * 8 + 1, "wire: dir 0 hàng chẵn");
    expect(applyDirection(1 * 8 + 1, 0, 8, 8) == 0 * 8 + 0, "wire: dir 0 hàng lẻ");
}

// Test 2b: đối chiếu TỪNG hướng 0..5 với đúng nhãn tài liệu API chính thức
// ("0=trên-trái,1=trên-phải,2=phải,3=dưới-phải,4=dưới-trái,5=trái, thuận chiều
// kim đồng hồ"), suy từ hình học pixel thật (hàng chẵn lệch phải nửa ô) — không
// chỉ dựa vào việc khớp hex_grid.hpp (test trên chỉ chứng minh 2 bảng khớp
// NHAU, không chứng minh khớp đúng NHÃN của BTC).
static void testDirectionLabelsMatchOfficialDoc() {
    const int width = 6, height = 6;
    // Tâm pixel x của ô (row,col): col*W + (row chẵn ? W/2 : 0); y = row (đơn
    // điệu theo hàng, không cần giá trị thật). W=2 để so sánh bằng số nguyên.
    auto pixelX = [&](int row, int col) { return col * 2 + (row % 2 == 0 ? 1 : 0); };
    auto label = [&](int fromCell, int toCell) -> std::string {
        int fr = fromCell / width, fc = fromCell % width;
        int tr = toCell / width, tc = toCell % width;
        int dx = pixelX(tr, tc) - pixelX(fr, fc);
        int dy = tr - fr;  // hàng tăng xuống dưới
        if (dy < 0 && dx < 0) return "up-left";
        if (dy < 0 && dx > 0) return "up-right";
        if (dy == 0 && dx > 0) return "right";
        if (dy > 0 && dx > 0) return "down-right";
        if (dy > 0 && dx < 0) return "down-left";
        if (dy == 0 && dx < 0) return "left";
        return "unknown";
    };
    static const std::array<std::string, 6> kExpected = {
        "up-left", "up-right", "right", "down-right", "down-left", "left"};
    int checked = 0;
    for (int row = 1; row < height - 1; ++row) {
        for (int col = 1; col < width - 1; ++col) {
            int cell = row * width + col;
            for (int dir = 0; dir < 6; ++dir) {
                auto next = applyDirection(cell, dir, width, height);
                expect(next.has_value(), "labels: hop le trong noi bo ban do");
                if (!next) continue;
                std::string got = label(cell, *next);
                expect(got == kExpected[dir], "labels: huong " + std::to_string(dir) +
                                                   " tai o (" + std::to_string(row) + "," +
                                                   std::to_string(col) + ") phai la " +
                                                   kExpected[dir] + ", got " + got);
                ++checked;
            }
        }
    }
    expect(checked > 0, "labels: da kiem tra it nhat 1 o");
}

// Test 3: parse setup đúng ví dụ trong tài liệu định dạng chính thức.
static void testParseOfficialSetupExample() {
    const std::string text = R"({
      "startsAt": 1778227200,
      "daySeconds": [5, 5, 5, 10],
      "daySteps": [50, 100, 150, 200],
      "map": {
        "height": 8, "width": 8,
        "cells": [
          [3,0,1,2,0,1,2,0],[3,0,1,2,0,1,2,0],[3,0,1,2,0,1,2,0],[3,0,1,2,0,1,2,0],
          [3,0,1,2,0,1,2,0],[3,0,1,2,0,1,2,0],[3,0,1,2,0,1,2,0],[3,0,1,2,0,1,2,0]
        ]
      },
      "spots": [
        {"brand": 0, "pos": 1, "stocks": 4},
        {"brand": 1, "pos": 9, "stocks": 1},
        {"brand": 0, "pos": 17, "stocks": 1},
        {"brand": 1, "pos": 25, "stocks": 3}
      ],
      "agents": [4, 12, 20, 28],
      "fuelLimits": 20,
      "players": 8,
      "busyThreshold": 2,
      "jammedThreshold": 4
    })";
    std::string error;
    auto setup = parseSetup(json::parse(text), &error);
    expect(setup.has_value(), "setup: parse thành công (" + error + ")");
    if (!setup) return;
    expect(setup->width == 8 && setup->height == 8, "setup: kích thước 8x8");
    expect(setup->daySteps.size() == 4 && setup->daySteps[3] == 200, "setup: daySteps");
    expect(setup->grid.cells[0].terrain == hexpath::Terrain::Pond, "setup: cell 0 là ao");
    expect(setup->grid.cells[2].terrain == hexpath::Terrain::Road, "setup: cell 2 là đường");
    expect(setup->grid.cells[3].terrain == hexpath::Terrain::Mountain, "setup: cell 3 là núi");
    expect(setup->destinations.size() == 4 && setup->destinations[0].maxStock == 4,
           "setup: 4 spot, kho spot đầu = 4");
    expect(setup->starts.size() == 4 &&
               hex::offsetToIndex(setup->starts[2], 8) == 20,
           "setup: agent 2 tại ô 20");
    expect(setup->fuelLimit == 20 && setup->players == 8, "setup: fuelLimits/players");
    expect(setup->busyThreshold == 2 && setup->jammedThreshold == 4, "setup: ngưỡng");
}

// Test 4: parse state đầu ngày theo ví dụ chính thức + áp vào mirror.
static void testParseDayStateAndMirror() {
    const std::string setupText = R"({
      "daySteps": [50, 60],
      "map": {"height": 8, "width": 8, "cells": [
        [0,0,1,0,0,0,0,0],[0,0,1,0,0,0,0,0],[0,0,1,0,0,0,0,0],[0,0,1,0,0,0,0,0],
        [0,0,1,0,0,0,0,0],[0,0,1,0,0,0,0,0],[0,0,1,0,0,0,0,0],[0,0,1,0,0,0,0,0]]},
      "spots": [{"brand": 0, "pos": 1, "stocks": 2}],
      "agents": [4, 12],
      "fuelLimits": 20, "players": 2, "busyThreshold": 2, "jammedThreshold": 4
    })";
    auto setup = parseSetup(json::parse(setupText));
    expect(setup.has_value(), "mirror: setup parse");
    if (!setup) return;

    const std::string stateText = R"({
      "endsAt": 1778227205, "day": 0,
      "agents": [{"kind":0,"pos":5,"fuel":33},{"kind":1,"pos":12,"fuel":20}],
      "others": [{"id":0,"agents":[{"kind":0,"pos":1,"fuel":2}]}],
      "traffics": [{"pos":2,"status":1},{"pos":10,"status":2}]
    })";
    auto state = parseDayState(json::parse(stateText));
    expect(state.has_value(), "mirror: state parse");
    if (!state) return;
    expect(state->agents.size() == 2 && state->agents[0].fuel == 33, "mirror: agent fuel");

    auto mirror = buildMirror(*setup, {hexsim::VehicleType::Patrol, hexsim::VehicleType::Refuel});
    mirror.startDay();
    applyDayState(mirror, *state);
    expect(hex::offsetToIndex(mirror.teams[0].agents[0].pos, 8) == 5,
           "mirror: vị trí lấy từ server");
    expect(mirror.fuelCapacity == 33,
           "mirror: nới trần nhiên liệu khi server báo vượt setup, got " +
               std::to_string(mirror.fuelCapacity));
    expect(mirror.grid.cells[2].roadState == hexpath::RoadState::Busy, "mirror: đường 2 đông đúc");
    expect(mirror.grid.cells[10].roadState == hexpath::RoadState::Jammed, "mirror: đường 10 ùn tắc");
    expect(mirror.grid.cells[18].roadState == hexpath::RoadState::Clear,
           "mirror: đường không nêu trong traffics là thông thoáng");
}

// Test 5: mã hoá kế hoạch — tổng bước PHẢI khớp đúng stepsToday, gộp wait,
// move được dịch thành hướng đúng.
static void testEncodePlansExactSteps() {
    hexpath::Grid g;
    g.width = 5;
    g.height = 1;
    g.cells.assign(5, {hexpath::Terrain::Plains, {}});

    // (0,0) -> (1,0) -> (2,0): 2 move x 2 bước; ngày 10 bước -> đệm -6.
    std::vector<hexsim::Action> actions = {
        {hexsim::ActionType::Move, {1, 0}, 0},
        {hexsim::ActionType::Move, {2, 0}, 0},
    };
    auto plan = encodeAgentPlan(g, 0, actions, 10);
    expect(plan.has_value(), "encode: kế hoạch hợp lệ");
    if (plan) {
        expect(plan->size() == 3 && (*plan)[0] == 2 && (*plan)[1] == 2 && (*plan)[2] == -6,
               "encode: [2,2,-6] (đi phải x2 rồi đứng 6 bước)");
        long long total = 0;
        for (int x : *plan) total += x >= 0 ? 2 : -x;  // hàng 0 chẵn, plains 2 bước/move
        expect(total == 10, "encode: tổng bước khớp đúng ngày");
    }

    // Move tới ô không kề -> phải trả nullopt (chặn bug trước khi tới server).
    std::vector<hexsim::Action> teleport = {{hexsim::ActionType::Move, {3, 0}, 0}};
    expect(!encodeAgentPlan(g, 0, teleport, 10).has_value(), "encode: chặn ô không kề");

    // Vượt quá số bước của ngày -> nullopt.
    expect(!encodeAgentPlan(g, 0, actions, 3).has_value(), "encode: chặn vượt bước");
}

// Test 6: encodeDayActions né kết thúc ngày trên ô đường khi còn dư bước.
static void testAvoidEndingOnRoad() {
    hexpath::Grid g;
    g.width = 3;
    g.height = 1;
    g.cells = {{hexpath::Terrain::Plains, {}},
               {hexpath::Terrain::Road, hexpath::RoadState::Clear},
               {hexpath::Terrain::Plains, {}}};
    std::vector<AgentState> agents = {{0, 0, 20}};  // patrol tại ô 0, fuel 20
    // Kế hoạch: đi vào ô đường 1 rồi hết lệnh (còn dư bước).
    std::vector<std::vector<hexsim::Action>> actions = {
        {{hexsim::ActionType::Move, {1, 0}, 0}}};
    auto encoded = encodeDayActions(g, agents, actions, 10);
    expect(encoded.has_value(), "road-end: mã hoá được");
    if (encoded) {
        const auto& plan = (*encoded)[0].asArray();
        // Phải có thêm 1 move rời ô đường trước khi wait: [2, <dir>, -wait].
        expect(plan.size() == 3 && plan[1].asInt() >= 0 && plan[2].asInt() < 0,
               "road-end: chèn move rời đường rồi mới đứng, plan=" + (*encoded)[0].dump());
    }

    // Hết bước thì đành đứng trên đường (không được vượt ngày).
    auto tight = encodeDayActions(g, agents, actions, 2);
    expect(tight.has_value(), "road-end: ngày 2 bước vẫn mã hoá được");
    if (tight) {
        const auto& plan = (*tight)[0].asArray();
        expect(plan.size() == 1 && plan[0].asInt() == 2, "road-end: không còn chỗ thì thôi");
    }
}

// Test 7: pipeline đầy đủ setup -> mirror -> planner -> encode, thu udon thật
// trong simulator và payload đúng chuẩn wire.
static void testFullPipelineOnOfficialExample() {
    const std::string setupText = R"({
      "daySteps": [30],
      "map": {"height": 8, "width": 8, "cells": [
        [0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0],
        [0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0]]},
      "spots": [{"brand":0,"pos":1,"stocks":4},{"brand":1,"pos":9,"stocks":1},
                 {"brand":0,"pos":17,"stocks":1},{"brand":1,"pos":25,"stocks":3}],
      "agents": [4, 12, 20, 28],
      "fuelLimits": 20, "players": 8, "busyThreshold": 2, "jammedThreshold": 4
    })";
    auto setup = parseSetup(json::parse(setupText));
    expect(setup.has_value(), "pipeline: setup parse");
    if (!setup) return;

    std::vector<hexsim::VehicleType> kinds(setup->starts.size(), hexsim::VehicleType::Patrol);
    auto mirror = buildMirror(*setup, kinds);
    mirror.startDay();

    hexplanner::PlannerOptions opts;
    opts.timeBudgetMs = 200;
    auto plan = hexplanner::planTeamDay(mirror, 0, opts);
    expect(plan.valid, "pipeline: plan hợp lệ");
    expect(plan.plannedDailyBrands == 2, "pipeline: phủ đủ 2 loại, got " +
                                              std::to_string(plan.plannedDailyBrands));

    std::vector<AgentState> agents;
    for (const auto& a : mirror.teams[0].agents)
        agents.push_back({a.type == hexsim::VehicleType::Refuel ? 1 : 0,
                          hex::offsetToIndex(a.pos, 8), a.fuel});
    auto payload = encodeDayActions(mirror.grid, agents, plan.actions, 30);
    expect(payload.has_value(), "pipeline: mã hoá payload");
    if (payload) {
        expect(payload->size() == 4, "pipeline: đủ 4 agent trong payload");
        // Kiểm tra từng agent: mô phỏng lại mảng wire, tổng bước phải đúng 30.
        for (size_t ai = 0; ai < payload->size(); ++ai) {
            int cell = agents[ai].pos;
            long long total = 0;
            for (const auto& item : (*payload)[ai].asArray()) {
                long long x = item.asInt();
                if (x < 0) {
                    total += -x;
                } else {
                    total += hexpath::moveCostOf(mirror.grid.cells[cell]).steps;
                    auto next = applyDirection(cell, static_cast<int>(x), 8, 8);
                    expect(next.has_value(), "pipeline: hướng hợp lệ trong payload");
                    if (next) cell = *next;
                }
            }
            expect(total == 30, "pipeline: agent " + std::to_string(ai) +
                                     " dùng đúng 30 bước, got " + std::to_string(total));
        }
    }

    // Chạy thật trong simulator để chốt: kế hoạch thu được udon.
    for (size_t ai = 0; ai < plan.actions.size(); ++ai)
        mirror.queueActions(0, static_cast<int>(ai), plan.actions[ai]);
    mirror.executeDay();
    expect(mirror.teams[0].distinctTypesEver.size() == 2, "pipeline: simulator thu đủ 2 loại");
}

// BTC 2026-08-04: applyDayState phai dong bo ca LOAI XE tu server, khong duoc
// tin doi hinh MINH DA NOP. Bug that lam mat trang mot tran (m-1482): doi hinh
// nop muon bi server tra E_STALE_DAY + valid:false, server dung mac dinh TOAN
// XE TUAN TRA, nhung bot van tuong minh co 1 xe tiep lieu -> lap lo trinh dua
// vao hub KHONG TON TAI -> can xang -> server tu choi ke hoach 9/10 ngay voi
// E_NO_FUEL, chi duoc 68 phan (binh thuong 400).
static void testApplyDayStateSyncsAgentKindFromServer() {
    hexwire::Setup s;
    s.width = 3; s.height = 1;
    s.grid.width = 3; s.grid.height = 1;
    s.grid.cells.assign(3, hexpath::CellType{hexpath::Terrain::Plains, {}});
    s.daySteps = {10};
    s.fuelLimit = 50;
    s.starts = {hex::Offset{0, 0}, hex::Offset{1, 0}};
    s.destinations = {{hex::Offset{2, 0}, 0, 1}};

    // Ta NGHI minh co 1 xe tiep lieu (index 1) — giong luc nop doi hinh.
    std::vector<hexsim::VehicleType> believed = {hexsim::VehicleType::Patrol,
                                                 hexsim::VehicleType::Refuel};
    hexsim::Match m = hexwire::buildMirror(s, believed);
    m.startDay();
    expect(m.teams[0].agents[1].type == hexsim::VehicleType::Refuel,
           "kind-sync: truoc khi dong bo, mirror tin theo doi hinh da nop");

    // Nhung SERVER bao ca hai deu la xe tuan tra (kind=0) — doi hinh bi tu choi.
    hexwire::DayState st;
    st.day = 0;
    st.agents = {{0, 0, 50}, {0, 1, 50}};  // {kind, pos, fuel}
    hexwire::applyDayState(m, st);

    expect(m.teams[0].agents[1].type == hexsim::VehicleType::Patrol,
           "kind-sync: applyDayState PHAI sua lai loai xe theo server (kind=0 -> tuan tra), "
           "neu khong planner se lap lo trinh dua vao mot hub khong ton tai");
    expect(m.teams[0].agents[0].type == hexsim::VehicleType::Patrol,
           "kind-sync: xe von la tuan tra van phai giu nguyen");

    // Va chieu nguoc lai: server bao co xe tiep lieu thi mirror phai nhan.
    st.agents = {{0, 0, 50}, {1, 1, 50}};
    hexwire::applyDayState(m, st);
    expect(m.teams[0].agents[1].type == hexsim::VehicleType::Refuel,
           "kind-sync: server bao kind=1 thi mirror phai thanh xe tiep lieu");
}

int main() {
    testApplyDayStateSyncsAgentKindFromServer();
    testJsonRoundtrip();
    testDirectionTablesMatchHexGrid();
    testDirectionLabelsMatchOfficialDoc();
    testParseOfficialSetupExample();
    testParseDayStateAndMirror();
    testEncodePlansExactSteps();
    testAvoidEndingOnRoad();
    testFullPipelineOnOfficialExample();

    if (failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << failures << " TEST(S) FAILED\n";
    return 1;
}
