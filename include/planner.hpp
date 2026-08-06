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

#include "hex_grid.hpp"
#include "pathfinding.hpp"
#include "route_table.hpp"
#include "simulator.hpp"

// Tầng chiến thuật "mạnh" thay thế baseline greedy trong strategy.hpp. Bám sát
// thứ tự tiêu chí thắng của thể lệ (mục 9): loại udon mới cả trận >> loại mới
// trong ngày >> tổng phần >> (giữ sức cho ngày sau). Khác biệt chính so với
// baseline:
//
//   1. Lộ trình NHIỀU chặng mỗi xe mỗi ngày (beam search trên chuỗi điểm đến),
//      thay vì mỗi xe 1 điểm/ngày.
//   2. Tìm đường "Pareto theo tài nguyên": trạng thái (ô, nhiên liệu) — giữ
//      nhiều phương án (nhanh-nhưng-tốn-xăng / chậm-nhưng-tiết-kiệm) thay vì
//      một đường ngắn nhất duy nhất.
//   3. Xe tiếp nhiên liệu chủ động di chuyển tới "điểm hẹn" (1-median có trọng
//      số theo kho udon + cứu xe kẹt), trở thành hub nạp đầy cho xe tuần tra.
//      Mô hình nạp bám đúng semantics simulator/thể lệ: cùng ô >= 1 bước mới
//      được nạp, nên hub chỉ được coi là active theo CỬA SỔ THỜI GIAN (từ lúc
//      xe tiếp liệu thực sự đến nơi) — tránh lập kế hoạch "nạp ké" ảo.
//   4. Nhiều lượt lập kế hoạch (xoay vòng thứ tự ưu tiên các xe — LNS rút gọn)
//      rồi chọn nghiệm toàn đội tốt nhất theo tiêu chí mục 9.
//   5. Ngày thường giữ "sàn nhiên liệu" cho ngày sau; ngày cuối dốc toàn lực.
//   6. Tự đề xuất phân loại tác nhân đầu trận (bao nhiêu xe tiếp liệu) dựa
//      trên tổng bước cả trận và dung lượng bình.
//
// Giới hạn: theo dõi điểm đã ghé bằng bitset 128 bit — bản đồ có > 128 điểm
// đến thì chỉ 128 điểm đầu được xét (thể lệ thực tế: số điểm cỡ vài chục là
// nhiều; nới từ 64 lên 128 — 2026-07-28 — để an toàn hơn với bản đồ lạ).
namespace hexplanner {

constexpr int kInf = std::numeric_limits<int>::max() / 4;

struct PlannerOptions {
    int beamWidth = 96;    // số node giữ lại mỗi tầng beam
    int pathBranch = 3;    // số phương án Pareto mỗi cặp (xuất phát, đích) — cũng
                           // truyền vào ParetoRouter làm trần thật (trước đây có
                           // 2 hằng số tách rời không đồng bộ, xem deriveOptions)
    int maxLegs = 12;      // số chặng tối đa của một lộ trình trong ngày
    int timeBudgetMs = 200;  // ngân sách thời gian lập kế hoạch mỗi ngày
    int maxPasses = 0;     // 0 = bằng số xe tuần tra (mỗi xe được dẫn đầu 1 lượt)
    unsigned lnsSeed = 0;  // 0 = ngẫu nhiên thật (std::random_device); khác 0 = cố định (test)
    int poolCap = 24;      // trần số route/xe giữ lại cho B&B tái tổ hợp
    int ruinMax = 3;       // số xe tối đa bị "tháo" mỗi vòng lặp LNS
};

// Tự suy beamWidth/pathBranch/poolCap/ruinMax/assignBudgetMs từ QUY MÔ THẬT
// của trận (số ô, nhiên liệu hiệu dụng sau trần chính xác của Fix 2, số bước
// ngày dài nhất, số xe tuần tra) thay vì hằng số cố định tinh chỉnh trên một
// bản đồ lịch sử cụ thể — tinh thần Reactive Search / instance-specific
// algorithm configuration (Battiti & Tecchiolli 1994; SATzilla/ISAC). Neo tại
// đúng quy mô đã kiểm chứng qua nhiều trận thật (cells~1024 tức 32x32,
// fuelCap~100-400, 8 xe tuần tra) — TẠI ĐÚNG QUY MÔ ĐÓ hàm này trả về CHÍNH
// XÁC các giá trị mặc định cũ (không đổi hành vi đã kiểm chứng); co giãn mượt
// theo hướng NGƯỢC với chi phí một truy vấn Dijkstra (ô * mức-nhiên-liệu) cho
// cấu hình lớn/nhỏ hơn chưa từng gặp — bản đồ/nhiên liệu nhỏ hơn được dò rộng
// hơn (tận dụng ngân sách dư), lớn hơn tự thu hẹp để không vượt ngân sách thời
// gian (BTC, 2026-07-28).
inline PlannerOptions deriveOptions(const hexpath::Grid& grid, const std::vector<int>& stepsPerDay,
                                    int fuelCapacity, int patrolCount) {
    PlannerOptions opts;
    const long long cells = static_cast<long long>(grid.width) * grid.height;
    int maxStepsPerDay = 0;
    for (int s : stepsPerDay) maxStepsPerDay = std::max(maxStepsPerDay, s);
    const long long effectiveFuelCap = std::min<long long>(
        std::max(0, fuelCapacity), static_cast<long long>(maxStepsPerDay) * hexpath::kMaxFuelPerStep);
    const long long stateSize =
        std::max<long long>(1, cells * std::max<long long>(1, effectiveFuelCap));
    // cells~1024 (32x32), fuelCap~100 — quy mô đa số trận thật đã kiểm chứng.
    constexpr long long kRefStateSize = 1024LL * 100;
    const double scale = static_cast<double>(kRefStateSize) / static_cast<double>(stateSize);

    // ĐÃ THỬ VÀ BÁC BỎ (BTC, 2026-07-29) phương án "chỉ nới rộng, chặn sàn tại
    // 96". Xuất phát từ một tương quan trên 8 trận thật (beamWidth 96-150 thắng
    // cả 4, 24-48 thua cả 4) — nhưng đó là TƯƠNG QUAN GIẢ: beamWidth và kết quả
    // thắng/thua đều bị chi phối bởi cùng một biến (số bước/ngày). Thí nghiệm
    // có kiểm soát trên fixture m-0726 (200 bước/ngày) bác bỏ thẳng: nâng
    // beamWidth 48 -> 96 làm số phần TỤT 210 -> 178. Lý do: deadline cắt tìm
    // kiếm GIỮA CHỪNG mỗi tầng, nên beam rộng hơn = ít TẦNG hơn = lộ trình
    // NÔNG hơn; mà ngân sách 200 bước/ngày lại cần lộ trình SÂU (nhiều chặng).
    // Vậy "beam rộng thì vô hại vì có deadline" là sai — đánh đổi rộng/sâu là
    // có thật. Giữ nguyên công thức co giãn hai chiều.
    auto clampd = [](double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); };
    opts.beamWidth = static_cast<int>(std::lround(clampd(96.0 * scale, 24.0, 256.0)));
    // sqrt(scale): pathBranch nhân dồn với beamWidth trong tổng chi phí (mỗi
    // node beam thử pathBranch phương án) — co giãn tuyến tính CẢ HAI theo
    // cùng scale sẽ phóng đại tốc độ co giãn lên bậc 2, vượt quá mức cần thiết.
    opts.pathBranch = static_cast<int>(std::lround(clampd(3.0 * std::sqrt(scale), 2.0, 6.0)));
    opts.poolCap = static_cast<int>(std::lround(clampd(24.0 * scale, 8.0, 48.0)));
    // ruinMax phản ánh "tháo bao nhiêu xe mỗi vòng LNS cho MỘT lượt lặp có
    // nghĩa" — phụ thuộc QUY MÔ ĐỘI (patrolCount), không phụ thuộc stateSize
    // (chi phí máy). Ở patrolCount=8 (mọi trận thật đã kiểm chứng) công thức
    // này cho đúng 3 — bằng hằng số cũ, không đổi hành vi hiện tại.
    opts.ruinMax = std::max(1, static_cast<int>(std::lround(patrolCount / 3.0)));
    return opts;
}

// HubWindow chuyển sang route_table.hpp (dùng chung giữa ParetoRouter cũ và
// RouteTable mới) — xem #include ở đầu file.

struct DayPlan {
    std::vector<std::vector<hexsim::Action>> actions;  // theo index agent trong đội
    long long plannedPieces = 0;
    int plannedNewMatchBrands = 0;
    int plannedDailyBrands = 0;
    int readyPatrols = 0;
    bool valid = true;
    std::string note;
};

