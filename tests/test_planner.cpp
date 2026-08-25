#include <iostream>
#include <string>

#include "../include/planner.hpp"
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

static Match makeMatch(int width, int height, std::vector<int> stepsPerDay, int fuelCap) {
    Match m;
    m.grid.width = width;
    m.grid.height = height;
    m.grid.cells.assign(width * height, CellType{Terrain::Plains, {}});
    m.stepsPerDay = std::move(stepsPerDay);
    m.fuelCapacity = fuelCap;
    m.busyThreshold = 1000;  // mặc định: đường không bao giờ tắc trong test
    m.jamThreshold = 2000;
    return m;
}

static void runPlannedDay(Match& m, int teamIdx, const hexplanner::DayPlan& plan) {
    for (size_t ai = 0; ai < plan.actions.size(); ++ai)
        m.queueActions(teamIdx, static_cast<int>(ai), plan.actions[ai]);
    m.executeDay();
}

// Test 1: lộ trình NHIỀU chặng — 1 xe, 3 điểm thẳng hàng, ngày đủ dài phải thu
// được CẢ 3 (baseline cũ chỉ thu 1 điểm/ngày). Đường đi và chi phí tính tay:
// (0,0) -> (1,0) -> (2,0) -> (3,0), mỗi bước Plains 2 steps/1 fuel.
static void testMultiStopRoute() {
    Match m = makeMatch(5, 1, {20}, 10);
    m.destinations = {{Offset{1, 0}, 1, 1}, {Offset{2, 0}, 2, 1}, {Offset{3, 0}, 3, 1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 10}};
    m.teams = {team};
    m.startDay();

    auto plan = hexplanner::planTeamDay(m, 0);
    expect(plan.valid, "multi-stop: plan hop le");
    expect(plan.plannedPieces == 3, "multi-stop: len ke hoach thu ca 3 diem, got " +
                                         std::to_string(plan.plannedPieces));
    runPlannedDay(m, 0, plan);
    expect(m.teams[0].totalPortionsCollected == 3,
           "multi-stop: simulator xac nhan thu 3 phan, got " +
               std::to_string(m.teams[0].totalPortionsCollected));
    expect(m.teams[0].distinctTypesEver.size() == 3, "multi-stop: du 3 loai udon");
}

// Test 2: ưu tiên LOẠI MỚI hơn nhiều phần (tiêu chí #1 mục 9). Hai hướng: đi
// trái ăn 2 điểm CÙNG loại đã thu rồi, đi phải ăn 1 điểm loại mới -> phải đi phải.
static void testNewBrandBeatsMorePieces() {
    Match m = makeMatch(7, 1, {8}, 20);
    // agent đứng giữa (3,0); trái: 2 điểm loại 1 tại (2,0),(1,0); phải: 1 điểm loại 9 tại (4,0).
    m.destinations = {{Offset{2, 0}, 1, 1}, {Offset{1, 0}, 1, 1}, {Offset{4, 0}, 9, 1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{3, 0}, 20}};
    team.distinctTypesEver = {1};  // loại 1 đã thu từ ngày trước
    m.teams = {team};
    m.startDay();
    // Ngày chỉ 8 bước: đủ đi 4 chặng Plains (2 bước/chặng) — chọn nhánh nào cũng kịp,
    // nhưng chỉ MỘT hướng có loại mới.
    auto plan = hexplanner::planTeamDay(m, 0);
    expect(plan.plannedNewMatchBrands == 1,
           "brand-first: phai chon nhanh co loai moi, got new=" +
               std::to_string(plan.plannedNewMatchBrands));
    runPlannedDay(m, 0, plan);
    expect(m.teams[0].distinctTypesEver.count(9) == 1, "brand-first: da thu loai 9");
}

// Test 3: nhiên liệu không đủ đi thẳng — phải ghé hub (xe tiếp liệu đứng sẵn)
// để nạp rồi mới tới điểm xa. Map 1 hàng: agent(0,0) fuel=2, hub(2,0), điểm(4,0).
// Đi thẳng cần 4 fuel; qua hub: 2 fuel tới hub, nạp đầy, 2 fuel tới điểm.
static void testRefuelViaHub() {
    Match m = makeMatch(5, 1, {20}, 6);
    m.destinations = {{Offset{4, 0}, 5, 1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 2},
                   {1, VehicleType::Refuel, Offset{2, 0}, 0}};
    m.teams = {team};
    m.startDay();
    m.teams[0].agents[0].fuel = 2;  // ép lại sau startDay (ngày 1 nạp đầy = 6)

    auto plan = hexplanner::planTeamDay(m, 0);
    expect(plan.valid, "hub: plan hop le");
    expect(plan.plannedPieces == 1, "hub: van len ke hoach thu duoc diem xa nho hub, got " +
                                         std::to_string(plan.plannedPieces));
    runPlannedDay(m, 0, plan);
    expect(m.teams[0].totalPortionsCollected == 1,
           "hub: simulator xac nhan thu duoc (fuel duoc nap tai hub), got " +
               std::to_string(m.teams[0].totalPortionsCollected));
}

// Test 4: xe đứng SẴN trên điểm đầu ngày phải biết "ra rồi vào lại" để kích
// hoạt thu (simulator chỉ thu khi HOÀN THÀNH lệnh di chuyển vào ô điểm).
static void testCycleCollectsSpotUnderfoot() {
    Match m = makeMatch(3, 1, {10}, 10);
    m.destinations = {{Offset{0, 0}, 7, 1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 10}};
    m.teams = {team};
    m.startDay();

    auto plan = hexplanner::planTeamDay(m, 0);
    expect(plan.plannedPieces == 1, "cycle: len ke hoach ra-vao de thu diem dang dung");
    runPlannedDay(m, 0, plan);
    expect(m.teams[0].totalPortionsCollected == 1,
           "cycle: simulator xac nhan thu duoc, got " +
               std::to_string(m.teams[0].totalPortionsCollected));
}

