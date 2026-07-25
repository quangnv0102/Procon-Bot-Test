#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "hex_grid.hpp"
#include "pathfinding.hpp"
#include "simulator.hpp"

// Tầng chiến thuật "mạnh" thay thế baseline greedy trong strategy.hpp. Bám sát
// thứ tự tiêu chí thắng của thể lệ (mục 9): loại udon mới cả trận >> loại mới
// trong ngày >> tổng phần >> (giữ sức cho ngày sau). Khác biệt chính so với
// baseline:
//
//   1. Lộ trình NHIỀU chặng mỗi xe mỗi ngày (beam search trên chuỗi điểm đến),
//      thay vì mỗi xe 1 điểm/ngày.
//   2. Tìm đường "Pareto theo tài nguyên": trạng thái (ô, nhiên liệu) — giữ
//      nhiều phương án (nhanh-nhưng-tốn-xăng / chậm-nhưng-tiết-kiệm) thay vì
//      một đường ngắn nhất duy nhất.
//   3. Xe tiếp nhiên liệu chủ động di chuyển tới "điểm hẹn" (1-median có trọng
//      số theo kho udon + cứu xe kẹt), trở thành hub nạp đầy cho xe tuần tra.
//      Mô hình nạp bám đúng semantics simulator/thể lệ: cùng ô >= 1 bước mới
//      được nạp, nên hub chỉ được coi là active theo CỬA SỔ THỜI GIAN (từ lúc
//      xe tiếp liệu thực sự đến nơi) — tránh lập kế hoạch "nạp ké" ảo.
//   4. Nhiều lượt lập kế hoạch (xoay vòng thứ tự ưu tiên các xe — LNS rút gọn)
//      rồi chọn nghiệm toàn đội tốt nhất theo tiêu chí mục 9.
//   5. Ngày thường giữ "sàn nhiên liệu" cho ngày sau; ngày cuối dốc toàn lực.
//   6. Tự đề xuất phân loại tác nhân đầu trận (bao nhiêu xe tiếp liệu) dựa
//      trên tổng bước cả trận và dung lượng bình.
//
// Giới hạn: theo dõi điểm đã ghé bằng bitmask 64 bit — bản đồ có > 64 điểm đến
// thì chỉ 64 điểm đầu được xét (thể lệ thực tế: số điểm cỡ vài chục là nhiều).
namespace hexplanner {

constexpr int kInf = std::numeric_limits<int>::max() / 4;

struct PlannerOptions {
    int beamWidth = 96;    // số node giữ lại mỗi tầng beam
    int pathBranch = 3;    // số phương án Pareto mỗi cặp (xuất phát, đích)
    int maxLegs = 12;      // số chặng tối đa của một lộ trình trong ngày
    int timeBudgetMs = 200;  // ngân sách thời gian lập kế hoạch mỗi ngày
    int maxPasses = 0;     // 0 = bằng số xe tuần tra (mỗi xe được dẫn đầu 1 lượt)
};

// Hub nạp nhiên liệu: ô mà một xe tiếp liệu sẽ đậu, active từ bước `from` (đã
// tính thời gian nó di chuyển tới nơi) cho tới hết ngày.
struct HubWindow {
    int cell = -1;
    int from = 0;
};

struct DayPlan {
    std::vector<std::vector<hexsim::Action>> actions;  // theo index agent trong đội
    long long plannedPieces = 0;
    int plannedNewMatchBrands = 0;
    int plannedDailyBrands = 0;
    int readyPatrols = 0;
    bool valid = true;
    std::string note;
};

namespace detail {

using Score = std::array<long long, 6>;

// Thước đo toàn đội DUY NHẤT, đúng thứ tự tiêu chí mục 9 (mọi nơi — pass,
// recombine, bound — phải chấm cùng một thước để so sánh có nghĩa).
inline Score composeScore(long long newMatch, long long newDaily, long long pieces,
                          long long ready, long long fuel, bool lastDay, bool protectFuture) {
    if (lastDay) return {newMatch, newDaily, pieces, fuel, 0, 0};
    if (protectFuture) return {newMatch, newDaily, ready, pieces, fuel, 0};
    return {newMatch, newDaily, pieces, ready, fuel, 0};
}

inline hexsim::Action makeMove(int cell, int width) {
    return {hexsim::ActionType::Move, hex::indexToOffset(cell, width), 0};
}

inline hexsim::Action makeWait(int steps) {
    return {hexsim::ActionType::Wait, {}, steps};
}

// Một phương án di chuyển tới đích: dãy ô ĐẾN (mỗi phần tử một lệnh Move),
// tổng số bước tiêu thụ và nhiên liệu còn lại khi tới nơi.
struct PathOption {
    std::vector<int> cells;
    int steps = 0;
    int endFuel = 0;
};

// Bộ tìm đường Pareto (ô, nhiên liệu) dùng chung cho cả ngày, có cache theo
// (ô xuất phát, nhiên liệu xuất phát, tập hub đang active).
class ParetoRouter {
public:
    ParetoRouter(const hexsim::Match& match, std::vector<HubWindow> hubs)
        : match_(match), hubs_(std::move(hubs)) {
        const auto& g = match_.grid;
        const int n = g.width * g.height;
        neighbors_.resize(n);
        for (int i = 0; i < n; ++i) {
            for (const auto& o : hex::neighbors(hex::indexToOffset(i, g.width), g.width, g.height))
                neighbors_[i].push_back(hex::offsetToIndex(o, g.width));
        }
        hubBits_.assign(n, 0);
        for (size_t h = 0; h < hubs_.size() && h < 8; ++h)
            if (hubs_[h].cell >= 0) hubBits_[hubs_[h].cell] |= static_cast<uint8_t>(1u << h);
        targets_.clear();
        for (const auto& d : match_.destinations) targets_.push_back(hex::offsetToIndex(d.pos, g.width));
        for (const auto& h : hubs_)
            if (h.cell >= 0) targets_.push_back(h.cell);
        std::sort(targets_.begin(), targets_.end());
        targets_.erase(std::unique(targets_.begin(), targets_.end()), targets_.end());
    }

    // Bitmask hub đã active tại thời điểm t0 (bắt đầu một chặng). Conservative:
    // hub chưa tới nơi (from > t0) không được dùng trong chặng này — beam sẽ
    // tự dùng nó ở chặng sau khi t0 đã vượt from.
    uint8_t activeMask(int t0) const {
        uint8_t mask = 0;
        for (size_t h = 0; h < hubs_.size() && h < 8; ++h)
            if (hubs_[h].cell >= 0 && hubs_[h].from <= t0) mask |= static_cast<uint8_t>(1u << h);
        return mask;
    }

    // Các phương án Pareto từ (fromCell, fuel) tới target, đường không dài quá
    // maxSteps. isPatrol=false (xe tiếp liệu): không ràng buộc nhiên liệu.
    //
    // LƯU Ý HIỆU NĂNG: cache bên dưới khoá theo (fromCell, fuel, mask, isPatrol)
    // — KHÔNG có maxSteps. Nếu gọi cùng khoá với maxSteps NHỎ HƠN lần tính gốc,
    // vẫn AN TOÀN (nơi gọi luôn tự lọc lại theo "node.t + option.steps quá ngân
    // sách còn lại của chính nó" — xem beamSearchPatrol/finalizeNode). Vì vậy
    // nơi gọi nên truyền maxSteps CỐ ĐỊNH (trọn ngân sách ngày) thay vì "ngân
    // sách còn lại tại node hiện tại" — cùng (ô, xăng, mask) sẽ luôn trúng
    // cache dù được hỏi ở độ sâu/thời điểm khác nhau trong beam, thay vì tính
    // lại Dijkstra (hàng trăm nghìn trạng thái ô*mức-nhiên-liệu) mỗi lần thấy
    // ngân sách còn lại khác đi dù chỉ 1 bước. Đo thật: đây là nút thắt hiệu
    // năng chính tìm được ở m-0319/m-0321 (BTC, 2026-07-24) sau khi loại trừ
    // beam width, protectFuture, số xe tiếp liệu, độ chặt B&B, số lượt xoay
    // vòng — none trong số đó là nguyên nhân; ngân sách 8000ms (không an toàn
    // thực tế) vẫn cho thêm ~12% phần so với 4000ms, chứng tỏ bị giới hạn bởi
    // tốc độ tính toán thô, không phải cấu trúc thuật toán.
    const std::vector<PathOption>& routes(int fromCell, int fuel, uint8_t mask, int target,
                                          int maxSteps, bool isPatrol = true) {
        auto& perTarget = ensureComputed(fromCell, fuel, mask, maxSteps, isPatrol);
        static const std::vector<PathOption> kEmpty;
        auto it = perTarget.find(target);
        return it == perTarget.end() ? kEmpty : it->second;
    }

    const std::vector<HubWindow>& hubs() const { return hubs_; }
    bool isHubCell(int cell, uint8_t mask) const {
        return cell >= 0 && (hubBits_[cell] & mask) != 0;
    }

private:
    using Key = std::tuple<int, int, uint8_t, bool>;

    std::map<int, std::vector<PathOption>>& ensureComputed(int fromCell, int fuel, uint8_t mask,
                                                           int maxSteps, bool isPatrol) {
        Key key{fromCell, fuel, mask, isPatrol};
        auto found = cache_.find(key);
        if (found != cache_.end()) return found->second;
        auto& result = cache_[key];
        runDijkstra(fromCell, fuel, mask, maxSteps, isPatrol, result);
        return result;
    }

    hexpath::MoveCost costAt(int cell) const {
        return hexpath::moveCostOf(match_.grid.cells[cell]);
    }