namespace detail {

using Score = std::array<long long, 6>;

// Thước đo toàn đội DUY NHẤT, đúng thứ tự tiêu chí mục 9 (mọi nơi — pass,
// recombine, bound — phải chấm cùng một thước để so sánh có nghĩa).
inline Score composeScore(long long newMatch, long long newDaily, long long pieces,
                          long long ready, long long fuel, bool lastDay, bool protectFuture) {
    if (lastDay) return {newMatch, newDaily, pieces, fuel, 0, 0};
    if (protectFuture) return {newMatch, newDaily, ready, pieces, fuel, 0};
    return {newMatch, newDaily, pieces, ready, fuel, 0};
}

// Sàn nhiên liệu GRADUATED thay vì bậc thang cố định (BTC, 2026-07-28, đối
// chiếu trận thật m-0638: sàn CỐ ĐỊNH fuelCap*2/5 không phân biệt "hơi thiếu
// xăng" với "rất thiếu xăng" — 1 xe cạn còn fuel=8/100 giữa trận dù
// protectFuture lẽ ra phải kích hoạt). Giữ NGUYÊN ngưỡng 3/5 đã kiểm chứng an
// toàn bằng bug thật m-0305 (`protectFuture` do nơi gọi tính, cùng ngưỡng
// này), nhưng biến sàn thành hàm LIÊN TỤC theo đúng tỉ lệ fuelCap/remainingSteps
// thay vì hằng số bất kể còn cách ngưỡng bao xa: càng thiếu xăng so với hành
// trình còn lại thì sàn càng cao, liên tục về 0 đúng tại ngưỡng 3/5 (không
// nhảy bậc). remainingSteps tự co lại mỗi ngày trôi qua -> tỉ lệ tự tăng dần
// -> sàn tự nới lỏng về cuối trận mà không cần thêm state lịch sử nhiên liệu
// đã tiêu ngày trước. Tách hàm riêng để test được trực tiếp (không cần dựng
// cả Match/planTeamDay).
inline int graduatedFuelFloor(int fuelCap, long long remainingSteps, bool protectFuture) {
    if (!protectFuture) return 0;
    const double target = 3.0 / 5.0;
    const double r =
        remainingSteps > 0 ? static_cast<double>(fuelCap) / static_cast<double>(remainingSteps) : 0.0;
    return std::max(2, static_cast<int>(fuelCap * (target - r) / target));
}

inline hexsim::Action makeMove(int cell, int width) {
    return {hexsim::ActionType::Move, hex::indexToOffset(cell, width), 0};
}

inline hexsim::Action makeWait(int steps) {
    return {hexsim::ActionType::Wait, {}, steps};
}

// PathOption chuyển sang route_table.hpp để ParetoRouter (cũ) và RouteTable
// (mới) trả về CÙNG MỘT KIỂU — nhờ vậy đổi qua lại được mà 7 nơi gọi không
// phải sửa dòng nào.
using PathOption = hexplanner::PathOption;

// Bộ tìm đường Pareto (ô, nhiên liệu) dùng chung cho cả ngày, có cache theo
// (ô xuất phát, nhiên liệu xuất phát, tập hub đang active).
class ParetoRouter {
public:
    // maxBranch: trần số phương án Pareto giữ lại mỗi (nguồn, đích) — trước
    // đây là hằng số static kMaxBranch=3 tách rời khỏi PlannerOptions::pathBranch
    // (dùng ở nơi gọi routes()), khiến pathBranch gần như vô nghĩa vì
    // kMaxBranch đã trần trước với giá trị CỐ ĐỊNH bất kể quy mô trận. Gộp làm
    // một, truyền từ deriveOptions() để co giãn cùng lúc (BTC, 2026-07-28).
    ParetoRouter(const hexsim::Match& match, std::vector<HubWindow> hubs, int maxBranch = 3)
        : maxBranch_(std::max(1, maxBranch)), match_(&match), hubs_(std::move(hubs)) {
        const auto& g = match_->grid;
        const int n = g.width * g.height;
        neighbors_.resize(n);
        for (int i = 0; i < n; ++i) {
            for (const auto& o : hex::neighbors(hex::indexToOffset(i, g.width), g.width, g.height))
                neighbors_[i].push_back(hex::offsetToIndex(o, g.width));
        }
        hubBits_.assign(n, 0);
        // Trần 32 hub đồng thời (uint32_t) — trước đây uint8_t chỉ cho 8, âm
        // thầm bỏ sót hub nếu số xe tiếp liệu vượt 8 (BTC, 2026-07-28, mở
        // rộng cùng lúc với Fix 5 nới khoảng thử refuel-count theo quy mô đội).
        for (size_t h = 0; h < hubs_.size() && h < 32; ++h)
            if (hubs_[h].cell >= 0) hubBits_[hubs_[h].cell] |= static_cast<uint32_t>(1u << h);
        targets_.clear();
        for (const auto& d : match_->destinations) targets_.push_back(hex::offsetToIndex(d.pos, g.width));
        for (const auto& h : hubs_)
            if (h.cell >= 0) targets_.push_back(h.cell);
        std::sort(targets_.begin(), targets_.end());
        targets_.erase(std::unique(targets_.begin(), targets_.end()), targets_.end());
    }

    // Bitmask hub đã active tại thời điểm t0 (bắt đầu một chặng). Conservative:
    // hub chưa tới nơi (from > t0) không được dùng trong chặng này — beam sẽ
    // tự dùng nó ở chặng sau khi t0 đã vượt from.
    uint32_t activeMask(int t0) const {
        uint32_t mask = 0;
        for (size_t h = 0; h < hubs_.size() && h < 32; ++h)
            if (hubs_[h].cell >= 0 && hubs_[h].from <= t0) mask |= static_cast<uint32_t>(1u << h);
        return mask;
    }

    // Các phương án Pareto từ (fromCell, fuel) tới target, đường không dài quá
    // maxSteps. isPatrol=false (xe tiếp liệu): không ràng buộc nhiên liệu.
    //
    // LƯU Ý HIỆU NĂNG: cache bên dưới khoá theo (fromCell, fuel, mask, isPatrol)
    // — KHÔNG có maxSteps. Nếu gọi cùng khoá với maxSteps NHỎ HƠN lần tính gốc,
    // vẫn AN TOÀN (nơi gọi luôn tự lọc lại theo "node.t + option.steps quá ngân
    // sách còn lại của chính nó" — xem beamSearchPatrol/finalizeNode). Vì vậy
    // nơi gọi nên truyền maxSteps CỐ ĐỊNH (trọn ngân sách ngày) thay vì "ngân
    // sách còn lại tại node hiện tại" — cùng (ô, xăng, mask) sẽ luôn trúng
    // cache dù được hỏi ở độ sâu/thời điểm khác nhau trong beam, thay vì tính
    // lại Dijkstra (hàng trăm nghìn trạng thái ô*mức-nhiên-liệu) mỗi lần thấy
    // ngân sách còn lại khác đi dù chỉ 1 bước. Đo thật: đây là nút thắt hiệu
    // năng chính tìm được ở m-0319/m-0321 (BTC, 2026-07-24) sau khi loại trừ
    // beam width, protectFuture, số xe tiếp liệu, độ chặt B&B, số lượt xoay
    // vòng — none trong số đó là nguyên nhân; ngân sách 8000ms (không an toàn
    // thực tế) vẫn cho thêm ~12% phần so với 4000ms, chứng tỏ bị giới hạn bởi
    // tốc độ tính toán thô, không phải cấu trúc thuật toán.
    const std::vector<PathOption>& routes(int fromCell, int fuel, uint32_t mask, int target,
                                          int maxSteps, bool isPatrol = true) {
        auto& perTarget = ensureComputed(fromCell, fuel, mask, maxSteps, isPatrol);
        static const std::vector<PathOption> kEmpty;
        auto it = perTarget.find(target);
        return it == perTarget.end() ? kEmpty : it->second;
    }

    const std::vector<HubWindow>& hubs() const { return hubs_; }
    bool isHubCell(int cell, uint32_t mask) const {
        return cell >= 0 && (hubBits_[cell] & mask) != 0;
    }

private:
    using Key = std::tuple<int, int, uint32_t, bool>;

    std::map<int, std::vector<PathOption>>& ensureComputed(int fromCell, int fuel, uint32_t mask,
                                                           int maxSteps, bool isPatrol) {
        Key key{fromCell, fuel, mask, isPatrol};
        auto found = cache_.find(key);
        if (found != cache_.end()) return found->second;
        auto& result = cache_[key];
        runDijkstra(fromCell, fuel, mask, maxSteps, isPatrol, result);
        return result;
    }

    hexpath::MoveCost costAt(int cell) const {
        return hexpath::moveCostOf(match_->grid.cells[cell]);
    }

