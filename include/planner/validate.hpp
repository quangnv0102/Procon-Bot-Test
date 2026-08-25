#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <queue>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../hex_grid.hpp"
#include "../pathfinding.hpp"
#include "../route_table.hpp"
#include "../simulator.hpp"
#include "recombine.hpp"

namespace hexplanner {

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

    // ---- XE TIẾP LIỆU THẬT SỰ Ở ĐÂU, TRONG KHOẢNG BƯỚC NÀO ----
    //
    // Trước đây chỗ này chỉ tra `hubs`: xe tuần tra đứng trên ô hub tại bước
    // >= hub.from thì coi như được nạp đầy. Đó là GIẢ ĐỊNH xe tiếp liệu sẽ có
    // mặt — còn máy chủ chỉ nạp khi nó THẬT SỰ đứng cùng ô (thể lệ mục 6).
    //
    // Khi hai thứ lệch nhau, kế hoạch qua được validator của ta nhưng bị máy chủ
    // LOẠI THẲNG: m-3515 dính E_NO_FUEL ba ngày liên tiếp (ngày 7, 8, 9), mất
    // trọn cả ba ngày. Lỗi chưa từng xuất hiện trong 24 trận trước đó; nó lộ ra
    // khi bản sửa `minFuel > 0` làm hub dời chỗ thường xuyên hơn.
    //
    // Phải là KHOẢNG [đến, rời), không phải chỉ mốc đến: xe tiếp liệu xuất phát ở
    // một ô rồi đi chỗ khác thì ô đó chỉ nạp được trong lúc nó còn ở đấy.
    struct KhoangNap { int cell; int tu; int den; };
    std::vector<KhoangNap> khoangNap;
    bool coXeTiepLieu = false;
    for (size_t ri = 0; ri < plans.size(); ++ri) {
        if (team.agents[ri].type != hexsim::VehicleType::Refuel) continue;
        coXeTiepLieu = true;
        int c = hex::offsetToIndex(team.agents[ri].pos, g.width);
        int tu = 0, tt = 0;
        for (const auto& a : plans[ri]) {
            if (a.type == hexsim::ActionType::Wait) { tt += a.waitSteps; continue; }
            // Xe tiếp liệu không tốn nhiên liệu (mục 6) nhưng vẫn tốn bước, và
            // trong lúc di chuyển nó vẫn nằm ở Ô NGUỒN.
            tt += hexpath::moveCostOf(g.cells[c]).steps;
            khoangNap.push_back({c, tu, tt});
            c = hex::offsetToIndex(a.target, g.width);
            tu = tt;
        }
        khoangNap.push_back({c, tu, stepsToday});  // ô cuối: ở đó tới hết ngày
    }

    for (size_t ai = 0; ai < plans.size(); ++ai) {
        const auto& agent = team.agents[ai];
        bool patrol = agent.type == hexsim::VehicleType::Patrol;
        int cell = hex::offsetToIndex(agent.pos, g.width);
        int fuel = agent.fuel;
        int t = 0;
        // Xe tuần tra đứng ở ô `c` trong khoảng [a, b) có được nạp không?
        // Có, nếu một xe tiếp liệu cũng ở đúng ô đó trong khoảng giao nhau.
        //
        // Khi đội KHÔNG có xe tiếp liệu nào trong `plans` (vd. gọi kiểm riêng một
        // xe trước khi lộ trình xe tiếp liệu được dựng) thì lùi về cửa sổ hub như
        // cũ — không có thông tin thật thì không thể làm chặt hơn.
        auto duocNap = [&](int c, int a, int b) {
            if (!coXeTiepLieu) {
                for (const auto& h : hubs)
                    if (h.cell == c && h.from <= b) return true;
                return false;
            }
            // Khoảng của xe tiếp liệu là NỬA MỞ [tu, den): tại đúng bước `den` nó
            // đã sang ô khác. Xe tuần tra ở ô đó trong [a, b]. Giao nhau khi
            // `tu <= b` và `a < den`.
            for (const auto& k : khoangNap)
                if (k.cell == c && k.tu <= b && a < k.den) return true;
            return false;
        };
        for (const auto& action : plans[ai]) {
            if (action.type == hexsim::ActionType::Wait) {
                if (action.waitSteps <= 0) return fail("wait <= 0");
                t += action.waitSteps;
                if (patrol && duocNap(cell, t - action.waitSteps, t))
                    fuel = match.fuelCapacity;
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
                if (duocNap(cell, t, t)) fuel = match.fuelCapacity;  // nạp trước khi rời
                if (fuel < mc.fuel) return fail("not enough fuel");
                fuel -= mc.fuel;
                // ĐÃ BỎ (2026-08-26): cấp xăng trong lúc ĐANG RỜI ô, tức
                //     if (mc.steps >= 2 && duocNap(cell, t, t + mc.steps - 1))
                // Cùng lý do và cùng bằng chứng như bản bỏ ở hexwire::
                // validateEncodedPlan — xem chú thích đầy đủ tại đó (m-4182
                // ngày 9, xe 2, bước 114). Thể lệ mục 53 đòi cùng Ô trong một
                // hoặc nhiều bước; xe đang giữa nước đi không thoả.
            }
            t += mc.steps;
            cell = target;
            if (patrol && duocNap(cell, t, t)) fuel = match.fuelCapacity;
        }
        if (t > stepsToday) return fail("agent exceeds day steps");
    }
    return true;
}

}  // namespace hexplanner
