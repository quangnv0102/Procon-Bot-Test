#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "hex_grid.hpp"
#include "json.hpp"
#include "pathfinding.hpp"
#include "planner.hpp"
#include "simulator.hpp"

// Adapter giữa wire format chính thức của HEXUDON và cấu trúc nội bộ:
//
//   - Setup trước trận: {startsAt, daySeconds, daySteps, map{height,width,cells},
//     spots[{brand,pos,stocks}], agents[], fuelLimits, players, busyThreshold,
//     jammedThreshold}. cells: 0 đất trống, 1 đường, 2 núi, 3 ao.
//   - State đầu ngày: {endsAt, day, agents[{kind,pos,fuel}], others[], traffics[{pos,status}]}.
//   - Trả lời loại agent: [0,1,...] (0 tuần tra, 1 tiếp liệu).
//   - Trả lời kế hoạch: mỗi agent một mảng; 0..5 = hướng di chuyển (0 trên-trái,
//     theo chiều kim đồng hồ), số <= -1 = đứng yên bấy nhiêu bước. Tổng số bước
//     của từng agent PHẢI khớp đúng số bước của ngày; một agent sai là cả đội
//     bị từ chối (thể lệ mục "Định dạng trả lời kế hoạch hành động").
namespace hexwire {

// Bảng hướng 0..5 theo (dcol, drow), lưới even-r (hàng CHẴN lệch phải):
// 0 trên-trái, 1 trên-phải, 2 phải, 3 dưới-phải, 4 dưới-trái, 5 trái.
inline constexpr int kDirEven[6][2] = {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 0}};
inline constexpr int kDirOdd[6][2] = {{-1, -1}, {0, -1}, {1, 0}, {0, 1}, {-1, 1}, {-1, 0}};

inline std::optional<int> applyDirection(int cell, int dir, int width, int height) {
    if (dir < 0 || dir > 5) return std::nullopt;
    int row = cell / width, col = cell % width;
    const auto& d = (row % 2 == 0) ? kDirEven[dir] : kDirOdd[dir];
    int nc = col + d[0], nr = row + d[1];
    if (nc < 0 || nc >= width || nr < 0 || nr >= height) return std::nullopt;
    return nr * width + nc;
}

inline std::optional<int> directionBetween(int from, int to, int width, int height) {
    for (int dir = 0; dir < 6; ++dir)
        if (applyDirection(from, dir, width, height) == to) return dir;
    return std::nullopt;
}

// ---- Setup ----
struct Setup {
    int width = 0, height = 0;
    long long startsAt = 0;
    std::vector<int> daySeconds;
    std::vector<int> daySteps;
    hexpath::Grid grid;
    std::vector<hexsim::Destination> destinations;
    std::vector<hex::Offset> starts;
    int fuelLimit = 0;
    int players = 0;
    int busyThreshold = 0;
    int jammedThreshold = 0;
};