    // Dijkstra trên trạng thái (ô, nhiên liệu); dist = tổng bước. Nạp nhiên
    // liệu mô phỏng đúng phase-3 của simulator:
    //  - Đến (hoặc đang đứng ở) ô hub active -> cạnh chi phí 0 nâng fuel lên F.
    //  - Rời ô hub bằng lệnh >= 2 bước: xe còn đứng ở ô nguồn >= 1 checkpoint
    //    cuối bước -> tới đích với bình ĐẦY (vẫn phải đủ fuel lúc ra lệnh).
    void runDijkstra(int start, int startFuel, uint32_t mask, int maxSteps, bool isPatrol,
                     std::map<int, std::vector<PathOption>>& out) {
        const auto& g = match_->grid;
        const int n = g.width * g.height;
        const int fuelCap = std::max(0, match_->fuelCapacity);
        // Khi KHÔNG hub nào active cho lượt gọi này (mask==0 — luôn đúng nếu cả
        // đội không có xe tiếp liệu, hoặc chưa xe nào tới điểm hẹn), điều kiện
        // "nạp tại hub" dưới đây (hubBits_[cell] & mask) không bao giờ đúng —
        // nhiên liệu CHỈ GIẢM, không bao giờ vượt quá mức hiện có. Không gian
        // trạng thái vì vậy không cần vượt quá startFuel — AN TOÀN TUYỆT ĐỐI,
        // không mất trạng thái nào (mọi mức trên startFuel chưa từng đạt tới
        // được khi mask=0). Đo thật: đây là nút thắt tốc độ chính ở các trận
        // không dùng xe tiếp liệu (m-0319, BTC 2026-07-24: fuelCap=400 nhưng
        // xe tiêu hao dần qua các ngày, effectiveFuelCap co lại tương ứng).
        // Trần THỨ HAI, ĐỘC LẬP với nhánh mask==0 ở trên: bất kể hub có active
        // hay không, không route nào trong đúng maxSteps bước của truy vấn
        // NÀY có thể tốn quá maxSteps*kMaxFuelPerStep nhiên liệu — trần CHÍNH
        // XÁC (suy ra trực tiếp từ Bảng 1, không phải xấp xỉ/lượng tử hoá),
        // không bỏ sót phương án khả thi nào. Chặn không gian trạng thái (ô *
        // mức-nhiên-liệu) không phình vô hạn khi fuelCapacity cấu hình trận
        // lớn/chưa biết trước (mức nhiên liệu mỗi trận không cố định) — trước
        // đây nhánh có hub active dùng thẳng fuelCap thô, không giới hạn (BTC,
        // 2026-07-28). Với mọi trận đã kiểm chứng (fuelCap<=stepsToday*2, vd.
        // 100/100, 400/200) trần này >= fuelCap nên KHÔNG đổi hành vi hiện tại.
        const int fuelBudgetCap = std::max(0, maxSteps) * hexpath::kMaxFuelPerStep;
        int effectiveFuelCap = std::min(fuelCap, fuelBudgetCap);
        if (isPatrol && mask == 0) effectiveFuelCap = std::min(effectiveFuelCap, std::max(0, startFuel));
        const int fuelStates = isPatrol ? effectiveFuelCap + 1 : 1;
        auto stateOf = [&](int cell, int f) { return cell * fuelStates + (isPatrol ? f : 0); };

        std::vector<int> dist(static_cast<size_t>(n) * fuelStates, kInf);
        std::vector<int> parent(static_cast<size_t>(n) * fuelStates, -1);
        using QItem = std::pair<int, int>;
        std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;

        int f0 = isPatrol ? std::clamp(startFuel, 0, effectiveFuelCap) : 0;
        int s0 = stateOf(start, f0);
        dist[s0] = 0;
        pq.push({0, s0});
        while (!pq.empty()) {
            auto [d, s] = pq.top();
            pq.pop();
            if (d != dist[s]) continue;
            int cell = s / fuelStates;
            int fuel = isPatrol ? s % fuelStates : 0;

            // Nạp tại chỗ ở hub active (cạnh chi phí 0).
            if (isPatrol && (hubBits_[cell] & mask) && fuel < effectiveFuelCap) {
                int rs = stateOf(cell, effectiveFuelCap);
                if (d < dist[rs]) {
                    dist[rs] = d;
                    parent[rs] = s;
                    pq.push({d, rs});
                }
            }

            hexpath::MoveCost mc = costAt(cell);
            if (!mc.passable) continue;
            int fuelNeed = isPatrol ? mc.fuel : 0;
            if (isPatrol && fuel < fuelNeed) continue;
            int d2 = d + mc.steps;
            if (d2 > maxSteps) continue;
            bool refillOnDeparture =
                isPatrol && mc.steps >= 2 && (hubBits_[cell] & mask) != 0;
            for (int next : neighbors_[cell]) {
                if (!costAt(next).passable) continue;
                int f2 = !isPatrol ? 0 : (refillOnDeparture ? effectiveFuelCap : fuel - fuelNeed);
                int s2 = stateOf(next, f2);
                if (d2 < dist[s2]) {
                    dist[s2] = d2;
                    parent[s2] = s;
                    pq.push({d2, s2});
                }
            }
        }

        for (int target : targets_) {
            std::vector<PathOption>& options = out[target];
            if (target == start) {
                addCycleOption(start, f0, mask, maxSteps, isPatrol, options);
                continue;
            }
            // Gom nhãn (steps, fuel còn) đạt được tại target, lọc Pareto.
            std::vector<std::pair<int, int>> labels;  // (steps, fuel)
            for (int f = 0; f < fuelStates; ++f) {
                int s = stateOf(target, f);
                if (dist[s] < kInf) labels.push_back({dist[s], isPatrol ? f : 0});
            }
            auto all = labels;
            labels.erase(std::remove_if(labels.begin(), labels.end(),
                                        [&](const auto& lab) {
                                            return std::any_of(all.begin(), all.end(), [&](const auto& o) {
                                                return o.first <= lab.first && o.second >= lab.second &&
                                                       (o.first < lab.first || o.second > lab.second);
                                            });
                                        }),
                         labels.end());
            std::sort(labels.begin(), labels.end());
            if (static_cast<int>(labels.size()) > maxBranch_) {
                // Giữ maxBranch_ nhãn trải đều nhanh nhất -> tiết kiệm nhất
                // (thay vì luôn đúng 3 mốc cố định) — maxBranch_ co giãn theo
                // deriveOptions(); tại maxBranch_=3 (mặc định cũ) cho đúng
                // (đầu, giữa, cuối) như trước, không đổi hành vi đã kiểm chứng.
                std::vector<std::pair<int, int>> picked;
                picked.reserve(maxBranch_);
                for (int k = 0; k < maxBranch_; ++k) {
                    size_t idx = maxBranch_ == 1
                                     ? 0
                                     : (labels.size() - 1) * static_cast<size_t>(k) /
                                           static_cast<size_t>(maxBranch_ - 1);
                    picked.push_back(labels[idx]);
                }
                labels = std::move(picked);
            }
            for (auto [steps, fuelLeft] : labels) {
                PathOption option;
                option.steps = steps;
                option.endFuel = fuelLeft;
                int s = stateOf(target, fuelLeft);
                while (s != s0 && s >= 0) {
                    int p = parent[s];
                    if (p >= 0 && p / fuelStates != s / fuelStates) option.cells.push_back(s / fuelStates);
                    s = p;
                }
                std::reverse(option.cells.begin(), option.cells.end());
                options.push_back(std::move(option));
            }
        }
    }

    // Phương án "ra rồi quay lại" khi đích trùng ô đang đứng: cần thiết vì thu
    // udon chỉ kích hoạt khi HOÀN THÀNH một lệnh di chuyển vào ô điểm đến (xe
    // mở màn ngày ngay trên điểm sẽ không tự thu — mục 5/6 chỉ tính "đến điểm").
    void addCycleOption(int start, int f0, uint32_t mask, int maxSteps, bool isPatrol,
                        std::vector<PathOption>& options) {
        hexpath::MoveCost mcStart = costAt(start);
        if (!mcStart.passable) return;
        int best = -1, bestSteps = kInf, bestFuel = -1;
        for (int v : neighbors_[start]) {
            hexpath::MoveCost mcV = costAt(v);
            if (!mcV.passable) continue;
            int steps = mcStart.steps + mcV.steps;
            if (steps > maxSteps || steps >= bestSteps) continue;
            int fuel = f0;
            if (isPatrol) {
                const int cap = match_->fuelCapacity;
                bool hubStart = (hubBits_[start] & mask) != 0;
                bool hubV = (hubBits_[v] & mask) != 0;
                if (fuel < mcStart.fuel) continue;
                fuel = (hubStart && mcStart.steps >= 2) ? cap : fuel - mcStart.fuel;
                if (hubV) fuel = cap;
                if (fuel < mcV.fuel) continue;
                fuel = (hubV && mcV.steps >= 2) ? cap : fuel - mcV.fuel;
                if (hubStart) fuel = cap;  // quay về hub -> nạp ngay cuối bước đến
            }
            best = v;
            bestSteps = steps;
            bestFuel = fuel;
        }
        if (best < 0) return;
        PathOption option;
        option.cells = {best, start};
        option.steps = bestSteps;
        option.endFuel = isPatrol ? bestFuel : 0;
        options.push_back(std::move(option));
    }

    int maxBranch_ = 3;
    const hexsim::Match* match_;
    std::vector<HubWindow> hubs_;
    std::vector<std::vector<int>> neighbors_;
    std::vector<uint32_t> hubBits_;
    std::vector<int> targets_;
    std::map<Key, std::map<int, std::vector<PathOption>>> cache_;
};

// Dijkstra thuần theo bước (cho xe tiếp liệu / chọn điểm hẹn / dự đoán mai).
struct StepField {
    std::vector<int> dist;
    std::vector<int> parent;
};

inline StepField stepDijkstra(const hexpath::Grid& g, int start, int maxSteps) {
    const int n = g.width * g.height;
    StepField field{std::vector<int>(n, kInf), std::vector<int>(n, -1)};
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    field.dist[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != field.dist[cell]) continue;
        hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
        if (!mc.passable || d + mc.steps > maxSteps) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int next = hex::offsetToIndex(no, g.width);
            if (!hexpath::moveCostOf(g.cells[next]).passable) continue;
            int d2 = d + mc.steps;
            if (d2 < field.dist[next]) {
                field.dist[next] = d2;
                field.parent[next] = cell;
                pq.push({d2, next});
            }
        }
    }
    return field;
}

inline std::vector<int> reconstructCells(const StepField& field, int target) {
    std::vector<int> cells;
    for (int cur = target; cur >= 0 && field.parent[cur] >= 0; cur = field.parent[cur])
        cells.push_back(cur);
    std::reverse(cells.begin(), cells.end());
    return cells;
}

// Dijkstra tối thiểu hoá NHIÊN LIỆU (không hub) — dùng để biết một xe tuần tra
// với lượng xăng hiện tại có tự lực tới được ô nào.
// Với MỖI ô: cần ít nhất bao nhiêu nhiên liệu để đi TỪ ô đó TỚI một hub bất
// kỳ. Dùng làm "khoản dự trữ tối thiểu" thay cho sàn tích trữ cả trận —
// xem chỗ gọi trong finalizeNode để biết vì sao.
//
// Chi phí đi được tính theo Ô NGUỒN (mục 4 thể lệ), nên bài toán KHÔNG đối
// xứng: không thể chạy Dijkstra xuôi từ hub rồi lấy khoảng cách. Ở đây chạy
// Dijkstra NGƯỢC nhiều nguồn: xuất phát từ mọi hub, khi nới cạnh sang ô kề u
// thì cộng nhiên liệu của CHÍNH u (vì theo chiều xuôi, nước đi u -> v tốn
// nhiên liệu của u). Kết quả dist[u] = xăng tối thiểu để từ u về tới hub.
inline std::vector<int> minFuelToNearestHub(const hexsim::Match& match,
                                            const std::vector<HubWindow>& hubs) {
    const auto& g = match.grid;
    const int n = g.width * g.height;
    std::vector<int> dist(n, kInf);
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    for (const auto& h : hubs) {
        if (h.cell < 0 || h.cell >= n) continue;
        if (!hexpath::moveCostOf(g.cells[h.cell]).passable) continue;
        if (dist[h.cell] != 0) {
            dist[h.cell] = 0;
            pq.push({0, h.cell});
        }
    }
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != dist[cell]) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int u = hex::offsetToIndex(no, g.width);
            hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[u]);
            if (!mc.passable) continue;
            // Theo chiều xuôi: u -> cell, tốn nhiên liệu của u.
            if (d + mc.fuel < dist[u]) {
                dist[u] = d + mc.fuel;
                pq.push({dist[u], u});
            }
        }
    }
    return dist;
}

inline std::vector<int> minFuelDijkstra(const hexsim::Match& match, int start) {
    const auto& g = match.grid;
    const int n = g.width * g.height;
    std::vector<int> dist(n, kInf);
    using QItem = std::pair<int, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<>> pq;
    dist[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        auto [d, cell] = pq.top();
        pq.pop();
        if (d != dist[cell]) continue;
        hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
        if (!mc.passable) continue;
        auto o = hex::indexToOffset(cell, g.width);
        for (const auto& no : hex::neighbors(o, g.width, g.height)) {
            int next = hex::offsetToIndex(no, g.width);
            if (!hexpath::moveCostOf(g.cells[next]).passable) continue;
            if (d + mc.fuel < dist[next]) {
                dist[next] = d + mc.fuel;
                pq.push({dist[next], next});
            }
        }
    }
    return dist;
}

