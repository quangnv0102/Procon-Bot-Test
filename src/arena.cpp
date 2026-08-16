// Sân tự đấu (selfplay arena): sinh bản đồ ngẫu nhiên ĐÚNG THỂ LỆ rồi cho
// planner mới (include/planner.hpp) đấu với baseline greedy (include/strategy.hpp)
// trên cùng một trận — cùng bản đồ, cùng vị trí xuất phát, cùng luật giao thông.
//
// Tham số sinh trận bám các khoảng thể lệ quy định:
//   - bản đồ 8..32 mỗi chiều (mục 3), 4 loại địa hình, mọi ô đi được liên thông
//   - điểm đến nằm trên đồng bằng (mục 5), kho 1..(số tác nhân/đội)
//   - tác nhân 3..8, xuất phát trên đồng bằng không có điểm đến (mục 6)
//   - 4..10 ngày, số bước đổi theo ngày (mục 2); ngưỡng giao thông theo trận (mục 4)
//
// Cách dùng:
//   ./arena.exe [--matches N] [--seed S] [--budget-ms M] [--verbose]
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <thread>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "../include/planner.hpp"
#include "../include/strategy.hpp"

using hex::Offset;
using namespace hexsim;
using namespace hexpath;

namespace {

// Bốn đội đúng như giải đấu (ta + 3 bot BTC).
constexpr int kTeams = 4;

struct ArenaConfig {
    int matches = 20;
    uint64_t seed = 2026;
    int budgetMs = 120;
    bool verbose = false;
    int only = -1;   // >= 0: chỉ đấu trận thứ N (các trận khác vẫn sinh để giữ nguyên rng)
    bool mirror = false;  // đội 1 cũng dùng planner (đấu gương soi độ ổn định)
    int jobs = 0;         // số trận chạy SONG SONG; 0 = tự chọn theo số nhân
};

struct GeneratedMatch {
    Match match;
    std::vector<Offset> starts;  // vị trí xuất phát dùng chung cho cả 2 đội
    int agents = 0;
};

// Sinh địa hình rồi giữ lại thành phần liên thông đi-được lớn nhất (thể lệ:
// "tất cả các ô di chuyển được đều liên thông"); các ô đi được ngoài thành
// phần đó bị đổi thành ao.
GeneratedMatch generate(std::mt19937_64& rng) {
    auto randint = [&](int lo, int hi) {
        return static_cast<int>(std::uniform_int_distribution<int>(lo, hi)(rng));
    };

    GeneratedMatch out;
    Match& m = out.match;
    // CỠ BẢN ĐỒ ĐÚNG NHƯ BTC CHO CHỌN (5 mức, luôn VUÔNG): 8, 12, 16, 24, 32.
    //
    // VÌ SAO SỬA (BTC, 2026-08-06): bộ sinh cũ cho 8..20 (80% số trận) và
    // 24..32 (20%), nhiên liệu 15-50, 2 đội, bước 40-120 — KHÔNG khớp giải
    // đấu chút nào. Hậu quả đo được: bot BÃO HOÀ trên bản đồ arena (32 lần
    // ngân sách chỉ đổi +2,4% trong khi trên bản đồ thật là +8..15%), nên
    // arena trả về "trung tính" cho gần như mọi thay đổi. Tệ hơn: hằng số
    // kMoveShare=1/2 trong chooseAssignment từng được tinh chỉnh TRÊN CHÍNH
    // arena này, và nó là nguyên nhân thua m-1621/1623/1635.
    static const int kSides[] = {8, 12, 16, 24, 32};
    const int side = kSides[randint(0, 4)];
    int width = side, height = side;
    m.grid.width = width;
    m.grid.height = height;
    m.grid.cells.assign(width * height, CellType{Terrain::Plains, {}});

    // Rải núi/ao lốm đốm, vẽ vài "tuyến đường" ngang bản đồ bằng random walk.
    for (auto& cell : m.grid.cells) {
        int roll = randint(0, 99);
        if (roll < 12) cell.terrain = Terrain::Pond;
        else if (roll < 27) cell.terrain = Terrain::Mountain;
    }
    int numRoads = randint(2, 4);
    for (int r = 0; r < numRoads; ++r) {
        int row = randint(0, height - 1);
        for (int col = 0; col < width; ++col) {
            m.grid.cells[row * width + col] = {Terrain::Road, RoadState::Clear};
            row = std::clamp(row + randint(-1, 1), 0, height - 1);
        }
    }

    // Thành phần liên thông đi-được lớn nhất.
    const int n = width * height;
    std::vector<int> comp(n, -1);
    int bestComp = -1, bestSize = 0, compCount = 0;
    for (int i = 0; i < n; ++i) {
        if (comp[i] >= 0 || !moveCostOf(m.grid.cells[i]).passable) continue;
        std::vector<int> queue{i};
        comp[i] = compCount;
        int size = 0;
        while (!queue.empty()) {
            int cur = queue.back();
            queue.pop_back();
            ++size;
            for (const auto& no :
                 hex::neighbors(hex::indexToOffset(cur, width), width, height)) {
                int next = hex::offsetToIndex(no, width);
                if (comp[next] >= 0 || !moveCostOf(m.grid.cells[next]).passable) continue;
                comp[next] = compCount;
                queue.push_back(next);
            }
        }
        if (size > bestSize) {
            bestSize = size;
            bestComp = compCount;
        }
        ++compCount;
    }
    std::vector<int> component;
    for (int i = 0; i < n; ++i) {
        if (moveCostOf(m.grid.cells[i]).passable && comp[i] != bestComp)
            m.grid.cells[i].terrain = Terrain::Pond;
        else if (comp[i] == bestComp)
            component.push_back(i);
    }

    // Điểm đến trên đồng bằng thuộc thành phần liên thông.
    std::vector<int> plains;
    for (int cell : component)
        if (m.grid.cells[cell].terrain == Terrain::Plains) plains.push_back(cell);
    std::shuffle(plains.begin(), plains.end(), rng);

    out.agents = randint(3, 8);  // thể lệ mục 6
    int spotCount = std::min<int>(randint(4, 32), static_cast<int>(plains.size()) / 3);
    spotCount = std::max(spotCount, 1);
    int brands = std::min(spotCount, randint(2, 16));
    size_t cursor = 0;
    for (int s = 0; s < spotCount && cursor < plains.size(); ++s, ++cursor) {
        int brand = s < brands ? s : randint(0, brands - 1);  // mỗi loại có >= 1 điểm
        m.destinations.push_back(
            {hex::indexToOffset(plains[cursor], width), brand, randint(1, out.agents)});
    }
    for (int a = 0; a < out.agents && cursor < plains.size(); ++a, ++cursor)
        out.starts.push_back(hex::indexToOffset(plains[cursor], width));
    out.agents = static_cast<int>(out.starts.size());

    int days = randint(4, 10);  // thể lệ mục 2
    // BƯỚC/NGÀY buộc nằm trong [W+H, 4(W+H)] và BTC kẹp trần ở 200 (nhập 256
    // bị đổi về 200). Với 8x8 khoảng này là [16, 64] — đúng như trận thật
    // m-1654 (8x8, 16 bước/ngày).
    const int minStep = width + height;
    const int maxStep = std::min(200, 4 * (width + height));
    const int stepsPerDay = randint(minStep, maxStep);
    for (int d = 0; d < days; ++d) m.stepsPerDay.push_back(stepsPerDay);
    // MỨC NHIÊN LIỆU đúng 3 nấc BTC cho chọn: Thấp/Vừa/Cao = 1x/2x/3x số
    // bước mỗi ngày (kiểm trên log: fuelLimits luôn bằng daySteps nhân 1, 2
    // hoặc 3).
    m.fuelCapacity = stepsPerDay * randint(1, 3);
    m.busyThreshold = randint(4, 10);
    m.jamThreshold = m.busyThreshold + randint(4, 8);
    return out;
}

// Đội 0: planner mới (tự chọn phân loại tác nhân). Đội 1: baseline greedy với
// phân loại trung lập (1 xe tiếp liệu ở agent trung tâm nhất khi >= 5 tác nhân
// — chính sách hào phóng hơn baseline gốc vốn không dùng xe tiếp liệu).
void setupTeams(GeneratedMatch& gm, int budgetMs, bool mirror) {
    Match& m = gm.match;
    auto smartKinds = hexplanner::chooseAssignment(m.grid, m.destinations, gm.starts,
                                                   m.stepsPerDay, m.fuelCapacity, budgetMs, kTeams,
                                                   m.busyThreshold, m.jamThreshold);
    if (mirror) {  // đấu gương: mọi đội cùng cấu hình planner chọn
        m.teams.clear();
        for (int t = 0; t < kTeams; ++t) {
            TeamState a;
            for (int i = 0; i < gm.agents; ++i)
                a.agents.push_back({i, smartKinds[i], gm.starts[i], 0});
            m.teams.push_back(a);
        }
        return;
    }
    std::vector<VehicleType> neutralKinds(gm.agents, VehicleType::Patrol);
    if (gm.agents >= 5) {
        std::vector<std::pair<long long, int>> central;
        for (int i = 0; i < gm.agents; ++i) {
            long long sum = 0;
            for (const auto& d : m.destinations) sum += hex::hexDistance(gm.starts[i], d.pos);
            central.push_back({sum, i});
        }
        std::sort(central.begin(), central.end());
        neutralKinds[central.front().second] = VehicleType::Refuel;
    }

    // BỐN ĐỘI, không phải hai. Lưu lượng giao thông = tổng bước dừng của MỌI
    // đội CHIA CHO SỐ ĐỘI (thể lệ mục 4), nên mẫu số sai làm đường tắc nhanh
    // gấp đôi thực tế. Trận thật luôn 4 đội (ta + 3 bot BTC), nên ở đây cũng
    // 4: đội 0 dùng planner, ba đội còn lại dùng baseline greedy — vừa đúng
    // mẫu số, vừa tạo tải đường thật thay vì đội "ma" đứng yên.
    TeamState smart;
    for (int i = 0; i < gm.agents; ++i)
        smart.agents.push_back({i, smartKinds[i], gm.starts[i], 0});
    m.teams = {smart};
    for (int t = 1; t < kTeams; ++t) {
        TeamState baseline;
        for (int i = 0; i < gm.agents; ++i)
            baseline.agents.push_back({i, neutralKinds[i], gm.starts[i], 0});
        m.teams.push_back(baseline);
    }
}

struct MatchOutcome {
    int winner = -1;
    std::array<long long, kTeams> pieces{};
    std::array<size_t, kTeams> types{};
    std::array<long long, kTeams> dailyTypes{};
    long long ceiling = 0;   // Σ min(kho_i, số xe thu của ĐỘI 0) × số ngày
    // Số lượt (xe tuần tra, ngày) của ĐỘI 0 kết thúc ngày với xăng dưới 10% bình
    // — tức xe gần như vô dụng cho ngày hôm sau.
    //
    // VÌ SAO ĐO RIÊNG: hiện tượng "xe cạn xăng nằm liệt" xuất hiện ở 9/84 trận
    // thật đã lưu log (11%), tập trung ở cấu hình xăng = bước/ngày. Nhưng một
    // lỗi chỉ đánh vào 11% số trận thì CHÌM NGHỈM trong tổng số phần (nhiễu
    // giữa các bản đồ tới ±15%). Bốn thí nghiệm sửa lỗi này đều đo ra "trung
    // tính" chính vì đo bằng tổng phần — sai chỉ số, không phải sai bản sửa.
    // Đo thẳng số lượt kẹt thì một bản sửa giảm 11% xuống 2% sẽ thấy được ngay.
    long long strandedDays = 0;
    long long patrolDays = 0;
};

MatchOutcome playMatch(GeneratedMatch& gm, const ArenaConfig& config) {
    MatchOutcome outcome;
    Match& m = gm.match;
    hexplanner::PlannerOptions opts;
    opts.timeBudgetMs = config.budgetMs;

    for (size_t day = 0; day < m.stepsPerDay.size(); ++day) {
        m.startDay();

        auto plan = hexplanner::planTeamDay(m, 0, opts);
        if (!plan.valid) std::cout << "  [!] planner fallback: " << plan.note << "\n";
        for (size_t ai = 0; ai < plan.actions.size(); ++ai)
            m.queueActions(0, static_cast<int>(ai), plan.actions[ai]);

        for (int t = 1; t < kTeams; ++t) {
            if (config.mirror) {
                auto planT = hexplanner::planTeamDay(m, t, opts);
                for (size_t ai = 0; ai < planT.actions.size(); ++ai)
                    m.queueActions(t, static_cast<int>(ai), planT.actions[ai]);
            } else {
                auto assignments = hexstrategy::planDay(m, t);
                for (auto& a : assignments)
                    m.queueActions(t, a.agentIdx, hexstrategy::pathToActions(a.path));
            }
        }

        m.executeDay();

        for (const auto& a : m.teams[0].agents) {
            if (a.type != VehicleType::Patrol) continue;
            ++outcome.patrolDays;
            if (a.fuel * 10 < m.fuelCapacity) ++outcome.strandedDays;
        }

        if (config.only >= 0) {
            std::cout << "  day " << day << " steps=" << m.stepsPerDay[day]
                      << " | planner: planToday=" << plan.plannedDailyBrands
                      << " planPieces=" << plan.plannedPieces
                      << " simToday=" << m.teams[0].distinctTypesToday.size()
                      << " | baseline simToday=" << m.teams[1].distinctTypesToday.size() << "\n";
            std::cout << "    planner ends:";
            for (const auto& a : m.teams[0].agents)
                std::cout << " " << (a.type == VehicleType::Refuel ? "R" : "P") << "(" << a.pos.col
                          << "," << a.pos.row << ")f" << a.fuel;
            std::cout << "\n";
        }
    }

    outcome.winner = m.determineWinner();
    // TRẦN ĐIỂM của đội 0: luật "mỗi xe tối đa 1 phần/quán/ngày" (mục 5).
    int patrols = 0;
    for (const auto& a : m.teams[0].agents)
        patrols += a.type == VehicleType::Patrol ? 1 : 0;
    for (const auto& d : m.destinations)
        outcome.ceiling += std::min<long long>(d.maxStock, patrols);
    outcome.ceiling *= static_cast<long long>(m.stepsPerDay.size());
    for (int t = 0; t < kTeams; ++t) {
        outcome.pieces[t] = m.teams[t].totalPortionsCollected;
        outcome.types[t] = m.teams[t].distinctTypesEver.size();
        outcome.dailyTypes[t] = m.teams[t].cumulativeDistinctTypesPerDay;
    }
    return outcome;
}

}  // namespace