inline std::optional<Setup> parseSetup(const json::Value& v, std::string* error = nullptr) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return std::nullopt;
    };
    const auto& map = v["map"];
    Setup s;
    s.width = static_cast<int>(map["width"].asInt());
    s.height = static_cast<int>(map["height"].asInt());
    if (s.width < 1 || s.height < 1) return fail("map.width/height không hợp lệ");
    const auto& cells = map["cells"];
    if (!cells.isArray()) return fail("map.cells thiếu");
    s.grid.width = s.width;
    s.grid.height = s.height;
    for (const auto& rowValue : cells.asArray()) {
        // cells có thể là mảng lồng theo hàng (ví dụ chính thức) hoặc phẳng.
        const auto appendCell = [&](long long t) {
            hexpath::CellType cell;
            switch (t) {
                case 1: cell.terrain = hexpath::Terrain::Road; break;
                case 2: cell.terrain = hexpath::Terrain::Mountain; break;
                case 3: cell.terrain = hexpath::Terrain::Pond; break;
                default: cell.terrain = hexpath::Terrain::Plains; break;
            }
            s.grid.cells.push_back(cell);
        };
        if (rowValue.isArray()) {
            for (const auto& cellValue : rowValue.asArray()) appendCell(cellValue.asInt());
        } else {
            appendCell(rowValue.asInt());
        }
    }
    if (static_cast<int>(s.grid.cells.size()) != s.width * s.height)
        return fail("map.cells sai kích thước");

    for (const auto& spot : v["spots"].asArray()) {
        int pos = static_cast<int>(spot["pos"].asInt(-1));
        if (pos < 0 || pos >= s.width * s.height) return fail("spot.pos ngoài bản đồ");
        s.destinations.push_back({hex::indexToOffset(pos, s.width),
                                  static_cast<int>(spot["brand"].asInt()),
                                  static_cast<int>(spot["stocks"].asInt(1))});
    }
    for (const auto& agent : v["agents"].asArray()) {
        int pos = static_cast<int>(agent.asInt(-1));
        if (pos < 0 || pos >= s.width * s.height) return fail("agents[i] ngoài bản đồ");
        s.starts.push_back(hex::indexToOffset(pos, s.width));
    }
    if (s.starts.empty()) return fail("setup không có agent nào");

    s.startsAt = v["startsAt"].asInt();
    for (const auto& x : v["daySeconds"].asArray())
        s.daySeconds.push_back(static_cast<int>(x.asInt()));
    for (const auto& x : v["daySteps"].asArray())
        s.daySteps.push_back(static_cast<int>(x.asInt()));
    if (s.daySteps.empty()) return fail("daySteps rỗng");
    s.fuelLimit = static_cast<int>(v["fuelLimits"].asInt(20));
    s.players = static_cast<int>(v["players"].asInt(2));
    s.busyThreshold = static_cast<int>(v["busyThreshold"].asInt(1 << 20));
    s.jammedThreshold = static_cast<int>(v["jammedThreshold"].asInt(1 << 20));
    return s;
}

// ---- State đầu ngày ----
struct AgentState {
    int kind = 0;  // 0 tuần tra, 1 tiếp liệu
    int pos = 0;
    int fuel = 0;
};

struct DayState {
    long long endsAt = 0;
    int day = 0;
    std::vector<AgentState> agents;                 // đội mình, đúng thứ tự setup
    std::vector<std::pair<int, int>> traffics;      // (pos, status 0/1/2)
    std::vector<int> otherAgentCells;  // vị trí HIỆN TẠI mọi tác nhân đội khác (mục 4: lưu lượng tính theo TẤT CẢ các đội)
};

inline std::optional<DayState> parseDayState(const json::Value& v, std::string* error = nullptr) {
    if (!v["agents"].isArray()) {
        if (error) *error = "state.agents thiếu";
        return std::nullopt;
    }
    DayState s;
    s.endsAt = v["endsAt"].asInt();
    s.day = static_cast<int>(v["day"].asInt());
    for (const auto& a : v["agents"].asArray()) {
        s.agents.push_back({static_cast<int>(a["kind"].asInt()),
                            static_cast<int>(a["pos"].asInt()),
                            static_cast<int>(a["fuel"].asInt())});
    }
    for (const auto& t : v["traffics"].asArray())
        s.traffics.push_back({static_cast<int>(t["pos"].asInt()),
                              static_cast<int>(t["status"].asInt())});
    for (const auto& team : v["others"].asArray())
        for (const auto& a : team["agents"].asArray())
            s.otherAgentCells.push_back(static_cast<int>(a["pos"].asInt()));
    return s;
}

// ---- Mã hoá trả lời ----
inline json::Value encodeAssignment(const std::vector<hexsim::VehicleType>& kinds) {
    json::Array arr;
    for (auto k : kinds) arr.push_back(k == hexsim::VehicleType::Refuel ? 1 : 0);
    return json::Value(std::move(arr));
}