    // Dijkstra trên trạng thái (ô, nhiên liệu); dist = tổng bước. Nạp nhiên
    // liệu mô phỏng đúng phase-3 của simulator:
    //  - Đến (hoặc đang đứng ở) ô hub active -> cạnh chi phí 0 nâng fuel lên F.
    //  - Rời ô hub bằng lệnh >= 2 bước: xe còn đứng ở ô nguồn >= 1 checkpoint
    //    cuối bước -> tới đích với bình ĐẦY (vẫn phải đủ fuel lúc ra lệnh).
    void runDijkstra(int start, int startFuel, uint8_t mask, int maxSteps, bool isPatrol,
                     std::map<int, std::vector<PathOption>>& out) {
        const auto& g = match_.grid;
        const int n = g.width * g.height;
        const int fuelCap = std::max(0, match_.fuelCapacity);
        // Khi KHÔNG hub nào active cho lượt gọi này (mask==0 — luôn đúng nếu cả
        // đội không có xe tiếp liệu, hoặc chưa xe nào tới điểm hẹn), điều kiện
        // "nạp tại hub" dưới đây (hubBits_[cell] & mask) không bao giờ đúng —
        // nhiên liệu CHỈ GIẢM, không bao giờ vượt quá mức hiện có. Không gian
        // trạng thái vì vậy không cần vượt quá startFuel — AN TOÀN TUYỆT ĐỐI,
        // không mất trạng thái nào (mọi mức trên startFuel chưa từng đạt tới
        // được khi mask=0). Đo thật: đây là nút thắt tốc độ chính ở các trận
        // không dùng xe tiếp liệu (m-0319, BTC 2026-07-24: fuelCap=400 nhưng
        // xe tiêu hao dần qua các ngày, effectiveFuelCap co lại tương ứng).
        const int effectiveFuelCap =
            (isPatrol && mask == 0) ? std::min(fuelCap, std::max(0, startFuel)) : fuelCap;
        const int fuelStates = isPatrol ? effectiveFuelCap + 1 : 1;
        auto stateOf = [&](int cell, int f) { return cell * fuelStates + (isPatrol ? f : 0); };

        std::vector<int> dist(static_cast<size_t>(n) * fuelStates, kInf);
        std::vector<int> parent(static_cast<size_t>(n) * fuelStates, -1);
        using QItem = std::pair<int, int>;
        std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;

        int f0 = isPatrol ? std::clamp(startFuel, 0, effectiveFuelCap) : 0;
        int s0 = stateOf(start, f0);
        dist[s0] = 0;
        pq.push({0, s0});
        while (!pq.empty()) {
            auto [d, s] = pq.top();
            pq.pop();
            if (d != dist[s]) continue;
            int cell = s / fuelStates;
            int fuel = isPatrol ? s % fuelStates : 0;

            // Nạp tại chỗ ở hub active (cạnh chi phí 0).
            if (isPatrol && (hubBits_[cell] & mask) && fuel < effectiveFuelCap) {
                int rs = stateOf(cell, effectiveFuelCap);
                if (d < dist[rs]) {
                    dist[rs] = d;
                    parent[rs] = s;
                    pq.push({d, rs});
                }
            }

            hexpath::MoveCost mc = costAt(cell);
            if (!mc.passable) continue;
            int fuelNeed = isPatrol ? mc.fuel : 0;
            if (isPatrol && fuel < fuelNeed) continue;
            int d2 = d + mc.steps;
            if (d2 > maxSteps) continue;
            bool refillOnDeparture =
                isPatrol && mc.steps >= 2 && (hubBits_[cell] & mask) != 0;
            for (int next : neighbors_[cell]) {
                if (!costAt(next).passable) continue;
                int f2 = !isPatrol ? 0 : (refillOnDeparture ? effectiveFuelCap : fuel - fuelNeed);
                int s2 = stateOf(next, f2);
                if (d2 < dist[s2]) {
                    dist[s2] = d2;
                    parent[s2] = s;
                    pq.push({d2, s2});
                }
            }
        }

        for (int target : targets_) {
            std::vector<PathOption>& options = out[target];
            if (target == start) {
                addCycleOption(start, f0, mask, maxSteps, isPatrol, options);
                continue;
            }
            // Gom nhãn (steps, fuel còn) đạt được tại target, lọc Pareto.
            std::vector<std::pair<int, int>> labels;  // (steps, fuel)
            for (int f = 0; f < fuelStates; ++f) {
                int s = stateOf(target, f);
                if (dist[s] < kInf) labels.push_back({dist[s], isPatrol ? f : 0});
            }
            auto all = labels;
            labels.erase(std::remove_if(labels.begin(), labels.end(),
                                        [&](const auto& lab) {
                                            return std::any_of(all.begin(), all.end(), [&](const auto& o) {
                                                return o.first <= lab.first && o.second >= lab.second &&
                                                       (o.first < lab.first || o.second > lab.second);
                                            });
                                        }),
                         labels.end());
            std::sort(labels.begin(), labels.end());
            if (static_cast<int>(labels.size()) > kMaxBranch) {
                // Giữ nhanh nhất, tiết kiệm nhất và một nhãn giữa.
                std::vector<std::pair<int, int>> picked{labels.front(), labels[labels.size() / 2],
                                                        labels.back()};
                labels = std::move(picked);
            }
            for (auto [steps, fuelLeft] : labels) {
                PathOption option;
                option.steps = steps;
                option.endFuel = fuelLeft;
                int s = stateOf(target, fuelLeft);
                while (s != s0 && s >= 0) {
                    int p = parent[s];
                    if (p >= 0 && p / fuelStates != s / fuelStates) option.cells.push_back(s / fuelStates);
                    s = p;
                }
                std::reverse(option.cells.begin(), option.cells.end());
                options.push_back(std::move(option));
            }
        }
    }

    // Phương án "ra rồi quay lại" khi đích trùng ô đang đứng: cần thiết vì thu
    // udon chỉ kích hoạt khi HOÀN THÀNH một lệnh di chuyển vào ô điểm đến (xe
    // mở màn ngày ngay trên điểm sẽ không tự thu — mục 5/6 chỉ tính "đến điểm").
    void addCycleOption(int start, int f0, uint8_t mask, int maxSteps, bool isPatrol,
                        std::vector<PathOption>& options) {
        hexpath::MoveCost mcStart = costAt(start);
        if (!mcStart.passable) return;
        int best = -1, bestSteps = kInf, bestFuel = -1;
        for (int v : neighbors_[start]) {
            hexpath::MoveCost mcV = costAt(v);
            if (!mcV.passable) continue;
            int steps = mcStart.steps + mcV.steps;
            if (steps > maxSteps || steps >= bestSteps) continue;
            int fuel = f0;
            if (isPatrol) {
                const int cap = match_.fuelCapacity;
                bool hubStart = (hubBits_[start] & mask) != 0;
                bool hubV = (hubBits_[v] & mask) != 0;
                if (fuel < mcStart.fuel) continue;
                fuel = (hubStart && mcStart.steps >= 2) ? cap : fuel - mcStart.fuel;
                if (hubV) fuel = cap;
                if (fuel < mcV.fuel) continue;
                fuel = (hubV && mcV.steps >= 2) ? cap : fuel - mcV.fuel;
                if (hubStart) fuel = cap;  // quay về hub -> nạp ngay cuối bước đến
            }
            best = v;
            bestSteps = steps;
            bestFuel = fuel;
        }
        if (best < 0) return;
        PathOption option;
        option.cells = {best, start};
        option.steps = bestSteps;
        option.endFuel = isPatrol ? bestFuel : 0;
        options.push_back(std::move(option));
    }

    static constexpr int kMaxBranch = 3;
    const hexsim::Match& match_;
    std::vector<HubWindow> hubs_;
    std::vector<std::vector<int>> neighbors_;
    std::vector<uint8_t> hubBits_;
    std::vector<int> targets_;
    std::map<Key, std::map<int, std::vector<PathOption>>> cache_;
};

// Dijkstra thuần theo bước (cho xe tiếp liệu / chọn điểm hẹn / dự đoán mai).
struct StepField {
    std::vector<int> dist;
    std::vector<int> parent;
};

inline StepField stepDijkstra(const hexpath::Grid& g, int start, int maxSteps) {
    const int n = g.width * g.height;
    StepField field{std::vector<int>(n, kInf), std::vector<int>(n, -1)};
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    field.dist[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != field.dist[cell]) continue;
        hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
        if (!mc.passable || d + mc.steps > maxSteps) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int next = hex::offsetToIndex(no, g.width);
            if (!hexpath::moveCostOf(g.cells[next]).passable) continue;
            int d2 = d + mc.steps;
            if (d2 < field.dist[next]) {
                field.dist[next] = d2;
                field.parent[next] = cell;
                pq.push({d2, next});
            }
        }
    }
    return field;
}

inline std::vector<int> reconstructCells(const StepField& field, int target) {
    std::vector<int> cells;
    for (int cur = target; cur >= 0 && field.parent[cur] >= 0; cur = field.parent[cur])
        cells.push_back(cur);
    std::reverse(cells.begin(), cells.end());
    return cells;
}

// Dijkstra tối thiểu hoá NHIÊN LIỆU (không hub) — dùng để biết một xe tuần tra
// với lượng xăng hiện tại có tự lực tới được ô nào.
inline std::vector<int> minFuelDijkstra(const hexsim::Match& match, int start) {
    const auto& g = match.grid;
    const int n = g.width * g.height;
    std::vector<int> dist(n, kInf);
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    dist[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != dist[cell]) continue;
        hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
        if (!mc.passable) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int next = hex::offsetToIndex(no, g.width);
            if (!hexpath::moveCostOf(g.cells[next]).passable) continue;
            if (d + mc.fuel < dist[next]) {
                dist[next] = d + mc.fuel;
                pq.push({dist[next], next});
            }
        }
    }
    return dist;
}

