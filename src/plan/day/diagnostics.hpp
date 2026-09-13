#pragma once
// Các đèn đo bật bằng biến môi trường HEX_DBG_*: không bật thì không tốn gì.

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

// HEX_DBG_PHA: in một dòng sau mỗi pha — phần (chặn theo kho), số loại, số xe ready, tổng xăng cuối ngày,
// mili-giây đã trôi — để thấy pha nào làm điểm tăng hay tụt.
inline void tracePhase(DayContext& c, const char* ten) {
    if (!c.dbg.pha) return;
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - c.planStart).count();
    if (c.best.routes.size() != c.team.agents.size()) {
        std::fprintf(stderr, "[PHA] ngay=%d %-22s t=%5lldms (chua co nghiem)\n", c.match.currentDay, ten, ms);
        return;
    }
    std::set<int> loai;
    long long xang = 0;
    int ready = 0;
    for (int pi : c.patrolIdx) {
        const RouteResult& r = c.best.routes[pi];
        for (int b : r.brands) loai.insert(b);
        xang += r.endFuel;
        ready += r.ready ? 1 : 0;
    }
    std::fprintf(stderr, "[PHA] ngay=%d %-22s t=%5lldms phan=%lld loai=%zu ready=%d/%zu xang=%lld\n",
                 c.match.currentDay, ten, ms, c.phanChanKho(c.best.routes), loai.size(), ready,
                 c.patrolIdx.size(), xang);
}

// HEX_DBG_VONG: tuyến chốt dùng bao nhiêu bước so với TSP chính xác trên đúng tập quán nó ghé.
inline void debugVong(DayContext& c) {
    const hexsim::TeamState& team = c.team;
    const hexpath::Grid& g = c.g;
    const std::vector<int>& spotCell = c.spotCell;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    const std::vector<StepField>* truongQuanPtr = c.truongQuanPtr;
    PassResult& best = c.best;

    if (c.dbg.vong && truongQuanPtr && !patrolIdx.empty()) {
        const auto& F = *truongQuanPtr;
        long long tDung = 0, tToiUu = 0, tXe = 0, tQuan = 0;
        for (int pi : patrolIdx) {
            const RouteResult& r = best.routes[pi];
            std::vector<int> q(r.collected.begin(), r.collected.end());
            std::sort(q.begin(), q.end());
            q.erase(std::unique(q.begin(), q.end()), q.end());
            const int k = static_cast<int>(q.size());
            if (k == 0 || k > 12) continue;
            const int o0 = hex::offsetToIndex(team.agents[pi].pos, g.width);
            std::vector<std::vector<int>> dp(1 << k, std::vector<int>(k, kInf));
            bool oke = true;
            for (int j = 0; j < k; ++j) {
                dp[1 << j][j] = F[q[j]].dist[o0];
                if (dp[1 << j][j] >= kInf) oke = false;
            }
            if (!oke) continue;
            for (int m = 0; m < (1 << k); ++m)
                for (int j = 0; j < k; ++j) {
                    const int v = dp[m][j];
                    if (v >= kInf || !((m >> j) & 1)) continue;
                    for (int t2 = 0; t2 < k; ++t2) {
                        if ((m >> t2) & 1) continue;
                        const int d = F[q[j]].dist[spotCell[q[t2]]];
                        if (d >= kInf) continue;
                        if (v + d < dp[m | (1 << t2)][t2]) dp[m | (1 << t2)][t2] = v + d;
                    }
                }
            const int toiUu = *std::min_element(dp[(1 << k) - 1].begin(), dp[(1 << k) - 1].end());
            if (toiUu >= kInf) continue;
            tDung += r.usedSteps;
            tToiUu += toiUu;
            tQuan += k;
            ++tXe;
        }
        if (tXe)
            std::fprintf(stderr, "VONG xe=%lld quan/xe=%.1f dung=%.1f toiuu=%.1f phi=%.0f%%\n",
                         tXe, (double)tQuan / tXe, (double)tDung / tXe, (double)tToiUu / tXe,
                         100.0 * (tDung - tToiUu) / std::max(1LL, tDung));
    }
}

