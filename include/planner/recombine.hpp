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
#include "route_build.hpp"

namespace hexplanner {
namespace detail {

// ---- Tái tổ hợp hồ lộ trình (route pool + branch-and-bound) ----
//
// Các lượt pass sinh nhiều lộ trình ứng viên cho từng xe nhưng greedy tuần tự
// chỉ ghép chúng theo MỘT thứ tự. B&B chọn đúng một lộ trình mỗi xe, tối đa
// hoá điểm toàn đội với kho cap CHÍNH XÁC theo luật: mỗi điểm mỗi ngày cả đội
// thu tối đa min(kho, số xe ghé) — mỗi xe chỉ 1 phần/điểm/ngày (mục 5/6), và
// simulator cho xe đến sau thu phần còn thừa nên tổng đúng bằng công thức đó.
// Nghiệm khởi tạo (incumbent) là nghiệm hiện tại: chỉ trả kết quả khi TỐT HƠN
// HẲN, không bao giờ làm xấu đi. Bound lạc quan theo từng thành phần (hợp mọi
// loại còn lại, cộng trần pieces/fuel) nên cắt tỉa an toàn với thứ tự lex.
struct RecombineContext {
    const std::vector<hexsim::Destination>& destinations;
    const std::vector<int>& stock;      // kho đầu ngày của đội
    const std::set<int>& everBrands;    // loại đã thu cả trận
    const std::set<int>& todayBrands;   // loại đã thu hôm nay (trước khi plan)
    bool lastDay;
    int protectFuture;  // bitmask — xem composeScore
    std::chrono::steady_clock::time_point deadline;
};

struct RecombineResult {
    std::vector<int> choice;  // choice[k] = index lộ trình được chọn của patrol thứ k
    Score score;
};

inline std::optional<RecombineResult> recombineRoutePools(
    const RecombineContext& ctx, const std::vector<std::vector<const RouteResult*>>& pools,
    Score incumbent) {
    const int P = static_cast<int>(pools.size());
    if (P == 0) return std::nullopt;
    for (const auto& pool : pools)
        if (pool.empty()) return std::nullopt;

    // Ánh xạ loại udon -> bit (bỏ cuộc nếu > 64 loại — thể lệ thực tế nhỏ hơn nhiều).
    std::map<int, int> brandBit;
    for (const auto& d : ctx.destinations)
        if (!brandBit.count(d.franchiseId)) {
            int bit = static_cast<int>(brandBit.size());
            if (bit >= 64) return std::nullopt;
            brandBit[d.franchiseId] = bit;
        }
    uint64_t eligibleMatch = 0, eligibleDaily = 0;
    for (const auto& [brand, bit] : brandBit) {
        if (!ctx.everBrands.count(brand)) eligibleMatch |= 1ull << bit;
        if (!ctx.todayBrands.count(brand)) eligibleDaily |= 1ull << bit;
    }
    auto routeBrandMask = [&](const RouteResult& r) {
        uint64_t mask = 0;
        for (int s : r.collected) mask |= 1ull << brandBit[ctx.destinations[s].franchiseId];
        return mask;
    };

    // Bound lạc quan cho hậu tố: hợp loại + trần pieces/fuel của các xe còn lại.
    std::vector<uint64_t> suffixBrands(P + 1, 0);
    std::vector<long long> suffixPieces(P + 1, 0), suffixFuel(P + 1, 0);
    for (int k = P - 1; k >= 0; --k) {
        uint64_t brands = 0;
        long long pieces = 0, fuel = 0;
        for (const RouteResult* r : pools[k]) {
            brands |= routeBrandMask(*r);
            pieces = std::max<long long>(pieces, r->pieces);
            fuel = std::max<long long>(fuel, r->endFuel);
        }
        suffixBrands[k] = suffixBrands[k + 1] | brands;
        suffixPieces[k] = suffixPieces[k + 1] + pieces;
        suffixFuel[k] = suffixFuel[k + 1] + fuel;
    }

    std::vector<int> requests(ctx.stock.size(), 0);
    uint64_t mask = 0;
    long long newMatch = 0, newDaily = 0, pieces = 0, ready = 0, fuel = 0;
    std::vector<int> choice(P, -1);
    std::optional<RecombineResult> best;
    long long nodes = 0;
    constexpr long long kNodeCap = 200'000;

    auto popcount = [](uint64_t x) {
        int n = 0;
        while (x) {
            x &= x - 1;
            ++n;
        }
        return n;
    };

    // Đệ quy thử từng lộ trình cho patrol thứ k.
    auto search = [&](auto&& self, int k) -> void {
        if (nodes > kNodeCap) return;
        if ((nodes & 1023) == 0 && std::chrono::steady_clock::now() >= ctx.deadline) {
            nodes = kNodeCap + 1;
            return;
        }
        if (k == P) {
            Score score = composeScore(
                newMatch, newDaily, pieces, ready, fuel, ctx.lastDay, ctx.protectFuture);
            Score target = best ? best->score : incumbent;
            if (score > target) best = RecombineResult{choice, score};
            return;
        }
        Score target = best ? best->score : incumbent;
        Score bound = composeScore(
            newMatch + popcount(suffixBrands[k] & ~mask & eligibleMatch),
            newDaily + popcount(suffixBrands[k] & ~mask & eligibleDaily),
            pieces + suffixPieces[k], ready + (P - k), fuel + suffixFuel[k], ctx.lastDay,
            ctx.protectFuture);
        if (!(bound > target)) return;

        for (size_t ci = 0; ci < pools[k].size(); ++ci) {
            const RouteResult& r = *pools[k][ci];
            ++nodes;
            // Áp lộ trình: đếm request theo điểm (cap kho), cập nhật loại.
            long long dMatch = 0, dDaily = 0, dPieces = 0;
            uint64_t addedBits = 0;
            for (int s : r.collected) {
                if (++requests[s] <= ctx.stock[s]) ++dPieces;
                uint64_t bit = 1ull << brandBit[ctx.destinations[s].franchiseId];
                if (!(mask & bit) && !(addedBits & bit)) {
                    addedBits |= bit;
                    if (bit & eligibleMatch) ++dMatch;
                    if (bit & eligibleDaily) ++dDaily;
                }
            }
            mask |= addedBits;
            newMatch += dMatch;
            newDaily += dDaily;
            pieces += dPieces;
            ready += r.ready ? 1 : 0;
            fuel += r.endFuel;
            choice[k] = static_cast<int>(ci);

            self(self, k + 1);

            // Hoàn tác.
            choice[k] = -1;
            fuel -= r.endFuel;
            ready -= r.ready ? 1 : 0;
            pieces -= dPieces;
            newDaily -= dDaily;
            newMatch -= dMatch;
            mask &= ~addedBits;
            for (int s : r.collected) --requests[s];
            if (nodes > kNodeCap) return;
        }
    };
    search(search, 0);
    return best;
}

// Điểm bắt đầu xoay vòng thứ tự xe theo NGÀY (tách riêng để test không phụ
// thuộc đồng hồ thật — xem lý do đầy đủ tại nơi gọi trong planTeamDay).
inline size_t dayLeaderRotation(int currentDay, size_t patrolCount) {
    return patrolCount == 0 ? 0 : static_cast<size_t>(currentDay) % patrolCount;
}

// Quyết định có chấp nhận PHƯƠNG ÁN (candidate) thay cho đương kim (incumbent)
// khi chọn số xe tiếp liệu, theo đúng thứ tự tiêu chí mục 9: outcome[0]=số loại
// cả trận (#1), outcome[1]=tổng loại/ngày luỹ kế (#2), outcome[2]=tổng phần (#3).
// #1 khác biệt thì quyết luôn; #2 hơn rõ (>=3) thì nhận (đổi #2 luôn đúng theo
// thứ tự ưu tiên, không cần xét #3); #2 xêm xêm (trong khoảng ±3, biên nhiễu mô
// phỏng theo đồng hồ) thì bắt buộc phải phân xử bằng #3 — hai phương án tưởng
// "hoà loại" nhưng một bên hết xăng giữa trận (không xe tiếp liệu) sẽ thua rất
// đậm ở #3 dù không thấy trong #1/#2, vì hai tiêu chí đó bão hoà rất sớm trên
// bản đồ nhiều loại. `rerun` chỉ được gọi (2 lần mô phỏng thêm) khi thực sự rơi
// vào vùng biên này — lười tính để không tốn ngân sách thời gian trước trận.
template <typename RerunFn>
inline bool acceptRefuelCandidate(const std::array<long long, 3>& incumbent,
                                  const std::array<long long, 3>& candidate, RerunFn&& rerun) {
    if (candidate[0] != incumbent[0]) return candidate[0] > incumbent[0];
    if (candidate[1] >= incumbent[1] + 3) return true;
    if (candidate[1] > incumbent[1] - 3) {
        // Chỉ đổi khi PIECES thực sự hơn (biên +4 qua tổng 2 lần chạy) —
        // dùng ">" chứ không phải ">=" vì khi hoà tuyệt đối (ví dụ bản đồ chỉ
        // có 1 điểm, cắt xe nào cũng ra cùng kết quả) phải GIỮ incumbent (ít
        // xe tiếp liệu hơn), không được trôi dần lên nhiều xe tiếp liệu chỉ vì
        // vòng lặp thử refuels=1 rồi refuels=2 theo thứ tự tăng dần.
        auto [incumbentRerun, candidateRerun] = rerun();
        return candidate[2] + candidateRerun[2] > incumbent[2] + incumbentRerun[2] + 4;
    }
    return false;
}




// (chooseAssignment nằm cuối file — cần planTeamDay để mô phỏng thử.)

}  // namespace detail

}  // namespace hexplanner
