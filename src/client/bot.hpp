#pragma once
// Bot: phần lõi dùng chung cho WS, HTTP và dry-run — chọn đội hình, giữ mirror, lập kế hoạch một ngày, lập trước ngày 0, commit.

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "client/config.hpp"
#include "proto/wire.hpp"

namespace hexclient {

// ---- Lõi dùng chung cho cả live lẫn dry-run ----
struct Bot {
    Config config;
    Logger& logger;
    hexwire::Setup setup;
    std::vector<hexsim::VehicleType> kinds;
    hexsim::Match mirror;

    Bot(const Config& config, Logger& logger) : config(config), logger(logger) {}

    bool init(const json::Value& setupJson) {
        std::string error;
        auto parsed = hexwire::parseSetup(unwrap(setupJson, "map"), &error);
        if (!parsed) {
            logger.log("setup_parse_failed", json::Value(json::Object{{"reason", json::Value(error)}}));
            return false;
        }
        setup = std::move(*parsed);

        if (config.refuelCount >= 0) {
            kinds = hexplanner::chonXeTiepLieuKMedian(setup.starts, setup.destinations,
                                                      config.refuelCount);
        } else {
            hexplanner::PlannerOptions refOpts = hexplanner::deriveOptions(
                setup.grid, setup.daySteps, setup.fuelLimit,
                static_cast<int>(setup.starts.size()));
            int scaledAssignBudget = static_cast<int>(std::clamp(
                config.assignBudgetMs * (96.0 / std::max(1, refOpts.beamWidth)), 200.0, 2000.0));
            kinds = hexplanner::chooseAssignment(setup.grid, setup.destinations, setup.starts,
                                                 setup.daySteps, setup.fuelLimit,
                                                 scaledAssignBudget, setup.players,
                                                 setup.busyThreshold, setup.jammedThreshold);
        }
        mirror = hexwire::buildMirror(setup, kinds);

        int refuels = 0;
        for (auto k : kinds) refuels += k == hexsim::VehicleType::Refuel ? 1 : 0;
        logger.log("setup_ok", json::Value(json::Object{
                                   {"cells", json::Value(setup.width * setup.height)},
                                   {"spots", json::Value(setup.destinations.size())},
                                   {"agents", json::Value(setup.starts.size())},
                                   {"days", json::Value(setup.daySteps.size())},
                                   {"fuel_limit", json::Value(setup.fuelLimit)},
                                   {"refuels", json::Value(refuels)}}));
        return true;
    }

    // Trả (payload, plan) cho một ngày; payload luôn hợp lệ (fallback đứng yên).
    std::pair<json::Value, hexplanner::DayPlan> planDay(const hexwire::DayState& state,
                                                        int budgetMs,
                                                        const hexplanner::DayIncumbent* khoiDau = nullptr,
                                                        hexplanner::DayIncumbent* ghiRa = nullptr) {
        // Mirror bắt kịp ngày server đang hỏi (bỏ lỡ ngày nào thì kho/loại của
        // ngày đó coi như không thu — không đoán mò).
        while (mirror.currentDay < state.day) mirror.startDay();
        hexwire::applyDayState(mirror, state);

        int patrolCount = 0;
        for (auto k : kinds)
            if (k == hexsim::VehicleType::Patrol) ++patrolCount;
        hexplanner::PlannerOptions opts = hexplanner::deriveOptions(
            mirror.grid, mirror.stepsPerDay, mirror.fuelCapacity, patrolCount);
        opts.timeBudgetMs = budgetMs;
        auto plan = hexplanner::planTeamDay(mirror, 0, opts, khoiDau, ghiRa);

        int stepsToday = mirror.stepsPerDay[mirror.currentDay];
        auto payload =
            hexwire::encodeDayActions(mirror.grid, state.agents, plan.actions, stepsToday);
        if (!plan.valid || !payload) {
            logger.log("plan_fallback_wait",
                       json::Value(json::Object{{"note", json::Value(plan.note)}}));
            return {hexwire::allWaitPlan(state.agents.size(), stepsToday), plan};
        }
        return {*payload, plan};
    }

    // Thứ hạng để so bản cải thiện với bản nhanh, theo đúng thứ tự tiêu chí thắng.
    static std::tuple<int, int, int, long long> rank(const hexplanner::DayPlan& p) {
        return std::make_tuple(p.valid ? 1 : 0, p.plannedNewMatchBrands, p.plannedDailyBrands,
                               p.plannedPieces);
    }

