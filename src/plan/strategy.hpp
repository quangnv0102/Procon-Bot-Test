#pragma once
// Chiến thuật khởi điểm (greedy một điểm mỗi xe) dùng làm đối chứng trong arena/test.

#include <algorithm>
#include <set>
#include <vector>

#include "game/pathfinding.hpp"
#include "game/simulator.hpp"

namespace hexstrategy {

struct Assignment {
    int agentIdx;
    int destIndex;
    hexpath::PathResult path;
};

inline long long destinationValueToday(int destIndex, const hexsim::Match& match,
                                        const hexsim::TeamState& team,
                                        const std::set<int>& typesPlannedToday) {
    if (team.stock[destIndex] <= 0) return 0;  // kho của đội đã cạn hôm nay
    int type = match.destinations[destIndex].franchiseId;
    if (!team.distinctTypesEver.count(type)) return 1'000'000;  // loại hoàn toàn mới
    if (!team.distinctTypesToday.count(type) && !typesPlannedToday.count(type))
        return 1'000;  // loại chưa thu trong ngày hôm nay
    return 1;  // chỉ còn góp thêm tổng số phần (#3)
}

inline std::vector<Assignment> planDay(const hexsim::Match& match, int teamIdx) {
    const auto& team = match.teams[teamIdx];
    int stepsToday = match.stepsPerDay[match.currentDay];

    std::vector<int> freeAgents;
    for (size_t i = 0; i < team.agents.size(); ++i)
        if (team.agents[i].type == hexsim::VehicleType::Patrol)
            freeAgents.push_back(static_cast<int>(i));

    std::set<int> typesPlannedToday;
    std::vector<bool> destTaken(match.destinations.size(), false);
    std::vector<Assignment> result;

    while (!freeAgents.empty()) {
        double bestScore = -1.0;
        int bestFreeSlot = -1, bestDest = -1;
        hexpath::PathResult bestPath;

        for (size_t ai = 0; ai < freeAgents.size(); ++ai) {
            const auto& agent = team.agents[freeAgents[ai]];
            for (size_t di = 0; di < match.destinations.size(); ++di) {
                if (destTaken[di]) continue;
                long long value = destinationValueToday(static_cast<int>(di), match, team, typesPlannedToday);
                if (value <= 0) continue;

                auto pr = hexpath::shortestBySteps(match.grid, agent.pos, match.destinations[di].pos,
                                                    /*isRefuelTruck=*/false);
                if (!pr.reachable) continue;
                if (pr.totalSteps == 0) continue;  // đã đứng sẵn tại đó -> không có "lệnh đến" để kích hoạt thu
                if (pr.totalSteps > stepsToday || pr.totalFuel > agent.fuel) continue;  // không kịp trong ngày

                double score = static_cast<double>(value) / pr.totalSteps;
                if (score > bestScore) {
                    bestScore = score;
                    bestFreeSlot = static_cast<int>(ai);
                    bestDest = static_cast<int>(di);
                    bestPath = pr;
                }
            }
        }

        if (bestFreeSlot < 0) break;  // không còn cặp (agent, điểm) khả thi nào

        int agentIdx = freeAgents[bestFreeSlot];
        result.push_back({agentIdx, bestDest, bestPath});
        typesPlannedToday.insert(match.destinations[bestDest].franchiseId);
        destTaken[bestDest] = true;
        freeAgents.erase(freeAgents.begin() + bestFreeSlot);
    }
    return result;
}

// Biến PathResult.path (danh sách ô, gồm cả ô xuất phát) thành chuỗi Action
// Move để nạp vào Match::queueActions.
inline std::vector<hexsim::Action> pathToActions(const hexpath::PathResult& path) {
    std::vector<hexsim::Action> actions;
    for (size_t i = 1; i < path.path.size(); ++i)
        actions.push_back({hexsim::ActionType::Move, path.path[i], 0});
    return actions;
}

}  // namespace hexstrategy