// Dự đoán trạng thái đường NGÀY MAI theo đúng công thức mục 4 của thể lệ:
//   lưu lượng(D+1) = (tải(D-1) + tải(D)) / số đội, so với ngưỡng đông đúc/ùn tắc
// (riêng D+1 là Ngày 2 thì chỉ tính tải Ngày 1 — công thức tự thoả vì chưa có D-1).
// Ta biết CHÍNH XÁC tải quá khứ trong loadHistory và tải mình sắp tạo hôm nay
// (từ kế hoạch đã chốt: mỗi lệnh Move cộng số bước vào Ô NGUỒN, mỗi Wait cộng
// vào ô đứng — đúng cách simulator/thể lệ đếm "số bước dừng lại"). Tải hôm nay
// của đối thủ không quan sát được -> ước lượng đối xứng: đội trung bình tạo tải
// như mình, tức flow ≈ tải_quá_khứ/số_đội + tải_kế_hoạch_của_mình.
inline hexpath::Grid predictTomorrowGrid(
    const hexsim::Match& match,
    const std::vector<std::pair<int, const std::vector<hexsim::Action>*>>& agentPlans) {
    hexpath::Grid g = match.grid;
    const int n = g.width * g.height;
    std::vector<long long> planned(n, 0);
    for (const auto& [startCell, actions] : agentPlans) {
        int cell = startCell;
        for (const auto& action : *actions) {
            if (action.type == hexsim::ActionType::Wait) {
                planned[cell] += action.waitSteps;
            } else {
                planned[cell] += hexpath::moveCostOf(g.cells[cell]).steps;
                cell = hex::offsetToIndex(action.target, g.width);
            }
        }
    }
    const int teams = std::max<int>(1, static_cast<int>(match.teams.size()));
    const int day = match.currentDay;
    for (int i = 0; i < n; ++i) {
        if (g.cells[i].terrain != hexpath::Terrain::Road) continue;
        double flow = static_cast<double>(planned[i]);
        if (day >= 1 && day - 1 < static_cast<int>(match.loadHistory.size()))
            flow += static_cast<double>(match.loadHistory[day - 1][i]) / teams;
        g.cells[i].roadState = flow >= match.jamThreshold    ? hexpath::RoadState::Jammed
                               : flow >= match.busyThreshold ? hexpath::RoadState::Busy
                                                             : hexpath::RoadState::Clear;
    }
    return g;
}

// ---- Beam search lộ trình nhiều chặng cho một xe tuần tra ----

struct RouteResult {
    std::vector<hexsim::Action> actions;
    std::vector<int> collected;  // index điểm đến, theo thứ tự thu
    std::set<int> brands;
    int pieces = 0;
    int endCell = -1;
    int endFuel = 0;
    int usedSteps = 0;
    bool ready = false;
    Score score{};
};

struct BeamContext {
    const hexsim::Match& match;
    ParetoRouter& router;
    const std::vector<int>& spotCell;   // cell index của mỗi điểm đến
    const std::vector<int>& spotAt;     // cell -> index điểm đến (-1 nếu không)
    const std::set<int>& everBrands;    // đã thu cả trận + đã lên kế hoạch hôm nay
    const std::set<int>& todayBrands;   // đã thu/lên kế hoạch hôm nay
    int budgetSteps;
    int fuelFloor;
    bool lastDay;
    bool protectFuture;
    std::chrono::steady_clock::time_point deadline;
};

struct BeamNode {
    int cell, fuel, t;
    uint64_t visited = 0;
    std::vector<int> collected;
    std::set<int> routeBrands;
    std::vector<hexsim::Action> actions;
    int newMatch = 0, newDaily = 0, pieces = 0;

    Score beamScore() const {
        return {newMatch, newDaily, pieces, fuel, -t, 0};
    }
};

inline void collectAlongPath(const BeamContext& ctx, const std::vector<int>& ledger,
                             BeamNode& node, const PathOption& option) {
    for (int cell : option.cells) {
        node.actions.push_back(makeMove(cell, ctx.match.grid.width));
        int spot = ctx.spotAt[cell];
        if (spot < 0 || spot >= 64) continue;
        if (node.visited >> spot & 1) continue;
        if (ledger[spot] <= 0) continue;
        node.visited |= 1ull << spot;
        node.collected.push_back(spot);
        ++node.pieces;
        int brand = ctx.match.destinations[spot].franchiseId;
        if (!node.routeBrands.count(brand)) {
            if (!ctx.everBrands.count(brand)) ++node.newMatch;
            if (!ctx.todayBrands.count(brand)) ++node.newDaily;
            node.routeBrands.insert(brand);
        }
    }
    node.cell = option.cells.empty() ? node.cell : option.cells.back();
    node.fuel = option.endFuel;
    node.t += option.steps;
}

inline Score routeScore(const BeamContext& ctx, int newMatch, int newDaily, int pieces, bool ready,
                        int fuel, int t) {
    if (ctx.lastDay) return {newMatch, newDaily, pieces, -t, 0, 0};
    if (ctx.protectFuture) return {newMatch, newDaily, ready ? 1 : 0, pieces, fuel, -t};
    return {newMatch, newDaily, pieces, ready ? 1 : 0, fuel, -t};
}

// Đánh giá một node như một lộ trình hoàn chỉnh: hoặc dừng tại chỗ, hoặc (nếu
// nhiên liệu dưới sàn) nối thêm chặng quay về hub để được nạp đầy cho ngày sau.
inline RouteResult finalizeNode(const BeamContext& ctx, const std::vector<int>& ledger,
                                const BeamNode& node) {
    uint8_t mask = ctx.router.activeMask(node.t);
    bool atHub = ctx.router.isHubCell(node.cell, mask);
    bool readyHere = atHub || node.fuel >= ctx.fuelFloor;
    RouteResult best;
    best.actions = node.actions;
    best.collected = node.collected;
    best.brands = node.routeBrands;
    best.pieces = node.pieces;
    best.endCell = node.cell;
    best.endFuel = atHub ? ctx.match.fuelCapacity : node.fuel;
    best.usedSteps = node.t;
    best.ready = readyHere;
    best.score = routeScore(ctx, node.newMatch, node.newDaily, node.pieces, readyHere, best.endFuel,
                            node.t);

    if (!ctx.lastDay && !readyHere) {
        // Thử chặng "về hub": chọn phương án ít bước nhất tới một hub active.
        for (const auto& hub : ctx.router.hubs()) {
            if (hub.cell < 0 || hub.from > node.t) continue;
            for (const auto& option :
                 ctx.router.routes(node.cell, node.fuel, mask, hub.cell, ctx.budgetSteps)) {
                if (node.t + option.steps > ctx.budgetSteps) continue;
                BeamNode extended = node;
                collectAlongPath(ctx, ledger, extended, option);  // đường về vẫn thu ké được
                RouteResult candidate;
                candidate.actions = extended.actions;
                candidate.collected = extended.collected;
                candidate.brands = extended.routeBrands;
                candidate.pieces = extended.pieces;
                candidate.endCell = extended.cell;
                candidate.endFuel = ctx.match.fuelCapacity;  // kết thúc tại hub -> nạp đầy
                candidate.usedSteps = extended.t;
                candidate.ready = true;
                candidate.score = routeScore(ctx, extended.newMatch, extended.newDaily,
                                             extended.pieces, true, candidate.endFuel, extended.t);
                if (candidate.score > best.score) best = candidate;
            }
        }
    }
    return best;
}

inline RouteResult rolloutNode(const BeamContext& ctx, const std::vector<int>& ledger, BeamNode node) {
    const size_t spotCount = std::min<size_t>(ctx.spotCell.size(), 64);
    
    auto stepToNext = [&](bool onlyNewBrand) -> bool {
        if (std::chrono::steady_clock::now() >= ctx.deadline) return false;
        uint8_t mask = ctx.router.activeMask(node.t);
        int bestSpot = -1;
        double bestSteps = kInf;
        const PathOption* bestOpt = nullptr;
        
        for (size_t s = 0; s < spotCount; ++s) {
            if (node.visited >> s & 1) continue;
            if (ledger[s] <= 0) continue;
            int brand = ctx.match.destinations[s].franchiseId;
            if (onlyNewBrand && (ctx.todayBrands.count(brand) || node.routeBrands.count(brand))) continue;

            const auto& options = ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[s], ctx.budgetSteps);
            if (!options.empty()) {
                const auto& opt = options.front();
                double score = opt.steps - ledger[s] * 2.0;
                if (node.t + opt.steps <= ctx.budgetSteps && score < bestSteps) {
                    bestSteps = score;
                    bestSpot = static_cast<int>(s);
                    bestOpt = &opt;
                }
            }
        }
        
        if (bestSpot >= 0 && bestOpt) {
            collectAlongPath(ctx, ledger, node, *bestOpt);
            return true;
        }
        return false;
    };

    auto tryRefill = [&]() -> bool {
        if (std::chrono::steady_clock::now() >= ctx.deadline) return false;
        uint8_t mask = ctx.router.activeMask(node.t);
        int bestHubWait = -1;
        for (const auto& hub : ctx.router.hubs()) {
            if (hub.cell < 0 || hub.from > ctx.budgetSteps) continue;
            for (const auto& option : ctx.router.routes(node.cell, node.fuel, mask, hub.cell, ctx.budgetSteps)) {
                int arrive = node.t + option.steps;
                int refillAt = std::max(arrive, hub.from);
                if (refillAt <= ctx.budgetSteps) {
                    if (bestHubWait < 0 || refillAt - node.t < bestHubWait) {
                        bestHubWait = refillAt - node.t;
                        BeamNode temp = node;
                        collectAlongPath(ctx, ledger, temp, option);
                        if (refillAt > arrive) {
                            temp.actions.push_back(makeWait(refillAt - arrive));
                            temp.t = refillAt;
                        }
                        node = temp;
                    }
                    break;
                }
            }
        }
        if (bestHubWait > 0) {
            node.fuel = ctx.match.fuelCapacity;
            return true;
        }
        return false;
    };

    while (true) {
        if (stepToNext(true)) continue;
        if (stepToNext(false)) continue;
        if (node.fuel < ctx.match.fuelCapacity) {
            if (tryRefill()) continue;
        }
        break;
    }
    return finalizeNode(ctx, ledger, node);
}