// Đổi chuỗi Action nội bộ của một agent thành mảng wire (hướng/-wait), đồng
// thời đệm Wait cuối cho TRÒN đúng stepsToday (bắt buộc theo thể lệ). Trả
// nullopt nếu gặp bước di chuyển không mã hoá được (ô không kề — bug planner).
inline std::optional<std::vector<int>> encodeAgentPlan(
    const hexpath::Grid& grid, int startCell, const std::vector<hexsim::Action>& actions,
    int stepsToday) {
    std::vector<int> out;
    int cell = startCell;
    int used = 0;
    for (const auto& action : actions) {
        if (action.type == hexsim::ActionType::Wait) {
            if (action.waitSteps <= 0) continue;
            // Gộp wait liên tiếp cho gọn payload.
            if (!out.empty() && out.back() < 0) out.back() -= action.waitSteps;
            else out.push_back(-action.waitSteps);
            used += action.waitSteps;
            continue;
        }
        int target = hex::offsetToIndex(action.target, grid.width);
        auto dir = directionBetween(cell, target, grid.width, grid.height);
        if (!dir) return std::nullopt;
        out.push_back(*dir);
        used += hexpath::moveCostOf(grid.cells[cell]).steps;  // Chi phí theo ô NGUỒN
        cell = target;
    }
    if (used > stepsToday) return std::nullopt;
    if (used < stepsToday) {
        if (!out.empty() && out.back() < 0) out.back() -= stepsToday - used;
        else out.push_back(-(stepsToday - used));
    }
    return out;
}

// Kế hoạch "an toàn tuyệt đối": mọi agent đứng yên tròn ngày.
inline json::Value allWaitPlan(size_t agentCount, int stepsToday) {
    json::Array arr;
    for (size_t i = 0; i < agentCount; ++i)
        arr.push_back(json::Array{json::Value(-stepsToday)});
    return json::Value(std::move(arr));
}

// Mã hoá toàn đội. Trước khi đệm wait, nếu một agent kết thúc ngày trên Ô
// ĐƯỜNG mà còn dư bước + nhiên liệu thì bước sang ô kề không phải đường rồi
// mới đứng: mỗi bước "dừng lại" trên ô đường bị tính vào lưu lượng (mục 4) —
// đậu cả buổi trên đường là tự tạo ùn tắc cho chính mình ngày mai.
inline std::optional<json::Value> encodeDayActions(
    const hexpath::Grid& grid, const std::vector<AgentState>& agents,
    std::vector<std::vector<hexsim::Action>> actions, int stepsToday) {
    if (agents.size() != actions.size()) return std::nullopt;
    json::Array arr;
    for (size_t ai = 0; ai < agents.size(); ++ai) {
        // Tính ô + nhiên liệu + số bước còn lại sau kế hoạch hiện có.
        int cell = agents[ai].pos;
        int fuel = agents[ai].fuel;
        int used = 0;
        bool patrol = agents[ai].kind == 0;
        for (const auto& action : actions[ai]) {
            if (action.type == hexsim::ActionType::Wait) {
                used += action.waitSteps;
            } else {
                hexpath::MoveCost mc = hexpath::moveCostOf(grid.cells[cell]);
                used += mc.steps;
                if (patrol) fuel -= mc.fuel;
                cell = hex::offsetToIndex(action.target, grid.width);
            }
        }
        if (grid.cells[cell].terrain == hexpath::Terrain::Road) {
            hexpath::MoveCost mc = hexpath::moveCostOf(grid.cells[cell]);
            int bestNext = -1;
            for (const auto& no :
                 hex::neighbors(hex::indexToOffset(cell, grid.width), grid.width, grid.height)) {
                int next = hex::offsetToIndex(no, grid.width);
                const auto& t = grid.cells[next].terrain;
                if (t == hexpath::Terrain::Pond || t == hexpath::Terrain::Road) continue;
                if (used + mc.steps > stepsToday) continue;
                if (patrol && fuel < mc.fuel) continue;
                if (bestNext < 0 || grid.cells[next].terrain == hexpath::Terrain::Plains)
                    bestNext = next;
            }
            if (bestNext >= 0)
                actions[ai].push_back(
                    {hexsim::ActionType::Move, hex::indexToOffset(bestNext, grid.width), 0});
        }
        auto encoded = encodeAgentPlan(grid, agents[ai].pos, actions[ai], stepsToday);
        if (!encoded) return std::nullopt;
        json::Array plan;
        for (int x : *encoded) plan.push_back(x);
        arr.push_back(std::move(plan));
    }
    return json::Value(std::move(arr));
}