// Test 5: hai xe cùng đội + một điểm kho 2 -> cả hai cùng thu được (baseline cũ
// chỉ cho 1 xe/điểm/ngày); kho 1 -> chỉ 1 xe được lên kế hoạch thu.
static void testStockAwareAssignment() {
    {
        Match m = makeMatch(3, 3, {20}, 20);
        m.destinations = {{Offset{1, 1}, 4, 2}};
        TeamState team;
        team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 20},
                       {1, VehicleType::Patrol, Offset{2, 2}, 20}};
        m.teams = {team};
        m.startDay();
        auto plan = hexplanner::planTeamDay(m, 0);
        runPlannedDay(m, 0, plan);
        expect(m.teams[0].totalPortionsCollected == 2,
               "stock2: ca 2 xe cung thu 1 diem kho 2, got " +
                   std::to_string(m.teams[0].totalPortionsCollected));
    }
    {
        Match m = makeMatch(3, 3, {20}, 20);
        m.destinations = {{Offset{1, 1}, 4, 1}};
        TeamState team;
        team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 20},
                       {1, VehicleType::Patrol, Offset{2, 2}, 20}};
        m.teams = {team};
        m.startDay();
        auto plan = hexplanner::planTeamDay(m, 0);
        expect(plan.plannedPieces == 1,
               "stock1: chi 1 xe duoc len ke hoach thu diem kho 1, got " +
                   std::to_string(plan.plannedPieces));
    }
}

// Test 6: validatePlan bắt kế hoạch lỗi (đi vào ao, ô không kề, thiếu fuel).
static void testValidatorRejectsBadPlans() {
    Match m = makeMatch(3, 1, {10}, 10);
    m.grid.cells[1] = {Terrain::Pond, {}};  // (1,0) là ao
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 10}};
    m.teams = {team};
    m.startDay();

    std::vector<std::vector<Action>> intoPond = {
        {{ActionType::Move, Offset{1, 0}, 0}}};
    expect(!hexplanner::validatePlan(m, 0, intoPond, {}), "validator: chan di vao ao");

    std::vector<std::vector<Action>> teleport = {
        {{ActionType::Move, Offset{2, 0}, 0}}};  // không kề (0,0)
    expect(!hexplanner::validatePlan(m, 0, teleport, {}), "validator: chan o khong ke");

    m.teams[0].agents[0].fuel = 0;
    std::vector<std::vector<Action>> noFuel = {
        {{ActionType::Move, Offset{0, 0}, 0}}};
    (void)noFuel;  // (0,0)->(0,0) không kề chính nó; dựng case thiếu fuel thật:
    m.grid.cells[1] = {Terrain::Plains, {}};
    std::vector<std::vector<Action>> move = {{{ActionType::Move, Offset{1, 0}, 0}}};
    expect(!hexplanner::validatePlan(m, 0, move, {}), "validator: chan lenh khi thieu fuel");
}

// Test 7: chooseAssignment (dựa trên mô phỏng) — bình lớn phủ cả trận -> toàn
// xe tuần tra; bình quá nhỏ + trận dài -> phải có xe tiếp liệu mới sống nổi.
static void testChooseAssignment() {
    hexpath::Grid g;
    g.width = 9;
    g.height = 1;
    g.cells.assign(9, CellType{Terrain::Plains, {}});

    {
        std::vector<Destination> dests = {{Offset{4, 0}, 1, 1}};
        std::vector<Offset> starts = {{0, 0}, {4, 0}, {8, 0}};
        auto all = hexplanner::chooseAssignment(g, dests, starts, {50, 50}, 200);
        int refuels = 0;
        for (auto k : all) refuels += k == VehicleType::Refuel ? 1 : 0;
        expect(refuels == 0, "assignment: binh 200 du ca tran -> khong can refuel, got " +
                                  std::to_string(refuels));
    }
    {
        // Hai điểm hai đầu bản đồ, bình chỉ 6 nhiên liệu, 8 ngày dài: không có
        // xe tiếp liệu thì các xe chết xăng từ giữa trận -> mô phỏng phải chọn
        // >= 1 xe tiếp liệu.
        std::vector<Destination> dests = {{Offset{1, 0}, 1, 2}, {Offset{7, 0}, 2, 2}};
        std::vector<Offset> starts = {{0, 0}, {4, 0}, {8, 0}};
        std::vector<int> days(8, 40);
        auto tight = hexplanner::chooseAssignment(g, dests, starts, days, 6);
        int refuels = 0;
        for (auto k : tight) refuels += k == VehicleType::Refuel ? 1 : 0;
        expect(refuels >= 1, "assignment: binh 6 + 8 ngay -> phai co refuel, got " +
                                  std::to_string(refuels));
    }
}

// Test 8: pipeline nhiều ngày với nhiên liệu eo hẹp — planner (có hub) phải thu
// nhiều hơn hẳn baseline greedy (không có tiếp liệu) trên cùng bản đồ.
static void testOutperformsBaselineTightFuel() {
    auto build = []() {
        Match m = makeMatch(9, 3, {24, 24, 24, 24}, 10);
        m.destinations = {{Offset{1, 1}, 1, 1}, {Offset{4, 0}, 2, 1},
                          {Offset{7, 1}, 3, 1}, {Offset{4, 2}, 4, 1}};
        TeamState team;
        team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 0},
                       {1, VehicleType::Patrol, Offset{8, 0}, 0},
                       {2, VehicleType::Refuel, Offset{4, 1}, 0}};
        m.teams = {team};
        return m;
    };

    Match planned = build();
    for (int day = 0; day < 4; ++day) {
        planned.startDay();
        auto plan = hexplanner::planTeamDay(planned, 0);
        expect(plan.valid, "tight-fuel day " + std::to_string(day) + ": plan hop le");
        runPlannedDay(planned, 0, plan);
    }

    Match baseline = build();
    for (int day = 0; day < 4; ++day) {
        baseline.startDay();
        auto assignments = hexstrategy::planDay(baseline, 0);
        for (auto& a : assignments)
            baseline.queueActions(0, a.agentIdx, hexstrategy::pathToActions(a.path));
        baseline.executeDay();
    }

    expect(planned.teams[0].totalPortionsCollected >
               baseline.teams[0].totalPortionsCollected,
           "tight-fuel: planner (" + std::to_string(planned.teams[0].totalPortionsCollected) +
               ") phai vuot baseline (" +
               std::to_string(baseline.teams[0].totalPortionsCollected) + ")");
    expect(planned.teams[0].distinctTypesEver.size() >=
               baseline.teams[0].distinctTypesEver.size(),
           "tight-fuel: so loai khong duoc thua baseline");
}