inline RouteResult harvestTour(const BeamContext& ctx, const hexsim::AgentState& agent,
                               const std::vector<int>& ledger, const PlannerOptions& opts) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    node.visited = 0;
    node.newMatch = 0;
    node.newDaily = 0;
    node.pieces = 0;

    return rolloutNode(ctx, ledger, node);
}

inline RouteResult beamSearchPatrol(const BeamContext& ctx, const hexsim::AgentState& agent,
                                    const std::vector<int>& ledger, const PlannerOptions& opts) {
    BeamNode root;
    root.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    root.fuel = agent.fuel;
    root.t = 0;

    RouteResult best = finalizeNode(ctx, ledger, root);
    std::vector<BeamNode> frontier{root};
    const size_t spotCount = std::min<size_t>(ctx.spotCell.size(), 64);

    for (int depth = 0; !frontier.empty(); ++depth) {
        if (std::chrono::steady_clock::now() >= ctx.deadline) break;
        std::vector<BeamNode> children;
        for (const auto& node : frontier) {
            // Kiểm tra deadline theo TỪNG NODE, không chỉ đầu mỗi tầng: một tầng
            // với beam gần đầy (tới 96 node) có thể cần hàng chục lần Dijkstra
            // (cache-miss, trạng thái ô*mức-nhiên-liệu tới hàng trăm nghìn) —
            // đủ để MỘT tầng một mình vượt xa phần thời gian được chia, "ăn"
            // luôn phần của các xe xử lý sau trong cùng lượt. Bug thật đo được
            // ở m-0314 (BTC, 2026-07-24, fuel=400/1024 ô): agent dẫn đầu được
            // chia 117ms nhưng chạy thật 1398ms — gấp ~12 lần — khiến 6/7 xe
            // sau đó nhận deadline đã trôi qua, đứng yên cả ngày dù còn 15 điểm
            // udon chưa ai ghé. Ngắt giữa tầng thay vì chỉ đầu tầng giữ cho việc
            // chia thời gian công bằng có tác dụng THẬT, không chỉ trên giấy.
            if (std::chrono::steady_clock::now() >= ctx.deadline) break;
            uint8_t mask = ctx.router.activeMask(node.t);
            for (size_t s = 0; s < spotCount; ++s) {
                if (node.visited >> s & 1) continue;
                if (ledger[s] <= 0) continue;
                const auto& options = ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[s],
                                                        ctx.budgetSteps);
                int branch = 0;
                for (const auto& option : options) {
                    if (node.t + option.steps > ctx.budgetSteps) continue;
                    if (++branch > opts.pathBranch) break;
                    BeamNode child = node;
                    collectAlongPath(ctx, ledger, child, option);
                    children.push_back(std::move(child));
                }
            }
            // Chặng trung gian "ghé hub nạp đầy" — cần thiết khi điểm kế tiếp
            // ngoài tầm bình xăng hiện tại. Với hub chưa active (xe tiếp liệu
            // đang trên đường tới), cho phép ĐẾN TRƯỚC RỒI ĐỢI: nạp xảy ra ở
            // cuối bước max(lúc mình đến, lúc hub đến) — đúng semantics
            // "cùng ô >= 1 bước" của thể lệ/simulator.
            if (node.fuel < ctx.match.fuelCapacity) {
                for (const auto& hub : ctx.router.hubs()) {
                    if (hub.cell < 0) continue;
                    if (node.cell == hub.cell) {
                        // Đứng sẵn tại điểm hẹn nhưng xe tiếp liệu chưa tới:
                        // đợi tại chỗ tới lúc nó đến là được nạp.
                        if (hub.from > node.t && hub.from <= ctx.budgetSteps) {
                            BeamNode child = node;
                            child.actions.push_back(makeWait(hub.from - node.t));
                            child.t = hub.from;
                            child.fuel = ctx.match.fuelCapacity;
                            children.push_back(std::move(child));
                        }
                        continue;
                    }
                    for (const auto& option : ctx.router.routes(node.cell, node.fuel, mask, hub.cell,
                                                                ctx.budgetSteps)) {
                        int arrive = node.t + option.steps;
                        int refillAt = std::max(arrive, hub.from);
                        if (refillAt > ctx.budgetSteps) continue;
                        BeamNode child = node;
                        collectAlongPath(ctx, ledger, child, option);  // dọc đường vẫn thu ké
                        if (refillAt > arrive) child.actions.push_back(makeWait(refillAt - arrive));
                        child.t = refillAt;
                        child.fuel = ctx.match.fuelCapacity;
                        children.push_back(std::move(child));
                        break;  // một phương án tới hub là đủ (đường ít bước nhất)
                    }
                }
            }
        }
        if (children.empty()) break;
        std::sort(children.begin(), children.end(),
                  [](const BeamNode& a, const BeamNode& b) { return a.beamScore() > b.beamScore(); });
        
        int currentBeamWidth = opts.beamWidth;
        auto now = std::chrono::steady_clock::now();
        if (now < ctx.deadline) {
            auto msLeft = std::chrono::duration_cast<std::chrono::milliseconds>(ctx.deadline - now).count();
            if (msLeft > 2000) currentBeamWidth *= 3;
            else if (msLeft > 1000) currentBeamWidth *= 2;
        }

        if (static_cast<int>(children.size()) > currentBeamWidth) children.resize(currentBeamWidth);
        for (const auto& child : children) {
            RouteResult candidate = rolloutNode(ctx, ledger, child);
            if (candidate.score > best.score) best = candidate;
        }
        frontier = std::move(children);
    }
    return best;
}

// ---- Tái tổ hợp hồ lộ trình (route pool + branch-and-bound) ----
//
// Các lượt pass sinh nhiều lộ trình ứng viên cho từng xe nhưng greedy tuần tự
// chỉ ghép chúng theo MỘT thứ tự. B&B chọn đúng một lộ trình mỗi xe, tối đa
// hoá điểm toàn đội với kho cap CHÍNH XÁC theo luật: mỗi điểm mỗi ngày cả đội
// thu tối đa min(kho, số xe ghé) — mỗi xe chỉ 1 phần/điểm/ngày (mục 5/6), và
// simulator cho xe đến sau thu phần còn thừa nên tổng đúng bằng công thức đó.
// Nghiệm khởi tạo (incumbent) là nghiệm hiện tại: chỉ trả kết quả khi TỐT HƠN
// HẲN, không bao giờ làm xấu đi. Bound lạc quan theo từng thành phần (hợp mọi
// loại còn lại, cộng trần pieces/fuel) nên cắt tỉa an toàn với thứ tự lex.
struct RecombineContext {
    const std::vector<hexsim::Destination>& destinations;
    const std::vector<int>& stock;      // kho đầu ngày của đội
    const std::set<int>& everBrands;    // loại đã thu cả trận
    const std::set<int>& todayBrands;   // loại đã thu hôm nay (trước khi plan)
    bool lastDay;
    bool protectFuture;
    std::chrono::steady_clock::time_point deadline;
};

struct RecombineResult {
    std::vector<int> choice;  // choice[k] = index lộ trình được chọn của patrol thứ k
    Score score;
};