    // Kiểm ĐÚNG gói tin sắp gửi; xe nào hỏng thì thay bằng tuyến của bản nhanh rồi kiểm lại.
    // Trả về gói tin sạch (và sửa `finalPlan.actions` cho khớp), hoặc nullopt nếu vá xong vẫn hỏng.
    std::optional<json::Value> kiemVaVa(const hexwire::DayState& state, const hexplanner::DayPlan& quickPlan,
                                        hexplanner::DayPlan& finalPlan, const json::Value& payload) {
        const int stepsToday = setup.daySteps[state.day];
        std::vector<int> xeHong;
        std::string lyDo;
        if (hexwire::validateEncodedPlan(mirror.grid, state.agents, payload, stepsToday,
                                         mirror.fuelCapacity, &xeHong, &lyDo))
            return payload;
        auto vaLai = finalPlan.actions;
        int soXeThay = 0;
        for (int ai : xeHong) {
            if (ai < 0 || static_cast<size_t>(ai) >= vaLai.size()) continue;
            vaLai[ai] = static_cast<size_t>(ai) < quickPlan.actions.size() ? quickPlan.actions[ai]
                                                                           : std::vector<hexsim::Action>{};
            ++soXeThay;
        }
        auto vaPayload = hexwire::encodeDayActions(mirror.grid, state.agents, vaLai, stepsToday);
        const bool sach = vaPayload && hexwire::validateEncodedPlan(mirror.grid, state.agents, *vaPayload,
                                                                    stepsToday, mirror.fuelCapacity);
        logger.log("va_ban_cai_thien", json::Value(json::Object{{"ly_do", json::Value(lyDo)},
                                                                {"so_xe_thay", json::Value(soXeThay)},
                                                                {"sach_sau_khi_va", json::Value(sach)}}));
        if (!sach) return std::nullopt;
        finalPlan.actions = std::move(vaLai);
        return *vaPayload;
    }

    // ---- LẬP TRƯỚC KẾ HOẠCH NGÀY 0, TRONG CỬA SỔ TRƯỚC TRẬN ----
    bool precomputeDay0(hexplanner::DayIncumbent& ghiRa, int budgetMs) {
        // Bản SAO: server còn có thể bác đội hình (E_STALE_DAY) và bắt ta dùng
        // toàn xe tuần tra, nên không được đụng vào `mirror` thật ở đây.
        hexsim::Match m = mirror;
        if (m.currentDay < 0) m.startDay();
        if (m.currentDay != 0) return false;

        int patrolCount = 0;
        for (auto k : kinds)
            if (k == hexsim::VehicleType::Patrol) ++patrolCount;
        hexplanner::PlannerOptions opts = hexplanner::deriveOptions(
            m.grid, m.stepsPerDay, m.fuelCapacity, patrolCount);
        opts.timeBudgetMs = budgetMs;

        auto plan = hexplanner::planTeamDay(m, 0, opts, nullptr, &ghiRa);
        const bool ok = plan.valid && ghiRa.day == 0 && !ghiRa.routes.empty() &&
                        ghiRa.routes.size() == m.teams[0].agents.size();
        logger.log("precompute_day0",
                   json::Value(json::Object{
                       {"budget_ms", json::Value(budgetMs)},
                       {"valid", json::Value(plan.valid)},
                       {"planned_pieces", json::Value(plan.plannedPieces)},
                       {"routes", json::Value(static_cast<int>(ghiRa.routes.size()))},
                       {"usable", json::Value(ok)}}));
        return ok;
    }

    // Mô phỏng trong mirror bản MÁY CHỦ ĐÃ NHẬN để theo dõi kho/loại (máy chủ chỉ báo vị trí và xăng;
    // đưa nhầm bản bị bác vào đây là bot tưởng đã có loại udon đó và không đi lấy nữa).
    void commitDay(const hexplanner::DayPlan& plan) {
        for (size_t ai = 0; ai < plan.actions.size(); ++ai)
            mirror.queueActions(0, static_cast<int>(ai), plan.actions[ai]);
        mirror.executeDay();
        logger.log("day_committed",
                   json::Value(json::Object{
                       {"day", json::Value(mirror.currentDay)},
                       {"types_ever", json::Value(mirror.teams[0].distinctTypesEver.size())},
                       {"pieces", json::Value(mirror.teams[0].totalPortionsCollected)},
                       {"planned_pieces", json::Value(plan.plannedPieces)},
                       {"note", json::Value(plan.note)}}));
    }
};

}  // namespace hexclient