// Test 9: dự đoán trạng thái đường ngày mai đúng công thức mục 4 — tải quá khứ
// chia số đội + tải kế hoạch hôm nay của chính mình; ngưỡng phân 3 trạng thái.
static void testPredictTomorrowRoads() {
    Match m = makeMatch(4, 1, {10, 10, 10}, 20);
    m.grid.cells[1] = {Terrain::Road, RoadState::Clear};
    m.grid.cells[2] = {Terrain::Road, RoadState::Clear};
    m.busyThreshold = 4;
    m.jamThreshold = 8;
    TeamState t0, t1;
    t0.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 20}};
    t1.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 20}};
    m.teams = {t0, t1};  // 2 đội -> tải quá khứ chia 2
    m.startDay();        // ngày 0
    m.executeDay();
    m.startDay();        // ngày 1
    // Tải "hôm qua" (ngày 0): ô 1 chịu 10 bước dừng (tổng mọi đội).
    m.loadHistory[0][1] = 10;

    // Kế hoạch hôm nay: đi 0->1->2 rồi đứng yên 4 bước trên ô 2 (mỗi lệnh Move
    // cộng số bước vào Ô NGUỒN, Wait cộng vào ô đứng — đúng cách đếm "bước dừng").
    std::vector<hexsim::Action> planOnRoad = {{ActionType::Move, Offset{1, 0}, 0},
                                              {ActionType::Move, Offset{2, 0}, 0},
                                              {ActionType::Wait, {}, 4}};
    std::vector<std::pair<int, const std::vector<hexsim::Action>*>> agentPlans = {
        {0, &planOnRoad}};
    auto tomorrow = hexplanner::detail::predictTomorrowGrid(m, agentPlans);

    // Ô 1: quá khứ 10/2=5 + kế hoạch (rời ô 1 bằng lệnh 1 bước đường thông
    // thoáng = 1) = 6 -> [4,8) = Busy.
    expect(tomorrow.cells[1].roadState == RoadState::Busy,
           "predict: o 1 phai Busy (flow 6 trong [4,8))");
    // Ô 2: chỉ có 4 bước wait (không có lệnh rời ô) = 4 -> Busy vừa chạm ngưỡng.
    expect(tomorrow.cells[2].roadState == RoadState::Busy,
           "predict: o 2 cham nguong dong duc");
    // Ô 0 là đồng bằng -> không đổi trạng thái đường.
    expect(tomorrow.cells[0].terrain == Terrain::Plains, "predict: dong bang giu nguyen");

    // Không kế hoạch, không quá khứ -> thông thoáng.
    std::vector<std::pair<int, const std::vector<hexsim::Action>*>> empty;
    auto quiet = hexplanner::detail::predictTomorrowGrid(m, empty);
    expect(quiet.cells[2].roadState == RoadState::Clear, "predict: khong tai -> Clear");
}

// Test 10: tái tổ hợp B&B tìm được tổ hợp mà greedy tuần tự bỏ sót, và không
// thay nghiệm khi incumbent đã tối ưu. Kịch bản: xe A chỉ có lộ trình {X,Y};
// xe B có {Y} (điểm cá nhân cao hơn) và {Z}. Greedy để B lấy {Y} -> Y bị thu
// trùng (kho 1), mất loại Z. Tổ hợp đúng: A={X,Y}, B={Z} -> đủ 3 loại.
static void testRecombineBeatsGreedy() {
    using hexplanner::detail::RouteResult;
    std::vector<Destination> dests = {{Offset{1, 0}, 1, 1},   // spot 0: loại 1, kho 1
                                      {Offset{2, 0}, 2, 1},   // spot 1: loại 2, kho 1
                                      {Offset{3, 0}, 3, 1}};  // spot 2: loại 3, kho 1
    std::vector<int> stock = {1, 1, 1};
    std::set<int> ever, today;

    RouteResult xy;
    xy.collected = {0, 1};
    xy.pieces = 2;
    xy.ready = true;
    xy.endFuel = 5;
    RouteResult y;
    y.collected = {1};
    y.pieces = 1;
    y.ready = true;
    y.endFuel = 5;
    RouteResult z;
    z.collected = {2};
    z.pieces = 1;
    z.ready = true;
    z.endFuel = 5;

    std::vector<std::vector<const RouteResult*>> pools = {{&xy}, {&y, &z}};
    hexplanner::detail::RecombineContext ctx{
        dests, stock, ever, today, /*lastDay=*/true, /*protectFuture=*/false,
        std::chrono::steady_clock::now() + std::chrono::seconds(1)};

    // Incumbent = greedy (A={X,Y}, B={Y}): Y trùng bị cap -> 2 loại, 2 phần.
    auto incumbent = hexplanner::detail::composeScore(2, 2, 2, 2, 10, true, false);
    auto combo = hexplanner::detail::recombineRoutePools(ctx, pools, incumbent);
    expect(combo.has_value(), "recombine: phai tim ra to hop tot hon greedy");
    if (combo) {
        expect(combo->choice[0] == 0 && combo->choice[1] == 1,
               "recombine: chon A={X,Y}, B={Z}");
        auto optimal = hexplanner::detail::composeScore(3, 3, 3, 2, 10, true, false);
        expect(combo->score == optimal, "recombine: diem to hop dung cong thuc cap kho");

        // Incumbent đã tối ưu -> không được trả gì (không đổi nghiệm vô ích).
        auto again = hexplanner::detail::recombineRoutePools(ctx, pools, combo->score);
        expect(!again.has_value(), "recombine: incumbent toi uu -> nullopt");
    }
}