// HEX_DBG_BOSOT: phần miễn phí bị bỏ lại và loại còn thiếu mà xe vẫn với tới được.
inline void debugBoSot(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const hexpath::Grid& g = c.g;
    const int stepsToday = c.stepsToday;
    const std::vector<int>& spotCell = c.spotCell;
    const std::set<int>& moiLoai = c.moiLoai;
    const std::vector<int>& patrolIdx = c.patrolIdx;
    RouteTable& router = c.router;
    std::vector<int>& hubReserve = c.hubReserve;
    PassResult& best = c.best;

    if (c.dbg.bosot && !patrolIdx.empty()) {
        std::vector<int> conKho = team.stock;
        for (int pi : patrolIdx)
            for (int s : best.routes[pi].collected) --conKho[s];
        int sotReady = 0, sotTuDo = 0, sotKhong = 0, xeRanh = 0;
        long long buocThua = 0;
        for (int pi : patrolIdx) {
            const RouteResult& r = best.routes[pi];
            const int thua = stepsToday - r.usedSteps;
            buocThua += thua;
            if (thua < 6) continue;
            ++xeRanh;
            const int tuO = r.endCell >= 0 ? r.endCell
                                           : hex::offsetToIndex(team.agents[pi].pos, g.width);
            std::set<int> daGhe(r.collected.begin(), r.collected.end());
            bool coReady = false, coTuDo = false;
            for (size_t s = 0; s < spotCell.size() && !coReady; ++s) {
                if (conKho[s] <= 0 || daGhe.count(static_cast<int>(s))) continue;
                for (const auto& opt :
                     router.routes(tuO, r.endFuel, router.activeMask(r.usedSteps), spotCell[s],
                                   thua)) {
                    if (opt.steps > thua) continue;
                    coTuDo = true;
                    const int duTru = hubReserve.empty() ? 0 : hubReserve[spotCell[s]];
                    if (opt.endFuel >= duTru) { coReady = true; break; }
                }
            }
            if (coReady) ++sotReady;
            else if (coTuDo) ++sotTuDo;
            else ++sotKhong;
        }
        std::set<int> daPhu = team.distinctTypesToday;
        for (int pi : patrolIdx)
            for (int b : best.routes[pi].brands) daPhu.insert(b);
        int loaiThieuCon = 0, loaiVoiToi = 0;
        for (int b : moiLoai) {
            if (daPhu.count(b)) continue;
            ++loaiThieuCon;
            bool toiDuoc = false;
            for (int pi : patrolIdx) {
                if (toiDuoc) break;
                const RouteResult& r = best.routes[pi];
                const int thua = stepsToday - r.usedSteps;
                if (thua <= 0) continue;
                const int tuO = r.endCell >= 0
                                    ? r.endCell
                                    : hex::offsetToIndex(team.agents[pi].pos, g.width);
                for (size_t s2 = 0; s2 < spotCell.size() && !toiDuoc; ++s2) {
                    if (match.destinations[s2].franchiseId != b || conKho[s2] <= 0) continue;
                    for (const auto& opt :
                         router.routes(tuO, r.endFuel, router.activeMask(r.usedSteps),
                                       spotCell[s2], thua)) {
                        if (opt.steps > thua) continue;
                        const int duTru = hubReserve.empty() ? 0 : hubReserve[spotCell[s2]];
                        if (opt.endFuel >= duTru) { toiDuoc = true; break; }
                    }
                }
            }
            if (toiDuoc) ++loaiVoiToi;
        }
        std::fprintf(stderr,
                     "[SOT] ngay=%d xeRanh=%d SOT_READY=%d SOT_TU_DO=%d SOT_KHONG=%d "
                     "buocThua=%lld/%d LOAI_THIEU=%d LOAI_VOI_TOI=%d\n",
                     match.currentDay, xeRanh, sotReady, sotTuDo, sotKhong, buocThua,
                     stepsToday * static_cast<int>(patrolIdx.size()), loaiThieuCon,
                     loaiVoiToi);
    }
}

// HEX_DBG_CHON: in lộ trình được chọn cho từng xe (xăng, ready, ô cuối, dự trữ về trạm).
inline void debugChon(DayContext& c) {
    const hexsim::Match& match = c.match;
    const hexsim::TeamState& team = c.team;
    const hexpath::Grid& g = c.g;
    const std::vector<int>& refuelIdx = c.refuelIdx;
    std::vector<HubWindow>& hubs = c.hubs;
    PassResult& best = c.best;

    if (c.dbg.chon) {
        std::vector<int> duTru = refuelIdx.empty() ? std::vector<int>()
                                                   : minFuelToNearestHub(match, hubs);
        std::string oHub;
        for (const auto& h : hubs) oHub += " " + std::to_string(h.cell) + "@" + std::to_string(h.from);
        for (size_t ai = 0; ai < team.agents.size(); ++ai) {
            if (team.agents[ai].type != hexsim::VehicleType::Patrol) continue;
            if (ai >= best.routes.size()) continue;
            const RouteResult& r = best.routes[ai];
            const int ec = r.endCell >= 0 ? r.endCell : hex::offsetToIndex(team.agents[ai].pos, g.width);
            const int need = (ec >= 0 && ec < static_cast<int>(duTru.size())) ? duTru[ec] : -1;
            std::fprintf(stderr,
                         "[CHON] ngay=%d xe=%zu xangDau=%d xangCuoi=%d ready=%d oCuoi=%d "
                         "duTruVeHub=%d phan=%d hub=%s\n",
                         match.currentDay, ai, team.agents[ai].fuel, r.endFuel, (int)r.ready, ec,
                         need >= kInf ? -1 : need, r.pieces, oHub.c_str());
        }
    }
}

}  // namespace detail
}  // namespace hexplanner
