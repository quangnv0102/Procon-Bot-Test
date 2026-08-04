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
#include <cstdint>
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

struct ArenaConfig {
    int matches = 20;
    uint64_t seed = 2026;
    int budgetMs = 120;
    bool verbose = false;
    int only = -1;   // >= 0: chỉ đấu trận thứ N (các trận khác vẫn sinh để giữ nguyên rng)
    bool mirror = false;  // đội 1 cũng dùng planner (đấu gương soi độ ổn định)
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
    int width = randint(8, 20);
    int height = randint(8, 20);
    if (randint(0, 4) == 0) {  // thi thoảng thử bản đồ cỡ lớn nhất thể lệ cho phép
        width = randint(24, 32);
        height = randint(24, 32);
    }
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

    out.agents = randint(3, 8);
    int spotCount = std::min<int>(randint(6, 16), static_cast<int>(plains.size()) / 3);
    spotCount = std::max(spotCount, 1);
    int brands = std::min(spotCount, randint(3, 8));
    size_t cursor = 0;
    for (int s = 0; s < spotCount && cursor < plains.size(); ++s, ++cursor) {
        int brand = s < brands ? s : randint(0, brands - 1);  // mỗi loại có >= 1 điểm
        m.destinations.push_back(
            {hex::indexToOffset(plains[cursor], width), brand, randint(1, out.agents)});
    }
    for (int a = 0; a < out.agents && cursor < plains.size(); ++a, ++cursor)
        out.starts.push_back(hex::indexToOffset(plains[cursor], width));
    out.agents = static_cast<int>(out.starts.size());

    int days = randint(4, 10);
    for (int d = 0; d < days; ++d) m.stepsPerDay.push_back(randint(40, 120));
    m.fuelCapacity = randint(0, 3) == 0 ? randint(80, 160) : randint(15, 50);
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
                                                   m.stepsPerDay, m.fuelCapacity, budgetMs, 2,
                                                   m.busyThreshold, m.jamThreshold);
    if (mirror) {  // đấu gương: hai đội cùng cấu hình planner chọn
        TeamState a, b;
        for (int i = 0; i < gm.agents; ++i) {
            a.agents.push_back({i, smartKinds[i], gm.starts[i], 0});
            b.agents.push_back({i, smartKinds[i], gm.starts[i], 0});
        }
        m.teams = {a, b};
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

    TeamState smart, baseline;
    for (int i = 0; i < gm.agents; ++i) {
        smart.agents.push_back({i, smartKinds[i], gm.starts[i], 0});
        baseline.agents.push_back({i, neutralKinds[i], gm.starts[i], 0});
    }
    m.teams = {smart, baseline};
}

struct MatchOutcome {
    int winner = -1;
    std::array<long long, 2> pieces{};
    std::array<size_t, 2> types{};
    std::array<long long, 2> dailyTypes{};
};

MatchOutcome playMatch(GeneratedMatch& gm, const ArenaConfig& config) {
    Match& m = gm.match;
    hexplanner::PlannerOptions opts;
    opts.timeBudgetMs = config.budgetMs;

    for (size_t day = 0; day < m.stepsPerDay.size(); ++day) {
        m.startDay();

        auto plan = hexplanner::planTeamDay(m, 0, opts);
        if (!plan.valid) std::cout << "  [!] planner fallback: " << plan.note << "\n";
        for (size_t ai = 0; ai < plan.actions.size(); ++ai)
            m.queueActions(0, static_cast<int>(ai), plan.actions[ai]);

        if (config.mirror) {
            auto plan1 = hexplanner::planTeamDay(m, 1, opts);
            for (size_t ai = 0; ai < plan1.actions.size(); ++ai)
                m.queueActions(1, static_cast<int>(ai), plan1.actions[ai]);
        } else {
            auto assignments = hexstrategy::planDay(m, 1);
            for (auto& a : assignments)
                m.queueActions(1, a.agentIdx, hexstrategy::pathToActions(a.path));
        }

        m.executeDay();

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

    MatchOutcome outcome;
    outcome.winner = m.determineWinner();
    for (int t = 0; t < 2; ++t) {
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
        else {
            std::cout << "usage: arena [--matches N] [--seed S] [--budget-ms M] [--verbose] "
                         "[--only N] [--mirror] [--fuel-lambda X]\n";
            return 1;
        }
    }

    std::mt19937_64 rng(config.seed);
    int wins = 0, losses = 0, draws = 0;
    long long piecesSmart = 0, piecesBase = 0;
    long long typesSmart = 0, typesBase = 0;

    for (int game = 0; game < config.matches; ++game) {
        GeneratedMatch gm = generate(rng);
        if (config.only >= 0 && game != config.only) continue;
        setupTeams(gm, config.budgetMs, config.mirror);
        MatchOutcome outcome = playMatch(gm, config);

        wins += outcome.winner == 0 ? 1 : 0;
        losses += outcome.winner == 1 ? 1 : 0;
        draws += outcome.winner == -1 ? 1 : 0;
        piecesSmart += outcome.pieces[0];
        piecesBase += outcome.pieces[1];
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
                      << " | planner: types=" << outcome.types[0]
                      << " daily=" << outcome.dailyTypes[0] << " pieces=" << outcome.pieces[0]
                      << " | baseline: types=" << outcome.types[1]
                      << " daily=" << outcome.dailyTypes[1] << " pieces=" << outcome.pieces[1]
                      << " -> " << (outcome.winner == 0   ? "PLANNER"
                                    : outcome.winner == 1 ? "baseline"
                                                          : "draw")
                      << "\n";
        }
    }

    std::cout << "\n=== planner vs baseline: " << wins << " thang / " << losses << " thua / "
              << draws << " hoa (" << config.matches << " tran, seed " << config.seed << ")\n";
    std::cout << "tong phan udon:  planner " << piecesSmart << " | baseline " << piecesBase << "\n";
    std::cout << "tong loai udon:  planner " << typesSmart << " | baseline " << typesBase << "\n";
    return losses > wins ? 1 : 0;
}