// Test 11: acceptRefuelCandidate — tái hiện đúng bug thật tìm thấy ở trận
// m-0305 (BTC, 2026-07-24): map giàu loại khiến #1 (số loại cả trận) và #2
// (tổng loại/ngày) BÃO HOÀ GIỐNG NHAU dù có tiếp liệu hay không (mọi loại đã
// thu hết trong vài ngày đầu bất kể số xe tiếp liệu) — bug gốc so sánh NHẦM
// #2 lần thứ hai thay vì #3 (pieces) trong vùng biên, nên không bao giờ phát
// hiện được việc thiếu tiếp liệu làm xe hết xăng giữa trận, mất hẳn nửa sau
// trận đấu (167 phần vs đối thủ 278-307). Test này khoá lại đúng arithmetic,
// không cần dựng lại bản đồ 32x32 thật.
static void testAcceptRefuelCandidateMatchesRealBug() {
    using hexplanner::detail::acceptRefuelCandidate;
    // #1 khác biệt -> quyet theo #1, khong can rerun.
    {
        bool called = false;
        bool accept = acceptRefuelCandidate({8, 70, 100}, {7, 90, 200}, [&]() {
            called = true;
            return std::pair<std::array<long long, 3>, std::array<long long, 3>>{};
        });
        expect(!accept, "acceptRefuel: #1 giam (8->7) phai bi tu choi du #2/#3 hon");
        expect(!called, "acceptRefuel: khong duoc rerun khi #1 da quyet dinh duoc");
    }
    // #1 hoa, #2 hon han (+3) -> nhan luon, khong can rerun, DU #3 co the te hon
    // (dung tiêu chí thi #2 luon quan trong hon #3, khop dung thu tu muc 9).
    {
        bool called = false;
        bool accept = acceptRefuelCandidate({8, 70, 500}, {8, 73, 10}, [&]() {
            called = true;
            return std::pair<std::array<long long, 3>, std::array<long long, 3>>{};
        });
        expect(accept, "acceptRefuel: #1 hoa, #2 hon +3 -> nhan du #3 kem hon");
        expect(!called, "acceptRefuel: #2 da ro net thi khong can rerun");
    }
    // Kich ban that cua m-0305: #1 hoa (types_ever bao hoa ca hai phuong an),
    // #2 xem xem (trong bien +-3), #3 (pieces) lech RAT LON vi mot ben het xang
    // giua tran -> PHAI nhan phuong an nhieu tiep lieu hon.
    {
        std::array<long long, 3> noRefuel{8, 79, 167};
        std::array<long long, 3> withRefuel{8, 80, 280};
        bool accept = acceptRefuelCandidate(noRefuel, withRefuel, [&]() {
            return std::pair{noRefuel, withRefuel};  // rerun on dinh, khong nhieu
        });
        expect(accept, "acceptRefuel: phai phat hien loi het xang qua chenh lech pieces lon");
    }
    // Hoa tuyet doi ca 3 tieu chi (vd map chi co 1 diem, cat xe nao cung nhu
    // nhau) -> PHAI giu incumbent (khong duoc troi len nhieu tiep lieu hon chi
    // vi dung ">=" thay vi ">"). Day chinh la regression da bat duoc o
    // testChooseAssignment truoc khi them bien +4.
    {
        std::array<long long, 3> tied{1, 2, 2};
        bool accept = acceptRefuelCandidate(tied, tied, [&]() { return std::pair{tied, tied}; });
        expect(!accept, "acceptRefuel: hoa tuyet doi phai giu incumbent, khong troi len");
    }
    // Chenh lech pieces nho (nhieu mo phong ~vai phan) khong duoc coi la tin
    // hieu that -> van giu incumbent.
    {
        std::array<long long, 3> noRefuel{4, 40, 100};
        std::array<long long, 3> withRefuel{4, 41, 102};
        bool accept = acceptRefuelCandidate(noRefuel, withRefuel,
                                            [&]() { return std::pair{noRefuel, withRefuel}; });
        expect(!accept, "acceptRefuel: chenh lech nho trong bien nhieu khong duoc doi");
    }
}

// Test 12: dayLeaderRotation — chốt đúng công thức xoay vòng "ai được ưu tiên
// thời gian trước" theo ngày, độc lập với đồng hồ thật (test 13 mới là test
// hành vi thật, phụ thuộc thời gian).
static void testDayLeaderRotationCycles() {
    expect(hexplanner::detail::dayLeaderRotation(0, 7) == 0, "rotation: ngay 0 -> agent 0 dan dau");
    expect(hexplanner::detail::dayLeaderRotation(1, 7) == 1, "rotation: ngay 1 -> agent 1 dan dau");
    expect(hexplanner::detail::dayLeaderRotation(6, 7) == 6, "rotation: ngay 6 -> agent 6 dan dau");
    expect(hexplanner::detail::dayLeaderRotation(7, 7) == 0, "rotation: ngay 7 quay lai agent 0");
    expect(hexplanner::detail::dayLeaderRotation(15, 7) == 1, "rotation: ngay 15 -> agent 1 (15%7=1)");
    expect(hexplanner::detail::dayLeaderRotation(3, 0) == 0, "rotation: khong co patrol -> tra ve 0");
}

// Test 13: tái hiện đúng bug thật ở m-0310 (BTC, 2026-07-24, daySeconds=2 ép
// ngan sach noi bo con vai chuc ms): TRUOC khi sua, deadline "chia lượt" dùng
// CHUNG cho ca 7 xe tuan tra khien xe DAU TIEN trong thu tu mot minh "an" het
// gio, 6 xe con lai luon nhan duoc deadline DA QUA tu dau, dung yen CA TRAN
// (7/8 xe giu nguyen 400/400 nhien lieu suot 10 ngay lien tiep tren du lieu
// that). Test nay dung dung bo may planTeamDay (khong mock), tren mot map du
// lon de mot agent mot minh khong the "an" het 100% ngan sach, va xac nhan
// nhieu hon 1 xe co hoat dong that trong 1 ngay.
static void testTinyBudgetDoesNotStarveAllButOneAgent() {
    Match m = makeMatch(16, 16, {60}, 100);
    // Rai vai chuong ngai (nui) de beam search khong hoi tu qua nhanh/don gian.
    for (int i = 0; i < 256; i += 3) m.grid.cells[i].terrain = Terrain::Mountain;
    m.destinations.clear();
    for (int i = 0; i < 10; ++i)
        m.destinations.push_back({Offset{(i * 3) % 16, (i * 5) % 16}, i % 4, 2});
    TeamState team;
    for (int i = 0; i < 7; ++i)
        team.agents.push_back({i, VehicleType::Patrol, Offset{i % 16, (i * 2) % 16}, 0});
    m.teams = {team};
    m.startDay();

    hexplanner::PlannerOptions opts;
    opts.timeBudgetMs = 15;  // ngan sach cuc nho, mo phong daySeconds=2 that
    auto plan = hexplanner::planTeamDay(m, 0, opts);

    int agentsWithRealMoves = 0;
    for (const auto& actions : plan.actions) {
        bool moved = false;
        for (const auto& a : actions)
            if (a.type == ActionType::Move) { moved = true; break; }
        if (moved) ++agentsWithRealMoves;
    }
    expect(agentsWithRealMoves >= 2,
           "tiny-budget: phai co >= 2 xe duoc di that (khong chi 1 xe an het ngan sach), got " +
               std::to_string(agentsWithRealMoves));
}

// Test 14: harvestTour phải tận dụng được số bước (ngân sách) còn lại để ghé
// nhiều điểm thay vì dừng lại sớm như beam search khi phủ xong các loại mới.
static void testHarvestTourFillsBudget() {
    Match m = makeMatch(10, 1, {200}, 400);
    // Các điểm gần nhau, cùng một loại udon (brand = 1).
    m.destinations = {
        {Offset{1, 0}, 1, 1},
        {Offset{2, 0}, 1, 1},
        {Offset{3, 0}, 1, 1},
        {Offset{4, 0}, 1, 1},
        {Offset{5, 0}, 1, 1},
        {Offset{6, 0}, 1, 1},
        {Offset{7, 0}, 1, 1},
        {Offset{8, 0}, 1, 1}
    };
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 400}};
    m.teams = {team};
    m.startDay();

    auto plan = hexplanner::planTeamDay(m, 0);
    expect(plan.plannedPieces >= 8,
           "harvest-tour: phai nhat duoc >= 8 phan (lap day ngan sach), got " +
           std::to_string(plan.plannedPieces));
}