inline std::optional<RecombineResult> recombineRoutePools(
    const RecombineContext& ctx, const std::vector<std::vector<const RouteResult*>>& pools,
    Score incumbent) {
    const int P = static_cast<int>(pools.size());
    if (P == 0) return std::nullopt;
    for (const auto& pool : pools)
        if (pool.empty()) return std::nullopt;

    // Ánh xạ loại udon -> bit (bỏ cuộc nếu > 64 loại — thể lệ thực tế nhỏ hơn nhiều).
    std::map<int, int> brandBit;
    for (const auto& d : ctx.destinations)
        if (!brandBit.count(d.franchiseId)) {
            int bit = static_cast<int>(brandBit.size());
            if (bit >= 64) return std::nullopt;
            brandBit[d.franchiseId] = bit;
        }
    uint64_t eligibleMatch = 0, eligibleDaily = 0;
    for (const auto& [brand, bit] : brandBit) {
        if (!ctx.everBrands.count(brand)) eligibleMatch |= 1ull << bit;
        if (!ctx.todayBrands.count(brand)) eligibleDaily |= 1ull << bit;
    }
    auto routeBrandMask = [&](const RouteResult& r) {
        uint64_t mask = 0;
        for (int s : r.collected) mask |= 1ull << brandBit[ctx.destinations[s].franchiseId];
        return mask;
    };

    // Bound lạc quan cho hậu tố: hợp loại + trần pieces/fuel của các xe còn lại.
    std::vector<uint64_t> suffixBrands(P + 1, 0);
    std::vector<long long> suffixPieces(P + 1, 0), suffixFuel(P + 1, 0);
    for (int k = P - 1; k >= 0; --k) {
        uint64_t brands = 0;
        long long pieces = 0, fuel = 0;
        for (const RouteResult* r : pools[k]) {
            brands |= routeBrandMask(*r);
            pieces = std::max<long long>(pieces, r->pieces);
            fuel = std::max<long long>(fuel, r->endFuel);
        }
        suffixBrands[k] = suffixBrands[k + 1] | brands;
        suffixPieces[k] = suffixPieces[k + 1] + pieces;
        suffixFuel[k] = suffixFuel[k + 1] + fuel;
    }

    std::vector<int> requests(ctx.stock.size(), 0);
    uint64_t mask = 0;
    long long newMatch = 0, newDaily = 0, pieces = 0, ready = 0, fuel = 0;
    std::vector<int> choice(P, -1);
    std::optional<RecombineResult> best;
    long long nodes = 0;
    constexpr long long kNodeCap = 200'000;

    auto popcount = [](uint64_t x) {
        int n = 0;
        while (x) {
            x &= x - 1;
            ++n;
        }
        return n;
    };

    // Đệ quy thử từng lộ trình cho patrol thứ k.
    auto search = [&](auto&& self, int k) -> void {
        if (nodes > kNodeCap) return;
        if ((nodes & 1023) == 0 && std::chrono::steady_clock::now() >= ctx.deadline) {
            nodes = kNodeCap + 1;
            return;
        }
        if (k == P) {
            Score score = composeScore(newMatch, newDaily, pieces, ready, fuel, ctx.lastDay,
                                       ctx.protectFuture);
            Score target = best ? best->score : incumbent;
            if (score > target) best = RecombineResult{choice, score};
            return;
        }
        Score target = best ? best->score : incumbent;
        Score bound = composeScore(
            newMatch + popcount(suffixBrands[k] & ~mask & eligibleMatch),
            newDaily + popcount(suffixBrands[k] & ~mask & eligibleDaily),
            pieces + suffixPieces[k], ready + (P - k), fuel + suffixFuel[k], ctx.lastDay,
            ctx.protectFuture);
        if (!(bound > target)) return;

        for (size_t ci = 0; ci < pools[k].size(); ++ci) {
            const RouteResult& r = *pools[k][ci];
            ++nodes;
            // Áp lộ trình: đếm request theo điểm (cap kho), cập nhật loại.
            long long dMatch = 0, dDaily = 0, dPieces = 0;
            uint64_t addedBits = 0;
            for (int s : r.collected) {
                if (++requests[s] <= ctx.stock[s]) ++dPieces;
                uint64_t bit = 1ull << brandBit[ctx.destinations[s].franchiseId];
                if (!(mask & bit) && !(addedBits & bit)) {
                    addedBits |= bit;
                    if (bit & eligibleMatch) ++dMatch;
                    if (bit & eligibleDaily) ++dDaily;
                }
            }
            mask |= addedBits;
            newMatch += dMatch;
            newDaily += dDaily;
            pieces += dPieces;
            ready += r.ready ? 1 : 0;
            fuel += r.endFuel;
            choice[k] = static_cast<int>(ci);

            self(self, k + 1);

            // Hoàn tác.
            choice[k] = -1;
            fuel -= r.endFuel;
            ready -= r.ready ? 1 : 0;
            pieces -= dPieces;
            newDaily -= dDaily;
            newMatch -= dMatch;
            mask &= ~addedBits;
            for (int s : r.collected) --requests[s];
            if (nodes > kNodeCap) return;
        }
    };
    search(search, 0);
    return best;
}

// Điểm bắt đầu xoay vòng thứ tự xe theo NGÀY (tách riêng để test không phụ
// thuộc đồng hồ thật — xem lý do đầy đủ tại nơi gọi trong planTeamDay).
inline size_t dayLeaderRotation(int currentDay, size_t patrolCount) {
    return patrolCount == 0 ? 0 : static_cast<size_t>(currentDay) % patrolCount;
}

// Quyết định có chấp nhận PHƯƠNG ÁN (candidate) thay cho đương kim (incumbent)
// khi chọn số xe tiếp liệu, theo đúng thứ tự tiêu chí mục 9: outcome[0]=số loại
// cả trận (#1), outcome[1]=tổng loại/ngày luỹ kế (#2), outcome[2]=tổng phần (#3).
// #1 khác biệt thì quyết luôn; #2 hơn rõ (>=3) thì nhận (đổi #2 luôn đúng theo
// thứ tự ưu tiên, không cần xét #3); #2 xêm xêm (trong khoảng ±3, biên nhiễu mô
// phỏng theo đồng hồ) thì bắt buộc phải phân xử bằng #3 — hai phương án tưởng
// "hoà loại" nhưng một bên hết xăng giữa trận (không xe tiếp liệu) sẽ thua rất
// đậm ở #3 dù không thấy trong #1/#2, vì hai tiêu chí đó bão hoà rất sớm trên
// bản đồ nhiều loại. `rerun` chỉ được gọi (2 lần mô phỏng thêm) khi thực sự rơi
// vào vùng biên này — lười tính để không tốn ngân sách thời gian trước trận.
template <typename RerunFn>
inline bool acceptRefuelCandidate(const std::array<long long, 3>& incumbent,
                                  const std::array<long long, 3>& candidate, RerunFn&& rerun) {
    if (candidate[0] != incumbent[0]) return candidate[0] > incumbent[0];
    if (candidate[1] >= incumbent[1] + 3) return true;
    if (candidate[1] > incumbent[1] - 3) {
        // Chỉ đổi khi PIECES thực sự hơn (biên +4 qua tổng 2 lần chạy) —
        // dùng ">" chứ không phải ">=" vì khi hoà tuyệt đối (ví dụ bản đồ chỉ
        // có 1 điểm, cắt xe nào cũng ra cùng kết quả) phải GIỮ incumbent (ít
        // xe tiếp liệu hơn), không được trôi dần lên nhiều xe tiếp liệu chỉ vì
        // vòng lặp thử refuels=1 rồi refuels=2 theo thứ tự tăng dần.
        auto [incumbentRerun, candidateRerun] = rerun();
        return candidate[2] + candidateRerun[2] > incumbent[2] + incumbentRerun[2] + 4;
    }
    return false;
}

}  // namespace detail

// (chooseAssignment nằm cuối file — cần planTeamDay để mô phỏng thử.)

// ---- Kiểm tra kế hoạch trước khi nạp vào simulator (phòng bug planner) ----
//
// Mô phỏng khô đúng luật: kề 6 hướng, không vào ao, đủ nhiên liệu lúc ra lệnh,
// tổng bước không vượt số bước của ngày. Nạp nhiên liệu tính CONSERVATIVE theo
// cửa sổ hub (xe tiếp liệu phải đã đến nơi mới nạp được).
inline bool validatePlan(const hexsim::Match& match, int teamIdx,
                         const std::vector<std::vector<hexsim::Action>>& plans,
                         const std::vector<HubWindow>& hubs, std::string* reason = nullptr) {
    const auto& team = match.teams[teamIdx];
    const auto& g = match.grid;
    const int stepsToday = match.stepsPerDay[match.currentDay];
    auto fail = [&](const std::string& why) {
        if (reason) *reason = why;
        return false;
    };
    if (plans.size() != team.agents.size()) return fail("plan/agent count mismatch");

    for (size_t ai = 0; ai < plans.size(); ++ai) {
        const auto& agent = team.agents[ai];
        bool patrol = agent.type == hexsim::VehicleType::Patrol;
        int cell = hex::offsetToIndex(agent.pos, g.width);
        int fuel = agent.fuel;
        int t = 0;
        auto hubFromAt = [&](int c) {
            int from = kInf;
            for (const auto& h : hubs)
                if (h.cell == c) from = std::min(from, h.from);
            return from;
        };
        for (const auto& action : plans[ai]) {
            if (action.type == hexsim::ActionType::Wait) {
                if (action.waitSteps <= 0) return fail("wait <= 0");
                t += action.waitSteps;
                if (patrol && hubFromAt(cell) <= t) fuel = match.fuelCapacity;
                continue;
            }
            int target = hex::offsetToIndex(action.target, g.width);
            auto nbs = hex::neighbors(hex::indexToOffset(cell, g.width), g.width, g.height);
            bool adjacent = std::any_of(nbs.begin(), nbs.end(), [&](const hex::Offset& o) {
                return hex::offsetToIndex(o, g.width) == target;
            });
            if (!adjacent) return fail("move to non-adjacent cell");
            hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
            if (!mc.passable) return fail("move from pond");
            if (!hexpath::moveCostOf(g.cells[target]).passable) return fail("move into pond");
            if (patrol) {
                if (hubFromAt(cell) <= t) fuel = match.fuelCapacity;  // nạp trước khi rời hub
                if (fuel < mc.fuel) return fail("not enough fuel");
                fuel -= mc.fuel;
                // Cùng ô với hub >= 1 checkpoint trong lúc rời (lệnh >= 2 bước).
                if (mc.steps >= 2 && hubFromAt(cell) <= t + mc.steps - 1) fuel = match.fuelCapacity;
            }
            t += mc.steps;
            cell = target;
            if (patrol && hubFromAt(cell) <= t) fuel = match.fuelCapacity;
        }
        if (t > stepsToday) return fail("agent exceeds day steps");
    }
    return true;
}

