#pragma once

#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "hex_grid.hpp"
#include "pathfinding.hpp"

// Bộ mô phỏng local cho HEXUDON (Procon Việt Nam 2026), dựng lại từ thể lệ đã
// đọc để luyện chiến thuật trước khi có API thật của BTC. Hai chỗ thể lệ mô tả
// mức "tóm lược" (không phải đặc tả kỹ thuật đầy đủ), nên mô phỏng này đưa ra
// một cách hiểu CỤ THỂ, có ghi rõ giả định — khi có "Tài liệu API" chính thức,
// đối chiếu lại và chỉnh nếu sai:
//
//   (1) "Lưu lượng giao thông = tổng số bước dừng lại của mọi tác nhân" — mô
//       phỏng này tính: mỗi step mà một tác nhân đang "ở" một ô (kể cả các
//       step nó đang trả chi phí để RỜI ô đó khi di chuyển, lẫn khi chủ động
//       đợi) cộng 1 vào tải của ô đó, gộp mọi đội, không chia theo đội ở bước
//       này (việc chia cho số đội áp dụng khi suy ra trạng thái đường, theo
//       đúng công thức mục 4).
//   (2) "Mỗi xe tuần tra chỉ thu ở lần ghé đầu tiên mỗi điểm mỗi ngày" được
//       hiểu là giới hạn theo TỪNG xe (agent), không phải theo cả đội — nên
//       nhiều xe tuần tra cùng đội có thể cùng thu tại 1 điểm trong 1 ngày,
//       tối đa đến khi kho dự trữ (riêng của đội đó) về 0. Cách hiểu này khớp
//       với chi tiết "kho tối đa từ 1 đến số tác nhân/đội" trong thể lệ.
namespace hexsim {

enum class VehicleType { Patrol, Refuel };

struct AgentState {
    int id = 0;
    VehicleType type = VehicleType::Patrol;
    hex::Offset pos;
    int fuel = 0;  // vô nghĩa với Refuel (luôn coi như đầy/vô hạn)
};

enum class ActionType { Move, Wait };
struct Action {
    ActionType type;
    hex::Offset target;   // dùng khi Move: phải là ô kề của vị trí hiện tại
    int waitSteps = 0;    // dùng khi Wait
};

struct Destination {
    hex::Offset pos;
    int franchiseId = 0;  // loại udon — vị trí & chuỗi không đổi suốt trận
    int maxStock = 1;
};

struct TeamState {
    std::vector<AgentState> agents;
    std::vector<int> stock;  // stock[destIndex], riêng của đội, bổ sung đầy đầu mỗi ngày

    std::set<int> distinctTypesEver;      // tiêu chí thắng #1
    long long cumulativeDistinctTypesPerDay = 0;  // tiêu chí thắng #2
    long long totalPortionsCollected = 0;         // tiêu chí thắng #3

    std::set<std::pair<int, int>> visitedTodayByAgentDest;  // (agentId, destIndex), reset mỗi ngày
    std::set<int> distinctTypesToday;                        // reset mỗi ngày
    long long fuelDelivered = 0;
    long long refuelEvents = 0;
    // [NK-31] So luot xe toi noi ma kho DA CAN — cong suc di toi do la vut di.
    // Chi de DO co che; khong anh huong luat choi.
    long long wastedVisits = 0;

private:
    friend struct Match;
    struct ActiveAction {
        bool busy = false;
        ActionType type = ActionType::Wait;
        hex::Offset moveTarget{};
        int remaining = 0;
    };
    std::vector<std::vector<Action>> pendingQueue;  // hàng đợi lệnh còn lại của từng agent
    std::vector<ActiveAction> active;               // action đang thực thi của từng agent
};

struct Match {
    hexpath::Grid grid;
    std::vector<Destination> destinations;
    std::vector<TeamState> teams;
    std::vector<int> stepsPerDay;  // độ dài mỗi ngày (mục 2: 4..10 ngày)
    int fuelCapacity = 0;          // dung lượng nhiên liệu tối đa xe tuần tra, như nhau mọi đội
    int busyThreshold = 0;         // ngưỡng đông đúc (tham số hoá theo trận, mục 4)
    int jamThreshold = 0;          // ngưỡng ùn tắc

    int currentDay = -1;  // -1 = chưa bắt đầu; 0-based nội bộ, hiển thị là "Ngày currentDay+1"
    std::vector<std::vector<int>> loadHistory;  // loadHistory[ngày][cellIndex], gộp mọi đội
    // Vị trí HIỆN TẠI (đầu ngày) các tác nhân đội KHÁC — server cấp qua trường
    // "others" (mục 4: lưu lượng phải tính theo tất cả các đội). Chỉ có ý
    // nghĩa trong trận thật (client tự nạp qua applyDayState); rỗng khi mô
    // phỏng/arena tự sinh (không có đối thủ thật để biết vị trí).
    std::vector<int> otherAgentCells;