// Test 15: LNS (thao-lap ngau nhien, lap toi khi het gio) phai KHAI THAC duoc
// ngan sach du nhieu hon - map lon (8 xe, 26 diem, giong quy mo tran that)
// khien beam+pass (so vong bi chan cung theo so xe) hoi tu som; ngan sach lon
// hon phai cho phep LNS lap nhieu vong hon va thu duoc NHIEU phan hon ro ret.
static void testLnsExploitsExtraBudget() {
    Match m = makeMatch(32, 32, {200}, 100);
    std::vector<Destination> dests;
    std::mt19937 rng(777);
    std::uniform_int_distribution<int> coord(0, 31);
    std::uniform_int_distribution<int> stockD(1, 4);
    for (int i = 0; i < 26; ++i)
        dests.push_back({Offset{coord(rng), coord(rng)}, i % 8, stockD(rng)});
    m.destinations = dests;
    TeamState team;
    for (int i = 0; i < 8; ++i)
        team.agents.push_back({i, VehicleType::Patrol, Offset{coord(rng), coord(rng)}, 100});
    m.teams = {team};
    m.startDay();

    // TRAN mot ngay cua dung instance nay = Sum min(kho_i, so xe thu) = 71 phan
    // (luat: moi xe chi lay 1 phan/quan/ngay, kho <= 4 < 8 xe nen bang Sum kho).
    long long ceiling = 0;
    for (const auto& d : m.destinations) ceiling += std::min(d.maxStock, 8);

    // MOC DA DOI (BTC, 2026-08-06, sau khi thay ParetoRouter bang RouteTable):
    // ban CU can >300ms ma VAN chua cham tran, nen test cu so 30ms voi 300ms va
    // doi 300ms hon han. Bang tra Pareto nguoc lam mot truy van duong re di
    // 41-527 lan, nen gio bot CHAM TRAN NGAY TU 15ms -> 30ms va 300ms bang nhau
    // va test cu that bai. Do khong phai hoi quy: quet ngan sach cho thay
    // 5ms->3 phan, 15ms->71 (tran), va giu nguyen 71 toi 3000ms.
    //
    // Nen doi moc xuong dung vung con phan biet duoc, VA them mot khang dinh
    // MANH HON han test cu: phai dat DUNG tran trong ngan sach nho.
    hexplanner::PlannerOptions tinyOpts;
    tinyOpts.timeBudgetMs = 5;
    tinyOpts.lnsSeed = 777;
    auto tinyPlan = hexplanner::planTeamDay(m, 0, tinyOpts);

    // 100ms, khong phai 30ms (sua 2026-08-19). Ngan sach o day tinh theo DONG HO
    // THUC, nen khi may dang ban (vd. dang build cac test khac song song) thi
    // 30ms lam duoc it viec hon va test that bai gia — do duoc 1/20 lan, ra 70
    // thay vi 71. Test bap benh nguy hiem hon test yeu: no lam nguoi ta quen
    // dan voi mau do va bo qua hoi quy that.
    //
    // Khong ha khang dinh xuong ">= tran - 1": van doi CHAM DUNG TRAN, chi cho
    // them bien do thoi gian. Tren may ranh bot cham tran tu 15ms, nen 100ms van
    // la "ngan sach nho" theo dung tinh than cua test.
    hexplanner::PlannerOptions bigOpts;
    bigOpts.timeBudgetMs = 100;
    bigOpts.lnsSeed = 777;
    auto bigPlan = hexplanner::planTeamDay(m, 0, bigOpts);

    expect(bigPlan.valid, "LNS: ke hoach ngan sach lon van hop le");
    expect(bigPlan.plannedPieces >= ceiling,
           "LNS: chi 100ms phai CHAM TRAN " + std::to_string(ceiling) + " phan, got " +
               std::to_string(bigPlan.plannedPieces));

    // MOC DA DOI LAN 2 (2026-08-18, sau khi them LUOI AN TOAN 2f): khang dinh cu
    // la "ngan sach 30ms phai nhat NHIEU HON 5ms". No khong con dung, va khong
    // con dung vi mot LY DO TOT: luoi an toan chay sau khi ngan sach can, co moc
    // thoi gian RIENG, nen xe khong kip dung tuyen van duoc mot tuyen tham lam
    // thay vi dung yen ca ngay. Ghi chu ngay tren day tung do "5ms -> 3 phan";
    // gio 5ms cham DUNG tran 71 phan.
    //
    // Day KHONG phai lay test chieu theo ban sua: hieu ung duoc do doc lap tren
    // 24 log tran that (client.exe --dry-run, ep ngan sach 120ms de tai tao canh
    // thieu gio co that o m-3368 ngay 8): so luot (xe,ngay) CO VIEC LAM tang
    // 418 -> 634, tuc +9,0 luot/tran (t=+5,66), tot hon o 23/24 tran.
    //
    // Nen doi thanh khang dinh MANH HON han khang dinh cu: ngay ca ngan sach ti
    // hon cung phai cham tran. Neu ai do lam hong luoi an toan, test nay do do.
    expect(tinyPlan.plannedPieces >= ceiling,
           "LNS: luoi an toan phai giup CA ngan sach ti hon (5ms) cham tran " +
               std::to_string(ceiling) + " phan, got " +
               std::to_string(tinyPlan.plannedPieces));
}

// Test 16 (Fix 0, BTC 2026-07-28): beamScore() TRUOC DAY mu hoan toan voi
// fuelFloor - chi finalizeNode/routeScore (ap dung cho ung vien DA SONG SOT
// qua cat tia tang trung gian) moi xet san nhien lieu. Mot nhanh giu du xang
// vi vay co the bi loai o do sau vai buoc vi thua diem tho (pieces/fuel)
// truoc khi kip duoc danh gia day du. Test truc tiep ham da sua.
static void testBeamScoreRespectsFuelFloor() {
    using hexplanner::detail::BeamNode;
    BeamNode greedy;
    greedy.pieces = 5;
    greedy.fuel = 10;  // duoi san
    BeamNode conservative;
    conservative.pieces = 3;
    conservative.fuel = 50;  // tren san

    const int floor = 40;
    expect(conservative.beamScore(floor) > greedy.beamScore(floor),
           "beamScore: node giu du xang (fuel>=floor) phai duoc uu tien HON node nhieu "
           "pieces hon nhung duoi san, khi fuelFloor>0 (protectFuture dang bat)");
    // floor=0 (protectFuture=false): thu tu van theo pieces nhu truoc - KHONG doi hanh vi cu.
    expect(greedy.beamScore(0) > conservative.beamScore(0),
           "beamScore: khi fuelFloor=0 thu tu van phai theo pieces nhu truoc, khong doi hanh vi");
}