// ---- Lập kế hoạch một ngày cho một đội ----
inline DayPlan planTeamDay(const hexsim::Match& match, int teamIdx,
                           const PlannerOptions& opts = {}) {
    using namespace detail;
    const auto& team = match.teams[teamIdx];
    const auto& g = match.grid;
    const int stepsToday = match.stepsPerDay[match.currentDay];
    const int fuelCap = match.fuelCapacity;
    const bool lastDay = match.currentDay + 1 >= static_cast<int>(match.stepsPerDay.size());
    // Cần "giữ sức" khi bình MỎNG SO VỚI HÀNH TRÌNH CÒN LẠI CỦA CẢ TRẬN, không
    // phải một số nhiên liệu tuyệt đối cố định. Bug thật tìm thấy ở trận m-0305
    // (BTC, 2026-07-24): bình 200 bị ngưỡng cũ (<=80) coi là dư dả, nhưng map
    // dài 10 ngày x 100 bước (1000 bước cả trận) khiến patrol không tiếp liệu
    // hết xăng giữa chừng, mất hẳn nửa sau trận (167 phần vs đối thủ 278-307).
    // Tỉ lệ 3/5 khớp đúng ngưỡng chooseAssignment() dùng khi ước lượng tổng
    // nhu cầu nhiên liệu cả trận. Ngưỡng tự nới lỏng khi trận sắp hết (còn ít
    // ngày) — không cần giữ sức cho tương lai gần hết.
    long long remainingSteps = 0;
    for (size_t d = static_cast<size_t>(match.currentDay); d < match.stepsPerDay.size(); ++d)
        remainingSteps += match.stepsPerDay[d];
    const bool protectFuture =
        !lastDay && static_cast<long long>(fuelCap) * 5 < remainingSteps * 3;
    const int fuelFloor = protectFuture ? std::max(2, fuelCap * 2 / 5) : 0;
    // Chia ngân sách thời gian thành khoang riêng để bước vá phủ loại (quyết
    // định tiêu chí #2) không bao giờ bị các lượt pass "ăn" hết giờ — ngày đầu
    // cache còn lạnh rất dễ xảy ra đúng điều đó.
    const auto planStart = std::chrono::steady_clock::now();
    const auto deadlinePasses =
        planStart + std::chrono::milliseconds(opts.timeBudgetMs * 55 / 100);
    const auto deadlineRepair =
        planStart + std::chrono::milliseconds(opts.timeBudgetMs * 85 / 100);
    const auto deadline = planStart + std::chrono::milliseconds(opts.timeBudgetMs);

    std::vector<int> spotCell;
    std::vector<int> spotAt(g.width * g.height, -1);
    for (size_t i = 0; i < match.destinations.size(); ++i) {
        int cell = hex::offsetToIndex(match.destinations[i].pos, g.width);
        spotCell.push_back(cell);
        if (i < 64) spotAt[cell] = static_cast<int>(i);
    }

    std::vector<int> patrolIdx, refuelIdx;
    for (size_t i = 0; i < team.agents.size(); ++i)
        (team.agents[i].type == hexsim::VehicleType::Patrol ? patrolIdx : refuelIdx)
            .push_back(static_cast<int>(i));

    // ---- 1. Kế hoạch xe tiếp liệu: điểm hẹn 1-median trọng số kho + cứu hộ ----
    std::vector<HubWindow> hubs;
    std::vector<std::vector<hexsim::Action>> plans(team.agents.size());
    std::vector<double> spotWeight(spotCell.size());
    for (size_t s = 0; s < spotCell.size(); ++s) {
        double w = std::max(0, team.stock[s]);
        if (!team.distinctTypesEver.count(match.destinations[s].franchiseId)) w += 2.0;
        spotWeight[s] = w;
    }
    // Xe tuần tra "nghèo xăng": với bình hiện tại không tự tới nổi bất kỳ điểm
    // còn kho nào -> hub PHẢI nằm trong tầm với của nó, nếu không nó thành vô
    // dụng cả ngày (và có thể cả trận).
    struct FuelPoor {
        int cell;
        int fuel;
        std::vector<int> minFuel;  // nhiên liệu tối thiểu để tới từng ô
    };
    std::vector<FuelPoor> fuelPoor;
    for (int pi : patrolIdx) {
        const auto& a = team.agents[pi];
        int cell = hex::offsetToIndex(a.pos, g.width);
        std::vector<int> minFuel = minFuelDijkstra(match, cell);
        bool canReachSpot = false;
        for (size_t s = 0; s < spotCell.size() && !canReachSpot; ++s)
            if (team.stock[s] > 0 && minFuel[spotCell[s]] <= a.fuel) canReachSpot = true;
        if (!canReachSpot) fuelPoor.push_back({cell, a.fuel, std::move(minFuel)});
    }
    for (int ri : refuelIdx) {
        int startCell = hex::offsetToIndex(team.agents[ri].pos, g.width);
        StepField fromRefuel = stepDijkstra(g, startCell, stepsToday);
        std::vector<int> candidates = spotCell;
        candidates.push_back(startCell);
        for (const auto& fp : fuelPoor) candidates.push_back(fp.cell);
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

        int bestCell = startCell;
        double bestScore = std::numeric_limits<double>::max();
        for (int c : candidates) {
            if (fromRefuel.dist[c] >= kInf) continue;
            StepField fromC = stepDijkstra(g, c, g.width * g.height * 4);
            double score = static_cast<double>(fromRefuel.dist[c]);
            for (size_t s = 0; s < spotCell.size(); ++s) {
                int d = fromC.dist[spotCell[s]];
                score += spotWeight[s] * (d >= kInf ? g.width * 8 : d);
            }
            // Ràng buộc cứu hộ: hub phải nằm trong tầm bình xăng của xe nghèo
            // xăng; trong tầm rồi thì vị trí cụ thể do 1-median kho udon quyết.
            for (const auto& fp : fuelPoor)
                if (fp.minFuel[c] > fp.fuel) score += 5000.0;
            if (score < bestScore) {
                bestScore = score;
                bestCell = c;
            }
        }
        std::vector<int> pathCells = reconstructCells(fromRefuel, bestCell);
        for (int cell : pathCells) plans[ri].push_back(makeMove(cell, g.width));
        hubs.push_back({bestCell, fromRefuel.dist[bestCell] >= kInf ? 0 : fromRefuel.dist[bestCell]});
        // Xe tiếp liệu sau nên tản ra: các điểm đã gần hub này giảm trọng số.
        StepField fromHub = stepDijkstra(g, bestCell, g.width * g.height * 4);
        for (size_t s = 0; s < spotCell.size(); ++s)
            if (fromHub.dist[spotCell[s]] < g.width * 2) spotWeight[s] /= 4.0;
        fuelPoor.clear();  // một hub cứu hộ là đủ, tránh mọi refuel cùng đổ đi cứu
    }

    ParetoRouter router(match, hubs);

    // ---- 2. Nhiều lượt lập kế hoạch toàn đội ----
    // Mỗi lượt (pass) lập tuần tự từng xe theo một thứ tự. Ngoài các lượt xoay
    // vòng (mỗi xe được dẫn đầu một lần — LNS rút gọn), còn "lượt cưỡng bức":
    // ép xe dẫn đầu chỉ nhắm MỘT loại udon cụ thể, các xe sau tự lập lại kế
    // hoạch bù phần còn lại — cách duy nhất cứu loại nằm xa mà chỉ một xe với
    // tới (hoán đổi đơn lẻ sẽ làm rơi loại khác và bị từ chối).
    struct PassResult {
        std::vector<RouteResult> routes;  // theo index agent gốc
        Score teamScore{std::numeric_limits<long long>::min(), 0, 0, 0, 0, 0};
    } best;

    // Hồ lộ trình: hứng MỌI ứng viên các pass sinh ra cho từng xe, dùng cho
    // bước tái tổ hợp B&B phía dưới. (Không đụng vào sau khi các pass kết thúc
    // để con trỏ vào phần tử được ổn định.)
    std::vector<std::vector<RouteResult>> routePool(team.agents.size());

    auto runPass = [&](const std::vector<int>& order, int forcedBrand,
                       std::chrono::steady_clock::time_point phaseDeadline) {
        PassResult result;
        result.routes.assign(team.agents.size(), RouteResult{});
        std::vector<int> ledger = team.stock;
        std::set<int> everPlus = team.distinctTypesEver;
        std::set<int> todayPlus = team.distinctTypesToday;
        long long pieces = 0, fuelSum = 0;
        std::set<int> passBrands;
        int readyCount = 0;
        bool leader = true;
        for (size_t k = 0; k < order.size(); ++k) {
            int pi = order[k];
            // Chia đều thời gian CÒN LẠI cho số xe CÒN LẠI trong lượt này, tính
            // lại ngay trước mỗi xe — không dùng chung một deadline cho cả
            // lượt. Bug thật tìm thấy ở trận m-0310 (BTC, 2026-07-24, daySeconds
            // cực ngắn ép ngân sách nội bộ xuống rất thấp): với deadline DÙNG
            // CHUNG, xe đầu tiên trong `order` một mình "ăn" hết ngân sách tìm
            // kiếm của cả lượt (beamSearchPatrol chỉ kiểm tra deadline ở ĐẦU mỗi
            // tầng, không chia phần), khiến MỌI xe sau nó nhận deadline đã qua
            // ngay từ đầu -> beamSearchPatrol thoát vòng lặp NGAY LẦN KIỂM ĐẦU
            // TIÊN, trả về lộ trình "đứng yên tại chỗ" mặc định. Hậu quả: 7/8
            // xe đứng yên CẢ TRẬN (bình vẫn đầy nguyên, không phải do hết
            // nhiên liệu) — không phải lỗi hết xăng, mà là lỗi chia ngân sách.
            auto nowTime = std::chrono::steady_clock::now();
            size_t remainingAgents = order.size() - k;
            auto perAgentDeadline =
                phaseDeadline > nowTime
                    ? nowTime + (phaseDeadline - nowTime) /
                                    static_cast<long long>(remainingAgents)
                    : nowTime;
            BeamContext ctx{match,    router,        spotCell,   spotAt,
                            everPlus, todayPlus,     stepsToday, fuelFloor,
                            lastDay,  protectFuture, perAgentDeadline};
            RouteResult route;
            if (leader && forcedBrand >= 0) {
                std::vector<int> forced = ledger;
                for (size_t s = 0; s < forced.size(); ++s)
                    if (match.destinations[s].franchiseId != forcedBrand) forced[s] = 0;
                route = beamSearchPatrol(ctx, team.agents[pi], forced, opts);
            } else {
                route = beamSearchPatrol(ctx, team.agents[pi], ledger, opts);
            }
            leader = false;
            for (int s : route.collected) --ledger[s];
            for (int b : route.brands) {
                everPlus.insert(b);
                todayPlus.insert(b);
                passBrands.insert(b);
            }
            pieces += route.pieces;
            readyCount += route.ready ? 1 : 0;
            fuelSum += route.endFuel;
            routePool[pi].push_back(route);  // góp vào hồ cho bước tái tổ hợp
            result.routes[pi] = std::move(route);
        }
        int newMatchTotal = 0, newDailyTotal = 0;
        for (int b : passBrands) {
            if (!team.distinctTypesEver.count(b)) ++newMatchTotal;
            if (!team.distinctTypesToday.count(b)) ++newDailyTotal;
        }
        result.teamScore = composeScore(newMatchTotal, newDailyTotal, pieces, readyCount, fuelSum,
                                        lastDay, protectFuture);
        return result;
    };

    int passes = opts.maxPasses > 0 ? opts.maxPasses
                                    : std::max<int>(1, static_cast<int>(patrolIdx.size()));
    passes = std::min<int>(passes, std::max<int>(1, static_cast<int>(patrolIdx.size())));
    // Xoay điểm bắt đầu theo NGÀY (không chỉ theo pass trong cùng ngày): khi
    // ngân sách một ngày quá hẹp (map lớn, daySeconds ngắn) có thể chỉ đúng
    // pass=0 chạy được trước khi hết giờ — nếu luôn bắt đầu từ patrolIdx gốc,
    // CÙNG vài xe đầu sẽ luôn được ưu tiên và CÙNG vài xe cuối luôn bị bỏ đói
    // suốt cả trận. Xoay theo ngày trải đều "ai được đi trước" qua nhiều ngày.
    const size_t dayRotation = detail::dayLeaderRotation(match.currentDay, patrolIdx.size());
    for (int pass = 0; pass < passes; ++pass) {
        if (pass > 0 && std::chrono::steady_clock::now() >= deadlinePasses) break;
        std::vector<int> order = patrolIdx;
        std::rotate(order.begin(),
                    order.begin() + (dayRotation + pass) % std::max<size_t>(1, order.size()),
                    order.end());
        PassResult result = runPass(order, -1, deadlinePasses);
        if (result.teamScore > best.teamScore) best = std::move(result);
    }

    // ---- 2b. Lượt cưỡng bức phủ loại ----
    // Với mỗi loại còn kho mà nghiệm tốt nhất chưa ghé hôm nay: thử từng xe làm
    // mũi nhọn (xe có lộ trình yếu trước), giữ nghiệm nếu điểm toàn đội tăng.
    if (!patrolIdx.empty()) {
        std::set<int> allSpotBrands;
        for (const auto& d : match.destinations) allSpotBrands.insert(d.franchiseId);
        for (int brand : allSpotBrands) {
            if (std::chrono::steady_clock::now() >= deadlineRepair) break;
            std::set<int> covered = team.distinctTypesToday;
            for (int pi : patrolIdx)
                for (int b : best.routes[pi].brands) covered.insert(b);
            if (covered.count(brand)) continue;
            bool hasStock = false;
            for (size_t s = 0; s < spotCell.size(); ++s)
                if (match.destinations[s].franchiseId == brand && team.stock[s] > 0)
                    hasStock = true;
            if (!hasStock) continue;

            std::vector<int> byScore = patrolIdx;
            std::sort(byScore.begin(), byScore.end(), [&](int a, int b) {
                return best.routes[a].score < best.routes[b].score;
            });
            for (int pi : byScore) {
                if (std::chrono::steady_clock::now() >= deadlineRepair) break;
                std::vector<int> order{pi};
                for (int pj : patrolIdx)
                    if (pj != pi) order.push_back(pj);
                PassResult result = runPass(order, brand, deadlineRepair);
                if (result.teamScore > best.teamScore) {
                    best = std::move(result);
                    break;
                }
            }
        }
    }

    // ---- 2b'. Tái tổ hợp hồ lộ trình (B&B trên route pool) ----
    // Chọn lại đúng một lộ trình mỗi xe từ TẤT CẢ ứng viên các pass đã sinh,
    // tối ưu điểm toàn đội. Incumbent = nghiệm hiện tại nên chỉ có thể tốt lên.
    if (!patrolIdx.empty()) {
        std::vector<std::vector<const RouteResult*>> dedupPerAgent(team.agents.size());
        for (int pi : patrolIdx) {
            std::map<std::vector<int>, const RouteResult*> byKey;
            for (const auto& r : routePool[pi]) {
                std::vector<int> key = r.collected;
                std::sort(key.begin(), key.end());
                auto it = byKey.find(key);
                if (it == byKey.end() || r.score > it->second->score) byKey[key] = &r;
            }
            std::vector<const RouteResult*> list;
            for (const auto& [key, ptr] : byKey) list.push_back(ptr);
            std::sort(list.begin(), list.end(),
                      [](const RouteResult* a, const RouteResult* b) { return a->score > b->score; });
            if (list.size() > 12) list.resize(12);  // giữ B&B nhỏ; ứng viên yếu ít khi thắng
            dedupPerAgent[pi] = std::move(list);
        }
        // Xe ít lựa chọn đi trước -> cây tìm kiếm hẹp ở gốc, cắt tỉa sớm.
        std::vector<int> order = patrolIdx;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return dedupPerAgent[a].size() < dedupPerAgent[b].size();
        });
        std::vector<std::vector<const RouteResult*>> pools;
        for (int pi : order) pools.push_back(dedupPerAgent[pi]);

        RecombineContext rctx{match.destinations, team.stock,     team.distinctTypesEver,
                              team.distinctTypesToday, lastDay,   protectFuture,
                              deadline};
        if (auto combo = recombineRoutePools(rctx, pools, best.teamScore)) {
            // Chỉ nhận tổ hợp cải thiện 2 thành phần ĐẦU (loại mới cả trận /
            // loại trong ngày) — đúng thứ quyết định thắng thua ở mục 9. Đo
            // thực nghiệm trong arena: cho phép cả hoán đổi "+pieces hôm nay"
            // hay "+nhiên liệu" làm đội hình co cụm về cụm điểm giàu/hub, tổng
            // pieces đa ngày tụt ~14%; giữ B&B làm công cụ phủ loại thuần tuý
            // thì được cả hai: phủ loại tối ưu VÀ động lực pieces của greedy.
            // (Đã thử nới biên cho phép nhận khi #1/#2 hoà nhưng pieces hơn hẳn
            // — trên dữ liệu thật m-0319, route pool sẵn có không đủ đa dạng để
            // B&B khai thác thêm dù nới biên tới đâu (267-269 so với 266 gốc,
            // không đáng kể) — bottleneck nằm ở khâu SINH lộ trình (beam mỗi
            // xe + xoay vòng pass), không phải khâu TÁI TỔ HỢP. Giữ nguyên
            // prefix=2, không nới nữa.)
            const int prefix = 2;
            bool materiallyBetter = false;
            for (int i = 0; i < prefix; ++i) {
                if (combo->score[i] != best.teamScore[i]) {
                    materiallyBetter = combo->score[i] > best.teamScore[i];
                    break;
                }
            }
            if (materiallyBetter) {
                for (size_t k = 0; k < order.size(); ++k)
                    best.routes[order[k]] = *pools[k][combo->choice[k]];
                best.teamScore = combo->score;
            }
        }
    }

    // ---- 2c. Dàn quân cuối ngày (positioning repair) ----
    // Trên bản đồ lớn + ngày ngắn, lộ trình tối ưu trong ngày hay khiến các xe
    // tụ lại một vùng; sáng mai có loại udon ngoài tầm với của MỌI xe -> mất
    // điểm tiêu chí #2 dù hôm nay bội thu. Xe nào còn thừa bước thì đi trước về
    // phía loại xa nhất chưa ai "trực", dừng cách điểm 1 ô (mai bước vào là thu).
    if (!lastDay && !patrolIdx.empty()) {
        const int stepsTomorrow = match.stepsPerDay[match.currentDay + 1];
        // Tầm với "ngày mai" tính trên bản đồ DỰ ĐOÁN của ngày mai (mục 4),
        // không phải bản đồ hôm nay: đường mình vừa cày nát hôm nay thì mai
        // đông/tắc, chi phí gấp 2-4 lần — đứng "trực" sau con đường đó là bẫy.
        std::vector<std::pair<int, const std::vector<hexsim::Action>*>> agentPlans;
        for (int pi : patrolIdx)
            agentPlans.push_back(
                {hex::offsetToIndex(team.agents[pi].pos, g.width), &best.routes[pi].actions});
        for (int ri : refuelIdx)
            agentPlans.push_back({hex::offsetToIndex(team.agents[ri].pos, g.width), &plans[ri]});
        const hexpath::Grid tomorrowGrid = predictTomorrowGrid(match, agentPlans);

        std::set<int> repositioned;
        std::set<int> allSpotBrands2;
        for (const auto& d : match.destinations) allSpotBrands2.insert(d.franchiseId);
        for (int brand : allSpotBrands2) {
            if (std::chrono::steady_clock::now() >= deadline) break;
            // Loại này ngày mai có ai với tới không?
            int bestReach = kInf;
            for (int pi : patrolIdx) {
                int endCell = best.routes[pi].endCell >= 0
                                  ? best.routes[pi].endCell
                                  : hex::offsetToIndex(team.agents[pi].pos, g.width);
                StepField field = stepDijkstra(tomorrowGrid, endCell, stepsTomorrow + 1);
                for (size_t s = 0; s < spotCell.size(); ++s)
                    if (match.destinations[s].franchiseId == brand)
                        bestReach = std::min(bestReach, field.dist[spotCell[s]]);
            }
            if (bestReach <= stepsTomorrow) continue;

            // Chọn xe thừa bước nhiều nhất (chưa được điều đi dàn quân) tiến về
            // điểm gần nhất của loại đó.
            int bestPatrol = -1, bestLeftover = 0;
            for (int pi : patrolIdx) {
                if (repositioned.count(pi)) continue;
                int leftover = stepsToday - best.routes[pi].usedSteps;
                if (leftover > bestLeftover) {
                    bestLeftover = leftover;
                    bestPatrol = pi;
                }
            }
            if (bestPatrol < 0) continue;
            RouteResult& route = best.routes[bestPatrol];
            int endCell = route.endCell >= 0
                              ? route.endCell
                              : hex::offsetToIndex(team.agents[bestPatrol].pos, g.width);
            // Chọn ĐÍCH theo khoảng cách dự đoán ngày mai; còn đường ĐI BỘ tối
            // nay thì tính bằng chi phí hôm nay (bước đi xảy ra hôm nay).
            StepField fieldTomorrow = stepDijkstra(tomorrowGrid, endCell, g.width * g.height * 4);
            int targetSpot = -1, targetDist = kInf;
            for (size_t s = 0; s < spotCell.size(); ++s)
                if (match.destinations[s].franchiseId == brand &&
                    fieldTomorrow.dist[spotCell[s]] < targetDist) {
                    targetDist = fieldTomorrow.dist[spotCell[s]];
                    targetSpot = static_cast<int>(s);
                }
            if (targetSpot < 0 || targetDist >= kInf) continue;
            StepField fieldToday = stepDijkstra(g, endCell, g.width * g.height * 4);
            if (fieldToday.dist[spotCell[targetSpot]] >= kInf) continue;
            std::vector<int> path = reconstructCells(fieldToday, spotCell[targetSpot]);
            if (!path.empty()) path.pop_back();  // dừng cách điểm 1 ô

            int walkCell = endCell, walkFuel = route.endFuel, walkSteps = 0;
            std::vector<hexsim::Action> walkActions;
            for (int cell : path) {
                hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[walkCell]);
                if (walkSteps + mc.steps > bestLeftover) break;
                if (walkFuel - mc.fuel < fuelFloor) break;  // không phá sàn nhiên liệu
                walkFuel -= mc.fuel;
                walkSteps += mc.steps;
                walkActions.push_back(makeMove(cell, g.width));
                walkCell = cell;
            }
            if (walkActions.empty()) continue;
            route.actions.insert(route.actions.end(), walkActions.begin(), walkActions.end());
            route.endCell = walkCell;
            route.endFuel = walkFuel;
            route.usedSteps += walkSteps;
            repositioned.insert(bestPatrol);
        }
    }

    // ---- 3. Ghép kế hoạch, đệm Wait cho tròn ngày (luật: kế hoạch phủ đủ số bước) ----
    DayPlan plan;
    plan.actions.resize(team.agents.size());
    for (size_t ai = 0; ai < team.agents.size(); ++ai) {
        if (team.agents[ai].type == hexsim::VehicleType::Patrol && ai < best.routes.size()) {
            const RouteResult& route = best.routes[ai];
            plan.actions[ai] = route.actions;
            plan.plannedPieces += route.pieces;
            plan.readyPatrols += route.ready ? 1 : 0;
        } else {
            plan.actions[ai] = plans[ai];
        }
    }
    std::set<int> allBrands;
    for (const auto& route : best.routes)
        for (int b : route.brands) allBrands.insert(b);
    for (int b : allBrands) {
        if (!match.teams[teamIdx].distinctTypesEver.count(b)) ++plan.plannedNewMatchBrands;
        if (!match.teams[teamIdx].distinctTypesToday.count(b)) ++plan.plannedDailyBrands;
    }
    // KHÔNG đệm Wait cho tròn ngày: mỗi bước "dừng lại" đều bị tính vào lưu
    // lượng giao thông (mục 4) — đứng đợi cả buổi trên ô đường là tự tạo ùn tắc
    // cho chính mình ngày mai. Simulator cho phép agent hết lệnh thì đứng im
    // không tải. LƯU Ý cho tầng giao tiếp server thật sau này: wire format đòi
    // kế hoạch phủ ĐÚNG tổng số bước của ngày, nên adapter phải tự thêm Wait
    // cuối — và nên né kết thúc ngày trên ô đường.

    std::string reason;
    if (!validatePlan(match, teamIdx, plan.actions, hubs, &reason)) {
        // Không bao giờ nộp kế hoạch lỗi: cả đội đứng yên còn hơn bị huỷ cả ngày.
        plan.valid = false;
        plan.note = "validation failed: " + reason;
        for (auto& actions : plan.actions) actions = {makeWait(stepsToday)};
        plan.plannedPieces = 0;
        plan.plannedNewMatchBrands = 0;
        plan.plannedDailyBrands = 0;
        plan.readyPatrols = 0;
    }
    return plan;
}

