#pragma once
// Bảng tra lộ trình: Dijkstra đa nhãn ngược từ mỗi đích, trả biên Pareto (bước, xăng) cho mọi ô xuất phát; trạm nạp qua bitmask.

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <queue>
#include <tuple>
#include <vector>

#include "game/hex_grid.hpp"
#include "game/pathfinding.hpp"
#include "game/simulator.hpp"

namespace hexplanner {

struct HubWindow {
    int cell = -1;
    int from = 0;
};

// Một phương án di chuyển tới đích: dãy ô ĐẾN (mỗi phần tử một lệnh Move),
// tổng số bước, và nhiên liệu còn lại khi tới nơi.
struct PathOption {
    std::vector<int> cells;
    int steps = 0;
    int endFuel = 0;
};

namespace rtdetail {

struct BackLabel {
    int steps = 0;
    int need = 0;
    int post = 0;
    bool refilled = false;
    int nextCell = -1;  // ô kế tiếp trên đường tới đích (-1 nếu u chính là đích)
    int nextIdx = 0;    // index nhãn tại nextCell
    bool alive = true;
};

inline int endFuelIfFull(const BackLabel& l, int cap) {
    return l.refilled ? cap - l.post : cap - l.need;
}

}  // namespace rtdetail

class RouteTable {
public:
    // maxSteps: ngân sách bước LỚN NHẤT của một ngày — chặn luôn lúc dựng bảng
    // để không lan ra vùng bản đồ không bao giờ với tới.
    RouteTable(const hexsim::Match& match, std::vector<HubWindow> hubs, int maxSteps,
               int maxLabels = 8)
        : match_(&match),
          hubs_(std::move(hubs)),
          maxSteps_(std::max(0, maxSteps)),
          maxLabels_(std::max(1, maxLabels)) {
        const auto& g = match_->grid;
        const int n = g.width * g.height;
        neighbors_.resize(n);
        for (int i = 0; i < n; ++i)
            for (const auto& o : hex::neighbors(hex::indexToOffset(i, g.width), g.width, g.height))
                neighbors_[i].push_back(hex::offsetToIndex(o, g.width));
        hubBits_.assign(n, 0);
        for (size_t h = 0; h < hubs_.size() && h < 32; ++h)
            if (hubs_[h].cell >= 0 && hubs_[h].cell < n)
                hubBits_[hubs_[h].cell] |= static_cast<uint32_t>(1u << h);
    }

    // Bitmask hub đã tới nơi tại thời điểm t0 (giữ nguyên ngữ nghĩa ParetoRouter).
    uint32_t activeMask(int t0) const {
        uint32_t mask = 0;
        for (size_t h = 0; h < hubs_.size() && h < 32; ++h)
            if (hubs_[h].cell >= 0 && hubs_[h].from <= t0) mask |= static_cast<uint32_t>(1u << h);
        return mask;
    }

    bool isHubCell(int cell, uint32_t mask) const {
        return cell >= 0 && cell < static_cast<int>(hubBits_.size()) &&
               (hubBits_[cell] & mask) != 0;
    }

    const std::vector<HubWindow>& hubs() const { return hubs_; }

    std::vector<PathOption> routes(int fromCell, int fuel, uint32_t mask, int target,
                                   int maxSteps) {
        std::vector<PathOption> out;
        buildQuery(fromCell, fuel, mask, target, maxSteps, out);
        return out;
    }

    long long tablesBuilt() const { return tablesBuilt_; }

private:
    using TableKey = std::pair<uint32_t, int>;                 // (mask, đích)
    using Labels = std::vector<std::vector<rtdetail::BackLabel>>;

    hexpath::MoveCost costAt(int cell) const {
        return hexpath::moveCostOf(match_->grid.cells[cell]);
    }

    const Labels& table(uint32_t mask, int target) {
        TableKey key{mask, target};
        auto it = tables_.find(key);
        if (it != tables_.end()) return it->second;
        auto& labels = tables_[key];
        build(mask, target, labels);
        ++tablesBuilt_;
        return labels;
    }