    int destIndexAt(const hex::Offset& o) const {
        for (size_t i = 0; i < destinations.size(); ++i)
            if (destinations[i].pos == o) return static_cast<int>(i);
        return -1;
    }

    // Mục 8 "Tham số đầu ngày": set vị trí/nhiên liệu (chỉ Ngày 1), bổ sung kho
    // đầy, tính lại trạng thái đường, và reset các bộ đếm "trong ngày".
    void startDay() {
        ++currentDay;
        for (auto& team : teams) {
            team.stock.resize(destinations.size());
            for (size_t i = 0; i < destinations.size(); ++i) team.stock[i] = destinations[i].maxStock;
            team.visitedTodayByAgentDest.clear();
            team.distinctTypesToday.clear();
            team.pendingQueue.assign(team.agents.size(), {});
            team.active.assign(team.agents.size(), {});
            if (currentDay == 0) {
                for (auto& a : team.agents)
                    if (a.type == VehicleType::Patrol) a.fuel = fuelCapacity;
            }
        }
        applyRoadStateForDay();
        loadHistory.push_back(std::vector<int>(grid.width * grid.height, 0));
    }

    // Mục 4: trạng thái đường của Ngày D dựa trên lưu lượng 2 ngày trước (Ngày
    // 1 luôn thông thoáng; Ngày 2 chỉ theo lưu lượng Ngày 1).
    void applyRoadStateForDay() {
        int numTeams = static_cast<int>(teams.size());
        for (int idx = 0; idx < grid.width * grid.height; ++idx) {
            if (grid.cells[idx].terrain != hexpath::Terrain::Road) continue;
            if (currentDay == 0) {
                grid.cells[idx].roadState = hexpath::RoadState::Clear;
                continue;
            }
            long long load = 0;
            if (currentDay == 1) {
                load = loadHistory[0][idx];
            } else {
                load = loadHistory[currentDay - 2][idx] + loadHistory[currentDay - 1][idx];
            }
            double flow = numTeams > 0 ? static_cast<double>(load) / numTeams : 0.0;
            if (flow >= jamThreshold)
                grid.cells[idx].roadState = hexpath::RoadState::Jammed;
            else if (flow >= busyThreshold)
                grid.cells[idx].roadState = hexpath::RoadState::Busy;
            else
                grid.cells[idx].roadState = hexpath::RoadState::Clear;
        }
    }

    // Nạp hành động trong ngày cho 1 agent của 1 đội (gọi trước executeDay()).
    void queueActions(int teamIdx, int agentIdx, std::vector<Action> actions) {
        teams[teamIdx].pendingQueue[agentIdx] = std::move(actions);
    }