// Dự đoán trạng thái đường NGÀY MAI theo đúng công thức mục 4 của thể lệ:
//   lưu lượng(D+1) = (tải(D-1) + tải(D)) / số đội, so với ngưỡng đông đúc/ùn tắc
// (riêng D+1 là Ngày 2 thì chỉ tính tải Ngày 1 — công thức tự thoả vì chưa có D-1).
// Ta biết CHÍNH XÁC tải quá khứ trong loadHistory và tải mình sắp tạo hôm nay
// (từ kế hoạch đã chốt: mỗi lệnh Move cộng số bước vào Ô NGUỒN, mỗi Wait cộng
// vào ô đứng — đúng cách simulator/thể lệ đếm "số bước dừng lại"). Tải hôm nay
// của đối thủ không quan sát được -> ước lượng đối xứng: đội trung bình tạo tải
// như mình, tức flow ≈ tải_quá_khứ/số_đội + tải_kế_hoạch_của_mình.
inline hexpath::Grid predictTomorrowGrid(
    const hexsim::Match& match,
    const std::vector<std::pair<int, const std::vector<hexsim::Action>*>>& agentPlans) {
    hexpath::Grid g = match.grid;
    const int n = g.width * g.height;
    std::vector<long long> planned(n, 0);
    for (const auto& [startCell, actions] : agentPlans) {
        int cell = startCell;
        for (const auto& action : *actions) {
            if (action.type == hexsim::ActionType::Wait) {
                planned[cell] += action.waitSteps;
            } else {
                planned[cell] += hexpath::moveCostOf(g.cells[cell]).steps;
                cell = hex::offsetToIndex(action.target, g.width);
            }
        }
    }
    const int teams = std::max<int>(1, static_cast<int>(match.teams.size()));
    const int day = match.currentDay;
    // Trường "others" (mục 4: lưu lượng tính theo TẤT CẢ các đội) — server cho
    // vị trí THẬT của tác nhân đội khác đầu ngày; trước đây bị bỏ qua hoàn
    // toàn. Không biết kế hoạch của họ hôm nay, nên chỉ cộng thêm tín hiệu
    // NHỎ, THẬN TRỌNG dựa trên dữ liệu quan sát được thật (không suy đoán lộ
    // trình): agent đang đứng ngay trên ô đường thì ô đó chắc chắn có ít nhất
    // 1 lượt qua lại hôm nay — cộng dồn vào ước lượng đối xứng đã có, không
    // thay thế nó.
    std::vector<int> otherOnRoad(n, 0);
    for (int cell : match.otherAgentCells)
        if (cell >= 0 && cell < n && g.cells[cell].terrain == hexpath::Terrain::Road)
            ++otherOnRoad[cell];
    for (int i = 0; i < n; ++i) {
        if (g.cells[i].terrain != hexpath::Terrain::Road) continue;
        double flow = static_cast<double>(planned[i]);
        if (day >= 1 && day - 1 < static_cast<int>(match.loadHistory.size()))
            flow += static_cast<double>(match.loadHistory[day - 1][i]) / teams;
        flow += static_cast<double>(otherOnRoad[i]) / teams;
        g.cells[i].roadState = flow >= match.jamThreshold    ? hexpath::RoadState::Jammed
                               : flow >= match.busyThreshold ? hexpath::RoadState::Busy
                                                             : hexpath::RoadState::Clear;
    }
    return g;
}

// ---- Beam search lộ trình nhiều chặng cho một xe tuần tra ----

struct RouteResult {
    std::vector<hexsim::Action> actions;
    std::vector<int> collected;  // index điểm đến, theo thứ tự thu
    std::set<int> brands;
    int pieces = 0;
    int endCell = -1;
    int endFuel = 0;
    int usedSteps = 0;
    bool ready = false;
    Score score{};
};

struct BeamContext {
    const hexsim::Match& match;
    RouteTable& router;
    const std::vector<int>& spotCell;   // cell index của mỗi điểm đến
    const std::vector<int>& spotAt;     // cell -> index điểm đến (-1 nếu không)
    const std::set<int>& everBrands;    // đã thu cả trận + đã lên kế hoạch hôm nay
    const std::set<int>& todayBrands;   // đã thu/lên kế hoạch hôm nay
    int budgetSteps;
    int fuelFloor;
    bool lastDay;
    bool protectFuture;
    std::chrono::steady_clock::time_point deadline;
    // Xăng tối thiểu để từ mỗi ô về tới hub gần nhất (minFuelToNearestHub).
    // nullptr khi đội KHÔNG có xe tiếp liệu — khi đó quay về dùng fuelFloor.
    const std::vector<int>* hubReserve = nullptr;
};

// Khoản nhiên liệu xe PHẢI giữ lại khi kết thúc ngày tại ô `cell`.
//
// Sàn cũ (`fuelFloor`) làm GỘP hai ràng buộc vốn khác hẳn nhau:
//   (a) chống mắc kẹt — luôn cần, và chỉ cần đủ xăng để về tới hub;
//   (b) tích trữ cho cả trận — CHỈ cần khi đội không có xe tiếp liệu, vì khi
//       đó nhiên liệu là ngân sách cố định không tái tạo được.
// Vì luôn áp (b) nên nó siết oan đúng lúc không cần: đo thật trên m-1565
// (fuelCap=200, 10 ngày) sàn ép giữ 166/200 xăng, tức mỗi ngày chỉ được tiêu
// 34 xăng ≈ 68/200 bước — nên gần như MỌI xe, MỌI ngày đều dừng ở ~1/3 ngày
// (đo được 68/70 lượt (xe,ngày) còn thừa bước). Trên bản đồ kho dày điều này
// rất đắt: m-1566 chỉ lấy 472/1050 = 44% trần.
//
// Ngược lại, bỏ hẳn sàn khi có hub thì mất luôn (a) và xe tự mắc kẹt: đo thật
// arena tụt 5934 -> 4324, thắng 25/30 thay vì 30/30.
//
// Nay tách đúng hai việc: CÓ hub thì chỉ đòi (a) — đủ xăng về tới hub gần
// nhất, tính chính xác theo địa hình; KHÔNG có hub thì giữ nguyên (b).
inline int requiredFuelReserve(const BeamContext& ctx, int cell) {
    if (ctx.hubReserve && cell >= 0 && cell < static_cast<int>(ctx.hubReserve->size())) {
        int need = (*ctx.hubReserve)[cell];
        if (need < kInf) return need;
    }
    return ctx.fuelFloor;
}

struct BeamNode {
    int cell, fuel, t;
    // 128 điểm — trần thực tế đã thấy trong trận thật chỉ tới ~30, nhưng thể
    // lệ không giới hạn cứng số điểm đến trên bản đồ tối đa 32x32; nới rộng
    // hơn nhiều so với 64 cũ để an toàn hơn với bản đồ lạ chưa từng gặp.
    std::bitset<128> visited;
    std::vector<int> collected;
    std::set<int> routeBrands;
    std::vector<hexsim::Action> actions;
    int newMatch = 0, newDaily = 0, pieces = 0;

    // fuelFloor: cắt tỉa TẦNG TRUNG GIAN trước đây mù hoàn toàn với
    // ctx.fuelFloor/protectFuture — chỉ finalizeNode/routeScore (áp dụng cho
    // ứng viên đã SỐNG SÓT qua cắt tỉa) mới xét sàn nhiên liệu. Một nhánh giữ
    // đủ xăng vì vậy có thể bị loại ở độ sâu vài bước vì thua điểm thô
    // (pieces/fuel) trước khi kịp được đánh giá đầy đủ — bất kỳ công thức sàn
    // nhiên liệu nào (cũ hay mới) đều bị bug này làm giảm hiệu lực (phát hiện
    // BTC 2026-07-28, đối chiếu trận thật m-0638: đội cạn xăng giữa trận dù
    // protectFuture lẽ ra phải kích hoạt). Khi fuelFloor=0 (protectFuture=false)
    // fuel>=0 luôn đúng cho mọi node -> không đổi thứ tự so sánh, hành vi CŨ
    // giữ nguyên y hệt.
    Score beamScore(int fuelFloor) const {
        return {newMatch, newDaily, fuel >= fuelFloor ? 1 : 0, pieces, fuel, -t};
    }
};

inline void collectAlongPath(const BeamContext& ctx, const std::vector<int>& ledger,
                             BeamNode& node, const PathOption& option) {
    for (int cell : option.cells) {
        node.actions.push_back(makeMove(cell, ctx.match.grid.width));
        int spot = ctx.spotAt[cell];
        if (spot < 0 || spot >= 128) continue;
        if (node.visited.test(spot)) continue;
        if (ledger[spot] <= 0) continue;
        node.visited.set(spot);
        node.collected.push_back(spot);
        ++node.pieces;
        int brand = ctx.match.destinations[spot].franchiseId;
        if (!node.routeBrands.count(brand)) {
            if (!ctx.everBrands.count(brand)) ++node.newMatch;
            if (!ctx.todayBrands.count(brand)) ++node.newDaily;
            node.routeBrands.insert(brand);
        }
    }
    node.cell = option.cells.empty() ? node.cell : option.cells.back();
    node.fuel = option.endFuel;
    node.t += option.steps;
}

inline Score routeScore(const BeamContext& ctx, int newMatch, int newDaily, int pieces, bool ready,
                        int fuel, int t) {
    if (ctx.lastDay) return {newMatch, newDaily, pieces, -t, 0, 0};
    if (ctx.protectFuture) return {newMatch, newDaily, ready ? 1 : 0, pieces, fuel, -t};
    return {newMatch, newDaily, pieces, ready ? 1 : 0, fuel, -t};
}

