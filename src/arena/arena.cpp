// Arena: đấu planner với baseline trên bản đồ sinh ngẫu nhiên đúng thể lệ, nhiều seed, đa luồng.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <tuple>
#include <thread>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "plan/planner.hpp"
#include "plan/strategy.hpp"

using hex::Offset;
using namespace hexsim;
using namespace hexpath;

namespace {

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

GeneratedMatch generate(std::mt19937_64& rng) {
    auto randint = [&](int lo, int hi) {
        return static_cast<int>(std::uniform_int_distribution<int>(lo, hi)(rng));
    };

    GeneratedMatch out;
    Match& m = out.match;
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
    const int minStep = width + height;
    const int maxStep = std::min(200, 4 * (width + height));
    const int stepsPerDay = randint(minStep, maxStep);
    for (int d = 0; d < days; ++d) m.stepsPerDay.push_back(stepsPerDay);
    m.fuelCapacity = stepsPerDay * randint(1, 3);
    m.busyThreshold = randint(4, 10);
    m.jamThreshold = m.busyThreshold + randint(4, 8);
    return out;
}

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
    long long strandedDays = 0;
    long long patrolDays = 0;
};

MatchOutcome playMatch(GeneratedMatch& gm, const ArenaConfig& config) {
    MatchOutcome outcome;
    Match& m = gm.match;
    // Cùng cấu hình với client: tham số suy theo quy mô trận, hai bản nộp mỗi ngày.
    int patrolCount = 0;
    for (const auto& a : m.teams[0].agents) patrolCount += a.type == VehicleType::Patrol ? 1 : 0;
    hexplanner::PlannerOptions opts =
        hexplanner::deriveOptions(m.grid, m.stepsPerDay, m.fuelCapacity, patrolCount);
    opts.timeBudgetMs = config.budgetMs;
    auto planTwoStage = [&](int team) {
        hexplanner::PlannerOptions quickOpts = opts;
        quickOpts.timeBudgetMs = std::max(20, std::min(200, config.budgetMs));
        const auto t0 = std::chrono::steady_clock::now();
        hexplanner::DayIncumbent moc;
        auto quick = hexplanner::planTeamDay(m, team, quickOpts, nullptr, &moc);
        const int daTieu = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                std::chrono::steady_clock::now() - t0).count());
        const int conLai = config.budgetMs - daTieu;
        if (conLai <= 50) return quick;
        hexplanner::PlannerOptions finalOpts = opts;
        finalOpts.timeBudgetMs = conLai;
        auto cuoi = hexplanner::planTeamDay(m, team, finalOpts, &moc);
        auto rank = [](const hexplanner::DayPlan& p) {
            return std::make_tuple(p.valid ? 1 : 0, p.plannedNewMatchBrands, p.plannedDailyBrands,
                                   p.plannedPieces);
        };
        return rank(cuoi) >= rank(quick) ? cuoi : quick;
    };

    for (size_t day = 0; day < m.stepsPerDay.size(); ++day) {
        m.startDay();

        auto plan = planTwoStage(0);
        if (!plan.valid) std::cout << "  [!] planner fallback: " << plan.note << "\n";
        for (size_t ai = 0; ai < plan.actions.size(); ++ai)
            m.queueActions(0, static_cast<int>(ai), plan.actions[ai]);

        for (int t = 1; t < kTeams; ++t) {
            if (config.mirror) {
                auto planT = planTwoStage(t);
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
        losses += outcome.winner >= 1 ? 1 : 0;  // đội đối thủ nào thắng cũng là thua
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