// Test 17 (Fix 1, BTC 2026-07-28): san nhien lieu phai la ham LIEN TUC theo ti
// le fuelCap/remainingSteps (khong con la bac thang co dinh fuelCap*2/5), tu
// noi long dan khi remainingSteps giam (con it ngay hon), va = 0 dung tai
// protectFuture=false. So khop bang tay voi dung kich ban that m-0638
// (fuelCap=100, 4 ngay x 100 buoc).
static void testGraduatedFuelFloorContinuous() {
    using hexplanner::detail::graduatedFuelFloor;
    int floorDay0 = graduatedFuelFloor(100, 400, true);  // ngay 0: con ca 400 buoc
    expect(floorDay0 == 58,
           "graduated floor: fuelCap=100 remainingSteps=400 phai la 58, got " +
               std::to_string(floorDay0));
    int floorDay1 = graduatedFuelFloor(100, 300, true);  // ngay 1: con 300 buoc
    expect(floorDay1 == 44,
           "graduated floor: remainingSteps=300 phai la 44, got " + std::to_string(floorDay1));
    expect(floorDay1 < floorDay0,
           "graduated floor: san phai TU NOI LONG khi remainingSteps giam dan qua cac ngay");
    int floorDay2 = graduatedFuelFloor(100, 200, true);  // ngay 2: con 200 buoc
    expect(floorDay2 == 16,
           "graduated floor: remainingSteps=200 phai la 16, got " + std::to_string(floorDay2));
    expect(floorDay2 < floorDay1, "graduated floor: tiep tuc noi long ve cuoi tran");
    expect(graduatedFuelFloor(100, 100, false) == 0,
           "graduated floor: protectFuture=false (qua nguong 3/5) -> san phai = 0");
}

// Test 21 (BTC 2026-07-28): BUG THAT tim bang so hoc tren log tran m-0682 —
// dieu kien protectFuture CU so `fuelCap` (HANG SO, khong bao gio giam) voi
// `remainingSteps` (CO LAI moi ngay), nen co che giu nhien lieu tu TAT DAN ve
// cuoi tran, nguoc hoan toan voi thuc te. Voi fuelCap=200, 4 ngay x 100 buoc:
// ngay 0 BAT nhung ngay 1 va 2 TAT -> dung 2 ngay doi dot sach xang, 2 xe bi
// liet ngay cuoi (chi di duoc 14/100 va 56/100 buoc) va thua tran.
// Sua: so NHIEN LIEU HIEN CO cua CHINH XE DO, nen dieu kien chi co the chat
// dan len khi xe can xang — dung chieu.
static void testProtectFutureUsesCurrentFuelNotCapacity() {
    auto oldRule = [](int fuelCap, long long remainingSteps) {
        return static_cast<long long>(fuelCap) * 5 < remainingSteps * 3;
    };
    auto newRule = [](int agentFuel, long long remainingSteps) {
        return static_cast<long long>(agentFuel) * 5 < remainingSteps * 3;
    };
    // Kich ban that m-0682: fuelCap=200; nhien lieu THAT dau moi ngay lay tu log.
    expect(oldRule(200, 400) && newRule(200, 400),
           "protectFuture ngay 0 (fuel=200, con 400 buoc): ca hai luat deu BAT");
    // Ngay 1: luat CU tat (bug), luat MOI van bat vi xe chi con 121-174 xang.
    expect(!oldRule(200, 300), "protectFuture ngay 1: luat CU (theo fuelCap) TAT — day la bug");
    expect(newRule(121, 300),
           "protectFuture ngay 1: luat MOI (xe con 121 xang / 300 buoc) phai BAT");
    // Ngay 2: luat CU van tat, luat MOI bat cho xe ngheo (52) va tat cho xe giau (128).
    expect(!oldRule(200, 200), "protectFuture ngay 2: luat CU van TAT — bug");
    expect(newRule(52, 200), "protectFuture ngay 2: xe con 52 xang phai BAT (sap can)");
    expect(!newRule(128, 200),
           "protectFuture ngay 2: xe con 128 xang KHONG can giu (phan biet dung TUNG XE)");
}

// Test 18 (BTC 2026-07-28): tran nhien lieu CHINH XAC theo
// maxSteps*kMaxFuelPerStep phai chan khong gian trang thai Dijkstra, KHONG
// phinh theo fuelCapacity cau hinh tho (mo phong mot muc nhien lieu 1000x
// lon hon quy mo da kiem chung). Ket qua PHAI GIONG HET (tran chinh xac,
// khong xap xi) va thoi gian KHONG DUOC CHAM HON DANG KE.
static void testFuelBudgetCapBoundsRuntime() {
    std::vector<Destination> dests = {
        {Offset{2, 0}, 0, 1}, {Offset{4, 0}, 1, 1}, {Offset{0, 3}, 2, 1}};
    hexplanner::PlannerOptions opts;
    opts.lnsSeed = 123;
    opts.timeBudgetMs = 50;

    auto planWithFuelCap = [&](int fuelCap) {
        Match m = makeMatch(6, 6, {20}, fuelCap);
        m.destinations = dests;
        TeamState team;
        team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, fuelCap}};
        m.teams = {team};
        m.startDay();
        auto t0 = std::chrono::steady_clock::now();
        auto result = hexplanner::planTeamDay(m, 0, opts);
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();
        return std::pair{result, elapsedMs};
    };

    auto [planSmall, msSmall] = planWithFuelCap(100);
    auto [planHuge, msHuge] = planWithFuelCap(100000);
    expect(planSmall.valid && planHuge.valid, "fuel budget cap: ca hai ke hoach phai hop le");
    expect(planSmall.plannedPieces == planHuge.plannedPieces,
           "fuel budget cap: fuelCap=100 va fuelCap=100000 phai cho CUNG so phan (tran CHINH "
           "XAC theo maxSteps*kMaxFuelPerStep, khong phu thuoc do lon fuelCap tho), got small=" +
               std::to_string(planSmall.plannedPieces) +
               " huge=" + std::to_string(planHuge.plannedPieces));
    expect(msHuge < msSmall * 5 + 200,
           "fuel budget cap: fuelCap=100000 khong duoc CHAM HON DANG KE so voi fuelCap=100 "
           "(khong gian trang thai phai bi chan boi ngan sach buoc, khong phinh theo fuelCap), "
           "got small=" + std::to_string(msSmall) + "ms huge=" + std::to_string(msHuge) + "ms");
}

