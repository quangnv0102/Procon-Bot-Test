#pragma once
// Ghép lộ trình các xe thành DayPlan, kiểm lần cuối và ghi nghiệm cho lần gọi sau.

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "plan/day/context.hpp"

namespace hexplanner {
namespace detail {

// Ghi nghiệm ra để lần gọi sau trong cùng ngày nối tiếp.
inline void writeIncumbent(DayContext& c, DayIncumbent* ghiRa) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    PassResult& best = c.best;

    if (ghiRa) {
        ghiRa->routes = best.routes;
        ghiRa->day = match.currentDay;
        ghiRa->agents = team.agents.size();
        ghiRa->chiPhiPassMs = c.chiPhiPassMs;
        ghiRa->passDaChay = c.passDaChay;
        ghiRa->passTong = c.totalPasses;
    }
}

// Pha 3: ghép kế hoạch cả đội, kiểm theo luật; xe hỏng thì đứng yên, cả đội hỏng thì đứng yên toàn bộ.
inline DayPlan assemble(DayContext& c) {
    const hexsim::Match& match = c.match;
    const int teamIdx = c.teamIdx;
    const hexsim::TeamState& team = c.team;
    const int stepsToday = c.stepsToday;
    std::vector<HubWindow>& hubs = c.hubs;
    std::vector<std::vector<hexsim::Action>>& plans = c.plans;
    PassResult& best = c.best;

    DayPlan plan;
    plan.lnsIterations = c.lnsIterations;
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

    std::string reason;
    if (!validatePlan(match, teamIdx, plan.actions, hubs, &reason)) {
        plan.note = "validation failed: " + reason;
        long long rescuedPieces = 0;
        int rescuedReady = 0;
        std::set<int> rescuedBrands;
        for (size_t ai = 0; ai < plan.actions.size(); ++ai) {
            std::vector<std::vector<hexsim::Action>> solo(team.agents.size());
            solo[ai] = plan.actions[ai];
            if (validatePlan(match, teamIdx, solo, hubs)) {
                if (team.agents[ai].type == hexsim::VehicleType::Patrol &&
                    ai < best.routes.size()) {
                    rescuedPieces += best.routes[ai].pieces;
                    rescuedReady += best.routes[ai].ready ? 1 : 0;
                    for (int b : best.routes[ai].brands) rescuedBrands.insert(b);
                }
                continue;
            }
            plan.actions[ai] = {makeWait(stepsToday)};
        }
        // Kiểm lại toàn bộ: nếu VẪN hỏng (không nên xảy ra vì các agent độc
        // lập) thì mới chịu cho cả đội đứng yên — an toàn tuyệt đối.
        if (!validatePlan(match, teamIdx, plan.actions, hubs)) {
            for (auto& actions : plan.actions) actions = {makeWait(stepsToday)};
            plan.valid = false;
            plan.plannedPieces = 0;
            plan.plannedNewMatchBrands = 0;
            plan.plannedDailyBrands = 0;
            plan.readyPatrols = 0;
            return plan;
        }
        plan.plannedPieces = rescuedPieces;
        plan.readyPatrols = rescuedReady;
        plan.plannedNewMatchBrands = 0;
        plan.plannedDailyBrands = 0;
        for (int b : rescuedBrands) {
            if (!team.distinctTypesEver.count(b)) ++plan.plannedNewMatchBrands;
            if (!team.distinctTypesToday.count(b)) ++plan.plannedDailyBrands;
        }
    }
    return plan;
}

}  // namespace detail
}  // namespace hexplanner