// ---- Phân loại tác nhân đầu trận (mục 7: chọn 1 lần, không đổi) ----
//
// Quyết định bằng MÔ PHỎNG thay vì công thức đoán: chạy thử cả trận solo
// (không đối thủ, đường luôn thông thoáng) với từng phương án số xe tiếp liệu
// {0, 1, 2}, dùng chính planner + simulator, rồi so kết quả theo đúng thứ tự
// tiêu chí mục 9. Xe tiếp liệu (nếu có) đặt vào agent "trung tâm" nhất — tổng
// khoảng cách lục giác tới các điểm đến nhỏ nhất — để lập hub nhanh.
inline std::vector<hexsim::VehicleType> chooseAssignment(
    const hexpath::Grid& grid, const std::vector<hexsim::Destination>& destinations,
    const std::vector<hex::Offset>& starts, const std::vector<int>& stepsPerDay,
    int fuelCapacity, int simBudgetMsPerDay = 60, int players = 1) {
    const int agents = static_cast<int>(starts.size());
    std::vector<std::pair<long long, int>> central;
    for (int i = 0; i < agents; ++i) {
        long long sum = 0;
        for (const auto& d : destinations) sum += hex::hexDistance(starts[i], d.pos);
        central.push_back({sum, i});
    }
    std::sort(central.begin(), central.end());

    auto kindsFor = [&](int refuels) {
        std::vector<hexsim::VehicleType> kinds(agents, hexsim::VehicleType::Patrol);
        for (int r = 0; r < refuels && r < agents - 1; ++r)
            kinds[central[r].second] = hexsim::VehicleType::Refuel;
        return kinds;
    };
    auto simulate = [&](const std::vector<hexsim::VehicleType>& kinds) {
        hexsim::Match m;
        m.grid = grid;
        m.destinations = destinations;
        m.stepsPerDay = stepsPerDay;
        m.fuelCapacity = fuelCapacity;
        m.busyThreshold = std::numeric_limits<int>::max() / 2;  // solo: không dữ liệu đối thủ
        m.jamThreshold = std::numeric_limits<int>::max() / 2;
        hexsim::TeamState team;
        for (int i = 0; i < agents; ++i) team.agents.push_back({i, kinds[i], starts[i], 0});
        m.teams = {team};
        PlannerOptions opts;
        opts.timeBudgetMs = simBudgetMsPerDay;
        for (size_t day = 0; day < m.stepsPerDay.size(); ++day) {
            m.startDay();
            DayPlan plan = planTeamDay(m, 0, opts);
            for (size_t ai = 0; ai < plan.actions.size(); ++ai)
                m.queueActions(0, static_cast<int>(ai), plan.actions[ai]);
            m.executeDay();
        }
        return std::array<long long, 3>{
            static_cast<long long>(m.teams[0].distinctTypesEver.size()),
            m.teams[0].cumulativeDistinctTypesPerDay, m.teams[0].totalPortionsCollected};
    };

    // Quyết định theo detail::acceptRefuelCandidate (#1 -> #2 -> #3, xem cắt
    // nghĩa ở đó). Đây là quyết định trước trận, thời gian thoải mái nên chấp
    // nhận mô phỏng lại 2 lần khi cần phân xử bằng #3.
    int bestRefuels = 0;
    auto bestOutcome = simulate(kindsFor(0));
    for (int refuels : {1, 2}) {
        if (refuels >= agents) break;
        auto outcome = simulate(kindsFor(refuels));
        bool accept = detail::acceptRefuelCandidate(bestOutcome, outcome, [&] {
            return std::pair{simulate(kindsFor(bestRefuels)), simulate(kindsFor(refuels))};
        });
        if (accept) {
            bestOutcome = outcome;
            bestRefuels = refuels;
        }
    }
    return kindsFor(bestRefuels);
}

}  // namespace hexplanner