// Đánh giá một node như một lộ trình hoàn chỉnh: hoặc dừng tại chỗ, hoặc (nếu
// nhiên liệu dưới sàn) nối thêm chặng quay về hub để được nạp đầy cho ngày sau.
inline RouteResult finalizeNode(const BeamContext& ctx, const std::vector<int>& ledger,
                                const BeamNode& node) {
    uint32_t mask = ctx.router.activeMask(node.t);
    bool atHub = ctx.router.isHubCell(node.cell, mask);
    bool readyHere = atHub || node.fuel >= requiredFuelReserve(ctx, node.cell);
    RouteResult best;
    best.actions = node.actions;
    best.collected = node.collected;
    best.brands = node.routeBrands;
    best.pieces = node.pieces;
    best.endCell = node.cell;
    best.endFuel = atHub ? ctx.match.fuelCapacity : node.fuel;
    best.usedSteps = node.t;
    best.ready = readyHere;
    best.score = routeScore(ctx, node.newMatch, node.newDaily, node.pieces, readyHere, best.endFuel,
                            node.t);

    if (!ctx.lastDay && !readyHere) {
        // Thử chặng "về hub": chọn phương án ít bước nhất tới một hub active.
        for (const auto& hub : ctx.router.hubs()) {
            if (hub.cell < 0 || hub.from > node.t) continue;
            for (const auto& option :
                 ctx.router.routes(node.cell, node.fuel, mask, hub.cell, ctx.budgetSteps)) {
                if (node.t + option.steps > ctx.budgetSteps) continue;
                BeamNode extended = node;
                collectAlongPath(ctx, ledger, extended, option);  // đường về vẫn thu ké được
                RouteResult candidate;
                candidate.actions = extended.actions;
                candidate.collected = extended.collected;
                candidate.brands = extended.routeBrands;
                candidate.pieces = extended.pieces;
                candidate.endCell = extended.cell;
                candidate.endFuel = ctx.match.fuelCapacity;  // kết thúc tại hub -> nạp đầy
                candidate.usedSteps = extended.t;
                candidate.ready = true;
                candidate.score = routeScore(ctx, extended.newMatch, extended.newDaily,
                                             extended.pieces, true, candidate.endFuel, extended.t);
                if (candidate.score > best.score) best = candidate;
            }
        }
    }
    return best;
}

inline RouteResult rolloutNode(const BeamContext& ctx, const std::vector<int>& ledger, BeamNode node) {
    const size_t spotCount = std::min<size_t>(ctx.spotCell.size(), 128);
    
    auto stepToNext = [&](bool onlyNewBrand) -> bool {
        if (std::chrono::steady_clock::now() >= ctx.deadline) return false;
        uint32_t mask = ctx.router.activeMask(node.t);
        int bestSpot = -1;
        double bestSteps = kInf;
        PathOption bestOpt;  // BẢN SAO — không giữ tham chiếu/con trỏ vào cache
                             // của router qua nhiều lần gọi routes() liên tiếp
                             // (mỗi lần gọi có thể chèn thêm vào cache_ và làm
                             // tham chiếu cũ vào entry KHÁC bị treo tuỳ cài đặt
                             // container; sao chép PathOption nhỏ, rẻ, an toàn
                             // tuyệt đối). Bug thật: crash ngẫu nhiên chỉ ở
                             // build -O2 (2026-07-27) khi rolloutNode giữ con
                             // trỏ &opt qua nhiều lần gọi ctx.router.routes().
        bool haveOpt = false;

        for (size_t s = 0; s < spotCount; ++s) {
            if (node.visited.test(s)) continue;
            if (ledger[s] <= 0) continue;
            int brand = ctx.match.destinations[s].franchiseId;
            if (onlyNewBrand && (ctx.todayBrands.count(brand) || node.routeBrands.count(brand))) continue;

            // GIỮ options.front() (phương án ít bước nhất). Đã THỬ VÀ BÁC BỎ
            // (BTC, 2026-07-28) giả thuyết "chọn front() là sai vì nó tốn xăng
            // nhất": thay bằng thước Lagrange cost = steps + λ·xăng, đo A/B
            // arena 30 trận cùng seed cho 6036 so với 6030 phần (chênh 0.1%,
            // thuần nhiễu) và trên dữ liệu thật m-0682 còn XẤU ĐI (0.555 ->
            // 0.567 xăng/bước, 158 -> 150 phần). Lý do: sửa bộ SINH lộ trình
            // mà không sửa thước ĐO (vẫn xếp hạng theo số phần) thì lộ trình
            // tiết kiệm xăng chỉ đơn giản bị loại ở bước chấm điểm. Việc tiết
            // kiệm nhiên liệu nay do NGÂN SÁCH SAN ĐỀU (agentFuelFloor trong
            // planTeamDay) đảm nhiệm — cắm thẳng vào thước đo sẵn có.
            const auto& options = ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[s], ctx.budgetSteps);
            if (!options.empty()) {
                const auto& opt = options.front();
                double score = opt.steps - ledger[s] * 2.0;
                if (node.t + opt.steps <= ctx.budgetSteps && score < bestSteps) {
                    bestSteps = score;
                    bestSpot = static_cast<int>(s);
                    bestOpt = opt;
                    haveOpt = true;
                }
            }
        }

        if (bestSpot >= 0 && haveOpt) {
            collectAlongPath(ctx, ledger, node, bestOpt);
            return true;
        }
        return false;
    };

    auto tryRefill = [&]() -> bool {
        if (std::chrono::steady_clock::now() >= ctx.deadline) return false;
        uint32_t mask = ctx.router.activeMask(node.t);
        int bestHubWait = -1;
        for (const auto& hub : ctx.router.hubs()) {
            if (hub.cell < 0 || hub.from > ctx.budgetSteps) continue;
            for (const auto& option : ctx.router.routes(node.cell, node.fuel, mask, hub.cell, ctx.budgetSteps)) {
                int arrive = node.t + option.steps;
                int refillAt = std::max(arrive, hub.from);
                if (refillAt <= ctx.budgetSteps) {
                    if (bestHubWait < 0 || refillAt - node.t < bestHubWait) {
                        bestHubWait = refillAt - node.t;
                        BeamNode temp = node;
                        collectAlongPath(ctx, ledger, temp, option);
                        if (refillAt > arrive) {
                            temp.actions.push_back(makeWait(refillAt - arrive));
                            temp.t = refillAt;
                        }
                        node = temp;
                    }
                    break;
                }
            }
        }
        if (bestHubWait > 0) {
            node.fuel = ctx.match.fuelCapacity;
            return true;
        }
        return false;
    };

    while (true) {
        if (stepToNext(true)) continue;
        if (stepToNext(false)) continue;
        if (node.fuel < ctx.match.fuelCapacity) {
            if (tryRefill()) continue;
        }
        break;
    }
    return finalizeNode(ctx, ledger, node);
}

inline RouteResult harvestTour(const BeamContext& ctx, const hexsim::AgentState& agent,
                               const std::vector<int>& ledger, const PlannerOptions& opts) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    node.visited.reset();
    node.newMatch = 0;
    node.newDaily = 0;
    node.pieces = 0;

    return rolloutNode(ctx, ledger, node);
}

// Dựng một lộ trình đi qua CÁC QUÁN THEO ĐÚNG THỨ TỰ cho trước, rồi tham lam
// gặt tiếp phần ngân sách còn thừa. Đây là mảnh còn thiếu để làm được các
// toán tử tìm kiếm cục bộ chuẩn của Team Orienteering (2-opt, Or-opt): muốn
// thử "đảo thứ tự đoạn này" hay "chuyển quán kia lên trước" thì phải dựng lại
// được tuyến từ một thứ tự tuỳ ý.
//
// LƯU Ý QUAN TRỌNG (lý do trước đây hoãn việc này): lộ trình KHÔNG phải hoán
// vị của danh sách quán nó ghé — collectAlongPath còn thu "tiện đường" những
// quán nằm trên đường đi giữa hai chặng. Nên đổi thứ tự làm đổi luôn tập quán
// ăn ké, và KHÔNG có công thức delta O(1) như 2-opt cổ điển trên TSP. Vì vậy
// ở đây dựng lại hẳn rồi chấm điểm thật — đắt hơn nhưng đúng, và vẫn rẻ hơn
// beam nhiều vì chỉ là một chuỗi truy vấn đường đi.
//
// Bỏ qua quán không tới được/không đủ ngân sách thay vì bỏ cuộc, để một thứ
// tự "hơi xấu" vẫn cho ra tuyến hợp lệ (chỉ ngắn hơn) — nhờ vậy toán tử cục
// bộ luôn có ứng viên để so, không bị kẹt.
inline RouteResult buildRouteFromSpotOrder(const BeamContext& ctx,
                                           const hexsim::AgentState& agent,
                                           const std::vector<int>& order,
                                           const std::vector<int>& ledger) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    for (int spot : order) {
        if (spot < 0 || spot >= static_cast<int>(ctx.spotCell.size())) continue;
        if (spot < 128 && node.visited.test(spot)) continue;  // đã ăn ké dọc đường
        if (ledger[spot] <= 0) continue;
        uint32_t mask = ctx.router.activeMask(node.t);
        const auto& options =
            ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[spot], ctx.budgetSteps);
        const PathOption* pick = nullptr;
        for (const auto& opt : options) {
            if (node.t + opt.steps > ctx.budgetSteps) continue;
            pick = &opt;  // options sắp theo số bước tăng dần -> lấy cái đầu tiên vừa
            break;
        }
        if (!pick) continue;
        PathOption chosen = *pick;  // SAO CHÉP: routes() sau đó có thể làm hỏng tham chiếu
        collectAlongPath(ctx, ledger, node, chosen);
    }
    return rolloutNode(ctx, ledger, node);  // vét nốt ngân sách thừa
}