int main(int argc, char** argv) {
    ArenaConfig config;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto next = [&]() { return std::stoll(argv[++i]); };
        if (arg == "--matches") config.matches = static_cast<int>(next());
        else if (arg == "--seed") config.seed = static_cast<uint64_t>(next());
        else if (arg == "--budget-ms") config.budgetMs = static_cast<int>(next());
        else if (arg == "--verbose") config.verbose = true;
        else if (arg == "--only") config.only = static_cast<int>(next());
        else if (arg == "--mirror") config.mirror = true;
        else if (arg == "--jobs") config.jobs = static_cast<int>(next());
        else {
            std::cout << "usage: arena [--matches N] [--seed S] [--budget-ms M] [--verbose] "
                         "[--only N] [--mirror] [--fuel-lambda X]\n";
            return 1;
        }
    }

    std::mt19937_64 rng(config.seed);
    // IN NGÂN SÁCH RA ĐẦU BÁO CÁO. Lỗi thật đã mắc (BTC, 2026-08-06): mọi số
    // đo arena trước đó chạy ở MẶC ĐỊNH 120ms trong khi trận thật là ~3800ms
    // — sai 32 lần — mà không ai nhận ra vì báo cáo không in ngân sách.
    // SỐ LUỒNG. Các trận hoàn toàn độc lập (không có biến toàn cục ghi được;
    // ngẫu nhiên duy nhất là mt19937 cục bộ trong planTeamDay), nên chia luồng
    // không đổi kết quả — chỉ nhanh hơn. Mặc định = số NHÂN THẬT (không phải
    // số luồng logic): planner chạy theo ĐỒNG HỒ, nên hai luồng chia nhau một
    // nhân thì mỗi bên làm được ít việc hơn trong cùng deadline, làm lệch số
    // liệu tuyệt đối.
    const unsigned hw = std::thread::hardware_concurrency();
    if (config.jobs <= 0) config.jobs = static_cast<int>(std::max(1u, hw / 2));
    config.jobs = std::max(1, std::min(config.jobs, std::max(1, config.matches)));
    std::cout << "arena: " << config.matches << " tran | seed " << config.seed
              << " | ngan sach " << config.budgetMs << " ms/ngay | " << kTeams << " doi"
              << " | " << config.jobs << " luong"
              << (config.mirror ? " | MIRROR" : "") << "\n";
    if (config.budgetMs < 1000)
        std::cout << "  [!] ngan sach " << config.budgetMs
                  << "ms THAP hon tran that (~3800ms) - ket qua chi dung de soi crash,"
                     " KHONG dung de ket luan manh yeu\n";

    int wins = 0, losses = 0, draws = 0;
    long long piecesSmart = 0, piecesBase = 0;
    long long typesSmart = 0, typesBase = 0;
    std::vector<double> pctOfCeiling;
    long long totStranded = 0, totPatrolDays = 0;

    // SINH TUẦN TỰ rồi CHƠI SONG SONG. Phải sinh tuần tự để giữ nguyên bộ bản
    // đồ cho mọi lần chạy cùng seed — sinh song song sẽ đổi thứ tự rút số ngẫu
    // nhiên, bản đồ khác đi, mất khả năng so hai phiên bản trên cùng tập.
    std::vector<GeneratedMatch> games;
    games.reserve(static_cast<size_t>(config.matches));
    for (int g = 0; g < config.matches; ++g) games.push_back(generate(rng));

    std::vector<MatchOutcome> outcomes(static_cast<size_t>(config.matches));
    std::vector<char> played(static_cast<size_t>(config.matches), 0);
    std::atomic<int> cursor{0};
    {
        std::vector<std::thread> pool;
        for (int t = 0; t < config.jobs; ++t) {
            pool.emplace_back([&]() {
                for (;;) {
                    int g = cursor.fetch_add(1);
                    if (g >= config.matches) break;
                    if (config.only >= 0 && g != config.only) continue;
                    setupTeams(games[g], config.budgetMs, config.mirror);
                    outcomes[g] = playMatch(games[g], config);
                    played[g] = 1;
                }
            });
        }
        for (auto& th : pool) th.join();
    }

    for (int game = 0; game < config.matches; ++game) {
        if (!played[game]) continue;
        const GeneratedMatch& gm = games[game];
        const MatchOutcome& outcome = outcomes[game];

        wins += outcome.winner == 0 ? 1 : 0;
        losses += outcome.winner == 1 ? 1 : 0;
        draws += outcome.winner == -1 ? 1 : 0;
        piecesSmart += outcome.pieces[0];
        for (int t = 1; t < kTeams; ++t) piecesBase = std::max(piecesBase, outcome.pieces[t]);
        totStranded += outcome.strandedDays;
        totPatrolDays += outcome.patrolDays;
        if (outcome.ceiling > 0)
            pctOfCeiling.push_back(100.0 * static_cast<double>(outcome.pieces[0]) /
                                   static_cast<double>(outcome.ceiling));
        typesSmart += static_cast<long long>(outcome.types[0]);
        typesBase += static_cast<long long>(outcome.types[1]);

        if (config.verbose) {
            const Match& m = gm.match;
            int refuelsSmart = 0, refuelsBase = 0;
            for (const auto& a : m.teams[0].agents)
                refuelsSmart += a.type == VehicleType::Refuel ? 1 : 0;
            for (const auto& a : m.teams[1].agents)
                refuelsBase += a.type == VehicleType::Refuel ? 1 : 0;
            std::cout << "match " << game << ": " << m.grid.width << "x" << m.grid.height
                      << " spots=" << m.destinations.size() << " agents=" << gm.agents
                      << " refuels=" << refuelsSmart << "/" << refuelsBase
                      << " days=" << m.stepsPerDay.size() << " fuel=" << m.fuelCapacity
                      << " | planner pieces=" << outcome.pieces[0] << "/" << outcome.ceiling
                      << " (" << (outcome.ceiling ? 100 * outcome.pieces[0] / outcome.ceiling : 0)
                      << "%) types=" << outcome.types[0] << " daily=" << outcome.dailyTypes[0]
                      << " | baseline best pieces="
                      << *std::max_element(outcome.pieces.begin() + 1, outcome.pieces.end())
                      << " -> " << (outcome.winner == 0   ? "PLANNER"
                                    : outcome.winner == 1 ? "baseline"
                                                          : "draw")
                      << "\n";
        }
    }

    std::cout << "\n=== planner vs baseline: " << wins << " thang / " << losses << " thua / "
              << draws << " hoa (" << config.matches << " tran, seed " << config.seed << ")\n";
    std::cout << "tong phan udon:  planner " << piecesSmart << " | baseline tot nhat "
              << piecesBase << "\n";
    std::cout << "tong loai udon:  planner " << typesSmart << " | baseline " << typesBase << "\n";
    // THƯỚC CHÍNH: % trần điểm trung bình, kèm khoảng tin cậy 95%.
    //
    // Tỉ lệ thắng/thua so với baseline greedy VÔ NGHĨA: planner hơn nó ~7-30
    // lần nên vẫn ra "30/0" kể cả khi bot tụt 50%. Còn "% trần" thì tụt 5% là
    // thấy ngay, và đó đúng là đại lượng cần tối đa hoá (tiêu chí #1/#2 bão
    // hoà ở mọi trận thật, nên trận đấu quyết bằng TỔNG PHẦN).
    if (!pctOfCeiling.empty()) {
        double sum = 0.0;
        for (double x : pctOfCeiling) sum += x;
        const double mean = sum / static_cast<double>(pctOfCeiling.size());
        double var = 0.0;
        for (double x : pctOfCeiling) var += (x - mean) * (x - mean);
        const double sd = pctOfCeiling.size() > 1
                              ? std::sqrt(var / static_cast<double>(pctOfCeiling.size() - 1))
                              : 0.0;
        const double ci = 1.96 * sd / std::sqrt(static_cast<double>(pctOfCeiling.size()));
        std::cout << "%TRAN DIEM:      " << mean << "% +/- " << ci << " (95%CI, n="
                  << pctOfCeiling.size() << ", do lech chuan " << sd << ")\n";
    }
    if (totPatrolDays > 0) {
        std::cout << "XE KET XANG:     " << totStranded << "/" << totPatrolDays
                  << " luot (xe,ngay) = "
                  << (100.0 * static_cast<double>(totStranded) / static_cast<double>(totPatrolDays))
                  << "% ket thuc ngay voi xang < 10% binh\n";
    }
    return losses > wins ? 1 : 0;
}
