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

int main() {
    testMultiStopRoute();
    testNewBrandBeatsMorePieces();
    testRefuelViaHub();
    testCycleCollectsSpotUnderfoot();
    testStockAwareAssignment();
    testValidatorRejectsBadPlans();
    testChooseAssignment();
    testOutperformsBaselineTightFuel();
    testPredictTomorrowRoads();
    testRecombineBeatsGreedy();
    testAcceptRefuelCandidateMatchesRealBug();
    testDayLeaderRotationCycles();
    testTinyBudgetDoesNotStarveAllButOneAgent();
    testHarvestTourFillsBudget();

    if (failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << failures << " TEST(S) FAILED\n";
    return 1;
}