// TÌM KIẾM CỤC BỘ trên THỨ TỰ GHÉ QUÁN — bộ toán tử chuẩn của Team
// Orienteering (2-opt: đảo ngược một đoạn; Or-opt/relocate: nhấc một quán sang
// vị trí khác) mà LNS trước đây HOÀN TOÀN THIẾU — nó chỉ biết tháo nguyên
// tuyến rồi dựng lại, không bao giờ tinh chỉnh thứ tự của một tuyến đã có.
//
// VÌ SAO ĐÁNG LÀM: đo trên trận thật m-1568 (32 quán, kho 133/ngày) bot tốn
// ~22 bước cho mỗi quán ghé được, trong khi khoảng cách lân cận gần nhất
// trung bình chỉ ~5,6 bước — tức tuyến đi dài gấp ~4 lần mức lý thuyết. Trên
// bản đồ kho dày, quãng đường (không phải kho, không phải nhiên liệu) mới là
// nút thắt: chỉ lấy được 47% trần.
//
// Chỉ nhận khi điểm lộ trình THỰC SỰ tốt hơn, nên không bao giờ làm xấu đi.
// Dừng ngay khi hết giờ — mỗi lần thử phải dựng lại tuyến nên không rẻ.
inline RouteResult localSearchSpotOrder(const BeamContext& ctx,
                                        const hexsim::AgentState& agent,
                                        const RouteResult& start,
                                        const std::vector<int>& ledger, std::mt19937& rng) {
    RouteResult best = start;
    if (best.collected.size() < 3) return best;  // dưới 3 quán thì không có gì để sắp lại
    std::vector<int> order = best.collected;
    const int kTries = 12;
    for (int t = 0; t < kTries; ++t) {
        if (std::chrono::steady_clock::now() >= ctx.deadline) break;
        std::vector<int> cand = order;
        size_t n = cand.size();
        if (n < 3) break;
        size_t i = rng() % n, j = rng() % n;
        if (i > j) std::swap(i, j);
        if (i == j) continue;
        if (rng() % 2 == 0) {
            std::reverse(cand.begin() + i, cand.begin() + j + 1);  // 2-opt
        } else {
            int moved = cand[j];                                   // Or-opt
            cand.erase(cand.begin() + j);
            cand.insert(cand.begin() + i, moved);
        }
        RouteResult built = buildRouteFromSpotOrder(ctx, agent, cand, ledger);
        if (built.score > best.score) {
            best = built;
            order = built.collected;  // nhận cải thiện rồi tiếp tục từ tuyến mới
        }
    }
    return best;
}

// Dựng lại trạng thái (ô, xăng, thời gian, tập đã ghé...) sau khi đã đi đúng
// `keepCollected` lần ghé ĐẦU TIÊN của một lộ trình đã có — bằng cách "replay"
// lại các lệnh (Move/Wait) của lộ trình đó, tính chi phí đúng như validatePlan
// (theo ô NGUỒN, mốc hub >= 1 checkpoint). Dùng cho toán tử "tháo-theo-đoạn"
// kiểu SISRs (Christiaens & Vanden Berghe 2020): GIỮ phần đầu tuyến còn tốt,
// chỉ tháo/lập lại phần ĐUÔI — rẻ hơn hẳn xây lại cả tuyến từ đầu (không cần
// beam dò lại phần đã biết là tốt), nên lặp được nhiều vòng LNS hơn trong
// cùng ngân sách thời gian.
inline BeamNode replayPrefix(const BeamContext& ctx, const hexsim::AgentState& agent,
                             const RouteResult& route, size_t keepCollected,
                             const std::vector<int>& ledger) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    auto hubFromAt = [&](int c) {
        int from = kInf;
        for (const auto& h : ctx.router.hubs())
            if (h.cell == c) from = std::min(from, h.from);
        return from;
    };
    for (const auto& action : route.actions) {
        if (node.collected.size() >= keepCollected) break;
        if (action.type == hexsim::ActionType::Wait) {
            node.t += action.waitSteps;
            if (hubFromAt(node.cell) <= node.t) node.fuel = ctx.match.fuelCapacity;
            node.actions.push_back(action);
            continue;
        }
        int target = hex::offsetToIndex(action.target, ctx.match.grid.width);
        hexpath::MoveCost mc = hexpath::moveCostOf(ctx.match.grid.cells[node.cell]);
        if (hubFromAt(node.cell) <= node.t) node.fuel = ctx.match.fuelCapacity;
        node.fuel -= mc.fuel;
        if (mc.steps >= 2 && hubFromAt(node.cell) <= node.t + mc.steps - 1)
            node.fuel = ctx.match.fuelCapacity;
        node.t += mc.steps;
        node.cell = target;
        if (hubFromAt(node.cell) <= node.t) node.fuel = ctx.match.fuelCapacity;
        node.actions.push_back(action);
        int spot = ctx.spotAt[node.cell];
        // Chỉ tính là "đã thu" nếu ledger HIỆN TẠI vẫn còn cho phép — xe khác
        // bị tháo cùng vòng lặp này, xử lý TRƯỚC xe này, có thể đã tiêu hết
        // đúng phần kho mà lộ trình CŨ (đang replay) từng thu được. Bug thật:
        // bỏ qua bước này làm đếm trùng phần ở đúng kịch bản kho=1, 2 xe cùng
        // bị tháo — xe replay "thu lại" đúng phần xe kia vừa mới thu.
        if (spot >= 0 && spot < 128 && !node.visited.test(spot) && ledger[spot] > 0) {
            node.visited.set(spot);
            node.collected.push_back(spot);
            ++node.pieces;
            int brand = ctx.match.destinations[spot].franchiseId;
            if (!node.routeBrands.count(brand)) {
                if (!ctx.everBrands.count(brand)) ++node.newMatch;
                if (!ctx.todayBrands.count(brand)) ++node.newDaily;
                node.routeBrands.insert(brand);
            }
        }
    }
    return node;
}

inline RouteResult beamSearchPatrol(const BeamContext& ctx, const hexsim::AgentState& agent,
                                    const std::vector<int>& ledger, const PlannerOptions& opts, int limitPieces = -1) {
    BeamNode root;
    root.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    root.fuel = agent.fuel;
    root.t = 0;

    RouteResult best = finalizeNode(ctx, ledger, root);
    std::vector<BeamNode> frontier{root};
    const size_t spotCount = std::min<size_t>(ctx.spotCell.size(), 128);

    for (int depth = 0; depth < opts.maxLegs && !frontier.empty(); ++depth) {
        if (std::chrono::steady_clock::now() >= ctx.deadline) break;
        std::vector<BeamNode> children;
        for (const auto& node : frontier) {
            // Kiểm tra deadline theo TỪNG NODE, không chỉ đầu mỗi tầng: một tầng
            // với beam gần đầy (tới 96 node) có thể cần hàng chục lần Dijkstra
            // (cache-miss, trạng thái ô*mức-nhiên-liệu tới hàng trăm nghìn) —
            // đủ để MỘT tầng một mình vượt xa phần thời gian được chia, "ăn"
            // luôn phần của các xe xử lý sau trong cùng lượt. Bug thật đo được
            // ở m-0314 (BTC, 2026-07-24, fuel=400/1024 ô): agent dẫn đầu được
            // chia 117ms nhưng chạy thật 1398ms — gấp ~12 lần — khiến 6/7 xe
            // sau đó nhận deadline đã trôi qua, đứng yên cả ngày dù còn 15 điểm
            // udon chưa ai ghé. Ngắt giữa tầng thay vì chỉ đầu tầng giữ cho việc
            // chia thời gian công bằng có tác dụng THẬT, không chỉ trên giấy.
            if (std::chrono::steady_clock::now() >= ctx.deadline) break;
            uint32_t mask = ctx.router.activeMask(node.t);
            for (size_t s = 0; s < spotCount; ++s) {
                if (node.visited.test(s)) continue;
                if (ledger[s] <= 0) continue;
                if (limitPieces >= 0 && node.pieces >= limitPieces) continue;
                const auto& options = ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[s],
                                                        ctx.budgetSteps);
                int branch = 0;
                for (const auto& option : options) {
                    if (node.t + option.steps > ctx.budgetSteps) continue;
                    if (++branch > opts.pathBranch) break;
                    BeamNode child = node;
                    collectAlongPath(ctx, ledger, child, option);
                    children.push_back(std::move(child));
                }
            }
            // Chặng trung gian "ghé hub nạp đầy" — cần thiết khi điểm kế tiếp
            // ngoài tầm bình xăng hiện tại. Với hub chưa active (xe tiếp liệu
            // đang trên đường tới), cho phép ĐẾN TRƯỚC RỒI ĐỢI: nạp xảy ra ở
            // cuối bước max(lúc mình đến, lúc hub đến) — đúng semantics
            // "cùng ô >= 1 bước" của thể lệ/simulator.
            if (node.fuel < ctx.match.fuelCapacity) {
                for (const auto& hub : ctx.router.hubs()) {
                    if (hub.cell < 0) continue;
                    if (node.cell == hub.cell) {
                        // Đứng sẵn tại điểm hẹn nhưng xe tiếp liệu chưa tới:
                        // đợi tại chỗ tới lúc nó đến là được nạp.
                        if (hub.from > node.t && hub.from <= ctx.budgetSteps) {
                            BeamNode child = node;
                            child.actions.push_back(makeWait(hub.from - node.t));
                            child.t = hub.from;
                            child.fuel = ctx.match.fuelCapacity;
                            children.push_back(std::move(child));
                        }
                        continue;
                    }
                    for (const auto& option : ctx.router.routes(node.cell, node.fuel, mask, hub.cell,
                                                                ctx.budgetSteps)) {
                        int arrive = node.t + option.steps;
                        int refillAt = std::max(arrive, hub.from);
                        if (refillAt > ctx.budgetSteps) continue;
                        BeamNode child = node;
                        collectAlongPath(ctx, ledger, child, option);  // dọc đường vẫn thu ké
                        if (refillAt > arrive) child.actions.push_back(makeWait(refillAt - arrive));
                        child.t = refillAt;
                        child.fuel = ctx.match.fuelCapacity;
                        children.push_back(std::move(child));
                        break;  // một phương án tới hub là đủ (đường ít bước nhất)
                    }
                }
            }
        }
        if (children.empty()) break;
        std::sort(children.begin(), children.end(),
                  [&ctx](const BeamNode& a, const BeamNode& b) {
                      return a.beamScore(requiredFuelReserve(ctx, a.cell)) >
                             b.beamScore(requiredFuelReserve(ctx, b.cell));
                  });
        if (static_cast<int>(children.size()) > opts.beamWidth) children.resize(opts.beamWidth);
        for (const auto& child : children) {
            RouteResult candidate = finalizeNode(ctx, ledger, child);
            if (candidate.score > best.score) best = candidate;
        }
        frontier = std::move(children);
    }
    return best;
}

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
    bool protectFuture;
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
            Score score = composeScore(newMatch, newDaily, pieces, ready, fuel, ctx.lastDay,
                                       ctx.protectFuture);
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

}  // namespace detail

