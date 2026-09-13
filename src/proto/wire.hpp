#pragma once
// Định dạng dây HEXUDON <-> cấu trúc nội bộ: parse setup/day_state, mã hoá đội hình và kế hoạch, kiểm gói tin trước khi gửi, mirror.

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "game/hex_grid.hpp"
#include "proto/json.hpp"
#include "game/pathfinding.hpp"
#include "plan/planner.hpp"
#include "game/simulator.hpp"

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

// ---- KIỂM ĐÚNG THỨ SẮP GỬI, Ở ĐÚNG DẠNG SẮP GỬI ----
inline bool validateEncodedPlan(const hexpath::Grid& grid,
                                const std::vector<AgentState>& agents,
                                const json::Value& payload, int stepsToday, int fuelCapacity,
                                std::vector<int>* xeHong = nullptr,
                                std::string* reason = nullptr) {
    if (!payload.isArray() || payload.size() != agents.size()) {
        if (reason) *reason = "payload khong khop so agent";
        return false;
    }
    struct Khoang { int cell; int tu; int den; };

    // Dựng khoảng thời gian-vị trí của một agent từ dãy hướng đã mã hoá.
    // Trả nullopt nếu chính dãy đó đã không hợp lệ (hướng lạ, ô không kề/ao).
    auto duongDi = [&](size_t ai, std::vector<Khoang>* ra, int* tongBuoc) -> bool {
        int cell = agents[ai].pos;
        int t = 0;
        const json::Value& p = payload[ai];
        if (!p.isArray()) return false;
        for (size_t k = 0; k < p.size(); ++k) {
            long long x = p[k].asInt(0);
            if (x < 0) {  // đợi
                if (ra) ra->push_back({cell, t, t + static_cast<int>(-x)});
                t += static_cast<int>(-x);
                continue;
            }
            auto next = applyDirection(cell, static_cast<int>(x), grid.width, grid.height);
            if (!next) return false;  // hướng ra ngoài lưới
            hexpath::MoveCost mc = hexpath::moveCostOf(grid.cells[cell]);
            if (!mc.passable || !hexpath::moveCostOf(grid.cells[*next]).passable) return false;
            if (ra) ra->push_back({cell, t, t + mc.steps});
            t += mc.steps;
            cell = *next;
        }
        if (ra) ra->push_back({cell, t, stepsToday});
        if (tongBuoc) *tongBuoc = t;
        return true;
    };

    std::vector<Khoang> khoangNap;
    bool coXeTiepLieu = false;
    for (size_t ai = 0; ai < agents.size(); ++ai) {
        if (agents[ai].kind != 1) continue;
        coXeTiepLieu = true;
        if (!duongDi(ai, &khoangNap, nullptr)) {
            if (xeHong) xeHong->push_back(static_cast<int>(ai));
            if (reason) *reason = "lo trinh xe tiep lieu khong hop le";
        }
    }
    auto duocNap = [&](int c, int a, int b) {
        if (!coXeTiepLieu) return false;
        for (const auto& k : khoangNap)
            if (k.cell == c && k.tu <= b && a < k.den) return true;
        return false;
    };

    bool ok = true;
    for (size_t ai = 0; ai < agents.size(); ++ai) {
        const bool patrol = agents[ai].kind == 0;
        int cell = agents[ai].pos;
        int fuel = agents[ai].fuel;
        int t = 0;
        auto hong = [&](const std::string& why) {
            ok = false;
            if (xeHong) xeHong->push_back(static_cast<int>(ai));
            if (reason && reason->empty())
                *reason = "xe " + std::to_string(ai) + " (buoc " + std::to_string(t) + "): " + why;
        };
        const json::Value& p = payload[ai];
        if (!p.isArray()) { hong("khong phai mang"); continue; }
        bool loi = false;
        for (size_t k = 0; k < p.size() && !loi; ++k) {
            long long x = p[k].asInt(0);
            if (x < 0) {
                t += static_cast<int>(-x);
                if (patrol && duocNap(cell, t + static_cast<int>(x), t)) fuel = fuelCapacity;
                continue;
            }
            if (x > 5) { hong("huong khong hop le"); loi = true; break; }
            auto next = applyDirection(cell, static_cast<int>(x), grid.width, grid.height);
            if (!next) { hong("o dich ngoai luoi"); loi = true; break; }
            hexpath::MoveCost mc = hexpath::moveCostOf(grid.cells[cell]);
            if (!mc.passable) { hong("di tu o ao"); loi = true; break; }
            if (!hexpath::moveCostOf(grid.cells[*next]).passable) { hong("di vao o ao"); loi = true; break; }
            if (patrol) {
                if (duocNap(cell, t, t)) fuel = fuelCapacity;
                if (fuel < mc.fuel) {
                    hong("khong du nhien lieu (con " + std::to_string(fuel) + ", can " +
                         std::to_string(mc.fuel) + ")");
                    loi = true;
                    break;
                }
                fuel -= mc.fuel;
            }
            if (t + mc.steps > stepsToday) { hong("khong du buoc de hoan thanh"); loi = true; break; }
            t += mc.steps;
            cell = *next;
            if (patrol && duocNap(cell, t, t)) fuel = fuelCapacity;
        }
        if (loi) continue;
        // Thể lệ đòi kế hoạch phủ ĐÚNG số bước của ngày.
        if (t != stepsToday)
            hong("tong buoc " + std::to_string(t) + " != " + std::to_string(stepsToday));
    }
    return ok;
}

// Kế hoạch "an toàn tuyệt đối": mọi agent đứng yên tròn ngày.
inline json::Value allWaitPlan(size_t agentCount, int stepsToday) {
    json::Array arr;
    for (size_t i = 0; i < agentCount; ++i)
        arr.push_back(json::Array{json::Value(-stepsToday)});
    return json::Value(std::move(arr));
}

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
