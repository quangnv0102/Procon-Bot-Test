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
#include "validate.hpp"

namespace hexplanner {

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
    // BUG THẬT (BTC, 2026-07-28, tìm bằng số học trên log m-0682): điều kiện CŨ
    // so `fuelCap` — một HẰNG SỐ không bao giờ giảm — với `remainingSteps` là
    // đại lượng CO LẠI mỗi ngày. Nên cơ chế giữ nhiên liệu tự TẮT DẦN về cuối
    // trận, ngược hoàn toàn với thực tế (càng cuối trận xăng càng cạn, càng
    // cần giữ). Ở m-0682 (fuelCap=200, 4 ngày x 100 bước): ngày 0 BẬT, ngày 1
    // TẮT (1000 < 900 sai), ngày 2 TẮT (1000 < 600 sai), ngày 3 là ngày cuối —
    // tức TOÀN BỘ cơ chế giữ xăng đã tắt đúng 2 ngày mà đội đốt sạch nhiên
    // liệu, khiến 2 xe (còn 7 và 31 xăng) bị liệt ngày cuối, chỉ đi được 14/100
    // và 56/100 bước. Đây cũng là lý do các fix trước giúp được m-0638
    // (fuelCap=100 -> luôn BẬT) nhưng vô tác dụng hoàn toàn với m-0682.
    //
    // Sửa: so NHIÊN LIỆU HIỆN CÓ của CHÍNH XE ĐÓ (đại lượng cũng co lại theo
    // thời gian, đúng bản chất) thay vì hằng số fuelCap, và tính theo TỪNG XE
    // thay vì một cờ chung cả đội — để không che khuất đúng ca một xe lẻ sắp
    // cạn giữa một đội nhìn chung còn dư dả (m-0682 ngày 2: xe #1 còn 52 xăng
    // cần giữ, xe #6 còn 128 thì không). Giữ NGUYÊN ngưỡng 3/5 đã kiểm chứng
    // bằng bug thật m-0305.
    auto agentProtectFuture = [&](int agentFuel) {
        return !lastDay && static_cast<long long>(agentFuel) * 5 < remainingSteps * 3;
    };
    // Sàn nhiên liệu graduated, nhưng tính trên nhiên liệu HIỆN CÓ của chính
    // xe đó (thay vì fuelCap chung).
    //
    // ĐÃ THỬ VÀ BÁC BỎ (BTC, 2026-07-28) một phương án chặt hơn: "ngân sách san
    // đều" `keep = fuel * (remainingSteps - stepsToday)/remainingSteps`. Nghe
    // hợp lý (mỗi ngày chỉ tiêu đúng phần của mình) và đúng là đã xoá được cú
    // đốt 79 xăng/ngày của một xe ở m-0682, nhưng đo thật thì HỎNG trên bản đồ
    // NHIỀU NGÀY: m-0445 (fuelCap=100, 10 ngày) cho ngân sách chỉ 10 xăng/ngày
    // = 20/100 bước -> 377 tụt còn 322 phần; m-0638 cũng tụt 127 -> 119. Bài
    // học: san đều tuyến tính bỏ qua chi phí CỐ ĐỊNH để tiếp cận cụm điểm mỗi
    // ngày — dưới một ngưỡng nhiên liệu nào đó thì "đi ít mỗi ngày" không thu
    // được gì cả. Sàn graduated (giảm phi tuyến, nới nhanh khi trận ngắn lại)
    // giữ được cả hai mốc đó nên là lựa chọn đúng.
    auto agentFuelFloor = [&](int agentFuel) {
        return graduatedFuelFloor(agentFuel, remainingSteps, agentProtectFuture(agentFuel));
    };
    // Cờ mức ĐỘI (chỉ dùng cho thước đo toàn đội composeScore, nơi cần một giá
    // trị duy nhất): bật nếu CÓ BẤT KỲ xe tuần tra nào cần giữ nhiên liệu.
    bool protectFuture = false;
    for (size_t i = 0; i < team.agents.size(); ++i)
        if (team.agents[i].type == hexsim::VehicleType::Patrol &&
            agentProtectFuture(team.agents[i].fuel))
            protectFuture = true;
    const int fuelFloor = graduatedFuelFloor(fuelCap, remainingSteps, protectFuture);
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
        if (i < 128) spotAt[cell] = static_cast<int>(i);
    }

    std::vector<int> patrolIdx, refuelIdx;
    for (size_t i = 0; i < team.agents.size(); ++i)
        (team.agents[i].type == hexsim::VehicleType::Patrol ? patrolIdx : refuelIdx)
            .push_back(static_cast<int>(i));

    // ---- 1. Kế hoạch xe tiếp liệu: điểm hẹn 1-median trọng số kho + cứu hộ ----

    struct PassResult {
        std::vector<detail::RouteResult> routes;
        detail::Score teamScore = {-1, -1, -1, -1, -1, -1};
    } best;

    std::vector<std::vector<hexsim::Action>> plans(team.agents.size());
    struct FuelPoor {
        int cell;
        int fuel;
        std::vector<int> minFuel;
    };

    auto computeHubs = [&](bool useBestRoutes) {
        std::vector<HubWindow> new_hubs;
        std::vector<double> spotWeight(spotCell.size());
        for (size_t s = 0; s < spotCell.size(); ++s) {
            double w = std::max(0, team.stock[s]);
            if (!team.distinctTypesEver.count(match.destinations[s].franchiseId)) w += 2.0;
            spotWeight[s] = w;
        }
        
        std::vector<FuelPoor> fuelPoor;
        for (int pi : patrolIdx) {
            const auto& a = team.agents[pi];
            int cell = hex::offsetToIndex(a.pos, g.width);
            std::vector<int> minFuel = minFuelDijkstra(match, cell);
            bool canReachSpot = false;
            for (size_t s = 0; s < spotCell.size() && !canReachSpot; ++s)
                if (team.stock[s] > 0 && minFuel[spotCell[s]] <= a.fuel) canReachSpot = true;
            // ĐÃ THỬ VÀ BÁC BỎ (2026-08-17): nới điều kiện cứu hộ thành
            // `!canReachSpot || fuel*4 < fuelCap` để kéo hub về phía xe SẮP cạn
            // thay vì đợi tới lúc đã kẹt.
            //
            // Nhắm vào một cơ chế CÓ THẬT ở m-2160 (thiếu 25 phần): hub không
            // đứng yên mà đổi chỗ 6 lần trong 10 ngày (596->497->...->589->298).
            // Xe lập lộ trình kết thúc ngày ở chỗ "còn đủ xăng về hub" tính theo
            // hub HÔM NAY, hôm sau hub dời đi thì không với tới nữa: PT#3 ngày 4
            // nạp đầy 100, tới ngày 7 còn 4 xăng đúng lúc hub vừa dời -> kẹt ở ô
            // 376 suốt 3 ngày cuối. Điều kiện cũ không bắt được vì với 16 xăng
            // xe VẪN với tới vài quán nên chưa bị coi là nghèo.
            //
            // Đo ra KHÔNG CÓ TÍN HIỆU: 0, 0, -4, -6, -10, +13, +6 trên 5 bản đồ.
            // Quan trọng hơn: MÔ PHỎNG KHÔNG TÁI HIỆN ĐƯỢC ca m-2160 — trận thật
            // 423 phần còn mô phỏng đạt 449-450 (kịch trần), nên không có gì để
            // sửa ở đó và cũng không có cách nào kiểm chứng bản sửa. Khác biệt
            // nằm ở lưu lượng giao thông do ĐỐI THỦ tạo ra, thứ selfplay không
            // mô phỏng. Ghi lại để biết: ca m-2160 KHÔNG kiểm chứng được bằng
            // công cụ hiện có, đừng sửa mò.
            if (!canReachSpot) fuelPoor.push_back({cell, a.fuel, std::move(minFuel)});
        }
        
        for (int ri : refuelIdx) {
            plans[ri].clear();
            int startCell = hex::offsetToIndex(team.agents[ri].pos, g.width);
            StepField fromRefuel = stepDijkstra(g, startCell, stepsToday);
            std::vector<int> candidates = spotCell;
            candidates.push_back(startCell);
            for (const auto& fp : fuelPoor) candidates.push_back(fp.cell);
            
            if (!fuelPoor.empty()) {
                for (int i = 0; i < g.width * g.height; ++i) {
                    if (fromRefuel.dist[i] <= stepsToday) {
                        candidates.push_back(i);
                    }
                }
            }
            
            std::sort(candidates.begin(), candidates.end());
            candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

            // Quy tắc U/2 (FCURP-MRS, xem dưới) — tính TRƯỚC vòng lặp ứng
            // viên (một lần cho mỗi hub đã có, không phải mỗi lần thử ứng
            // viên) để không tốn thêm Dijkstra trong vòng lặp nóng bên dưới.
            std::vector<bool> alreadyU2Covered(spotCell.size(), false);
            for (const auto& hub : new_hubs) {
                StepField fromHub = stepDijkstra(g, hub.cell, fuelCap / 2 + 1);
                for (size_t s = 0; s < spotCell.size(); ++s)
                    if (fromHub.dist[spotCell[s]] <= fuelCap / 2) alreadyU2Covered[s] = true;
            }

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

                // Quy tắc U/2 (Maini, Sundar, Rathinam, Sujit —
                // arXiv:1805.04417, FCURP-MRS): điểm đến chỉ THỰC SỰ phục vụ
                // bền vững được nếu cách điểm hẹn không quá F_max/2 (đi + về
                // vẫn còn xăng) — đây là ngưỡng KHẢ THI, quan trọng hơn khoảng
                // cách thô. Dùng số BƯỚC làm xấp xỉ cho khoảng cách nhiên liệu
                // (rẻ — tái dùng fromC đã tính, không thêm Dijkstra nhiên liệu
                // riêng) — cộng thưởng LỚN cho hub nào đưa thêm được điểm còn
                // kho vào trong ngưỡng này mà CHƯA hub nào trước đó phủ được.
                for (size_t s = 0; s < spotCell.size(); ++s) {
                    if (team.stock[s] <= 0 || alreadyU2Covered[s]) continue;
                    int d = fromC.dist[spotCell[s]];
                    if (d >= kInf || d > fuelCap / 2) continue;
                    score -= spotWeight[s] * 500.0;
                }

                for (int pi : patrolIdx) {
                    int targetCell = hex::offsetToIndex(team.agents[pi].pos, g.width);
                    if (useBestRoutes && best.routes.size() > static_cast<size_t>(pi)) {
                        if (best.routes[pi].endCell >= 0) targetCell = best.routes[pi].endCell;
                    }
                    int d = fromC.dist[targetCell];
                    score += (d >= kInf ? g.width * 8 : d) * 3.0; 
                }
                
                for (const auto& fp : fuelPoor) {
                    if (fp.minFuel[c] > fp.fuel) {
                        double dist = fp.minFuel[c];
                        if (dist >= kInf) dist = g.width * 8;
                        score += dist * 1000.0;
                    }
                }
                
                for (const auto& hub : new_hubs) {
                    int dhub = fromC.dist[hub.cell];
                    if (dhub < g.width * 2) {
                        score += 10000.0 * (g.width * 2 - dhub);
                    }
                }
                if (score < bestScore) {
                    bestScore = score;
                    bestCell = c;
                }
            }
            std::vector<int> pathCells = reconstructCells(fromRefuel, bestCell);
            for (int cell : pathCells) plans[ri].push_back(makeMove(cell, g.width));
            new_hubs.push_back({bestCell, fromRefuel.dist[bestCell] >= kInf ? 0 : fromRefuel.dist[bestCell]});
            
            StepField fromHub = stepDijkstra(g, bestCell, g.width * g.height * 4);
            for (size_t s = 0; s < spotCell.size(); ++s)
                if (fromHub.dist[spotCell[s]] < g.width * 2) spotWeight[s] /= 4.0;
            fuelPoor.clear();
        }
        return new_hubs;
    };

    std::vector<HubWindow> hubs = computeHubs(false);
    // RouteTable thay ParetoRouter: bảng tra Pareto ngược, dựng một lần cho mỗi
    // (đích, mask). Đo trên setup thật: 0,05 ms/truy vấn so với 2,0-27,9 ms của
    // bản cũ (41-527 lần), và cả ngày chỉ tốn 13-16 ms cho toàn bộ định tuyến.
    // `opts.pathBranch` KHÔNG còn dùng làm trần nhãn — nó vốn là số nhánh beam
    // thử mỗi (node, quán), vẫn giữ nguyên ở nơi gọi; trần nhãn Pareto để mặc
    // định 8 đúng như K_LABELS của HEXUDON_BOT_SPEC.md §4.2.
    RouteTable router(match, hubs, stepsToday);
    // Dự trữ nhiên liệu theo TỪNG Ô (xem requiredFuelReserve). Chỉ có ý nghĩa
    // khi đội thực sự có xe tiếp liệu; không có hub thì để rỗng và quay về
    // sàn tích trữ cả trận như cũ.
    std::vector<int> hubReserve;
    auto refreshHubReserve = [&]() {
        hubReserve = refuelIdx.empty() ? std::vector<int>() : minFuelToNearestHub(match, hubs);
    };
    refreshHubReserve();
    auto reservePtr = [&]() { return hubReserve.empty() ? nullptr : &hubReserve; };

    // ---- 2. Nhiều lượt lập kế hoạch toàn đội ----
    // Mỗi lượt (pass) lập tuần tự từng xe theo một thứ tự. Ngoài các lượt xoay
    // vòng (mỗi xe được dẫn đầu một lần — LNS rút gọn), còn "lượt cưỡng bức":
    // ép xe dẫn đầu chỉ nhắm MỘT loại udon cụ thể, các xe sau tự lập lại kế
    // hoạch bù phần còn lại — cách duy nhất cứu loại nằm xa mà chỉ một xe với
    // tới (hoán đổi đơn lẻ sẽ làm rơi loại khác và bị từ chối).


    // Hồ lộ trình: hứng MỌI ứng viên các pass sinh ra cho từng xe, dùng cho
    // bước tái tổ hợp B&B phía dưới. (Không đụng vào sau khi các pass kết thúc
    // để con trỏ vào phần tử được ổn định.)
    std::vector<std::vector<RouteResult>> routePool(team.agents.size());

    // Bộ tìm đường (Pareto router / stepDijkstra) MÔ HÌNH HOÁ mốc hub xấp xỉ
    // (bitmask theo thời điểm truy vấn, không tái hiện đúng luật "checkpoint
    // giữa lệnh nhiều bước" của validatePlan) — hiếm khi lệch nhưng khi lệch
    // thì lộ trình có thể hết xăng dọc đường dù router tưởng vẫn ổn (bug thật
    // tìm bằng arena fuzzing, 2026-07-27: ~8-12% ngày bị "not enough fuel").
    // Kiểm lại bằng CHÍNH validatePlan (chỉ agent này, agent khác để trống vì
    // validatePlan xét từng agent độc lập) trước khi CHO PHÉP một lộ trình
    // vào pool/kết quả — an toàn tuyệt đối, không phụ thuộc hiểu đúng hết mọi
    // trường hợp lệch mô hình.
    auto routeValidForAgent = [&](int pi, const std::vector<hexsim::Action>& actions) {
        std::vector<std::vector<hexsim::Action>> checkPlans(team.agents.size());
        checkPlans[pi] = actions;
        return validatePlan(match, teamIdx, checkPlans, hubs);
    };

    auto runPass = [&](const std::vector<int>& order, int forcedBrand, int limitPieces,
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
            BeamContext ctx{match,
                            router,
                            spotCell,
                            spotAt,
                            everPlus,
                            todayPlus,
                            stepsToday,
                            agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            agentProtectFuture(team.agents[pi].fuel),
                            perAgentDeadline,
                            reservePtr()};
            RouteResult route;
            int agentLimit = leader ? limitPieces : -1;
            if (leader && forcedBrand >= 0) {
                std::vector<int> forced = ledger;
                for (size_t s = 0; s < forced.size(); ++s)
                    if (match.destinations[s].franchiseId != forcedBrand) forced[s] = 0;
                route = beamSearchPatrol(ctx, team.agents[pi], forced, opts, agentLimit);
            } else {
                route = beamSearchPatrol(ctx, team.agents[pi], ledger, opts, agentLimit);
            }
            if (!routeValidForAgent(pi, route.actions)) route = RouteResult{};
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
    int totalPasses = passes * 2;
    for (int pass = 0; pass < totalPasses; ++pass) {
        if (pass == 1 && !best.routes.empty()) {
            hubs = computeHubs(true);
            router = RouteTable(match, hubs, stepsToday);
            refreshHubReserve();  // hub vừa dời -> dự trữ phải tính lại
            // Mốc hub vừa đổi (dời điểm hẹn theo lộ trình pass 0) — lộ trình
            // đã chốt trong `best` được sinh/kiểm với hub CŨ, có thể không còn
            // hợp lệ với mốc thời gian hub MỚI (bug thật tìm bằng arena
            // fuzzing, 2026-07-27: ~1 ngày/trận bị "not enough fuel" vì đúng
            // lý do này). Kiểm lại; hỏng thì bỏ hẳn best — pass kế tiếp (chạy
            // ngay, dùng hub mới) sẽ là nghiệm nền mới, không bao giờ giữ lại
            // một nghiệm đã sai mốc hub.
            bool stillValid = true;
            for (int pi : patrolIdx)
                if (!routeValidForAgent(pi, best.routes[pi].actions)) { stillValid = false; break; }
            if (!stillValid) {
                // Giữ đúng kích thước (không xoá hẳn vector) — code phía sau
                // giả định best.routes luôn có team.agents.size() phần tử.
                best.teamScore = {-1, -1, -1, -1, -1, -1};
                best.routes.assign(team.agents.size(), RouteResult{});
            }
        }
        if (pass > 0 && std::chrono::steady_clock::now() >= deadlinePasses) break;
        std::vector<int> order = patrolIdx;
        std::rotate(order.begin(),
                    order.begin() + (dayRotation + pass) % std::max<size_t>(1, order.size()),
                    order.end());
        int limitPieces = (pass >= passes) ? 2 : -1;
        PassResult result = runPass(order, -1, limitPieces, deadlinePasses);
        if (result.teamScore > best.teamScore) best = std::move(result);
    }

    // ---- 2a'. Lượt "gặt dày" (harvest tour) — bổ sung THUẦN vào route pool ----
    // Beam giỏi phủ loại nhưng có thể dừng sớm khi đã đủ loại, bỏ trống ngân
    // sách bước còn lại (bug thật: m-0314/m-0321, agent dùng 39/200 bước rồi
    // đứng yên). harvestTour tham lam ghé điểm gần nhất (ưu tiên loại mới, rồi
    // bất kỳ điểm còn kho) cho tới khi hết ngân sách/nhiên liệu. Chỉ ĐẨY VÀO
    // routePool — B&B (bước 2b') mới quyết định có dùng hay không, và incumbent
    // là nghiệm hiện tại nên không bao giờ làm xấu đi. Sinh tuần tự theo ledger
    // dùng chung để các xe tự né điểm nhau, xoay vòng thứ tự theo ngày.
    if (!patrolIdx.empty()) {
        std::vector<int> ledger = team.stock;
        std::set<int> everPlus = team.distinctTypesEver;
        std::set<int> todayPlus = team.distinctTypesToday;
        std::vector<int> order = patrolIdx;
        std::rotate(order.begin(),
                    order.begin() + dayRotation % std::max<size_t>(1, order.size()), order.end());
        for (size_t k = 0; k < order.size(); ++k) {
            if (std::chrono::steady_clock::now() >= deadlineRepair) break;
            int pi = order[k];
            auto nowTime = std::chrono::steady_clock::now();
            size_t remainingAgents = order.size() - k;
            auto perAgentDeadline =
                deadlineRepair > nowTime
                    ? nowTime + (deadlineRepair - nowTime) / static_cast<long long>(remainingAgents)
                    : nowTime;
            BeamContext ctx{match,
                            router,
                            spotCell,
                            spotAt,
                            everPlus,
                            todayPlus,
                            stepsToday,
                            agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            agentProtectFuture(team.agents[pi].fuel),
                            perAgentDeadline,
                            reservePtr()};
            RouteResult route = harvestTour(ctx, team.agents[pi], ledger, opts);
            if (!routeValidForAgent(pi, route.actions)) continue;
            for (int s : route.collected) --ledger[s];
            for (int b : route.brands) {
                everPlus.insert(b);
                todayPlus.insert(b);
            }
            routePool[pi].push_back(std::move(route));
        }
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
                PassResult result = runPass(order, brand, -1, deadlineRepair);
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
            // trần co giãn theo quy mô trận (deriveOptions) thay vì 24 cố định
            if (static_cast<int>(list.size()) > opts.poolCap) list.resize(opts.poolCap);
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
            
            std::set<int> covered = team.distinctTypesToday;
            for (int pi : patrolIdx)
                for (int b : best.routes[pi].brands) covered.insert(b);
            bool needToday = !covered.count(brand);
            
            if (!path.empty() && !needToday) path.pop_back();  // dừng cách điểm 1 ô nếu đã có loại này rồi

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
            std::vector<hexsim::Action> extendedActions = route.actions;
            extendedActions.insert(extendedActions.end(), walkActions.begin(), walkActions.end());
            if (!routeValidForAgent(bestPatrol, extendedActions)) continue;
            route.actions = std::move(extendedActions);
            route.endCell = walkCell;
            route.endFuel = walkFuel;
            route.usedSteps += walkSteps;
            repositioned.insert(bestPatrol);
        }
    }

    // ---- 2d. Large Neighborhood Search: dùng hết ngân sách còn lại để cải thiện ----
    //
    // Mọi bước trên (beam, gặt dày, cưỡng bức, B&B, dàn quân) XÂY DỰNG nghiệm
    // MỘT LẦN rồi dừng — hội tụ rất nhanh (số vòng "pass" bị chặn cứng theo số
    // xe, không phải theo đồng hồ) rồi bỏ phí phần lớn ngân sách thời gian còn
    // lại. Đo thật trên trận người (m-0359/0361/0362, BTC, 2026-07-27):
    // response_ms thực tế ~2300-2900ms trong khi ngân sách tự đặt 4000ms và
    // server cho phép ~5000ms — thuật toán dừng vì HẾT VÒNG LẶP của chính nó,
    // không phải hết giờ. Ta chỉ đạt 36-65% trần kho lý thuyết mỗi ngày trong
    // khi đối thủ người đạt 50-90% — đúng bằng phần "bỏ phí" này.
    //
    // LNS đúng nghĩa: lặp THÁO (rút vài xe ra, xoá lộ trình) — LẮP (lập lại
    // lộ trình những xe đó bằng đúng beam+gặt dày đã có, biết phần kho các xe
    // KHÔNG bị tháo đã chiếm) — CHẤP NHẬN nếu điểm đội tốt hơn hẳn, bỏ qua nếu
    // không — LẶP TỚI KHI HẾT GIỜ. Ngân sách nhiều (map dễ, daySeconds lớn)
    // thì lặp được nhiều lần hơn, cải thiện được nhiều hơn — tự nhiên linh
    // hoạt với BẤT KỲ daySeconds nào server đặt (5s/10s/15s/...), không cần
    // biết trước hay chỉnh tay. Nghiệm khởi tạo là `best` hiện có nên không
    // bao giờ làm xấu đi — mỗi vòng lặp chỉ có thể giữ nguyên hoặc tốt hơn.
    long long lnsIterations = 0;  // chỉ để ĐO (xem DayPlan::lnsIterations)
    // Bộ đếm ĐIỀU KHIỂN (không phải để đo): giữ phần thời gian beam quanh
    // opts.lnsBeamTimeShare — xem chỗ dùng trong vòng lặp LNS bên dưới.
    long long nsBeamSpent = 0, nsLnsSpent = 0;
    if (!patrolIdx.empty()) {
        auto teamScoreOf = [&](const std::vector<RouteResult>& routes) {
            long long pieces = 0, fuelSum = 0, readyCount = 0;
            std::set<int> seenBrands;
            for (int pi : patrolIdx) {
                const RouteResult& r = routes[pi];
                pieces += r.pieces;
                fuelSum += r.endFuel;
                readyCount += r.ready ? 1 : 0;
                for (int b : r.brands) seenBrands.insert(b);
            }
            int newMatchTotal = 0, newDailyTotal = 0;
            for (int b : seenBrands) {
                if (!team.distinctTypesEver.count(b)) ++newMatchTotal;
                if (!team.distinctTypesToday.count(b)) ++newDailyTotal;
            }
            return composeScore(newMatchTotal, newDailyTotal, pieces, readyCount, fuelSum, lastDay,
                                protectFuture);
        };

        // 88% (không phải 95%) — chừa phần cuối cho bước "vét cuối ngày" (2e),
        // thứ đã đo được là thu về phần MIỄN PHÍ mà LNS bỏ sót.
        const auto lnsDeadline = planStart + std::chrono::milliseconds(opts.timeBudgetMs * 88 / 100);
        std::mt19937 rng(opts.lnsSeed != 0 ? opts.lnsSeed : std::random_device{}());
        // trần co giãn theo quy mô ĐỘI (deriveOptions::ruinMax) thay vì 3 cố
        // định — đội đông xe hơn cần tháo nhiều xe/vòng lặp hơn mới đủ tạo
        // khác biệt có ý nghĩa trong cùng ngân sách thời gian.
        std::uniform_int_distribution<size_t> pickCount(
            1, std::max<size_t>(1, std::min<size_t>(static_cast<size_t>(opts.ruinMax), patrolIdx.size())));
        std::uniform_real_distribution<double> coin(0.0, 1.0);

        // Trọng số THÍCH ỨNG giữa 2 toán tử tháo (đúng tinh thần ALNS — Ropke &
        // Pisinger 2006 — thay vì tỉ lệ cố định): theo dõi tỉ lệ "được chấp
        // nhận" (Laplace-smoothed) của từng toán tử qua các vòng lặp trong
        // CHÍNH ngày này, rồi chọn toán tử theo xác suất tỉ lệ thuận tỉ lệ đó.
        // Không có kiểu tối ưu nào tốt hơn hẳn trên MỌI bản đồ — để bot tự học
        // trong lúc chạy thay vì đoán cứng một tỉ lệ.
        long long usedRandom = 0, wonRandom = 0, usedWorst = 0, wonWorst = 0;

        // Chấp nhận kiểu Simulated Annealing (STOP, Nguyen-Martinelli-Pham-Hà,
        // EJOR 2025 — công thức T0 lấy từ đó): tách `current` (trạng thái đang
        // dò, CÓ THỂ tạm tệ hơn để thoát cực trị cục bộ) khỏi `best` (tốt nhất
        // TỪNG THẤY, luôn chỉ tốt lên, là thứ cuối cùng được dùng). Chỉ áp SA
        // khi #1/#2 (loại mới cả trận/trong ngày) HOÀ với current — không bao
        // giờ dùng SA để đánh đổi lấy #1/#2 tệ hơn, vì 2 tiêu chí đó ưu tiên
        // tuyệt đối theo đúng thể lệ mục 9, SA chỉ có ý nghĩa trong phạm vi
        // "đã hoà #1/#2, đang tối ưu #3".
        PassResult current;
        current.routes = best.routes;
        current.teamScore = best.teamScore;
        long long initPieces = 0;
        for (int pi : patrolIdx) initPieces += best.routes[pi].pieces;

        // ĐÃ THỬ VÀ BÁC BỎ (2026-08-14): "ngày nào lộ trình khởi tạo đã chạm
        // trần kho của ngày thì quay về luôn chạy beam". Lý lẽ nghe hợp lý —
        // đã vét sạch kho thì LNS không còn phần nào để giành, mọi vòng lặp chỉ
        // là rủi ro làm hỏng nghiệm hoàn hảo — và nó ĐÚNG với đúng thứ nhắm tới
        // (m-2162 quay lại 12/12 lượt chạm 450, so với 10/12). Nhưng đo rộng thì
        // LỖ NẶNG: nhóm ít xe/nhiều quán tụt từ +10,65 xuống +5,10 phần/trận, và
        // chính nhóm bão hoà cũng tụt từ +0,92 xuống -3,00.
        // Vì sao lý lẽ đó sai: composeScore KHÔNG chỉ đếm phần — nó còn xếp theo
        // nhiên liệu còn lại và số xe sẵn sàng cho NGÀY SAU. Một ngày đã vét sạch
        // kho vẫn còn rất nhiều thứ để tối ưu (kết thúc ngày ở đâu, còn bao nhiêu
        // xăng), và đó chính là thứ quyết định các ngày tiếp theo. Bắt những ngày
        // đó quay về beam đắt = ít vòng lặp = quản lý xăng kém đi, thiệt hại lộ
        // rõ nhất ở m-2160 (bản đồ từng sụp vì cạn xăng 3 ngày cuối).
        // Giá phải trả khi KHÔNG có cơ chế này: ~17% khả năng mất 3 phần trên bản
        // đồ đã bão hoà tuyệt đối — nhỏ hơn nhiều so với thứ đánh đổi lấy nó.
        const double mu = 0.08;   // % tệ hơn chấp nhận ~50% lúc khởi đầu — chưa tinh chỉnh, an toàn vì chỉ ảnh hưởng `current`, không ảnh hưởng `best`
        const double t0 = mu * static_cast<double>(std::max<long long>(1, initPieces)) / 0.6931471805599453;
        const double tEnd = 0.05;

        // ĐÃ THỬ VÀ BÁC BỎ (2026-08-16): toán tử CHUYỂN QUÁN LIÊN TUYẾN
        // (relocate) — nhấc một quán từ xe A sang xe B rồi dựng lại CẢ HAI tuyến
        // bằng buildRouteFromSpotOrder (~4% thời gian một vòng lặp, so với ~93%
        // của một lượt tháo-dựng đầy đủ), cạnh tranh với toán tử tháo qua đúng
        // cơ chế trọng số thích ứng đang có.
        //
        // Lý lẽ rất vững và dựa trên số đo: lớp thay đổi liên tuyến ĐÃ chứng
        // minh có giá trị (chỉ riêng việc cho phép tháo 2 xe cùng lượt — ruinMax
        // sàn 2 — đã cho +4,9 phần/trận, t=5,53), mà hiện nó chỉ xảy ra NGẪU
        // NHIÊN và ĐẮT. Vậy mà đo ra KHÔNG ĐƯỢC GÌ:
        //     76 setup thật : +1,07 phần/trận (t=0,64) — vô nghĩa
        //     arena 60 map  : -29 phần, trần điểm 90,81% -> 90,62%
        // (Lần đo đầu còn dính lỗi cài đặt: chưa khoá quán X khỏi sổ kho nên xe
        // A nhặt lại chính X trong bước gặt tham lam của buildRouteFromSpotOrder,
        // biến phép chuyển thành phép rỗng. Sửa xong đo lại vẫn vô hiệu — nên
        // kết luận không phải do lỗi đó.)
        //
        // Giả thuyết vì sao vô ích: pha 2b' (tái tổ hợp B&B trên hồ lộ trình) đã
        // vét gần hết lợi ích của việc chia lại quán giữa các xe; và mọi tuyến
        // đều kết thúc bằng một bước gặt tham lam nên tự "vá" lại phần bị lấy
        // đi, làm phép chuyển gần như trung tính. Ghi lại để không thử lại.

        const auto lnsStart = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() < lnsDeadline) {
            ++lnsIterations;
            // Mẫu số của bộ điều khiển phần-thời-gian-beam: tổng thời gian LNS
            // đã trôi qua tính tới đầu vòng lặp này.
            nsLnsSpent = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::steady_clock::now() - lnsStart)
                             .count();
            // Tháo: trộn 2 toán tử theo đúng khuyến nghị tài liệu ALNS cho bài
            // toán Team Orienteering (Ropke & Pisinger; Santini 2019 — xem
            // báo cáo cùng phiên) — "random removal" (khám phá đều khắp) trộn
            // với "worst removal" (dồn nỗ lực vào xe đang đóng góp kém nhất,
            // hội tụ nhanh hơn thuần ngẫu nhiên).
            size_t ruinCount = std::min(pickCount(rng), patrolIdx.size());
            double scoreWorst = (wonWorst + 1.0) / (usedWorst + 2.0);
            double scoreRandom = (wonRandom + 1.0) / (usedRandom + 2.0);
            bool useWorst = coin(rng) < scoreWorst / (scoreWorst + scoreRandom);
            std::vector<int> pool = patrolIdx;
            if (useWorst) {
                ++usedWorst;
            } else {
                ++usedRandom;
            }
            if (useWorst && patrolIdx.size() > 1) {
                std::sort(pool.begin(), pool.end(), [&](int a, int b) {
                    return current.routes[a].pieces < current.routes[b].pieces;
                });
                size_t worstHalf = std::max<size_t>(ruinCount, pool.size() / 2 + 1);
                pool.resize(std::min(worstHalf, pool.size()));
            }
            std::shuffle(pool.begin(), pool.end(), rng);
            ruinCount = std::min(ruinCount, pool.size());
            std::vector<int> ruinList(pool.begin(), pool.begin() + ruinCount);
            std::set<int> ruinSet(ruinList.begin(), ruinList.end());

            std::vector<int> ledger = team.stock;
            std::set<int> everPlus = team.distinctTypesEver;
            std::set<int> todayPlus = team.distinctTypesToday;
            for (int pi : patrolIdx) {
                if (ruinSet.count(pi)) continue;
                for (int s : current.routes[pi].collected) --ledger[s];
                for (int b : current.routes[pi].brands) {
                    everPlus.insert(b);
                    todayPlus.insert(b);
                }
            }

            // Lắp: lập lại từng xe bị tháo, tuần tự (mỗi xe tự né phần kho xe
            // trước nó trong CÙNG vòng lặp này đã chiếm) — chia thời gian còn
            // lại công bằng theo số xe còn phải lập, giống hệt runPass.
            std::vector<RouteResult> candidate = current.routes;
            bool candidateOk = true;
            for (size_t k = 0; k < ruinList.size(); ++k) {
                auto nowTime = std::chrono::steady_clock::now();
                if (nowTime >= lnsDeadline) {
                    // Hết giờ giữa chừng khi tháo NHIỀU xe cùng lúc: các xe
                    // chưa kịp lập lại vẫn giữ lộ trình CŨ trong `candidate`
                    // (copy từ best.routes) — lộ trình cũ đó được tính TRÊN
                    // ledger CŨ (trước khi tháo), có thể trùng điểm với lộ
                    // trình MỚI của (các) xe đã lập lại xong. Phải coi cả tổ
                    // hợp này là KHÔNG DÙNG ĐƯỢC (không chỉ đơn giản dừng lại)
                    // — bug thật: 2 xe, 1 điểm kho=1, cả hai cùng bị tháo,
                    // hết giờ sau khi lập lại xe đầu -> xe sau giữ lộ trình cũ
                    // cũng nhắm đúng điểm đó -> đếm nhầm thành 2 phần.
                    candidateOk = false;
                    break;
                }
                int pi = ruinList[k];
                size_t remainingAgents = ruinList.size() - k;
                auto agentDeadline =
                    nowTime + (lnsDeadline - nowTime) / static_cast<long long>(remainingAgents);
                BeamContext ctx{match,
                                router,
                                spotCell,
                                spotAt,
                                everPlus,
                                todayPlus,
                                stepsToday,
                                agentFuelFloor(team.agents[pi].fuel),
                                lastDay,
                                agentProtectFuture(team.agents[pi].fuel),
                                agentDeadline,
                            reservePtr()};
                // Beam là toán tử ĐẮT NHẤT (đo thật: 93% thời gian mỗi vòng
                // lặp, ba toán tử còn lại cộng lại chỉ ~5%), nên bỏ bớt beam làm
                // vòng lặp rẻ đi cả chục lần và tổng số vòng tăng vọt.
                //
                // NHƯNG "bỏ bớt bao nhiêu" KHÔNG được là một con số cố định.
                // Đo thật (m-2161, 10 seed, âm 10/10, trung bình -10,2 phần):
                // ở bản đồ ÍT QUÁN TRÊN MỖI XE (26 quán/7 xe = 3,7) tuyến rất
                // ngắn nên beam vốn đã RẺ SẴN — cắt nó đi chỉ mất chất lượng mà
                // gần như không đổi lấy thêm vòng lặp nào. Ngược lại ở bản đồ
                // nhiều quán trên mỗi xe (32 quán/4 xe = 8,0) beam đắt gấp bội
                // và cắt bớt là lời to (+23,8 phần/trận).
                //
                // Vậy điều khiển theo THỜI GIAN THẬT beam đang ăn, chứ không
                // theo số lần chạy: giữ phần thời gian của beam quanh
                // `lnsBeamTimeShare`. Nơi beam đắt nó tự chạy thưa; nơi beam rẻ
                // nó tự chạy dày. Không cần biết trước bản đồ thuộc loại nào,
                // và tự đúng cho cả cấu hình chưa từng gặp.
                const bool runBeam = opts.lnsBeamTimeShare >= 100 ||
                                     nsBeamSpent * 100 <= nsLnsSpent * opts.lnsBeamTimeShare;
                const auto tBeamStart = std::chrono::steady_clock::now();
                RouteResult route;
                if (runBeam) route = beamSearchPatrol(ctx, team.agents[pi], ledger, opts);
                const auto tBeamEnd = std::chrono::steady_clock::now();
                if (runBeam)
                    nsBeamSpent +=
                        std::chrono::duration_cast<std::chrono::nanoseconds>(tBeamEnd - tBeamStart)
                            .count();
                RouteResult harvested = harvestTour(ctx, team.agents[pi], ledger, opts);
                if (!runBeam || harvested.score > route.score) route = harvested;
                // Tháo-theo-đoạn kiểu SISRs: giữ 1 phần đầu tuyến CŨ của xe này
                // (nếu nó từng có lộ trình), chỉ lập lại phần đuôi — rẻ hơn
                // beam/harvest ở trên (không dò lại phần đã biết tốt), nên góp
                // thêm một ứng viên gần như miễn phí mỗi vòng lặp.
                if (!current.routes[pi].collected.empty()) {
                    size_t total = current.routes[pi].collected.size();
                    size_t keep = static_cast<size_t>(rng() % (total + 1));
                    BeamNode checkpoint =
                        replayPrefix(ctx, team.agents[pi], current.routes[pi], keep, ledger);
                    RouteResult segRoute = rolloutNode(ctx, ledger, checkpoint);
                    if (segRoute.score > route.score) route = segRoute;
                }
                // Ứng viên thứ tư: tinh chỉnh THỨ TỰ ghé quán của tuyến tốt
                // nhất vừa có (2-opt / Or-opt). Ba ứng viên trên đều SINH tuyến
                // từ đầu theo kiểu tham lam "quán gần nhất kế tiếp"; không cái
                // nào biết sắp lại một tuyến đã có — đúng khoảng trống mà bộ
                // toán tử cục bộ lấp vào.
                {
                    RouteResult improved = localSearchSpotOrder(ctx, team.agents[pi], route,
                                                                ledger, rng);
                    if (improved.score > route.score) route = improved;
                }
                if (!routeValidForAgent(pi, route.actions)) {
                    candidateOk = false;
                    break;
                }
                for (int s : route.collected) --ledger[s];
                for (int b : route.brands) {
                    everPlus.insert(b);
                    todayPlus.insert(b);
                }
                candidate[pi] = std::move(route);
            }
            if (!candidateOk) continue;

            Score candidateScore = teamScoreOf(candidate);
            bool accept = false;
            if (candidateScore > current.teamScore) {
                accept = true;  // tốt hơn hẳn current -> luôn nhận
            } else if (candidateScore[0] == current.teamScore[0] &&
                       candidateScore[1] == current.teamScore[1]) {
                // Hoà #1/#2 với current (loại mới cả trận/trong ngày) — SA chỉ
                // hoạt động trong phạm vi này, đánh đổi #3 (tổng phần) tạm thời
                // để thoát cực trị cục bộ. Nhiệt độ nguội theo TỈ LỆ THỜI GIAN
                // đã trôi qua (không theo số vòng lặp — số vòng biến thiên rất
                // lớn theo map/máy, còn ngân sách thời gian thì cố định biết
                // trước).
                long long candidatePieces = 0, currentPieces = 0;
                for (int pi : patrolIdx) {
                    candidatePieces += candidate[pi].pieces;
                    currentPieces += current.routes[pi].pieces;
                }
                auto elapsed = std::chrono::duration_cast<std::chrono::duration<double>>(
                                   std::chrono::steady_clock::now() - planStart)
                                   .count();
                auto total = std::chrono::duration_cast<std::chrono::duration<double>>(
                                 lnsDeadline - planStart)
                                 .count();
                double frac = total > 0 ? std::min(1.0, std::max(0.0, elapsed / total)) : 1.0;
                double temperature = t0 * std::pow(tEnd / t0, frac);
                double diff = static_cast<double>(candidatePieces - currentPieces);
                accept = diff >= 0 || coin(rng) < std::exp(diff / std::max(1e-6, temperature));
            }
            if (accept) {
                current.routes = candidate;
                current.teamScore = candidateScore;
                if (useWorst) ++wonWorst; else ++wonRandom;
                if (candidateScore > best.teamScore) {
                    best.routes = std::move(candidate);
                    best.teamScore = candidateScore;
                }
            }
        }
    }

    // ---- 2e. Vét cuối ngày (greedy top-up) ----
    //
    // BẰNG CHỨNG ĐO ĐƯỢC (BTC, 2026-07-29, fixture m-0725 dựng từ trận thật):
    // sau khi CHẠY XONG toàn bộ beam + gặt dày + cưỡng bức + B&B + dàn quân +
    // LNS, vẫn còn **23 lượt (xe, ngày)** mà xe đứng đợi hàng chục tới hàng
    // TRĂM bước, thừa mứa nhiên liệu (500+ xăng), trong khi có quán CÒN KHO mà
    // chính xe đó CHƯA ghé chỉ cách 16-44 bước. Đối chiếu: 0 lượt "thật sự
    // không tới nổi". Tức đây là phần MIỄN PHÍ bị bỏ lại, không phải giới hạn
    // vật lý. Đã loại trừ bằng thực nghiệm: không phải do sàn nhiên liệu (tắt
    // hẳn -> không đổi), không phải protectFuture (tắt -> không đổi), không
    // phải thiếu thời gian (gấp 3,3 lần -> không tốt hơn), không phải số lượt
    // pass, không phải beamWidth, không phải số xe tiếp liệu.
    //
    // Vì nguyên nhân nằm sâu trong bộ sinh lộ trình và chưa cô lập được, ở đây
    // KHAI THÁC TRỰC TIẾP kết quả đo: chạy thêm một lượt tham lam cuối cùng —
    // dựng lại trạng thái cuối tuyến của từng xe (replayPrefix) rồi để
    // rolloutNode nối thêm điểm gần nhất còn kho cho tới khi hết bước/xăng.
    // Dùng lại đúng hai hàm đã có và đã kiểm chứng, không thêm thuật toán mới.
    // Chỉ NHẬN khi thu được nhiều phần hơn VÀ qua validatePlan, nên không bao
    // giờ làm xấu đi.
    if (!patrolIdx.empty()) {
        std::vector<int> ledgerAll = team.stock;
        for (int pi : patrolIdx)
            for (int s : best.routes[pi].collected) --ledgerAll[s];

        // Ưu tiên xe ĐANG RẢNH NHẤT trước (nhiều bước thừa nhất), thay vì xoay
        // vòng theo ngày. Bước vét chỉ được ~12% ngân sách nên rất dễ hết giờ
        // giữa chừng; khi đó thứ tự quyết định ai được cứu. Bug thật đo trên
        // trận m-1562 (thua sát 6 phần: 309 so với 315): CẢ 6 lượt bỏ sót đều
        // ở NGÀY 0 — nặng nhất là một xe còn nguyên 200/200 bước và 200/200
        // xăng (tức không hề di chuyển, do đói thời gian lúc cache còn lạnh)
        // trong khi có quán còn kho chỉ cách 17 bước. Xe đó đáng cứu nhất
        // nhưng lại nằm cuối hàng đợi xoay vòng.
        std::vector<int> order = patrolIdx;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            int leftA = stepsToday - best.routes[a].usedSteps;
            int leftB = stepsToday - best.routes[b].usedSteps;
            return leftA > leftB;
        });
        for (size_t k = 0; k < order.size(); ++k) {
            if (std::chrono::steady_clock::now() >= deadline) break;
            int pi = order[k];
            const RouteResult& cur = best.routes[pi];
            // Sổ kho theo góc nhìn của RIÊNG xe này: trả lại phần chính nó đã
            // lấy để replayPrefix dựng lại đúng tuyến cũ, các xe khác vẫn bị trừ.
            std::vector<int> ledger = ledgerAll;
            for (int s : cur.collected) ++ledger[s];

            auto nowTime = std::chrono::steady_clock::now();
            size_t remainingAgents = order.size() - k;
            auto perAgentDeadline =
                deadline > nowTime
                    ? nowTime + (deadline - nowTime) / static_cast<long long>(remainingAgents)
                    : nowTime;
            BeamContext ctx{match,
                            router,
                            spotCell,
                            spotAt,
                            team.distinctTypesEver,
                            team.distinctTypesToday,
                            stepsToday,
                            agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            agentProtectFuture(team.agents[pi].fuel),
                            perAgentDeadline,
                            reservePtr()};
            BeamNode tail =
                replayPrefix(ctx, team.agents[pi], cur, cur.collected.size(), ledger);
            RouteResult extended = rolloutNode(ctx, ledger, tail);
            // CHỐT NHIÊN LIỆU (bắt buộc): rolloutNode tham lam theo phần udon
            // và KHÔNG tự tôn trọng sàn nhiên liệu. Bỏ chốt này thì bước vét
            // đốt luôn xăng dành cho ngày sau — đo thật: fixture (vốn reset
            // xăng mỗi ngày nên không phạt được) tăng vọt +40%, nhưng arena
            // (mô phỏng đầy đủ, xăng tích luỹ) TỤT 6030 -> 5087 và thắng
            // 28/30 thay vì 30/30. Chỉ nhận phần vét nếu vẫn giữ đủ sàn; ngày
            // cuối sàn = 0 nên vẫn dốc toàn lực.
            if (extended.pieces > cur.pieces &&
                extended.endFuel >= requiredFuelReserve(ctx, extended.endCell) &&
                routeValidForAgent(pi, extended.actions))
                best.routes[pi] = std::move(extended);

            for (int s : best.routes[pi].collected) --ledger[s];
            ledgerAll = std::move(ledger);
        }
    }

    // ---- 3. Ghép kế hoạch, đệm Wait cho tròn ngày (luật: kế hoạch phủ đủ số bước) ----
    DayPlan plan;
    plan.lnsIterations = lnsIterations;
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
        // CỨU RIÊNG TỪNG XE, KHÔNG bắt cả đội đứng yên.
        //
        // Bug thật, mất một trận (BTC, 2026-08-04, m-1485): đúng MỘT ngày
        // (ngày 6) kế hoạch không qua được validatePlan ("not enough fuel"),
        // và cách xử lý cũ cho TOÀN ĐỘI đứng yên -> 0 phần cả ngày, mất ~45
        // phần và ~4 điểm tiêu chí #2 -> tụt từ đủ sức tranh nhất xuống hạng
        // BÉT (76 điểm loại so với 80 của cả ba đội kia), dù tổng phần vẫn
        // hạng 3. Một xe hỏng lộ trình không có lý do gì phải kéo theo 7 xe
        // còn lại.
        //
        // validatePlan xét TỪNG agent độc lập với nhau, nên chỉ cần thay lộ
        // trình hỏng bằng "đứng yên" là phần còn lại vẫn hợp lệ nguyên vẹn.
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

}  // namespace hexplanner