// (chooseAssignment nằm cuối file — cần planTeamDay để mô phỏng thử.)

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

    for (size_t ai = 0; ai < plans.size(); ++ai) {
        const auto& agent = team.agents[ai];
        bool patrol = agent.type == hexsim::VehicleType::Patrol;
        int cell = hex::offsetToIndex(agent.pos, g.width);
        int fuel = agent.fuel;
        int t = 0;
        auto hubFromAt = [&](int c) {
            int from = kInf;
            for (const auto& h : hubs)
                if (h.cell == c) from = std::min(from, h.from);
            return from;
        };
        for (const auto& action : plans[ai]) {
            if (action.type == hexsim::ActionType::Wait) {
                if (action.waitSteps <= 0) return fail("wait <= 0");
                t += action.waitSteps;
                if (patrol && hubFromAt(cell) <= t) fuel = match.fuelCapacity;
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
                if (hubFromAt(cell) <= t) fuel = match.fuelCapacity;  // nạp trước khi rời hub
                if (fuel < mc.fuel) return fail("not enough fuel");
                fuel -= mc.fuel;
                // Cùng ô với hub >= 1 checkpoint trong lúc rời (lệnh >= 2 bước).
                if (mc.steps >= 2 && hubFromAt(cell) <= t + mc.steps - 1) fuel = match.fuelCapacity;
            }
            t += mc.steps;
            cell = target;
            if (patrol && hubFromAt(cell) <= t) fuel = match.fuelCapacity;
        }
        if (t > stepsToday) return fail("agent exceeds day steps");
    }
    return true;
}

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
        const double mu = 0.08;   // % tệ hơn chấp nhận ~50% lúc khởi đầu — chưa tinh chỉnh, an toàn vì chỉ ảnh hưởng `current`, không ảnh hưởng `best`
        const double t0 = mu * static_cast<double>(std::max<long long>(1, initPieces)) / 0.6931471805599453;
        const double tEnd = 0.05;

        while (std::chrono::steady_clock::now() < lnsDeadline) {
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
                RouteResult route = beamSearchPatrol(ctx, team.agents[pi], ledger, opts);
                RouteResult harvested = harvestTour(ctx, team.agents[pi], ledger, opts);
                if (harvested.score > route.score) route = harvested;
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

// ---- Phân loại tác nhân đầu trận (mục 7: chọn 1 lần, không đổi) ----
//
// Quyết định bằng MÔ PHỎNG thay vì công thức đoán: chạy thử cả trận solo
// (không đối thủ, đường luôn thông thoáng) với từng phương án số xe tiếp liệu
// {0, 1, 2}, dùng chính planner + simulator, rồi so kết quả theo đúng thứ tự
// tiêu chí mục 9. Xe tiếp liệu (nếu có) đặt vào agent "trung tâm" nhất — tổng
// khoảng cách lục giác tới các điểm đến nhỏ nhất — để lập hub nhanh.
inline std::vector<hexsim::VehicleType> chooseAssignment(
    const hexpath::Grid& grid, const std::vector<hexsim::Destination>& destinations,
    const std::vector<hex::Offset>& starts, const std::vector<int>& stepsPerDay,
    int fuelCapacity, int simBudgetMsPerDay = 60, int players = 1,
    int busyThreshold = std::numeric_limits<int>::max() / 2,
    int jamThreshold = std::numeric_limits<int>::max() / 2) {
    const int agents = static_cast<int>(starts.size());
    std::vector<std::pair<long long, int>> central;
    for (int i = 0; i < agents; ++i) {
        long long sum = 0;
        for (const auto& d : destinations) sum += hex::hexDistance(starts[i], d.pos);
        central.push_back({sum, i});
    }
    std::sort(central.begin(), central.end());

    auto kindsFor = [&](int refuels) {
        std::vector<hexsim::VehicleType> kinds(agents, hexsim::VehicleType::Patrol);
        for (int r = 0; r < refuels && r < agents - 1; ++r)
            kinds[central[r].second] = hexsim::VehicleType::Refuel;
        return kinds;
    };
    // Tính opts MỘT LẦN theo tổng số xe CỐ ĐỊNH (không theo patrolCount của
    // từng ứng viên) — dùng CHUNG cho mọi ứng viên số xe tiếp liệu được so
    // sánh bên dưới. Bug thật (BTC, 2026-07-28, phát hiện qua so sánh trận
    // thật m-0445): để ruinMax (hay bất kỳ tham số nào) co giãn theo
    // patrolCount RIÊNG của từng ứng viên khiến so sánh không còn công bằng —
    // ứng viên có patrolCount nhỏ hơn (nhiều xe tiếp liệu hơn) tình cờ hợp với
    // ruinMax nhỏ hơn ở đúng ngân sách thử rẻ (simBudgetMsPerDay), khiến mô
    // phỏng thử chọn NHẦM ứng viên có nhiều xe tiếp liệu hơn dù ở ngân sách
    // thi đấu thật (4500ms) ứng viên đó lại kém hẳn (đo thật: 273 so với 377
    // phần nếu chọn đúng).
    const PlannerOptions refOpts = deriveOptions(grid, stepsPerDay, fuelCapacity, agents);
    auto simulate = [&](const std::vector<hexsim::VehicleType>& kinds) {
        hexsim::Match m;
        m.grid = grid;
        m.destinations = destinations;
        m.stepsPerDay = stepsPerDay;
        m.fuelCapacity = fuelCapacity;
        // Ngưỡng THẬT (không phải vô cực) — bug thật tìm bằng trận m-0445
        // (BTC, 2026-07-28): ngưỡng vô cực khiến mô phỏng thử coi đường không
        // bao giờ tắc, làm sai lệch ước lượng nhu cầu xăng, khiến quyết định
        // chọn THỪA xe tiếp liệu (2 xe, đo thật mất ~31% số phần so với đúng
        // 0-1 xe). Đội "ma" đứng yên (dưới đây) để đúng SỐ ĐỘI thật — mẫu số
        // chia lưu lượng (mục 4) phải khớp thật, không phải chia cho 1 đội.
        m.busyThreshold = busyThreshold;
        m.jamThreshold = jamThreshold;
        hexsim::TeamState team;
        for (int i = 0; i < agents; ++i) team.agents.push_back({i, kinds[i], starts[i], 0});
        m.teams.push_back(team);
        // Đội "ma": không lên kế hoạch, không di chuyển (M0 trong
        // HEXUDON_BOT_SPEC.md — giả định đối thủ không tạo tải, đơn giản hoá
        // hợp lý khi chưa biết đối thủ làm gì) — chỉ để đúng số đội, tránh
        // mẫu số sai (chia cho 1 thay vì chia cho players thật).
        for (int p = 1; p < std::max(1, players); ++p) {
            hexsim::TeamState ghost;
            ghost.agents.push_back({0, hexsim::VehicleType::Patrol, starts[0], 0});
            m.teams.push_back(ghost);
        }
        int patrolCount = 0;
        for (auto k : kinds) patrolCount += k == hexsim::VehicleType::Patrol ? 1 : 0;
        PlannerOptions opts = refOpts;
        // ĐÃ THỬ VÀ HOÀN TÁC (BTC, 2026-08-04): chuẩn hoá ngân sách mô phỏng
        // theo ĐẦU XE (budget tỉ lệ với patrolCount, để mỗi xe có cùng thời
        // gian) nhằm khử thiên lệch "nhiều xe thì bị chia mỏng nên bị chấm
        // thấp oan". Nghe hợp lý nhưng đo thật thì LÀM XẤU ĐI: trên bản đồ
        // m-1489 bản CŨ chọn đúng 1 xe tiếp liệu còn bản chuẩn hoá chọn 2 —
        // và đó chính là trận thua m-1489 (ta đạt 240/240 = 100% trần của
        // mình, nhưng trần chỉ 240 trong khi 7 xe thu cho 250; ba đội kia
        // được 242-244).
        //
        // Bài học: chỉ số "5/8 bản đồ chọn đúng" của phương án chuẩn hoá là
        // VÔ NGHĨA khi chưa đo bản CŨ trên cùng 8 bản đồ đó. Muốn kết luận
        // một thay đổi tốt hơn thì phải đo CẢ HAI trên CÙNG tập, không so với
        // trí nhớ.
        opts.timeBudgetMs = simBudgetMsPerDay;
        for (size_t day = 0; day < m.stepsPerDay.size(); ++day) {
            m.startDay();
            DayPlan plan = planTeamDay(m, 0, opts);
            for (size_t ai = 0; ai < plan.actions.size(); ++ai)
                m.queueActions(0, static_cast<int>(ai), plan.actions[ai]);
            m.executeDay();
        }
        return std::array<long long, 3>{
            static_cast<long long>(m.teams[0].distinctTypesEver.size()),
            m.teams[0].cumulativeDistinctTypesPerDay, m.teams[0].totalPortionsCollected};
    };

    // Quyết định theo detail::acceptRefuelCandidate (#1 -> #2 -> #3, xem cắt
    // nghĩa ở đó). Đây là quyết định trước trận, thời gian thoải mái nên chấp
    // nhận mô phỏng lại 2 lần khi cần phân xử bằng #3.
    //
    // Trần thử co giãn theo quy mô ĐỘI (trước đây cố định {1,2} bất kể số xe)
    // — đội đông xe hơn (chưa biết trước) có thể cần nhiều xe tiếp liệu hơn 2
    // (BTC, 2026-07-28). Tại đúng quy mô đã kiểm chứng (agents=8 ->
    // maxRefuelsToTry=2) nhánh dưới quét đủ TỪNG mức 1,2 không dừng sớm —
    // GIỮ NGUYÊN hành vi cũ. Chỉ đội đông hơn hẳn mới chuyển sang nhân đôi +
    // dừng sớm để không làm nổ thời gian mô phỏng trước trận (mỗi mức = 1
    // trận thử trọn vẹn).
    // ==== QUYẾT ĐỊNH THEO TRẦN ĐIỂM, KHÔNG XẾP HẠNG BẰNG MÔ PHỎNG ====
    //
    // VÌ SAO BỎ CÁCH CŨ (BTC, 2026-08-04, đo trên 9 bản đồ thật): cách cũ so
    // các phương án bằng SỐ PHẦN của mô phỏng thử. Nhưng mô phỏng chạy ở ngân
    // sách rẻ (~1000ms/ngày thay vì 4500ms thật), mà planTeamDay CHIA thời
    // gian cho từng xe — nên phương án NHIỀU xe thu hơn thì mỗi xe được ít giờ
    // hơn, lập kế hoạch tệ hơn, bị chấm thấp OAN. Đo trên m-1398: ở 1000ms thì
    // 1 xe tiếp liệu được 216 còn 2 xe được 289 (chọn 2 — SAI); ở 4500ms thì
    // 375 so với 358 (1 — ĐÚNG). Đây là sai HỆ THỐNG, không phải nhiễu, và
    // không chữa được bằng tăng ngân sách (đã thử: 227 giây, mất trắng ngày 0
    // ở m-1482) hay chuẩn hoá thời gian theo đầu xe (đã thử, không đủ vì suy
    // giảm là phi tuyến). Hậu quả đo được: chọn sai 6/9 bản đồ, mỗi lần mất
    // 5-9% điểm; riêng m-1489 thua trận vì đúng lỗi này.
    //
    // CÁCH MỚI dựa trên hai điều CHÍNH XÁC, không cần mô phỏng để xếp hạng:
    //
    // (1) TRẦN ĐIỂM tính được đúng bằng công thức. Luật "mỗi XE chỉ lấy tối đa
    //     1 phần/quán/ngày" nghĩa là trần mỗi ngày = Σ min(kho_i, số xe thu).
    //     Mỗi xe tiếp liệu cắt mất một xe thu nên HẠ TRẦN của chính đội mình.
    //     Và đo thật ở ngân sách thi đấu: mọi phương án ĐỦ XĂNG đều đạt 98-100%
    //     trần của nó (m-1483 100%, m-1488 100%, m-1489 100%, m-1490 98%,
    //     m-1398 99%) — nên TRẦN chính là dự đoán tốt nhất, sát hơn hẳn con số
    //     mô phỏng rẻ.
    //
    // (2) ĐỦ XĂNG HAY KHÔNG cũng suy được từ bảng chi phí: một xe có fuelCap
    //     xăng cho cả trận, ở mức tiết kiệm nhất (đồng bằng 2 bước/1 xăng) nó
    //     đi được fuelCap*2 bước. Ít hơn tổng số bước cả trận thì phương án 0
    //     xe tiếp liệu CHẮC CHẮN cạn xăng. Kiểm với m-0725 (fuelCap=600, 2000
    //     bước): 1200 < 2000 -> loại, khớp đo thật (0 xe chỉ được 350/380 còn
    //     1 xe được 363/370).
    //
    // Vì trần giảm đơn điệu theo số xe tiếp liệu, "trần cao nhất trong số
    // phương án đủ xăng" = "SỐ XE TIẾP LIỆU NHỎ NHẤT mà vẫn đủ xăng".
    const long long totalSteps =
        std::accumulate(stepsPerDay.begin(), stepsPerDay.end(), 0LL);

    // ĐÃ BỎ (BTC, 2026-08-06): mốc "chỉ cần đủ xăng cho MỘT NỬA số bước"
    //     constexpr long long kMoveShareNum = 1, kMoveShareDen = 2;
    //     minRefuels = fuelCap*2*2 >= totalSteps ? 0 : 1;
    // Hằng số 1/2 lấy từ số đo arena (6199 -> 5932). Nhưng arena sinh bản đồ
    // 8x8-20x20, fuelCap 15-50, 2 đội, và chạy ở 120ms/ngày — KHÔNG đại diện
    // cho giải đấu (32x32, fuelCap 64-600, 4 đội, ~3800ms). Trên bản đồ nhỏ
    // xăng chật thì "đi được nửa số bước là đủ" đúng; trên bản đồ 20 quán,
    // 200 bước/ngày thì SAI, và đó chính là cơ chế thua m-1621/1623/1635:
    // chọn 0 xe tiếp liệu -> mỗi xe chỉ đi được fuelCap*2 = 400 trong 800
    // bước -> trần cứng 50%, đo thật chỉ dùng 31% số bước, thua 96/117.
    //
    // THAY BẰNG: ước lượng SỐ PHẦN đạt được cho từng số xe tiếp liệu, rồi lấy
    // phương án cao nhất. Hai đại lượng, cả hai đều suy được trước trận:
    //
    //   trần(k)  = Σ min(kho_i, số xe thu) × số ngày      (luật mục 5: mỗi xe
    //              chỉ lấy 1 phần/quán/ngày, nên mỗi xe tiếp liệu HẠ trần)
    //   cần(k)   = số bước phải đi để gặt hết trần đó
    //              = Σ_ngày min(bước/ngày, (lượt ghé mỗi xe mỗi ngày) × giá 1 lượt)
    //   được(k)  = k=0 -> min(tổng bước, fuelCap × 2)   (xăng LÀ trần, không nạp lại)
    //              k>0 -> tổng bước                      (có hub nạp đầy)
    //   ước lượng = trần × min(1, được/cần)
    //
    // "Giá 1 lượt ghé" lấy TRUNG VỊ khoảng cách tới quán gần nhất kế tiếp —
    // trung vị để một vài quán lạc lõng không kéo lệch cả bản đồ.
    //
    // KIỂM CHỨNG trên TOÀN BỘ 42 setup thật đã có log: luật mới trùng luật cũ
    // ở 38/42, chỉ khác ở 4 trận (đều 4 ngày × 4 xe) — và cả 4 đều là chỗ
    // luật cũ chọn 0 xe tiếp liệu rồi thua/khai thác kém. Đặc biệt nó vẫn giữ
    // ĐÚNG lựa chọn 0 xe ở m-1624/m-1632 (cùng 4 ngày, 200 bước, 4 xe, 20
    // quán nhưng fuelCap 600) — nơi 0 xe là đúng và đạt 97% trần. Tức luật
    // mới phân biệt được đúng hai ca chỉ khác nhau ở fuelCap.
    // LUẬT: chọn 0 xe tiếp liệu CHỈ KHI nhiên liệu không thể nào là ràng
    // buộc — tức xăng mua nổi TOÀN BỘ số bước cả trận, kể cả khi xe đi liên
    // tục không nghỉ một bước nào:
    //
    //     fuelCap * kMaxStepsPerFuel  >=  tổng bước cả trận
    //
    // Ngược lại thì 1 xe tiếp liệu, vì nó biến nhiên liệu thành vô hạn (hub
    // nạp đầy) trong khi chỉ hạ trần điểm ~2-8%.
    //
    // VÌ SAO KHÔNG DÙNG CÔNG THỨC ƯỚC LƯỢNG PHỨC TẠP HƠN: đã thử và ĐO LÀ TỆ
    // HƠN. Bản ước lượng "trần × min(1, bước-mua-được / bước-cần)" (cần tính
    // trung vị khoảng cách quán-quán) nghe hợp lý nhưng A/B 90 trận arena cho
    // -1,2%: mỗi lần nó dám chọn 0 xe là một lần tệ đi 30-50% (10x8: 486->413;
    // 8x19: 222->164; 17x10: 93->43; 8x8: 160->111). Lý do: nó giả định "đủ
    // bước thì gặt được hết trần", nhưng không có hub thì sàn nhiên liệu chặn
    // xe tiêu xăng, nên bước "mua được trên giấy" không thành bước đi thật.
    //
    // MỐC 1/2 CŨ CŨNG SAI, theo hướng ngược lại: `fuelCap*2*2 >= totalSteps`
    // đúng ngay biên ở m-1621/1623/1635 (800 >= 800) nên chọn 0 xe -> trần
    // cứng 50% số bước -> thua cả ba trận. Mốc cũ được tinh chỉnh trên arena
    // ở ngân sách 120ms với router cũ; không còn hiệu lực.
    const long long reachableSteps =
        static_cast<long long>(std::max(0, fuelCapacity)) * hexpath::kMaxStepsPerFuel;
    int minRefuels = reachableSteps >= totalSteps ? 0 : 1;

    // GIỚI HẠN CÒN LẠI, ghi rõ: công thức giả định MỘT xe tiếp liệu là đủ biến
    // nhiên liệu thành vô hạn cho mọi xe thu — đúng khi mọi xe ghé được hub,
    // chưa kiểm chứng trên bản đồ cực rộng với quán rải rác. Trên 42 setup đã
    // có, nó chỉ bao giờ chọn 0 hoặc 1 (đúng khoảng luật cũ từng chọn).

    // ĐÃ THỬ VÀ BỎ một "lưới an toàn" dùng thêm MỘT lần mô phỏng để bắt ca
    // "bản đồ quá rộng, 1 hub không phủ nổi": nó nâng số xe tiếp liệu khi
    // phương án tối thiểu đạt dưới 70% trần. Nhưng con số đó lấy từ CHÍNH mô
    // phỏng rẻ đang bị thiên lệch, nên nó TÁI TẠO đúng lỗi vừa loại bỏ — đo
    // thật: chỉ đúng 2/5 bản đồ 14xx (m-1483/1484/1487 vẫn bị nâng lên 2 oan).
    // Bỏ hẳn -> quyết định thuần công thức, đúng 5/5.
    //
    // GIỚI HẠN CÒN LẠI, ghi rõ để không ai tưởng đã phủ hết: quy tắc này giả
    // định 1 xe tiếp liệu là đủ biến nhiên liệu thành vô hạn cho mọi xe thu.
    // Điều đó đúng khi mọi xe đều ghé được hub — chưa kiểm chứng trên bản đồ
    // CỰC RỘNG với quán rải rác, vì tập kiểm tra chưa có ca đó. Nếu sau này
    // gặp trận mà xe hụt xăng dù đã có 1 xe tiếp liệu, đây là chỗ cần xem
    // lại; cách đúng là kiểm HÌNH HỌC (quán có nằm trong tầm fuelCap/2 của
    // hub không — quy tắc U/2 đã dùng ở computeHubs), KHÔNG phải dùng lại mô
    // phỏng rẻ.
    (void)simulate;  // không còn dùng để xếp hạng
    return kindsFor(std::min(minRefuels, std::max(0, agents - 1)));
}

}  // namespace hexplanner