// Test 19 (BTC 2026-07-28): deriveOptions() phai tra ve DUNG cac hang so mac
// dinh cu (96/3/24/3) tai dung quy mo da kiem chung qua nhieu tran that
// (cells~1024, fuelCap~100, 8 xe tuan tra) - khong doi hanh vi da kiem chung;
// va phai tu CO GIAN (rong hon/hep hon) cho cau hinh khac quy mo do.
static void testDeriveOptionsMatchesReferenceScale() {
    Grid grid;
    grid.width = 32;
    grid.height = 32;
    grid.cells.assign(1024, CellType{Terrain::Plains, {}});
    std::vector<int> stepsPerDay(10, 100);

    auto opts = hexplanner::deriveOptions(grid, stepsPerDay, 100, 8);
    expect(opts.beamWidth == 96,
           "deriveOptions: dung quy mo da kiem chung phai tra ve beamWidth=96 (mac dinh cu), "
           "got " + std::to_string(opts.beamWidth));
    expect(opts.pathBranch == 3,
           "deriveOptions: dung quy mo da kiem chung phai tra ve pathBranch=3, got " +
               std::to_string(opts.pathBranch));
    expect(opts.poolCap == 24,
           "deriveOptions: dung quy mo da kiem chung phai tra ve poolCap=24, got " +
               std::to_string(opts.poolCap));
    expect(opts.ruinMax == 3,
           "deriveOptions: 8 xe tuan tra phai tra ve ruinMax=3 (bang hang so cu), got " +
               std::to_string(opts.ruinMax));

    auto optsBig = hexplanner::deriveOptions(grid, stepsPerDay, 100000, 8);
    expect(optsBig.beamWidth < opts.beamWidth,
           "deriveOptions: fuelCap lon hon nhieu han quy mo da kiem chung phai tu THU HEP "
           "beamWidth de khong vuot ngan sach thoi gian");

    Grid tinyGrid;
    tinyGrid.width = 8;
    tinyGrid.height = 8;
    tinyGrid.cells.assign(64, CellType{Terrain::Plains, {}});
    auto optsTiny = hexplanner::deriveOptions(tinyGrid, stepsPerDay, 20, 8);
    expect(optsTiny.beamWidth > opts.beamWidth,
           "deriveOptions: ban do/fuelCap nho hon nhieu quy mo da kiem chung phai duoc RO "
           "RONG hon de tan dung ngan sach du");
}

// Test 20 (BTC 2026-07-28): chooseAssignment truoc day chi thu co dinh {1,2}
// xe tiep lieu bat ke so xe trong doi - doi dong xe hon (chua biet truoc)
// khong bao gio duoc xet nhieu xe tiep lieu hon 2. Chi kiem tra KHONG CRASH,
// tra ve dung so luong, va khong bien toan bo doi thanh tiep lieu.
static void testChooseAssignmentScalesToLargerTeams() {
    Grid grid;
    grid.width = 10;
    grid.height = 10;
    grid.cells.assign(100, CellType{Terrain::Plains, {}});
    std::vector<Destination> dests;
    for (int i = 0; i < 10; ++i) dests.push_back({Offset{i, 0}, i % 3, 2});
    std::vector<Offset> starts;
    for (int i = 0; i < 21; ++i) starts.push_back(Offset{0, i % 10});
    std::vector<int> stepsPerDay(3, 30);

    auto kinds = hexplanner::chooseAssignment(grid, dests, starts, stepsPerDay, 50, 30, 1, 1000, 2000);
    expect(kinds.size() == 21, "chooseAssignment: doi 21 xe phai tra ve dung 21 phan tu");
    int refuels = 0;
    for (auto k : kinds) refuels += k == VehicleType::Refuel ? 1 : 0;
    expect(refuels < 21, "chooseAssignment: khong duoc bien TOAN BO doi thanh xe tiep lieu");
}

// Test 21 (BTC 2026-07-29): buoc "vet cuoi ngay" (muc 2e trong planTeamDay).
// Do that tren fixture m-0725 (dung tu tran that): sau khi chay XONG beam +
// gat day + cuong buc + B&B + dan quan + LNS, van con 23 luot (xe,ngay) dung
// doi hang chuc toi hang TRAM buoc, thua mu nhien lieu, trong khi co quan CON
// KHO ma chinh xe do CHUA ghe chi cach 16-44 buoc (doi chieu: 0 luot that su
// khong toi noi). Buoc vet dung lai replayPrefix + rolloutNode de nhat not
// phan mien phi do.
//
// Test nay dung NGAN SACH THOI GIAN RAT NHO de ep beam/LNS phai bo cuoc som —
// dung kich ban ma buoc vet phat huy tac dung. Khong co buoc vet thi xe chi
// thu duoc rat it; co buoc vet thi phai gom duoc gan het cac diem trong tam.
static void testEndOfDayTopUpHarvestsReachableSpots() {
    Match m = makeMatch(12, 1, {60}, 60);
    // 5 diem thang hang, moi diem cach nhau 1 o dong bang (2 buoc/1 xang).
    m.destinations = {{Offset{1, 0}, 1, 1}, {Offset{2, 0}, 2, 1}, {Offset{3, 0}, 3, 1},
                      {Offset{4, 0}, 4, 1}, {Offset{5, 0}, 5, 1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 60}};
    m.teams = {team};
    m.startDay();

    hexplanner::PlannerOptions opts;
    opts.timeBudgetMs = 5;  // rat nho: beam/LNS gan nhu khong kip lam gi
    opts.lnsSeed = 4242;
    auto plan = hexplanner::planTeamDay(m, 0, opts);
    expect(plan.valid, "top-up: ke hoach phai hop le");
    // Di het 5 diem ton 5*2=10 buoc va 5 xang — thua thai trong 60/60.
    expect(plan.plannedPieces >= 4,
           "top-up: voi ngan sach thoi gian rat nho, buoc vet cuoi ngay van phai gom duoc "
           ">=4/5 diem nam ngay trong tam (khong co no thi xe dung som), got " +
               std::to_string(plan.plannedPieces));
    runPlannedDay(m, 0, plan);
    expect(m.teams[0].totalPortionsCollected >= 4,
           "top-up: simulator xac nhan thu duoc >=4 phan, got " +
               std::to_string(m.teams[0].totalPortionsCollected));
}