    // Mô phỏng từng step trong ngày: khởi động action tiếp theo khi agent rảnh,
    // tick action đang chạy, áp dụng kết quả khi hoàn tất (di chuyển/thu udon/tiếp liệu).
    void executeDay() {
        const int steps = stepsPerDay[currentDay];
        auto& load = loadHistory[currentDay];

        for (int step = 0; step < steps; ++step) {
            // Pha 1: agent rảnh thì lấy lệnh tiếp theo và xác thực tính hợp lệ NGAY LÚC NÀY.
            for (auto& team : teams) {
                for (size_t ai = 0; ai < team.agents.size(); ++ai) {
                    auto& active = team.active[ai];
                    if (active.busy) continue;
                    auto& queue = team.pendingQueue[ai];
                    if (queue.empty()) continue;
                    Action act = queue.front();
                    queue.erase(queue.begin());
                    AgentState& agent = team.agents[ai];

                    if (act.type == ActionType::Wait) {
                        if (act.waitSteps <= 0) continue;  // lệnh rỗng, bỏ qua
                        active = {true, ActionType::Wait, {}, act.waitSteps};
                        continue;
                    }

                    // Move: phải là ô kề hợp lệ và đi được.
                    auto nbs = hex::neighbors(agent.pos, grid.width, grid.height);
                    bool isNeighbor = std::any_of(nbs.begin(), nbs.end(),
                                                   [&](auto& o) { return o == act.target; });
                    hexpath::MoveCost mc = hexpath::moveCostOf(grid.at(agent.pos));
                    bool targetPassable = hexpath::moveCostOf(grid.at(act.target)).passable;
                    bool isPatrol = agent.type == VehicleType::Patrol;
                    int fuelNeeded = isPatrol ? mc.fuel : 0;

                    if (!isNeighbor || !mc.passable || !targetPassable ||
                        mc.steps > steps - step || (isPatrol && agent.fuel < fuelNeeded)) {
                        continue;  // "lệnh không hợp lệ" (mục 6) -> bỏ qua, agent đứng yên tick này
                    }
                    if (isPatrol) agent.fuel -= fuelNeeded;  // trừ nhiên liệu ngay khi lệnh bắt đầu
                    active = {true, ActionType::Move, act.target, mc.steps};
                }
            }

            // Pha 2: mọi agent đang bận action thì tick 1 bước, cộng tải giao thông
            // tại VỊ TRÍ HIỆN TẠI (ô nguồn khi đang di chuyển, ô đứng khi đang đợi).
            for (auto& team : teams) {
                for (size_t ai = 0; ai < team.agents.size(); ++ai) {
                    auto& active = team.active[ai];
                    if (!active.busy) continue;
                    AgentState& agent = team.agents[ai];
                    ++load[hex::offsetToIndex(agent.pos, grid.width)];
                    --active.remaining;
                    if (active.remaining > 0) continue;

                    if (active.type == ActionType::Move) {
                        agent.pos = active.moveTarget;
                        if (agent.type == VehicleType::Patrol) tryCollect(team, ai);
                    }
                    active.busy = false;
                }
            }

            // Pha 3: xe tiếp liệu cùng ô với xe tuần tra >=1 bước -> nạp đầy
            // (thể lệ mục 53: "ở cùng ô với một xe tuần tra trong một hoặc
            // nhiều bước, nhiên liệu của xe tuần tra sẽ tự động được nạp đầy").
            //
            // XE ĐANG GIỮA MỘT NƯỚC ĐI THÌ KHÔNG TÍNH. Trong lúc di chuyển,
            // `agent.pos` vẫn là ô NGUỒN cho tới khi nước đi xong, nên nếu không
            // loại trừ thì một xe đang rời ô c vẫn được coi là "ở" c và được nạp
            // bởi xe tiếp liệu vừa tới c — máy chủ KHÔNG tính vậy.
            //
            // Bằng chứng: m-4182 ngày 9, xe 2 rời ô 595 ở bước 21 (nước đi 2
            // bước), xe tiếp liệu tới 595 ở bước 22. Mô hình cũ cấp đầy bình;
            // máy chủ loại cả bản với E_NO_FUEL ở bước 114. Xem chú thích đầy đủ
            // ở hexwire::validateEncodedPlan.
            for (auto& team : teams) {
                for (size_t ai = 0; ai < team.agents.size(); ++ai) {
                    auto& agent = team.agents[ai];
                    if (agent.type != VehicleType::Patrol) continue;
                    const auto& act = team.active[ai];
                    if (act.busy && act.type == ActionType::Move) continue;  // đang giữa nước đi
                    bool refuelPresent = std::any_of(
                        team.agents.begin(), team.agents.end(), [&](const AgentState& other) {
                            return other.type == VehicleType::Refuel && other.pos == agent.pos;
                        });
                    if (refuelPresent) {
                        if (agent.fuel < fuelCapacity) {
                            team.fuelDelivered += fuelCapacity - agent.fuel;
                            ++team.refuelEvents;
                        }
                        agent.fuel = fuelCapacity;
                    }
                }
            }
        }

        for (auto& team : teams) {
            team.cumulativeDistinctTypesPerDay += static_cast<long long>(team.distinctTypesToday.size());
        }
    }

    void tryCollect(TeamState& team, size_t agentIdx) {
        AgentState& agent = team.agents[agentIdx];
        int di = destIndexAt(agent.pos);
        if (di < 0) return;
        auto key = std::make_pair(static_cast<int>(agentIdx), di);
        if (team.visitedTodayByAgentDest.count(key)) return;  // xe này đã ghé điểm này hôm nay
        team.visitedTodayByAgentDest.insert(key);
        if (team.stock[di] <= 0) {
            ++team.wastedVisits;  // [NK-31] toi noi ma kho da can -> lang phi
            return;
        }
        --team.stock[di];
        ++team.totalPortionsCollected;
        int type = destinations[di].franchiseId;
        team.distinctTypesEver.insert(type);
        team.distinctTypesToday.insert(type);
    }

    // Mục 9, 4 tiêu chí đầu (tiêu chí #4 "thời gian phản hồi" chỉ có trong trận
    // thật qua mạng, không áp dụng cho mô phỏng local). Trả -1 nếu hoà tuyệt đối
    // trên cả 3 tiêu chí đầu (khi đó thể lệ quy định tung xúc xắc/tuyên bố hoà).
    int determineWinner() const {
        int best = -1;
        std::tuple<int, long long, long long> bestScore{-1, -1, -1};
        bool tie = false;
        for (size_t i = 0; i < teams.size(); ++i) {
            std::tuple<int, long long, long long> score{
                static_cast<int>(teams[i].distinctTypesEver.size()),
                teams[i].cumulativeDistinctTypesPerDay, teams[i].totalPortionsCollected};
            if (score > bestScore) {
                bestScore = score;
                best = static_cast<int>(i);
                tie = false;
            } else if (score == bestScore) {
                tie = true;
            }
        }
        return tie ? -1 : best;
    }
};

}  // namespace hexsim