    void build(uint32_t mask, int target, Labels& out) {
        const auto& g = match_->grid;
        const int n = g.width * g.height;
        const int cap = std::max(0, match_->fuelCapacity);
        out.assign(n, {});
        if (target < 0 || target >= n || !costAt(target).passable) return;

        struct QItem {
            int steps, cell, idx;
            bool operator>(const QItem& o) const { return steps > o.steps; }
        };
        std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;

        // Thêm một nhãn vào ô `cell` nếu nó không bị trội; tắt các nhãn bị nó trội.
        auto offer = [&](int cell, rtdetail::BackLabel lab) {
            if (lab.need > cap) return;  // không bình nào chứa nổi -> vô nghĩa
            if (lab.steps > maxSteps_) return;
            auto& list = out[cell];
            int aliveCount = 0, worstIdx = -1, worstSteps = -1;
            for (size_t i = 0; i < list.size(); ++i) {
                auto& e = list[i];
                if (!e.alive) continue;
                if (e.steps <= lab.steps && e.need <= lab.need &&
                    rtdetail::endFuelIfFull(e, cap) >= rtdetail::endFuelIfFull(lab, cap))
                    return;  // bị trội -> bỏ
                ++aliveCount;
                if (e.steps > worstSteps) {
                    worstSteps = e.steps;
                    worstIdx = static_cast<int>(i);
                }
            }
            for (auto& e : list) {
                if (!e.alive) continue;
                if (lab.steps <= e.steps && lab.need <= e.need &&
                    rtdetail::endFuelIfFull(lab, cap) >= rtdetail::endFuelIfFull(e, cap))
                    e.alive = false;  // TẮT CỜ, không xoá
            }
            if (aliveCount >= maxLabels_) {
                if (worstIdx < 0 || worstSteps <= lab.steps) return;
                list[worstIdx].alive = false;
            }
            list.push_back(lab);
            pq.push({lab.steps, cell, static_cast<int>(list.size()) - 1});
        };

        offer(target, rtdetail::BackLabel{0, 0, 0, false, -1, 0, true});

        while (!pq.empty()) {
            QItem item = pq.top();
            pq.pop();
            const rtdetail::BackLabel lab = out[item.cell][item.idx];
            if (!out[item.cell][item.idx].alive) continue;

            if (!lab.refilled && (hubBits_[item.cell] & mask) != 0) {
                rtdetail::BackLabel refilledLab = lab;
                refilledLab.need = 0;
                refilledLab.post = lab.need;
                refilledLab.refilled = true;
                offer(item.cell, refilledLab);
            }

            // Nới ngược: ô kề v đi TỚI item.cell, tốn chi phí của CHÍNH v.
            for (int v : neighbors_[item.cell]) {
                hexpath::MoveCost mc = costAt(v);
                if (!mc.passable) continue;
                rtdetail::BackLabel next;
                next.steps = lab.steps + mc.steps;
                next.need = lab.need + mc.fuel;
                // Nước đi v -> item.cell nằm TRƯỚC lần nạp (nếu có) ở phía sau,
                // nên không tính vào `post`.
                next.post = lab.refilled ? lab.post : next.need;
                next.refilled = lab.refilled;
                next.nextCell = item.cell;
                next.nextIdx = item.idx;
                offer(v, next);
            }
        }
    }

    // Dựng lại dãy ô ĐẾN từ một nhãn (đi xuôi theo con trỏ next).
    std::vector<int> reconstruct(const Labels& labels, int fromCell, int idx) const {
        std::vector<int> cells;
        int cell = fromCell, i = idx;
        while (true) {
            const auto& lab = labels[cell][i];
            if (lab.nextCell < 0) break;
            cells.push_back(lab.nextCell);
            i = lab.nextIdx;
            cell = lab.nextCell;
            if (cells.size() > static_cast<size_t>(maxSteps_) + 2) break;  // chặn an toàn
        }
        return cells;
    }

    void cycleOption(int start, int fuel, uint32_t mask, int maxSteps,
                     std::vector<PathOption>& out) const {
        const int cap = std::max(0, match_->fuelCapacity);
        hexpath::MoveCost mcStart = costAt(start);
        if (!mcStart.passable) return;
        int best = -1, bestSteps = std::numeric_limits<int>::max(), bestFuel = -1;
        for (int v : neighbors_[start]) {
            hexpath::MoveCost mcV = costAt(v);
            if (!mcV.passable) continue;
            int steps = mcStart.steps + mcV.steps;
            if (steps > maxSteps || steps >= bestSteps) continue;
            int f = fuel;
            bool hubStart = (hubBits_[start] & mask) != 0;
            bool hubV = (hubBits_[v] & mask) != 0;
            if (f < mcStart.fuel) continue;
            f = (hubStart && mcStart.steps >= 2) ? cap : f - mcStart.fuel;
            if (hubV) f = cap;
            if (f < mcV.fuel) continue;
            f = (hubV && mcV.steps >= 2) ? cap : f - mcV.fuel;
            if (hubStart) f = cap;
            best = v;
            bestSteps = steps;
            bestFuel = f;
        }
        if (best < 0) return;
        PathOption p;
        p.cells = {best, start};
        p.steps = bestSteps;
        p.endFuel = bestFuel;
        out.push_back(std::move(p));
    }

    void buildQuery(int fromCell, int fuel, uint32_t mask, int target, int maxSteps,
                    std::vector<PathOption>& out) {
        const int n = match_->grid.width * match_->grid.height;
        if (fromCell < 0 || fromCell >= n || target < 0 || target >= n) return;
        if (fromCell == target) {
            cycleOption(fromCell, fuel, mask, maxSteps, out);
            return;
        }
        const int cap = std::max(0, match_->fuelCapacity);
        const Labels& labels = table(mask, target);
        const auto& list = labels[fromCell];
        struct UngVien { int steps, endFuel, idx; };
        std::vector<UngVien> uv;
        uv.reserve(list.size());
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& lab = list[i];
            if (!lab.alive) continue;
            if (lab.steps > maxSteps) continue;
            if (lab.need > fuel) continue;  // không đủ xăng để đi cách này
            uv.push_back({lab.steps, lab.refilled ? cap - lab.post : fuel - lab.need,
                          static_cast<int>(i)});
        }
        std::sort(uv.begin(), uv.end(), [](const UngVien& a, const UngVien& b) {
            if (a.steps != b.steps) return a.steps < b.steps;
            return a.endFuel > b.endFuel;
        });
        std::vector<PathOption> keep;
        int bestFuel = -1;
        for (const auto& u : uv) {
            if (u.endFuel > bestFuel) {
                bestFuel = u.endFuel;
                PathOption p;
                p.steps = u.steps;
                p.endFuel = u.endFuel;
                p.cells = reconstruct(labels, fromCell, u.idx);
                if (p.cells.empty()) continue;
                keep.push_back(std::move(p));
            }
        }
        out = std::move(keep);
    }

    const hexsim::Match* match_;
    std::vector<HubWindow> hubs_;
    int maxSteps_;
    int maxLabels_;
    std::vector<std::vector<int>> neighbors_;
    std::vector<uint32_t> hubBits_;
    std::map<TableKey, Labels> tables_;
    long long tablesBuilt_ = 0;
};

}  // namespace hexplanner