// Test 22 (BTC 2026-08-04): khi ke hoach khong qua validatePlan, chi duoc vo
// hieu hoa DUNG XE HONG, khong duoc bat CA DOI dung yen.
// Bug that lam mat mot tran (m-1485): dung MOT ngay bi "not enough fuel", cach
// xu ly cu cho toan doi dung yen -> 0 phan ca ngay -> mat ~45 phan va ~4 diem
// tieu chi #2 -> tut xuong hang BET du tong phan van hang 3.
// validatePlan xet TUNG agent doc lap, nen thay lo trinh hong bang "dung yen"
// la du; cac xe con lai phai giu nguyen ke hoach.
static void testPartialFallbackKeepsValidAgents() {
    Match m = makeMatch(6, 1, {20}, 20);
    m.destinations = {{Offset{2, 0}, 1, 1}, {Offset{4, 0}, 2, 1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 20},
                   {1, VehicleType::Patrol, Offset{5, 0}, 20}};
    m.teams = {team};
    m.startDay();
    auto plan = hexplanner::planTeamDay(m, 0);
    expect(plan.valid, "partial-fallback: ke hoach binh thuong phai hop le");

    // Dung chinh validatePlan de kiem: mot ke hoach hop le cho xe 0 va mot ke
    // hoach HONG cho xe 1 (di vao o khong ke) thi xe 0 VAN phai hop le rieng.
    std::vector<std::vector<Action>> mixed(2);
    mixed[0] = plan.actions[0];
    mixed[1] = {{ActionType::Move, Offset{0, 0}, 0}};  // (5,0) -> (0,0): khong ke
    expect(!hexplanner::validatePlan(m, 0, mixed, {}),
           "partial-fallback: ke hoach tron ca hai phai bi tu choi");

    std::vector<std::vector<Action>> soloGood(2);
    soloGood[0] = plan.actions[0];
    expect(hexplanner::validatePlan(m, 0, soloGood, {}),
           "partial-fallback: rieng xe 0 phai VAN hop le — day la co so de cuu tung xe "
           "thay vi bat ca doi dung yen");
}


// Validator KHÔNG được tự cho là xe tuần tra sẽ được nạp xăng khi xe tiếp liệu
// không thật sự tới đó.
//
// Bug thật (m-3515, 2026-08-19): validatePlan nạp đầy bình khi xe tuần tra đứng
// trên ô hub tại bước >= hub.from — tức GIẢ ĐỊNH xe tiếp liệu có mặt. Máy chủ chỉ
// nạp khi nó THẬT SỰ đứng đó (thể lệ mục 6), nên kế hoạch qua được validator của
// ta lại bị máy chủ LOẠI THẲNG với E_NO_FUEL, mất trọn ba ngày liên tiếp.
static void testValidatorKhongTuNghiRaViecNapXang() {
    Match m = makeMatch(6, 1, {20}, 6);
    m.destinations = {{Offset{5, 0}, 5, 1}};
    TeamState team;
    team.agents = {{0, VehicleType::Patrol, Offset{0, 0}, 2},
                   {1, VehicleType::Refuel, Offset{3, 0}, 0}};
    m.teams = {team};
    m.startDay();
    m.teams[0].agents[0].fuel = 3;  // vừa đủ đi 3 ô tới chỗ xe tiếp liệu

    // Kế hoạch: xe tuần tra đi thẳng tới ô 5. Với 3 xăng nó tới đúng ô 3 rồi cạn,
    // nên muốn đi tiếp thì PHẢI được nạp ở đó — mà xe tiếp liệu ĐỨNG YÊN đúng ô 3.
    // Trường hợp này hợp lệ.
    std::vector<std::vector<hexsim::Action>> keHoach(2);
    for (int x = 1; x <= 5; ++x)
        keHoach[0].push_back({hexsim::ActionType::Move, Offset{x, 0}, 0});
    // Hub khai báo ở ô 3 từ bước 0 — khớp với chỗ xe tiếp liệu thật sự đứng.
    std::vector<hexplanner::HubWindow> hubs = {{3, 0}};
    expect(hexplanner::validatePlan(m, 0, keHoach, hubs),
           "validator: nap xang HOP LE khi xe tiep lieu that su dung o do");

    // Nay cho xe tiếp liệu ĐI CHỖ KHÁC (rời khỏi ô 3 ngay từ đầu) nhưng vẫn khai
    // báo hub ở ô 3. Kế hoạch cũ sẽ được chấp nhận nhầm; nay phải BỊ TỪ CHỐI vì
    // xe tuần tra không đủ xăng đi hết quãng đường.
    keHoach[1] = {{hexsim::ActionType::Move, Offset{2, 0}, 0},
                  {hexsim::ActionType::Move, Offset{1, 0}, 0}};
    std::string ly_do;
    expect(!hexplanner::validatePlan(m, 0, keHoach, hubs, &ly_do),
           "validator: PHAI tu choi khi xe tiep lieu khong toi cho da khai bao hub");
}

int main() {
    testPartialFallbackKeepsValidAgents();
    testMultiStopRoute();
    testNewBrandBeatsMorePieces();
    testRefuelViaHub();
    testCycleCollectsSpotUnderfoot();
    testStockAwareAssignment();
    testValidatorRejectsBadPlans();
    testValidatorKhongTuNghiRaViecNapXang();
    testChooseAssignment();
    testOutperformsBaselineTightFuel();
    testPredictTomorrowRoads();
    testRecombineBeatsGreedy();
    testAcceptRefuelCandidateMatchesRealBug();
    testDayLeaderRotationCycles();
    testTinyBudgetDoesNotStarveAllButOneAgent();
    testHarvestTourFillsBudget();
    testLnsExploitsExtraBudget();
    testBeamScoreRespectsFuelFloor();
    testGraduatedFuelFloorContinuous();
    testFuelBudgetCapBoundsRuntime();
    testDeriveOptionsMatchesReferenceScale();
    testChooseAssignmentScalesToLargerTeams();
    testProtectFutureUsesCurrentFuelNotCapacity();
    testEndOfDayTopUpHarvestsReachableSpots();

    if (failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << failures << " TEST(S) FAILED\n";
    return 1;
}