// ---- Mirror: dựng/duy trì hexsim::Match nội bộ khớp trạng thái server ----
//
// Server là nguồn sự thật cho vị trí/nhiên liệu (đầu ngày) và trạng thái đường;
// mirror mô phỏng phần còn lại (kho, loại đã thu) — chính xác vì kho độc lập
// theo đội và trạng thái đường không đổi trong ngày.
inline hexsim::Match buildMirror(const Setup& setup,
                                 const std::vector<hexsim::VehicleType>& kinds) {
    hexsim::Match m;
    m.grid = setup.grid;
    m.destinations = setup.destinations;
    m.stepsPerDay = setup.daySteps;
    m.fuelCapacity = setup.fuelLimit;
    m.busyThreshold = setup.busyThreshold;
    m.jamThreshold = setup.jammedThreshold;
    hexsim::TeamState team;
    for (size_t i = 0; i < setup.starts.size(); ++i)
        team.agents.push_back({static_cast<int>(i),
                               i < kinds.size() ? kinds[i] : hexsim::VehicleType::Patrol,
                               setup.starts[i], 0});
    m.teams = {team};
    return m;
}

// Đồng bộ mirror với state đầu ngày từ server (gọi SAU m.startDay()).
inline void applyDayState(hexsim::Match& m, const DayState& state) {
    auto& team = m.teams[0];
    for (size_t i = 0; i < team.agents.size() && i < state.agents.size(); ++i) {
        team.agents[i].pos = hex::indexToOffset(state.agents[i].pos, m.grid.width);
        team.agents[i].fuel = state.agents[i].fuel;
        // LOẠI XE cũng phải tin server, không phải tin đội hình MÌNH ĐÃ NỘP.
        // Bug thật, mất trắng một trận (BTC, 2026-08-04, m-1482): đội hình nộp
        // muộn bị server trả `E_STALE_DAY: trận đã bắt đầu`, `valid:false`, và
        // server dùng mặc định TOÀN XE TUẦN TRA. Bot không hề kiểm tra kết quả
        // đó nên vẫn đinh ninh có 1 xe tiếp liệu, rồi lập lộ trình dựa vào
        // việc được nạp tại hub — trong khi trên server KHÔNG CÓ xe tiếp liệu
        // nào. Hậu quả: xe cạn xăng giữa ngày, server từ chối kế hoạch 9/10
        // ngày với E_NO_FUEL, chỉ được 68 phần (so với 400 khi bình thường).
        // Đồng bộ ở đây phủ MỌI nguyên nhân gây lệch (nộp muộn, bị từ chối vì
        // lý do khác, BTC đổi luật...) chứ không riêng một trường hợp.
        team.agents[i].type = state.agents[i].kind == 1 ? hexsim::VehicleType::Refuel
                                                        : hexsim::VehicleType::Patrol;
        // Server báo fuel vượt fuelLimits của setup -> tin server, nới trần để
        // Dijkstra (đánh index theo mức nhiên liệu) không tràn.
        m.fuelCapacity = std::max(m.fuelCapacity, state.agents[i].fuel);
    }
    m.otherAgentCells = state.otherAgentCells;
    for (auto& cell : m.grid.cells)
        if (cell.terrain == hexpath::Terrain::Road) cell.roadState = hexpath::RoadState::Clear;
    for (auto [pos, status] : state.traffics) {
        if (pos < 0 || pos >= static_cast<int>(m.grid.cells.size())) continue;
        if (m.grid.cells[pos].terrain != hexpath::Terrain::Road) continue;
        m.grid.cells[pos].roadState = status == 2   ? hexpath::RoadState::Jammed
                                      : status == 1 ? hexpath::RoadState::Busy
                                                    : hexpath::RoadState::Clear;
    }
}

}  // namespace hexwire
