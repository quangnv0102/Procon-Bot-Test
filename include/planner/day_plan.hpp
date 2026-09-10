#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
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

// Trần số nhãn của bảng tra RIÊNG cho pha "cứu xe tê liệt" (2e''). Bảng chính
// dùng mặc định 8; xem chú thích dài tại pha đó để biết vì sao chỗ này cần cao
// hơn còn toàn cục thì KHÔNG. Đo bằng tools/do_nhan.exe: biên Pareto thật gần
// như không bao giờ rộng quá 24 (K=48 cho kết quả y hệt K=24), nên 24 ở đây
// tương đương "không cắt cụt".
inline constexpr int kNhanCuuTeLiet = 24;

// Số lượt pha 2e'' thực sự cứu được một xe tê liệt. Dùng để biết pha này có
// đủ tần suất để một phép A/B nhìn thấy được hay không.
inline long long& soLanCuuTeLiet() {
    static long long n = 0;
    return n;
}

// ---- Lập kế hoạch một ngày cho một đội ----
// Nghiệm của một ngày, để lần gọi SAU nối tiếp thay vì lập lại từ đầu.
//
// VÌ SAO CẦN: client lập kế hoạch HAI LẦN mỗi ngày (src/client.cpp:695-715) —
// bản nhanh <=200ms nộp ngay cho an toàn, rồi gọi lại với phần ngân sách còn
// lại. Trước đây lần hai bắt đầu từ con số 0, vứt sạch công của lần một. LNS là
// thuật toán ANYTIME: nó phải chạy TIẾP từ nghiệm hiện có.
//
// Không đặt trong `DayPlan` được: `include/planner.hpp` include `options.hpp`
// (nơi định nghĩa DayPlan) TRƯỚC `route_build.hpp` (nơi định nghĩa RouteResult).
struct DayIncumbent {
    std::vector<detail::RouteResult> routes;
    int day = -1;        // chỉ dùng lại khi đúng ngày
    size_t agents = 0;   // và đúng số xe
    // Chi phí vòng lặp pass ở lần gọi trước: thời gian đã tốn, số lượt CHẠY XONG
    // và tổng số lượt định chạy. Ba số này cho phép ước lượng chi phí một vòng
    // ĐẦY ĐỦ ngay cả khi lần trước bị cắt giữa chừng vì hết giờ — xem khối "1b".
    int chiPhiPassMs = 0;
    int passDaChay = 0;
    int passTong = 0;
};

inline DayPlan planTeamDay(const hexsim::Match& match, int teamIdx,
                           const PlannerOptions& opts = {},
                           const DayIncumbent* khoiDau = nullptr,
                           DayIncumbent* ghiRa = nullptr) {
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
    // Tỉ lệ 3/5 nay lấy từ opts (PlannerOptions::protectNum/protectDen, mặc
    // định vẫn đúng 3/5) để ĐO ĐƯỢC — xem chú thích đầy đủ ở options.hpp.
    // Tra ve MUC giu suc (0/1/2), xem composeScore. Muc 2 CHI thuc su doi thu tu
    // khi ke hoach dang cham con de sot loai — dieu kien do nam trong chinh ham
    // cham diem, khong phai o day.
    // Hai công tắc CHỈ ĐỂ ĐO (chẩn đoán 2026-09-10): tách riêng ảnh hưởng của
    // sàn nhiên liệu và của chế độ giữ sức, xem đâu là thứ bó tay beam/LNS.
    static const bool tatGiuSuc = std::getenv("HEX_TAT_GIUSUC") != nullptr;
    static const bool tatSan = std::getenv("HEX_TAT_SAN") != nullptr;
    // ĐÃ THỬ VÀ BÁC BỎ [NK-42] (2026-09-10) — NỚI GIỮ SỨC Ở 2 NGÀY CUỐI.
    //
    // CHẨN ĐOÁN VẪN ĐÚNG và đáng nhớ: công thức bật giữ sức dưới đây
    //     xăng_xe * 5  <  bước_còn_lại_cả_trận * 3      (tức xăng < 0,6 * bước)
    // được thiết kế để NỚI DẦN khi trận sắp hết, nhưng thay số thật vào thì nó
    // KHÔNG BAO GIỜ NỚI trên bản đồ eo hẹp: trận 10 ngày x 64 bước, ngày 8 còn
    // `remainingSteps`=128 nên ngưỡng là 76,8 — mà BÌNH XĂNG TỐI ĐA CHỈ 64. Luôn
    // đúng, luôn bật. Chỉ ngày cuối tắt được, nhờ cờ `lastDay` chặn cứng.
    // Nó chỉ thật sự nới trên bản đồ bình xăng LỚN hơn bước (64 bước/128 xăng).
    //
    // Khớp với dữ liệu 10 trận thật: NGÀY CUỐI kịch trần loại ở 10/10 trận (ngày
    // duy nhất tắt giữ sức); ngày giữa tụt và tụt đúng vào ngày xe ít xăng
    // (10/10 trận cùng chiều); kết trận còn thừa 35-53% bình xăng.
    //
    // ĐO (6 bản đồ khó x 5 hạt giống, n=30, nới 2 ngày cuối so với 1):
    //     LOAI trung binh +2,20 nhung TRUNG VI -1,0   thang 13 / thua 16
    //     CHETXANG 1 -> 5
    // Trung bình dương chỉ do HAI cặp ngoại lai, mà cả hai là nhánh A gặp vận rủi
    // (m-24936/s33: A=260 trong khi các seed khác 292-301). Bỏ 2 đầu 2 cuối còn
    // +1,35. Trung vị âm và chết xăng tăng gấp 5 -> không nhận.
    //
    // VÌ SAO: xăng KHÔNG reset mỗi ngày (chỉ đổ đầy ở currentDay==0), nên nới
    // giữ sức ở ngày áp chót làm xe cạn xăng đúng lúc còn một ngày phải chạy.
    // Cùng một bài học với [NK-41] — xem ghi chú dài ở pha 2f.

    auto agentProtectFuture = [&](int agentFuel) -> int {
        if (tatGiuSuc) return 0;
        const bool on = !lastDay && static_cast<long long>(agentFuel) * opts.protectDen <
                                        remainingSteps * opts.protectNum;
        if (!on) return 0;
        int lv = kProtectOn;
        if (opts.hardFuelFeasible) lv |= kProtectReadyHard;    // [NK-07]
        return lv;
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
        if (tatSan) return 0;
        return graduatedFuelFloor(agentFuel, remainingSteps, agentProtectFuture(agentFuel));
    };
    // Cờ mức ĐỘI (chỉ dùng cho thước đo toàn đội composeScore, nơi cần một giá
    // trị duy nhất): bật nếu CÓ BẤT KỲ xe tuần tra nào cần giữ nhiên liệu.
    int protectFuture = 0;
    for (size_t i = 0; i < team.agents.size(); ++i)
        if (team.agents[i].type == hexsim::VehicleType::Patrol)
            protectFuture |= agentProtectFuture(team.agents[i].fuel);  // bitmask, khong phai muc
    const int fuelFloor = graduatedFuelFloor(fuelCap, remainingSteps, protectFuture);
    // Chia ngân sách thời gian thành khoang riêng để bước vá phủ loại (quyết
    // định tiêu chí #2) không bao giờ bị các lượt pass "ăn" hết giờ — ngày đầu
    // cache còn lạnh rất dễ xảy ra đúng điều đó.
    //
    // LNS (pha 2d) KHÔNG có khoang riêng: nó chỉ dùng phần thừa giữa lúc pha vá
    // xong và `lnsDeadline`. Trên bản đồ dễ pha trước xong sớm nên LNS được
    // nhiều giờ; trên bản đồ khó pha trước chạy đúng đến hạn, LNS chỉ còn
    // (88−85)=3% ngân sách. Đo trên m-2893 (3 xe tuần tra): 200ms→0 vòng,
    // 400ms→5 vòng/ngày, 800ms→50 vòng/ngày; mà chính 50 vòng đó đem lại
    // +15/+9/+14 phần/ngày. Nên hai mốc dưới là THAM SỐ để chỉnh được.
    const auto planStart = std::chrono::steady_clock::now();
    // KHÔNG const: khi có nghiệm khởi đầu (warm start) hai mốc này được siết lại
    // để dồn giờ cho các pha CẢI THIỆN — xem khối "1b" bên dưới.
    auto deadlinePasses =
        planStart + std::chrono::milliseconds(opts.timeBudgetMs * opts.passTimeShare / 100);
    auto deadlineRepair =
        planStart + std::chrono::milliseconds(opts.timeBudgetMs * opts.repairTimeShare / 100);
    const auto deadline = planStart + std::chrono::milliseconds(opts.timeBudgetMs);

    std::vector<int> spotCell;
    std::vector<int> spotAt(g.width * g.height, -1);
    for (size_t i = 0; i < match.destinations.size(); ++i) {
        int cell = hex::offsetToIndex(match.destinations[i].pos, g.width);
        spotCell.push_back(cell);
        if (i < 128) spotAt[cell] = static_cast<int>(i);
    }

    // Tập LOẠI udon có trên bản đồ — dùng cho bộ đếm chẩn đoán ở cuối hàm
    // (`HEX_DBG_BOSOT`, cột LOAI_THIEU/LOAI_VOI_TOI). Tính một lần ở đây vì
    // `match.destinations` không đổi trong ngày.
    std::set<int> moiLoai;
    for (const auto& d : match.destinations) moiLoai.insert(d.franchiseId);

    std::vector<int> patrolIdx, refuelIdx;
    for (size_t i = 0; i < team.agents.size(); ++i)
        (team.agents[i].type == hexsim::VehicleType::Patrol ? patrolIdx : refuelIdx)
            .push_back(static_cast<int>(i));

    // ĐÃ THỬ VÀ BÁC BỎ (2026-08-18): cờ "cần nạp gấp" — xe còn dưới
    // `bước/ngày ÷ 2` xăng thì mở nhánh đi nạp sớm VÀ xếp "được nạp đầy" trên số
    // phần trong routeScore.
    //
    // Đo bằng tools/ab.sh (42 cấu hình thật x 3 seed, ghép cặp): TOÀN CỤC +1,56
    // phần (t=0,55 — không đủ bằng chứng), nhưng bóc theo nhóm thì HỎNG hai
    // nhóm: (8 xe, 64 bước, xăng 64) −6,33 (t=−2,98) và (8 xe, 64 bước, xăng
    // 128) −3,33 (t=−2,77). Nhóm đang chết (4 xe, xăng 64) chỉ +4,08 với t=0,94,
    // tức không chứng minh được gì.
    //
    // Sai từ chẩn đoán: bản sửa nhắm vào XE TUẦN TRA ("hãy tự về hub nạp"),
    // trong khi log thật cho thấy xe kẹt chỉ còn 1 xăng nên KHÔNG THỂ đi đâu —
    // cái hỏng nằm ở XE TIẾP LIỆU không chịu đi cứu. Xem bản sửa `minFuel > 0`
    // trong computeHubs ở dưới. Ghi lại để không thử lại lần nữa.
    //
    // Ngưỡng `bước/2` cũng sai về lượng: nó dựa trên đồng bằng (2 bước/1 xăng),
    // nhưng đường thoáng tốn 1 bước và 2 xăng — gấp 4 lần. Đo trên m-3370: xe
    // tiêu 40 xăng cho 64 bước, tức `bước/2 = 32` chỉ là cận dưới tuyệt đối.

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
        std::vector<FuelPoor> xeCanCuu;  // [NK-35] moi xe tuan tra + bang xang toi tung o
        for (int pi : patrolIdx) {
            const auto& a = team.agents[pi];
            int cell = hex::offsetToIndex(a.pos, g.width);
            std::vector<int> minFuel = minFuelDijkstra(match, cell);
            // `minFuel[...] > 0`: phải ĐI TỚI được một quán, không phải chỉ
            // "với tới". Theo thể lệ mục 5, udon chỉ được thu khi xe GHÉ TỚI
            // điểm đến. Xe đang ĐẬU SẴN trên một quán có `minFuel = 0` cho
            // chính quán đó, nên điều kiện cũ coi nó là vẫn làm ăn được — trong
            // khi thực tế nó không bao giờ "ghé" lại nữa và thu 0 phần mãi mãi.
            //
            // Đây là lý do `fuelPoor` LUÔN RỖNG và xe tiếp liệu chưa từng được
            // kéo đi cứu ai. Đo trên log thật m-3370 (dựng lại bằng
            // client.exe --dry-run): cả 10/10 ngày đều fuelPoor=0, kể cả khi cả
            // ba xe tuần tra nằm 1 xăng và thu 0 phần từ ngày 6 — cả ba đều đang
            // đậu đúng trên một quán còn kho (ô 147 kho 2, ô 668 kho 3, ô 25 kho
            // 2) và không có quán nào ở ô kề. Cùng kịch bản ở m-3372, m-3393.
            //
            // Mọi nước đi đều tốn ít nhất 1 xăng (Bảng 1: đồng bằng 1, núi 2,
            // đường 2), nên `minFuel == 0` xảy ra ĐÚNG ở ô xe đang đứng.
            //
            // ĐO (tools/ab.sh, 42 cấu hình thật x 3 seed, ghép cặp, ngân sách lấy
            // theo daySeconds từng trận):
            //   toàn cục   +6,69 phần (t=2,21)  +6,32 loại (t=2,88)
            //   3 xe/100   +66,0 phần (t=3,01)  +64,7 loại (t=3,06)
            //   4 xe/100   +52,4 phần (t=3,85)  +50,5 loại (t=3,81)
            //   ít xe (<=4) +26,3 phần (t=3,43) +25,0 loại (t=3,35)
            //   nhiều xe (>=6) -0,3 (t=-0,10) -> KHÔNG hồi quy nhóm đang mạnh
            bool canReachSpot = false;
            for (size_t s = 0; s < spotCell.size() && !canReachSpot; ++s)
                if (team.stock[s] > 0 && minFuel[spotCell[s]] > 0 &&
                    minFuel[spotCell[s]] <= a.fuel)
                    canReachSpot = true;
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
            // [NK-35] "CẦN CỨU" = KHÔNG VỚI TỚI ĐƯỢC CHỖ XE TIẾP LIỆU ĐANG ĐỨNG.
            //
            // Định nghĩa này KHÁC `fuelPoor` ở trên (`fuelPoor` = không tới nổi
            // một QUÁN nào). Xe bị nới dự trữ làm mắc kẹt vẫn tới được quán —
            // nó chỉ không VỀ được trạm. Nên nó không lọt vào `fuelPoor` và
            // không được cứu. Đo được: chỉ dùng `fuelPoor` làm tầng ưu tiên thì
            // slack vẫn làm hỏng (m-14969: 298 -> 289 -> 272 theo slack 0/6/12).
            //
            // Đây là tập xe THẬT SỰ phụ thuộc vào việc xe tiếp liệu chịu đi tới.
            xeCanCuu.push_back({cell, a.fuel, minFuel});
            if (!canReachSpot) fuelPoor.push_back({cell, a.fuel, std::move(minFuel)});
        }

        // ---- KHÔNG DỜI ĐIỂM HẸN TỚI CHỖ ĐỘI KHÔNG THEO NỔI [NK-25] ----
        //
        // Khoản dự trữ (`hubReserve`) tính theo điểm hẹn HÔM NAY, nhưng xe chỉ
        // DÙNG TỚI nó vào NGÀY MAI. `computeHubs` lại dựng lại điểm hẹn từ đầu
        // mỗi ngày, không có số hạng liên tục nào — đo trên trận thật thấy nó
        // nhảy tới 27 ô giữa hai ngày. Xe nhịn ăn giữ vừa đủ để về điểm hẹn hôm
        // nay, hôm sau nó đã dời, thế là kẹt vĩnh viễn.
        //
        // Vết ở m-14355 (2026-09-08): xe 3 kết thúc ngày 3 còn 12 xăng (thoả dự
        // trữ hôm đó) -> một xe tiếp liệu dời 11 ô -> ngày 4 vẫn thu 3 phần
        // nhưng cạn còn 1 -> nằm chết tới hết trận. Xe 7 y hệt. Trận còn 83%.
        // Lớp 75/75 tách sạch: 3 trận điểm hẹn đậu yên đạt 99-100% không xe nào
        // chết; 2 trận nó dời giữa trận thì mỗi trận 1 xe chết, còn 96-97%.
        //
        // Số hạng liên tục THỰC RA ĐÃ CÓ — `score += fromRefuel.dist[c]` ngay
        // dưới — nhưng trọng số 1,0 trong khi thưởng phủ U/2 là x500, nên nó bị
        // nhấn chìm hoàn toàn.
        //
        // ĐÃ THỬ VÀ BÁC BỎ (2026-09-08). Bản thử: RÀNG BUỘC hai tầng — đếm số xe
        // KHÔNG VỚI TỚI được ứng viên với lượng xăng chúng có lúc kết thúc ngày,
        // chọn ứng viên cắt đứt ít xe nhất TRƯỚC, bằng nhau mới so điểm cũ.
        //
        // Đo ghép cặp, 13 bản đồ x 3 hạt giống (n=39): XẤU RÕ, vượt ngưỡng.
        //   loại     -16,31  (t=-3,37)
        //   phần     -21,85  (t=-3,34)
        //   xăng cấp -13,64  (t=-2,95)
        //   chết xăng +0,23  (t=+1,46)  <-- xe chết NHIỀU HƠN, không ít hơn
        //
        // VÌ SAO SAI TỪ GỐC — thấy được bằng đọc mã, không cần đo: `hubReserve`
        // ĐẢM BẢO mọi xe kết thúc ngày còn đủ xăng về điểm hẹn HÔM NAY. Nên tập
        // "ứng viên mà MỌI xe với tới được" gần như chỉ còn đúng ô cũ, và ràng
        // buộc biến thành LỆNH CẤM DỜI ĐIỂM HẸN trá hình. Định làm "không tham
        // số nào để chỉnh", nhưng xếp hai tầng chính là gán trọng số VÔ HẠN.
        //
        // Và số đo dạy một điều chưa ai biết: CẤM DỜI ĐIỂM HẸN THÌ MẤT LOẠI, tức
        // phần lớn các lần dời là CÓ LỢI — bot dời hub để bám theo cụm quán, cái
        // lợi đó lớn hơn cái hại thỉnh thoảng bỏ rơi một xe. Nên hướng "giữ hub
        // đứng yên" hỏng; hai hướng còn lại là (a) tính dự trữ theo hub NGÀY MAI,
        // (b) cho xe tiếp liệu ĐI GẶP xe trong ngày (thể lệ cho phép, xem
        // THIET_KE_BOT_V2.md §1.2) — khi đó không cần dự trữ nữa.
        //
        // CẢNH BÁO VỀ CÔNG CỤ: selfplay KHÔNG tái hiện được ca hỏng này. Trận
        // thật m-14355 chết 2 xe, chạy offline cùng bản đồ chết 0 xe — vì không
        // có đối thủ nên không có tắc đường, mọi tuyến rẻ hơn thực tế. Cùng lớp
        // với ca m-2160 ghi ở trên. Nên ở đây selfplay chỉ đo được CÁI GIÁ, không
        // bao giờ đo được CÁI LỢI; đừng dùng nó để phán xét hướng (a)/(b).
        //
        // KHÁC `fuelPoor` ở trên: `fuelPoor` chỉ kéo điểm hẹn về phía xe ĐÃ kẹt
        // (chữa bệnh); cái này áp cho MỌI xe theo xăng CUỐI NGÀY (phòng bệnh).

        for (int ri : refuelIdx) {
            plans[ri].clear();
            int startCell = hex::offsetToIndex(team.agents[ri].pos, g.width);
            StepField fromRefuel = stepDijkstra(g, startCell, stepsToday);
            std::vector<int> candidates = spotCell;
            candidates.push_back(startCell);
            for (const auto& fp : fuelPoor) candidates.push_back(fp.cell);
            
            // [NK-11] GIU DIEM HEN TREN QUAN.
            //
            // Ban cu: he co MOT xe ket xang la them TOAN BO o voi toi duoc vao
            // danh sach ung vien. Hai hau qua, ca hai deu do duoc:
            //
            // (a) Hub roi khoi vung quan. Do tren 13 tran m-95xx: khi hub NAM
            //     TREN MOT QUAN thi nap xang gan nhu MIEN PHI (xe ghe quan do
            //     thu udon roi tien the nap), chi phi "di nap" = 0-1% so buoc.
            //     Khi no nam ngoai quan, nap thanh mot chuyen di RIENG:
            //         m-9550 (93%)  hub tren quan 10/10 ngay -> 0%
            //         m-9542 (100%)              10/10       -> 0%
            //         m-9548 (99,7%)             10/10       -> 1%
            //         m-9540 (86%)                4/10       -> 7%, te nhat bang
            //     Va do la VONG LUAN QUAN: hub roi quan -> nap dat -> xe bo qua
            //     -> them xe ket -> hub cang bi keo ra xa. m-9540 dinh dung vong
            //     nay tu ngay 4 tro di.
            //
            // (b) Moi ung vien chay MOT stepDijkstra toan ban do (xem vong duoi),
            //     nen hang tram ung vien = hang tram Dijkstra trong duong nong.
            //
            // O cua xe ket VAN nam trong `candidates` (day len ngay tren), nen
            // viec cuu xe ket KHONG mat — chi bo di hang tram o trong khong co
            // quan nao.
            // ĐÃ GỠ VÒNG NỔ ỨNG VIÊN (2026-09-07) — đoạn cũ là:
            //     if (!fuelPoor.empty())
            //         for (moi o i tren ban do)
            //             if (fromRefuel.dist[i] <= stepsToday) candidates.push_back(i);
            //
            // Chú thích [NK-11] ngay trên MÔ TẢ bản sửa này, nhưng code thì
            // chưa bao giờ được sửa — và [NK-11] kết luận vòng luẩn quẩn "không
            // còn kích hoạt nữa nhờ [NK-07]" rồi đo ra trung tính. Kết luận đó
            // SAI: 26 trận hồi đó chỉ tình cờ không trận nào chạm ngòi.
            //
            // TRẬN THẬT m-12312 (2026-09-07) chạm ngòi và thua từ hạng 1 xuống
            // HẠNG BÉT, TC2 156/320 = 49% — thấp hơn mọi trận từng ghi:
            //     ngày 3: xe 4 về 0 xăng -> fuelPoor khác rỗng
            //          -> ứng viên nổ ra cả bản đồ, hub rời cụm quán (598->787)
            //          -> xe tiếp liệu đi 14 nước/ngày, điểm hẹn gần như không mở
            //          -> thêm xe kẹt -> hub càng bị kéo xa
            //     ngày 7-9: 4/7 xe = 0 xăng, thu 0 phần
            // Client phải vá kế hoạch 7 lần vì hết xăng giữa chừng, trong khi
            // 28 trận khác chỉ vá 0-1 lần.
            //
            // Ô của xe kẹt VẪN nằm trong `candidates` (đẩy lên ngay trên), nên
            // việc cứu xe kẹt KHÔNG mất — chỉ bỏ đi hàng trăm ô trống không có
            // quán nào, thứ kéo điểm hẹn ra khỏi vùng quán. Đo được (13 trận
            // m-95xx): hub NẰM TRÊN QUÁN thì nạp gần như miễn phí (0-1% số
            // bước); ngoài quán thì thành chuyến đi riêng (7%).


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

            // TRONG TAM NHIEN LIEU CUA DOI: xang moi xe phai tieu de bo toi
            // tung o ung vien. Tinh mot lan cho moi xe (khong phai moi ung vien).
            std::vector<std::vector<int>> xangXeToi;
            if (opts.hubNearFleet) {
                xangXeToi.reserve(patrolIdx.size());
                for (int pi : patrolIdx) {
                    int o = hex::offsetToIndex(team.agents[pi].pos, g.width);
                    if (useBestRoutes && best.routes.size() > static_cast<size_t>(pi) &&
                        best.routes[pi].endCell >= 0)
                        o = best.routes[pi].endCell;
                    xangXeToi.push_back(minFuelDijkstra(match, o));
                }
            }

            // ---- [NK-35] CỨU XE KẸT LÀ RÀNG BUỘC CỨNG, KHÔNG PHẢI SỐ HẠNG ----
            //
            // Chú thích ngay dưới (số hạng `fuelPoor`) đã tự chỉ ra vấn đề: lực
            // kéo về phía xe kẹt YẾU HƠN THỰC TẾ CẦN và thua hẳn thưởng phủ quán
            // U/2 (đo m-9540 ngày 5: 9.000 so với 28.500). Nên điểm hẹn bỏ rơi
            // xe kẹt để đi phủ thêm quán.
            //
            // Nay xếp thành TẦNG ƯU TIÊN: ứng viên nào cứu được nhiều xe kẹt hơn
            // thắng tuyệt đối; bằng nhau mới so điểm cũ.
            //
            // KHÁC [NK-25] (đã đo -16,31 loại, t=-3,37): lần đó đếm MỌI xe không
            // với tới ứng viên. Mà `hubReserve` vốn đảm bảo mọi xe với tới điểm
            // hẹn HÔM NAY, nên tập đó gần như chỉ còn đúng ô cũ — thành lệnh cấm
            // dời điểm hẹn trá hình. Ở đây chỉ đếm `fuelPoor`, tức xe KHÔNG CÒN
            // TỚI NỔI MỘT QUÁN NÀO — thường 0-2 xe, và khi rỗng thì tầng này
            // bằng 0 cho mọi ứng viên nên hành vi y hệt bản cũ.
            //
            // VÌ SAO CẦN: đây là nửa còn lại của việc nới `reserveSlackSteps`.
            // Nới dự trữ = cho xe kết thúc ngày ở chỗ chỉ tới được nếu xe tiếp
            // liệu CHỊU ĐI về phía nó. Nới mà không bảo đảm nó đi thì thành lời
            // hứa suông — đã đo: slack 16 làm mất 55-116 điểm vì xe chết hàng
            // loạt. Hai nửa phải đi cùng nhau.
            auto soXeKetKhongCuuDuoc = [&](int c) {
                int n = 0;
                for (const auto& fp : fuelPoor)
                    if (fp.minFuel[c] > fp.fuel) ++n;
                // [NK-35] Cộng thêm những xe ĐANG PHỤ THUỘC vào việc xe tiếp
                // liệu đi tới: xe không với tới được chỗ nó đang đứng. Ứng viên
                // nào cũng không cứu được chúng thì bị phạt tầng.
                for (const auto& x : xeCanCuu)
                    if (x.minFuel[startCell] > x.fuel && x.minFuel[c] > x.fuel) ++n;
                return n;
            };

            int bestCell = startCell;
            double bestScore = std::numeric_limits<double>::max();
            int bestKet = std::numeric_limits<int>::max();
            for (int c : candidates) {
                if (fromRefuel.dist[c] >= kInf) continue;
                const int ket = soXeKetKhongCuuDuoc(c);
                if (ket > bestKet) continue;  // đã có ứng viên cứu được nhiều hơn
                if (opts.hubNearFleet) {
                    // Chi so hang duy nhat co nghia: tong XANG ca doi phai tieu
                    // de toi diem hen. Khoang cach cua chinh xe tiep lieu chi la
                    // phan quyet hoa (no di khong ton xang). Ung vien von da chi
                    // gom cac o QUAN nen "do tren quan" duoc bao dam san.
                    double sc = 0.001 * static_cast<double>(fromRefuel.dist[c]);
                    for (const auto& f : xangXeToi)
                        sc += f[c] >= kInf ? static_cast<double>(fuelCap) * 2.0
                                           : static_cast<double>(f[c]);
                    for (const auto& fp : fuelPoor)
                        if (fp.minFuel[c] > fp.fuel)
                            sc += (fp.minFuel[c] >= kInf ? g.width * 8 : fp.minFuel[c]) * 10.0;
                    if (ket < bestKet || (ket == bestKet && sc < bestScore)) {
                        bestKet = ket; bestScore = sc; bestCell = c;
                    }
                    continue;
                }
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

                // ĐÃ THỬ VÀ BÁC BỎ [NK-44] (2026-09-10) — CỘNG SỐ HẠNG ĐẾM LOẠI
                // VÀO THƯỞNG PHỦ U/2.
                //
                // Ý tưởng: thưởng U/2 ngay trên cân theo KHO, nên "phủ 3 quán kho
                // 1+1+2" và "phủ 2 quán kho 2+2" chấm BẰNG NHAU — dù cái đầu phủ
                // 3 LOẠI còn cái sau chỉ 2, mà tiêu chí #2 đếm LOẠI. Bản thử cộng
                // thêm `-100 * (số LOẠI trong tầm fuelCap/2)`.
                //
                // CA BỆNH: trận thua thật m-25287 (4 quán / 4 loại / 2 xe tuần
                // tra). Điểm hẹn 436 phủ 3 loại, 454 phủ 2 loại, tổng kho đều
                // bằng 4 nên hoà; bot chọn 454 rồi ngồi lì 6 ngày. Từ 454 khứ hồi
                // tới loại 1 mất 78 bước, loại 2 mất 100 bước — quá 64 bước/ngày.
                // Bot lấy 2/4 loại ngày 3-8, thua 27-30 dù DẪN ĐẦU số phần.
                //
                // ĐO A/B GHÉP CẶP (7 bản đồ x 5 hạt giống, n=35):
                //     LOAI -3,94 (t=-2,41)   PHAN -13,11 (t=-6,25)   CHETXANG 1->4
                //   m-25287 (4 loại) : +12 +12 +12 +12 +12   <- ăn đúng ca bệnh
                //   6 bản 24-32 loại : gần như toàn âm, tệ nhất -31
                // Trọng số 100 quá lớn: trên bản đồ 32 loại nó cộng tới -3 200,
                // ngang số hạng kho (500 x tổng kho), nên không "phá thế hoà" mà
                // CHIẾM QUYỀN quyết định và kéo điểm hẹn đi lung tung.
                //
                // VÀ CA BỆNH KIA LÀ HIẾM, đã kiểm bằng trận thật: cùng lớp cấu
                // hình (4 quán/4 loại/ít xe), bản mốc thắng 6/7 trận với TC2
                // 40/40 (m-25309, m-25528, m-25535, m-25543, m-25556, m-25733),
                // chỉ hỏng đúng m-25287. Không đáng đánh đổi.
                //
                // Nếu quay lại: hạ trọng số xuống ~1 để nó CHỈ phá thế hoà (trên
                // bản đồ 32 loại tối đa -32, dưới mọi số hạng khác), rồi đo lại.

                // ĐÃ THỬ VÀ BÁC BỎ (2026-09-09) — ĐỊNH GIÁ LẠI KHOẢN DỰ TRỮ.
                //
                // Bản cũ `score += fromC.dist[endCell] * 3.0` sai hai lần: đo
                // bằng BƯỚC trong khi dự trữ tính bằng XĂNG, và trọng số 3 trong
                // khi thưởng phủ quán U/2 là x500. Bản thử sửa cả hai, với tỉ giá
                // suy từ CP-SAT (cùng xăng, cùng bước, chỉ đổi mức dự trữ bắt
                // buộc; cả hai lần đều trả về TỐI ƯU):
                //     dự trữ 6 -> 32/32 loại | 9 -> 31/32 | 12 -> 30/32
                // tức 1 xăng dự trữ mỗi xe = 1/3 loại, ra trọng số ~139.
                //
                // ĐO RA: CỔNG CƠ CHẾ KHÔNG MỞ. `DUTRU` gần như không đổi, thậm
                // chí nhích LÊN: 60->62, 67->68, 55->60, 57->60. Điểm thì lung
                // tung (m-14358: 309 -> 275).
                //
                // VÌ SAO: dời một điểm hẹn ĐỨNG YÊN về phía vài xe thì nó xa các
                // xe khác ra — tổng dự trữ toàn đội gần như BẢO TOÀN. Đây là bài
                // toán 1-median và nghiệm hiện tại đã gần tối ưu. Đúng thứ
                // [NK-20] gọi là "thuế hình học", và là lý do `hubNearFleet`
                // ([NK-19]) cũng thất bại.
                //
                // HỆ QUẢ QUAN TRỌNG: khoản dự trữ KHÔNG GIẢM ĐƯỢC bằng cách chọn
                // chỗ đậu khác. Muốn giảm thì xe tiếp liệu phải THỰC SỰ DI CHUYỂN
                // trong ngày để đón xe — không có đường tắt nào khác.
                for (int pi : patrolIdx) {
                    int targetCell = hex::offsetToIndex(team.agents[pi].pos, g.width);
                    if (useBestRoutes && best.routes.size() > static_cast<size_t>(pi)) {
                        if (best.routes[pi].endCell >= 0) targetCell = best.routes[pi].endCell;
                    }
                    int d = fromC.dist[targetCell];
                    score += (d >= kInf ? g.width * 8 : d) * 3.0;
                }

                // Kéo điểm hẹn về phía xe đã cạn xăng (fuelPoor). Số hạng này
                // YẾU HƠN THỰC TẾ CẦN và chia tỉ lệ NGƯỢC — xem [NK-07] trong
                // NHAT_KY_TOI_UU.md: phạt tỉ lệ với khoảng cách tới xe kẹt, nên
                // xe kẹt càng GẦN thì lực kéo càng YẾU, và nó thua hẳn thưởng
                // phủ quán U/2 (đo m-9540 ngày 5: 9.000 so với 28.500).
                for (const auto& fp : fuelPoor) {
                    if (fp.minFuel[c] > fp.fuel) {
                        double dist = fp.minFuel[c];
                        if (dist >= kInf) dist = g.width * 8;
                        score += dist * 1000.0;
                    }
                }

                // [NK-11] SO HANG DAY HAI HUB RA XA — VUA THUA VUA AP DAO.
                //
                // `alreadyU2Covered` o tren DA la co che chong trung cho dung
                // dan: hub sau chi duoc thuong cho quan MOI phu them, tuc dung
                // buoc tham lam cua k-median / max-coverage. Chong len no la
                // hinh phat nay, va no ap dao:
                //     o khoang cach TOI UU 35 buoc : phat  290.000
                //     thuong phu quan tuong ung    :        40.000
                // Gap 7 lan. Ket qua do duoc tren ban do m-9540:
                //     cap hub toi uu (cach 35 buoc) : trung vi quan->hub 16 buoc
                //     luat phat ep cach >= 64 buoc  : trung vi           26 buoc
                //   -> quang duong nap DAI HON 59% so voi toi uu, va roi tro lai
                //      dung vung 80% ngan sach ngay tuc vung hong.
                // Do la ly do 2 xe tiep lieu do ra vo dung ([NK-02]) du so hoc
                // va doi thu that (6+2 dat 311/320 o m-4183) deu noi nguoc lai.
                // ĐÃ GỠ (2026-09-07) — đoạn cũ là:
                //     for (const auto& hub : new_hubs)
                //         if (fromC.dist[hub.cell] < g.width * 2)
                //             score += 10000.0 * (g.width * 2 - fromC.dist[hub.cell]);
                //
                // Cùng lớp lỗi với vòng nổ ứng viên ở trên: chú thích mô tả rất
                // kỹ vấn đề kèm số đo, nhưng code chưa bao giờ được sửa. [NK-11]
                // để lại vì "bot luôn chọn 1 xe tiếp liệu nên nó bằng 0" — đúng
                // ở thời điểm đó, nhưng nó biến MỌI phép đo 6+2 thành phép đo
                // một phương án đã bị làm hỏng sẵn.
                //
                // Đo trận thật 6+2 (m-12344/12345/12346, 2026-09-07): hai điểm
                // hẹn cách nhau 48 / 54 / 42 bước — đều DƯỚI ngưỡng 64, tức luật
                // phạt đang tác động ở cả ba trận.
                //
                // `alreadyU2Covered` ở trên đã là cơ chế chống trùng đúng đắn
                // (bước tham lam của k-median / max-coverage: hub sau chỉ được
                // thưởng cho quán MỚI phủ thêm). Chồng thêm hình phạt hình học
                // lên nó là vừa thừa vừa áp đảo.
                // [NK-35] hai tầng: cứu được nhiều xe kẹt hơn thắng tuyệt đối.
                if (ket < bestKet || (ket == bestKet && score < bestScore)) {
                    bestKet = ket;
                    bestScore = score;
                    bestCell = c;
                }
            }
            const int toiBest = fromRefuel.dist[bestCell] >= kInf ? 0 : fromRefuel.dist[bestCell];

            // ---- [NK-10] DUNG NGHI TREN QUAN NAM SAN TREN DUONG DI ----
            //
            // DO DUOC (13 tran m-95xx): khi diem hen NAM TREN MOT QUAN, viec nap
            // xang GAN NHU MIEN PHI — xe tuan tra ghe quan do thu udon roi tien
            // the nap luon, khong di them buoc nao. Chi phi "di nap" do duoc:
            //
            //   m-9550 (93%)  hub tren quan 10/10 ngay -> 0% buoc di cho viec nap
            //   m-9542 (100%)                10/10     -> 0%
            //   m-9548 (99,7%)               10/10     -> 1%
            //   m-9540 (86%)                  4/10     -> 7%, cao nhat bang
            //
            // Nen lang phi that KHONG phai quang duong, ma la: ca ngay chi co
            // DUNG MOT quan trong 32 la nap duoc. Xe tiep lieu thi bo phi 92%
            // ngan sach buoc (m-4556: 54/640) DU DI CHUYEN KHONG TON XANG.
            //
            // Ban nay lam dieu re nhat co the: tren duong di toi `bestCell`, neu
            // co mot O QUAN nam san tren duong thi DUNG NGHI o do mot khoang roi
            // di tiep. Khong di lech mot buoc nao — quang duong y het truoc — ma
            // trong ngay co HAI diem nap thay vi mot.
            //
            // VI SAO CHANG CUOI VAN LA bestCell: khoan du tru `ready` tinh theo
            // hub con song cuoi ngay (xem refreshHubReserve), nen giu bestCell
            // lam diem dung cuoi thi ngu nghia `ready` KHONG DOI va lop an toan
            // cua [NK-07] khong the bi pha.
            //
            // KHAC ban [NK-09] da truot: ban do cho xe tiep lieu di CUU mot xe
            // ket o noi KHONG co quan — tuc tai dien dung cai da lam hong m-9540.
            // Ban nay thi nguoc lai: LUON o tren quan, chi doi quan theo thoi gian.
            std::vector<int> pathCells = reconstructCells(fromRefuel, bestCell);
            for (int cell : pathCells) plans[ri].push_back(makeMove(cell, g.width));
            new_hubs.push_back({bestCell, toiBest});
            
            StepField fromHub = stepDijkstra(g, bestCell, g.width * g.height * 4);
            for (size_t s = 0; s < spotCell.size(); ++s)
                if (fromHub.dist[spotCell[s]] < g.width * 2) spotWeight[s] /= 4.0;
            fuelPoor.clear();
        }
        return new_hubs;
    };

    // Đ4: bảng giá trị ngày mai — dựng MỘT LẦN mỗi ngày (ngoài mọi vòng nóng).
    BangGiaTriMai bangMai;
    if (opts.tomorrowValue && !lastDay) bangMai = dungBangGiaTriMai(match);
    // [NK-26] Biên an toàn cho điều kiện kết thúc ngày — xem chú thích dài tại
    // `finalizeNode` (route_build.hpp). Đọc từ môi trường CHỈ để quét tham số;
    // bản chốt dùng `opts.bienAnToanXang`.
    const int bienAnToanXang = [&] {
        if (const char* e = std::getenv("HEX_BIEN")) {
            int v = std::atoi(e);
            if (v >= 0) return v;
        }
        return std::max(0, opts.bienAnToanXang);
    }();

    const BangGiaTriMai* giaTriMaiPtr =
        (opts.tomorrowValue && !lastDay && !bangMai.soLoai.empty()) ? &bangMai : nullptr;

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
    // `ready` nghia la "ket thuc ngay o cho con du xang ve toi diem hen", ma cai
    // co nghia cho NGAY MAI la noi xe tiep lieu DUNG LAI cuoi ngay. Nen khoan du
    // tru chi duoc tinh theo cac hub con hoat dong toi het ngay — hub tam thoi
    // (xe tiep lieu ghe qua roi di) KHONG duoc coi la cho ve. Bo qua diem nay
    // thi du tru se lac quan va xe ket lai — dung lop loi [NK-07] vua sua. [NK-09]
    // Đ2: nới tập "chỗ về được" từ ĐÚNG ô xe tiếp liệu đậu ra thành mọi ô nó
    // với tới trong `reserveSlackSteps` bước. Xe tiếp liệu đi không tốn xăng nên
    // đây là điều kiện khả thi ĐÚNG hơn; xem cắt nghĩa ở options.hpp.
    auto moRongTamVoi = [&](const std::vector<HubWindow>& goc) {
        if (opts.reserveSlackSteps <= 0) return goc;
        std::vector<HubWindow> rong;
        for (const auto& h : goc) {
            if (h.cell < 0) continue;
            StepField f = stepDijkstra(g, h.cell, opts.reserveSlackSteps);
            for (int c = 0; c < g.width * g.height; ++c)
                if (f.dist[c] <= opts.reserveSlackSteps) rong.push_back({c, h.from});
        }
        return rong.empty() ? goc : rong;
    };

    auto refreshHubReserve = [&]() {
        if (refuelIdx.empty()) { hubReserve.clear(); return; }
        hubReserve = minFuelToNearestHub(match, moRongTamVoi(hubs));
    };
    refreshHubReserve();
    auto reservePtr = [&]() { return hubReserve.empty() ? nullptr : &hubReserve; };

    // ---- [NK-39] MA TRẬN BƯỚC GIỮA CÁC QUÁN, DỰNG MỘT LẦN MỖI NGÀY ----
    //
    // ĐO ĐƯỢC TRÊN 5 TRẬN THẬT (lớp đã kịch loại, 70 lượt xe-ngày mỗi trận):
    //   bước đi 61,2 | bước chờ 2,7 | TSP CHÍNH XÁC trên ĐÚNG tập quán bot đã
    //   ghé chỉ tốn 55,5 -> BOT PHÍ 12-14% SỐ BƯỚC vì đi sai THỨ TỰ.
    //   Cùng lúc xe kết ngày còn dư 40/64 xăng, nên chỗ phí đó KHÔNG phải do
    //   phải vòng đường tiết kiệm xăng.
    // Đây là khoản thất thoát lớn nhất còn lại của lớp dễ: lượt ghé phí chỉ
    // chiếm 1-3%, còn "thiếu xe"/"không ghé" 70-90% đều quy về THIẾU BƯỚC.
    //
    // Ma trận này KHÔNG dùng để thay thước đo (lần thử 2026-08-28 hỏng đúng vì
    // thế: bước và xăng đối nghịch nhau, xem localSearchSpotOrder). Nó chỉ dùng
    // để XẾP HẠNG ứng viên trong tìm kiếm cục bộ, rồi vẫn dựng tuyến thật bằng
    // bộ định tuyến hai chiều để chấm. Rẻ: |quán| lượt Dijkstra bán kính
    // `stepsToday`, ~1-3 ms/ngày, dùng chung cho mọi pha.
    // CHỐT NGÂN SÁCH: dựng ma trận tốn |quán| lượt Dijkstra trả TRƯỚC. Với ngân
    // sách thật (~14 650 ms/ngày) đó là 0,02%, nhưng với ngân sách tí hon của
    // test (5 ms) thì nó nuốt trọn — đo được 71 -> 66 phần. Không có ma trận thì
    // `localSearchSpotOrder` tự quay về 12 nước bốc ngẫu nhiên như cũ.
    std::vector<StepField> truongQuan;
    if (std::getenv("HEX_DBG_VONG") && !spotCell.empty() && (int)spotCell.size() <= 128) {
        truongQuan.reserve(spotCell.size());
        for (int c : spotCell) truongQuan.push_back(stepDijkstra(g, c, stepsToday));
    }
    const std::vector<StepField>* truongQuanPtr = truongQuan.empty() ? nullptr : &truongQuan;


    // Chấm điểm TOÀN ĐỘI từ một bộ lộ trình. Dùng chung cho pha vá phủ loại (2b)
    // và LNS (2d) — trước đây chỉ LNS có, nên 2b phải dựng lại cả đội bằng
    // runPass mới chấm được, vừa đắt vừa phá hoại.
    // [NK-31] Bộ đệm dùng lại cho phép đếm số xe ghé từng quán (xem teamScoreOf).
    // Khai báo ngoài lambda để không cấp phát trong vòng lặp nóng của LNS.
    std::vector<int> demXeGhe(spotCell.size(), 0);

    // [NK-37] Tổng phần TOÀN ĐỘI chặn theo kho, đúng §1.4:
    //     sản lượng quán i = min(kho_i, số xe tuần tra KHÁC NHAU ghé i)
    // Tách khỏi `teamScoreOf` vì nhánh chấp nhận SA của LNS cũng cần đúng đại
    // lượng này (trước đây nó cộng thẳng `r.pieces` — xem chỗ dùng).
    auto phanChanKho = [&](const std::vector<RouteResult>& routes) {
        std::fill(demXeGhe.begin(), demXeGhe.end(), 0);
        for (int pi : patrolIdx)
            for (int s : routes[pi].collected)
                if (s >= 0 && s < static_cast<int>(demXeGhe.size())) ++demXeGhe[s];
        long long tong = 0;
        for (size_t s = 0; s < demXeGhe.size(); ++s)
            tong += std::min(demXeGhe[s], std::max(0, team.stock[s]));
        return tong;
    };

    auto teamScoreOf = [&](const std::vector<RouteResult>& routes) {
        // ---- [NK-31] SỐ PHẦN PHẢI CHẶN THEO KHO, ĐÚNG CÔNG THỨC THỂ LỆ ----
        //
        // Thể lệ (HEXUDON_BOT_SPEC.md §1.4): sản lượng một quán trong một ngày =
        //     min(kho quán, số xe tuần tra KHÁC NHAU ghé quán đó)
        // Bản cũ cộng thẳng `r.pieces` của từng tuyến, KHÔNG chặn theo kho. Nên
        // sáu xe cùng vào một quán kho 1 được chấm 6 điểm thay vì 1.
        //
        // VÌ SAO ĐÓ LÀ LỖI CHỨ KHÔNG PHẢI XẤP XỈ: hàm này là thước đo mà B&B
        // (pha 2b') và LNS (pha 2d) dùng để CHỌN TỔ HỢP tuyến. Sổ kho chỉ chặn
        // được lúc dựng tuyến TUẦN TỰ; khi ghép các tuyến sinh ra ở những lượt
        // khác nhau thì hàm này là chốt chặn duy nhất — và nó mù. Bộ tối ưu vì
        // thế thấy "chồng xe lên một quán" ăn điểm cao hơn "rải ra nhiều quán".
        //
        // BẰNG CHỨNG TRONG KẾ HOẠCH ĐÃ NỘP (m-15257, đấu người thật 2026-09-08):
        // ngày 1 và ngày 3 bot cử SÁU xe đi vòng vào một quán kho 1 (9/10 lượt là
        // đi vòng, không phải ngang qua), trong khi cùng ngày 4-5 quán KHÔNG AI
        // TỚI. Cả trận 33 lượt ghé phí. Bot 330 phần, đối thủ 344 — thua 14.
        //
        // Một tuyến không bao giờ ghé lại cùng quán (BeamNode::visited chặn), nên
        // đếm số lần quán xuất hiện qua các tuyến CHÍNH LÀ số xe khác nhau ghé.
        long long pieces = phanChanKho(routes);

        long long fuelSum = 0, readyCount = 0;
        std::set<int> seenBrands;
        for (int pi : patrolIdx) {
            const RouteResult& r = routes[pi];
            // Đ4: cùng phép đổi như routeScore — thước đo TOÀN ĐỘI phải dùng
            // cùng một đại lượng, nếu không thì pass/LNS/B&B chấm khác nhau.
            fuelSum += giaTriMaiPtr ? giaTriMaiPtr->giaTri(r.endCell, r.endFuel) : r.endFuel;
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
        // PHẢI kèm lộ trình xe tiếp liệu: validatePlan nay dựng mốc nạp xăng từ
        // CHÍNH lộ trình đó (thay vì tin vào cửa sổ hub). Bỏ trống thì nó thấy xe
        // tiếp liệu đứng im ở chỗ xuất phát và sẽ loại oan mọi tuyến dựa vào việc
        // gặp xe tiếp liệu giữa đường.
        for (int ri : refuelIdx) checkPlans[ri] = plans[ri];
        return validatePlan(match, teamIdx, checkPlans, hubs);
    };

    auto runPass = [&](const std::vector<int>& order, int limitPieces,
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
                            reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
            // (Nhánh "ép một loại duy nhất" đã gỡ cùng pha 2b — xem ghi chú ở đó.)
            int agentLimit = leader ? limitPieces : -1;
            RouteResult route = beamSearchPatrol(ctx, team.agents[pi], ledger, opts, agentLimit);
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

    // ---- 1b. Nạp nghiệm khởi đầu (nếu lần gọi trước trong CÙNG ngày đã có) ----
    //
    // Client lập kế hoạch hai lần mỗi ngày (src/client.cpp:695-715): bản nhanh
    // <=200ms nộp ngay cho an toàn, rồi bản đầy đủ với phần ngân sách còn lại.
    // Trước đây bản hai bắt đầu từ con số 0 — vứt sạch công của bản một. LNS là
    // thuật toán ANYTIME nên nó phải chạy TIẾP từ nghiệm hiện có.
    bool coKhoiDau = false;
    bool boQuaPass = false;
    if (khoiDau && khoiDau->day == match.currentDay &&
        khoiDau->agents == team.agents.size() &&
        khoiDau->routes.size() == team.agents.size() && !patrolIdx.empty()) {
        // Hub của lần gọi này (pha 1) có thể khác lần trước, nên phải kiểm lại
        // từng tuyến — đúng lớp bug đã ghi ở pass 1 (arena fuzzing 2026-07-27).
        bool honLe = true;
        for (int pi : patrolIdx)
            if (!routeValidForAgent(pi, khoiDau->routes[pi].actions)) { honLe = false; break; }
        if (honLe) {
            best.routes = khoiDau->routes;
            best.teamScore = teamScoreOf(best.routes);
            coKhoiDau = true;
        }
    }

    // Khi có nghiệm khởi đầu: bản nộp thứ hai xử lý các lượt pass thế nào?
    //
    // Mỗi lượt pass dùng một thứ tự xe dẫn đầu khác nhau (std::rotate theo
    // `pass`), nên chúng sinh ra các lời giải có CẤU TRÚC khác hẳn nhau — thứ mà
    // LNS không tự tạo được vì nó chỉ cải thiện dần một lời giải sẵn có.
    //
    // Chạy lại từ lượt 0 là lặp y nguyên công của bản nộp nhanh, nên khi khoang
    // thời gian không đủ cho một vòng đầy đủ thì BỎ QUA hết và dồn giờ cho LNS.
    // (Cách thứ ba — chạy tiếp từ lượt đã dừng — đã thử và bác bỏ, xem dưới.)
    if (coKhoiDau && khoiDau->passDaChay > 0) {
        // Chi phí một vòng pass ĐẦY ĐỦ, quy đổi từ lần trước (bản nhanh chỉ có
        // <=200ms nên vòng pass của nó gần như luôn bị cắt giữa chừng).
        const int khoangPassMs = opts.timeBudgetMs * opts.passTimeShare / 100;
        const int canDeChayDu = static_cast<int>(
            static_cast<long long>(khoiDau->chiPhiPassMs) * khoiDau->passTong /
            khoiDau->passDaChay);
        // ĐÃ THỬ VÀ BÁC BỎ (2026-08-19): thay vì bỏ hết, cho bản nộp thứ hai
        // CHẠY TIẾP các lượt pass từ chỗ bản nhanh đã dừng (`khoiDau->passDaChay`)
        // — nghe hợp lý vì không lặp việc cũ mà vẫn thêm đa dạng mới.
        //
        // Đo trên 16 bản đồ x 3 seed, ghép cặp: THUA 27 / thắng 9 (phép thử dấu
        // p=0,0039), trung vị chênh −1 phần. Trung bình +3,5 chỉ do vài lần thắng
        // rất lớn kéo lên (độ lệch chuẩn 86,8) — đa số lần thì thua.
        //
        // Lý do suy ra được: sự đa dạng mà các lượt pass tạo ra ĐÃ nằm trong
        // nghiệm của bản nộp nhanh rồi. Chạy thêm lượt nữa chỉ tốn thời gian mà
        // LNS dùng hiệu quả hơn.
        if (khoangPassMs < canDeChayDu) {
            boQuaPass = true;
            deadlinePasses = planStart;
            deadlineRepair =
                planStart + std::chrono::milliseconds(opts.timeBudgetMs * 20 / 100);
        }
    }

    if (boQuaPass) {
        // Không ai chạy pass nữa, nên đặt lại điểm hẹn ngay tại đây — đúng việc
        // mà pass 1 vẫn làm (computeHubs(true)).
        hubs = computeHubs(true);
        router = RouteTable(match, hubs, stepsToday);
        refreshHubReserve();
        for (int pi : patrolIdx)
            if (!routeValidForAgent(pi, best.routes[pi].actions)) {
                best.routes.assign(team.agents.size(), RouteResult{});
                best.teamScore = {-1, -1, -1, -1, -1, -1};
                coKhoiDau = false;
                boQuaPass = false;
                deadlinePasses =
                    planStart + std::chrono::milliseconds(opts.timeBudgetMs *
                                                          opts.passTimeShare / 100);
                deadlineRepair =
                    planStart + std::chrono::milliseconds(opts.timeBudgetMs *
                                                          opts.repairTimeShare / 100);
                break;
            }
    }

    // Xoay điểm bắt đầu theo NGÀY (không chỉ theo pass trong cùng ngày): khi
    // ngân sách một ngày quá hẹp (map lớn, daySeconds ngắn) có thể chỉ đúng
    // pass=0 chạy được trước khi hết giờ — nếu luôn bắt đầu từ patrolIdx gốc,
    // CÙNG vài xe đầu sẽ luôn được ưu tiên và CÙNG vài xe cuối luôn bị bỏ đói
    // suốt cả trận. Xoay theo ngày trải đều "ai được đi trước" qua nhiều ngày.
    const size_t dayRotation = detail::dayLeaderRotation(match.currentDay, patrolIdx.size());
    // CHẠY TIẾP các lượt pass thay vì chạy lại từ đầu.
    //
    // Mỗi lượt pass dùng một thứ tự xe dẫn đầu khác nhau (std::rotate theo
    // `pass`), nên chúng sinh ra những lời giải có CẤU TRÚC khác hẳn nhau — thứ
    // mà LNS không tự tạo được vì nó chỉ cải thiện dần một lời giải sẵn có.
    //
    // Bản nộp NHANH đã chạy được `passDaChay` lượt trước khi hết 200ms. Nếu bản
    // thứ hai chạy lại từ lượt 0 thì lặp y nguyên công cũ; nếu bỏ hết thì mất
    // luôn phần đa dạng chưa khai thác. Chạy tiếp từ đúng chỗ đã dừng thì được
    // cả hai: không lặp việc, vẫn thêm đa dạng mới, và thời gian còn lại vẫn
    // thuộc về LNS. Tự co giãn theo ngân sách — hẹp thì thêm được một hai lượt,
    // rộng thì thêm nhiều — nên không cần quy tắc bật/tắt nào.
    const auto tPassStart = std::chrono::steady_clock::now();
    int totalPasses = boQuaPass ? 0 : passes * 2;
    int passDaChay = 0;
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
        PassResult result = runPass(order, limitPieces, deadlinePasses);
        if (result.teamScore > best.teamScore) best = std::move(result);
        ++passDaChay;
    }

    const int chiPhiPassMs = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - tPassStart)
            .count());

    // ---- 2a''. BỂ TUYẾN ĐA DẠNG THEO VÙNG — beam chạy lại với LÃNH THỔ [NK-28] ----
    //
    // TRIỆU CHỨNG ĐO ĐƯỢC (19 trận thật, 2026-09-09): mỗi trận có 30-37 lượt ghé
    // TRÙNG quán mà xe khác đã phủ, trong khi đúng chừng ấy quán KHÔNG AI TỚI.
    // Ở lớp 32 quán/32 loại thì mỗi quán là một loại, nên mỗi lượt trùng là một
    // điểm tiêu chí #2 mất trắng. m-14965: 334 lượt ghé -> 297 loại (37 trùng),
    // thiếu đúng 23 điểm so với 320.
    //
    // VÀ NÓ KHẢ THI: CP-SAT chứng minh TỐI ƯU rằng ngày 3 của m-14969 phủ được
    // 32/32 loại chỉ với 33 lượt ghé — đúng bằng số lượt bot vẫn làm. Bot có đủ
    // lượt, chỉ ném sai chỗ.
    //
    // VÌ SAO B&B (2b') KHÔNG CỨU ĐƯỢC: nó chọn lại một tuyến cho mỗi xe từ bể
    // ứng viên để tối ưu điểm TOÀN ĐỘI — nhưng nếu cả 6 bể đều chỉ chứa tuyến
    // phủ cùng một cụm quán thì không tồn tại phân hoạch nào phủ đủ 32. B&B tìm
    // tối ưu trên một bể nghèo nàn.
    //
    // CHÚ THÍCH TẠI 2b' ĐÃ CHỈ ĐÚNG CÁCH SỬA (2026-08-28) rồi tự bác bỏ:
    //   "ĐA DẠNG KHÔNG ĐỦ — bể cần thêm ứng viên vừa khác nhau vừa TỐT. Muốn vậy
    //    phải cho beam chạy lại với ràng buộc vùng, không phải dựng tham lam.
    //    Đắt hơn nhiều, và chưa có bằng chứng là đáng."
    // Lần đó ép tuyến BẮT ĐẦU TỪ một quán rồi dựng THAM LAM -> chất lượng thua
    // beam nên B&B không thèm dùng, mà vẫn ngốn giờ.
    //
    // LÝ DO CÁI GIÁ ĐÓ KHÔNG CÒN: đo 2026-09-09, cho bot gấp 12 lần thời gian
    // (1505 -> 18266 vòng LNS/ngày) thì điểm KHÔNG ĐỔI (302 -> 297 loại). Máy
    // tìm kiếm đã hội tụ, thời gian đang thừa. Nên chạy beam thêm vài lượt là
    // miễn phí theo đúng nghĩa đen.
    //
    // CÁCH LÀM: không ép điểm xuất phát, không dựng tham lam. Chỉ CHE SỔ KHO —
    // giữ lại các quán quanh một "hạt giống" rồi để CHÍNH BEAM dựng tuyến tốt
    // nhất trong vùng đó. Ứng viên vừa khác nhau (khác vùng) vừa tốt (vẫn là
    // beam), đúng thứ chú thích trên đòi.
    //
    // CHỐT NGÂN SÁCH: pha này chạy tới 4x(số xe) lượt beam, mà một lượt beam có
    // thể phải DỰNG BẢNG tra (~2 ms/đích). Bản đầu không có chốt và làm hỏng test
    // ngân sách tí hon 5 ms (71 -> 4 phần). Nó chỉ đáng chạy khi còn giờ thật.
    const long long conLaiVaMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     deadlineRepair - std::chrono::steady_clock::now())
                                     .count();
    if (!patrolIdx.empty() && spotCell.size() >= 8 && conLaiVaMs >= 200) {
        // HẠT GIỐNG rải đều bằng lấy mẫu điểm-xa-nhất (farthest-point sampling).
        const int soHat = std::min<int>(static_cast<int>(patrolIdx.size()), 4);
        std::vector<int> hat;
        hat.push_back(0);
        while (static_cast<int>(hat.size()) < soHat) {
            int xa = -1, xaNhat = -1;
            for (size_t s = 0; s < spotCell.size(); ++s) {
                int gan = INT_MAX;
                for (int h : hat)
                    gan = std::min(gan, hex::hexDistance(match.destinations[s].pos,
                                                         match.destinations[h].pos));
                if (gan > xaNhat) { xaNhat = gan; xa = static_cast<int>(s); }
            }
            if (xa < 0) break;
            hat.push_back(xa);
        }
        // Mỗi vùng giữ ~1,5 lần phần chia đều, để các vùng CHỒNG LẤN — không cắt
        // cứng lãnh thổ (cắt cứng chính là [NK-17], đã đo ra trung tính).
        const size_t coVung = std::max<size_t>(
            4, (spotCell.size() * 3) / (2 * std::max<size_t>(1, patrolIdx.size())));
        for (int h : hat) {
            if (std::chrono::steady_clock::now() >= deadlineRepair) break;
            std::vector<std::pair<int, int>> theoGan;
            for (size_t s = 0; s < spotCell.size(); ++s)
                theoGan.emplace_back(
                    hex::hexDistance(match.destinations[s].pos, match.destinations[h].pos),
                    static_cast<int>(s));
            std::sort(theoGan.begin(), theoGan.end());
            std::vector<int> cheKho(spotCell.size(), 0);
            for (size_t i = 0; i < theoGan.size() && i < coVung; ++i)
                cheKho[theoGan[i].second] = team.stock[theoGan[i].second];
            for (int pi : patrolIdx) {
                if (std::chrono::steady_clock::now() >= deadlineRepair) break;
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
                                deadlineRepair,
                                reservePtr(),
                                giaTriMaiPtr,
                                bienAnToanXang,
                            truongQuanPtr};
                RouteResult r = beamSearchPatrol(ctx, team.agents[pi], cheKho, opts);
                if (r.pieces > 0 && routeValidForAgent(pi, r.actions))
                    routePool[pi].push_back(std::move(r));
            }
        }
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
                            reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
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

    // ---- 2b. Vá phủ loại bằng CHÈN ĐIỂM ----
    //
    // Tiêu chí #1 (số loại cả trận) và #2 (luỹ kế số loại mỗi ngày) xếp TRÊN số
    // phần, nên đây là pha quan trọng nhất về mặt luật.
    //
    // BẢN CŨ HỎNG: với mỗi loại còn thiếu nó gọi `runPass` DỰNG LẠI CẢ ĐỘI rồi
    // chỉ nhận nếu điểm toàn đội tăng. Đo trên 147 lượt (bản đồ, ngày) thì chỉ
    // cải thiện được 2,7%. Hỏng hai đường:
    //   - Quá đắt: m-3514/m-3380 chỉ kịp xét 1 loại, thử 1 lần rồi HẾT GIỜ, dù
    //     kế hoạch còn thiếu 10 loại.
    //   - Quá phá hoại: m-3393 đủ giờ, thử 28 lần, NHẬN 0 — ép một xe chạy đi lấy
    //     loại xa làm hỏng tuyến của nó, mất nhiều loại khác nên điểm không tăng.
    //
    // BẢN NÀY dùng toán tử CHÈN (cheapest insertion, chuẩn Team Orienteering):
    // giữ nguyên mọi xe khác, chèn quán của loại còn thiếu vào MỘT tuyến rồi dựng
    // lại đúng tuyến đó bằng buildRouteFromSpotOrder. Cơ chế tốt hẳn: nhận 2-6
    // lần/ngày thay vì 0, thử 200-326 lần trong cùng ngân sách thay vì 1-2, và
    // m-3380 ngày 0 lên 22 -> 25 loại.
    //
    // ĐO KẾT QUẢ CUỐI: A/B 49 bản đồ x 3 seed cho −1,20 phần (t=−0,46) và −0,04
    // loại (t=−0,02) — tức TRUNG TÍNH. Lý do: LNS ở sau vốn tự thêm loại ở 18,4%
    // số lượt nên đã gánh sẵn việc này.
    //
    // VÌ SAO VẪN GIỮ dù đo ra trung tính: bàn thử ngoại tuyến MÙ với thiếu hụt
    // tiêu chí #2 thật — trên m-3511/m-3512 nó báo 320/320 (kịch trần) trong khi
    // trận thật cho 314 và 303. Nên "trung tính" ở đây KHÔNG có nghĩa là vô ích,
    // chỉ có nghĩa là không đo được. Giữ pha này tốn khoảng 1 phần (tiêu chí #3,
    // không có ý nghĩa thống kê); gỡ nó có thể mất loại (tiêu chí #2, xếp TRÊN
    // #3) ở những tình huống bàn thử không tạo ra được — nhất là khi LNS bị đói
    // giờ. Đổi #2 lấy #3 là đổi ngược thứ tự luật.
    //
    // Thứ tự thử xe: theo khoảng cách lục giác từ chỗ xe KẾT THÚC tuyến tới quán
    // đó — xe gần nhất phải đi vòng ít nhất. Không phải hằng số chỉnh tay, chỉ là
    // xếp ứng viên có triển vọng lên trước để deadline cắt vào phần ít hứa hẹn.
    if (!patrolIdx.empty()) {
        std::set<int> daThu;  // loại đã thử mà không chèn được -> không thử lại
        while (std::chrono::steady_clock::now() < deadlineRepair) {
            std::set<int> covered = team.distinctTypesToday;
            for (int pi : patrolIdx)
                for (int b : best.routes[pi].brands) covered.insert(b);

            int target = -1;
            std::vector<int> targetSpots;
            for (size_t sIdx = 0; sIdx < spotCell.size() && target < 0; ++sIdx) {
                int b = match.destinations[sIdx].franchiseId;
                if (covered.count(b) || daThu.count(b)) continue;
                for (size_t s2 = 0; s2 < spotCell.size(); ++s2)
                    if (match.destinations[s2].franchiseId == b && team.stock[s2] > 0)
                        targetSpots.push_back(static_cast<int>(s2));
                if (!targetSpots.empty()) target = b;
            }
            if (target < 0) break;
            daThu.insert(target);
            if (std::getenv("HEX_DBG_VA"))
                std::fprintf(stderr, "[VA] ngay=%d thu loai=%d (%zu quan ung vien) daPhu=%zu/%zu\n",
                             match.currentDay, target, targetSpots.size(), covered.size(),
                             spotCell.size());

            bool nhan = false;
            for (int spot : targetSpots) {
                if (nhan || std::chrono::steady_clock::now() >= deadlineRepair) break;
                std::vector<int> byNear = patrolIdx;
                std::sort(byNear.begin(), byNear.end(), [&](int a, int b) {
                    auto dist = [&](int pj) {
                        int endCell = best.routes[pj].endCell >= 0
                                          ? best.routes[pj].endCell
                                          : hex::offsetToIndex(team.agents[pj].pos, g.width);
                        return hex::hexDistance(hex::indexToOffset(endCell, g.width),
                                                match.destinations[spot].pos);
                    };
                    return dist(a) < dist(b);
                });
                for (int pi : byNear) {
                    if (nhan || std::chrono::steady_clock::now() >= deadlineRepair) break;
                    // Sổ kho theo góc nhìn xe pi: trừ phần các xe KHÁC đã lấy.
                    std::vector<int> ledger = team.stock;
                    for (int pj : patrolIdx)
                        if (pj != pi)
                            for (int s2 : best.routes[pj].collected) --ledger[s2];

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
                                    deadlineRepair,
                                    reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
                    const std::vector<int>& base = best.routes[pi].collected;
                    // [NK-27] DỰNG TỪ *TẬP* QUÁN, không phải từ dãy có chèn.
                    //
                    // Bản cũ thử k+1 vị trí chèn, mỗi vị trí dựng lại cả tuyến
                    // theo ĐÚNG dãy đó — mà `buildRouteFromSpotOrder` bám cứng
                    // thứ tự và âm thầm bỏ quán không tới nổi, nên chèn vào giữa
                    // đẩy đuôi tuyến rụng theo. Xem chẩn đoán ngay dưới: chèn 1
                    // quán làm rơi 2 quán khác nên phép chèn bị từ chối đúng.
                    //
                    // Với tiêu chí #2 thì thứ tự KHÔNG quan trọng — chỉ tập quán
                    // ghé được mới quan trọng. `buildRouteFromSpotSet` tự chọn
                    // quán gần nhất còn lại ở mỗi bước, nên không còn đuôi để
                    // rụng, VÀ chỉ dựng tuyến MỘT lần thay vì k+1 lần.
                    {
                        std::vector<int> want = base;
                        want.push_back(spot);
                        RouteResult cand =
                            buildRouteFromSpotSet(ctx, team.agents[pi], want, ledger);
                        if (!routeValidForAgent(pi, cand.actions)) continue;
                        // ---- GỐC RỄ CỦA VIỆC KHÔNG PHỦ ĐỦ 32 LOẠI ----
                        //
                        // Đo 2026-08-28 (HEX_DBG_VA2, fixture m-4183): khâu vá
                        // này thử 5-16 loại mỗi ngày mà chỉ chèn được 0-5, và
                        //   tuChoi_khongHopLe = 0 ở MỌI NGÀY
                        // tức KHÔNG hề bị xăng hay bước chặn. Nó bị chặn vì:
                        //   ngay=2 xe=3 quan=3 | loaiNgay 31 -> 29 | tuyen 7 -> 5 quan
                        //   ngay=2 xe=5 quan=0 | loaiNgay 26 -> 23 | tuyen 5 -> 3 quan
                        // Chèn thêm 1 quán làm xe ĐÁNH RƠI 2 quán khác, nên tổng
                        // loại toàn đội GIẢM và phép chèn bị từ chối đúng.
                        //
                        // Lý do: `buildRouteFromSpotOrder` đi ĐÚNG thứ tự đưa
                        // vào, quán nào không tới nổi trong ngân sách thì bỏ qua.
                        // Chèn vào giữa làm cả đuôi tuyến lệch pha và rụng.
                        //
                        // ĐÃ THỬ VÀ BÁC BỎ (2026-08-28): gọi `localSearchSpotOrder`
                        // (2-opt + Or-opt, vốn chỉ dùng ở khâu LNS) ngay sau khi
                        // chèn, để quán mới được hấp thụ vào tuyến thay vì đẩy
                        // đuôi ra ngoài. Đo trên bàn đo chuẩn:
                        //   nhóm bệnh   LOAI 1576 -> 1560, phần 1975 -> 1894,
                        //               CHETXANG 0 -> 14
                        //   đối chứng   phần 1916 -> 1889
                        // Hỏng vì nó dựng lại tuyến 12 lần cho MỖI vị trí chèn
                        // thử, ngốn hết `deadlineRepair` nên khâu vá làm được ít
                        // việc hơn và các pha sau bị đói giờ.
                        //
                        // Hướng đúng nếu quay lại: giảm số lần dựng lại (chỉ tinh
                        // chỉnh ứng viên TỐT NHẤT trong các vị trí chèn, không
                        // tinh chỉnh từng vị trí), hoặc cấp riêng ngân sách cho
                        // khâu vá thay vì lấy chung.
                        std::vector<RouteResult> thu = best.routes;
                        thu[pi] = cand;
                        Score sc = teamScoreOf(thu);
                        if (sc > best.teamScore) {
                            best.routes = std::move(thu);
                            best.teamScore = sc;
                            nhan = true;
                            break;
                        }
                    }
                }
            }
        }
    }

    // ĐÃ THỬ VÀ BÁC BỎ (2026-08-28): pha sinh BỂ LỘ TRÌNH ĐA DẠNG THEO VÙNG.
    //
    // Nhắm vào một triệu chứng CÓ THẬT, đo được trên m-4183/m-4232: mỗi ngày bot
    // thu ~30 phần nhưng chỉ ra ~25 loại — tức ~5 lượt ghé TRÙNG quán đã có xe
    // khác phủ, trong khi ~7 quán KHÔNG AI TỚI. Chuyển được 5 lượt đó sang quán
    // chưa phủ là +5 loại/ngày = +50 điểm tiêu chí #2 cả trận.
    //
    // Và chú thích ngay dưới (2b') tự chỉ đúng chỗ: "bottleneck nằm ở khâu SINH
    // lộ trình... route pool sẵn có không đủ đa dạng để B&B khai thác thêm".
    //
    // Cách làm đã thử: với mỗi xe, ép sinh thêm 5 tuyến BẮT ĐẦU TỪ NHỮNG QUÁN
    // KHÁC NHAU rải đều theo khoảng cách, để B&B có lựa chọn phân công lãnh thổ
    // thật thay vì chọn giữa bảy tuyến na ná nhau.
    //
    // ĐO TRÊN BÀN ĐO CHUẨN:
    //   nhóm bệnh   LOAI 1577 -> 1574,  phần 1977 -> 1982   (đứng im)
    //   đối chứng   LOAI  840 ->  835,  phần 1923 -> 1884   (xấu đi)
    //
    // Vì sao hỏng: các tuyến ép-bắt-đầu-từ-một-quán được dựng tham lam nên chất
    // lượng thua hẳn tuyến của beam, B&B gần như không dùng cái nào; đổi lại
    // chúng ngốn `deadlineRepair` nên khâu vá phủ loại làm được ít việc hơn.
    //
    // Bài học: ĐA DẠNG KHÔNG ĐỦ — bể cần thêm ứng viên vừa khác nhau vừa TỐT.
    // Muốn vậy phải cho beam chạy lại với ràng buộc vùng, không phải dựng tham
    // lam. Đắt hơn nhiều, và chưa có bằng chứng là đáng.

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

        RecombineContext rctx{match.destinations,     team.stock, team.distinctTypesEver,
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

        // 88% (không phải 95%) — chừa phần cuối cho bước "vét cuối ngày" (2e),
        // thứ đã đo được là thu về phần MIỄN PHÍ mà LNS bỏ sót.
        const auto lnsDeadline =
            planStart + std::chrono::milliseconds(opts.timeBudgetMs * opts.lnsEndShare / 100);
        // [NK-34] Thoát sớm khi hội tụ — xem chú thích dài ở cuối vòng lặp.
        // Kiên nhẫn tính theo TỈ LỆ ngân sách LNS, không phải hằng số mili giây.
        const auto kienNhanLns = std::chrono::milliseconds(
            std::max<long long>(20, static_cast<long long>(opts.timeBudgetMs) *
                                        opts.kienNhanLnsPhanTram / 100));
        auto lanCuoiCaiThien = std::chrono::steady_clock::now();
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
            // ĐÃ THỬ VÀ BÁC BỎ [NK-36] (2026-09-10) — TOÁN TỬ RELOCATE LIÊN XE.
            //
            // Ý tưởng: hai toán tử trên đều "đập NGUYÊN TUYẾN của 1-3 xe rồi dựng
            // lại", còn `localSearchSpotOrder` chỉ đổi thứ tự TRONG MỘT tuyến —
            // không có nước nào chuyển MỘT quán từ xe này sang xe khác. Đã cài:
            // chọn xe A có quán, bốc một quán, chọn xe B chưa có quán đó, dựng
            // lại cả hai bằng buildRouteFromSpotSet với sổ kho riêng cho cặp,
            // nhận khi teamScoreOf tăng. Toán tử CÓ CHẠY (253-651 lượt/ngày,
            // thắng 4-37) nhưng đo ra trung tính.
            //
            // ĐO A/B GHÉP CẶP, TÁCH THEO LỚP BẢN ĐỒ (n=30):
            //   lớp DỄ (loại đã kịch trần):  phần +0,00 (t=0,00)  — 2 thắng/3 thua/4 hoà
            //   lớp KHÓ:                     loại +1,81 (t=1,42)  phần +3,24 (t=1,14)
            // Gộp với [NK-37]/[NK-38] rồi đo lại SẠCH so với mốc: loại −1,13
            // (t=−1,17), phần +0,50 (t=0,26). Không chứng minh được gì.
            //
            // VÌ SAO VÔ ÍCH — bóc phần thất thoát theo đúng công thức thể lệ trên
            // 5 trận thật cho thấy LƯỢT GHÉ PHÍ chỉ chiếm 1-3% (m-15257 là 7%,
            // cao nhất), còn "không ghé" + "thiếu xe" chiếm 70-90%. Relocate chữa
            // đúng cái 1-3% đó. Muốn ăn 70-90% kia thì phải có thêm LƯỢT GHÉ, mà
            // lượt ghé bị chặn bởi BƯỚC — xem [NK-39]/[NK-40]/[NK-41].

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
                // ĐÃ THỬ VÀ BÁC BỎ [NK-38] (2026-09-10): xếp hạng "xe tệ nhất"
                // theo ĐÓNG GÓP BIÊN — phần thực nhận nếu chia đều chỗ chồng lấn
                // (min(1, kho/số xe ghé)) cộng trọng số 50 cho loại mà CHỈ xe này
                // có. Lý lẽ: `r.pieces` thô không trừ chồng lấn nên xe chồng lên
                // quán đã hết kho vẫn "có công" và không bao giờ lọt vào nửa bị
                // tháo; và xe ít phần nhưng giữ loại độc nhất lại bị tháo trước.
                // Đo A/B sạch (gộp [NK-36]/[NK-37]): loại −1,13 (t=−1,17).
                // Chồng lấn thực tế chỉ chiếm 1-3% thất thoát nên vế (a) gần như
                // không có việc để làm, còn vế (b) đã được `teamScoreOf` chặn ở
                // khâu NHẬN rồi.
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
                            reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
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
                // ĐÃ THỬ VÀ BÁC BỎ [NK-37] (2026-09-10): đổi hai dòng dưới sang
                // `phanChanKho(...)` (số phần CHẶN THEO KHO như `teamScoreOf` đã
                // làm từ [NK-31]). Lý lẽ nghe vững — ở đây SA đang so hai bộ lộ
                // trình HOÀ tiêu chí #1/#2, và tổng thô ghi công cho cả sáu xe
                // chồng lên một quán kho 1. Nhưng đo A/B sạch gộp với [NK-36]
                // và [NK-38]: loại −1,13 (t=−1,17), phần +0,50 (t=0,26).
                // Đây là tiêu chí CHẤP NHẬN của SA, tức một thước đa dạng hoá chứ
                // không phải thước chấm điểm — dùng tổng thô ở đây không sai luật.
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
                    lanCuoiCaiThien = std::chrono::steady_clock::now();  // [NK-34]
                }
            }
            // ---- [NK-34] THOÁT SỚM KHI ĐÃ HỘI TỤ ----
            //
            // TIÊU CHÍ #4 chấm TỔNG thời gian phản hồi và phân định khi ba tiêu
            // chí trên hoà. Bot đang đốt trọn ngân sách MỌI ngày MỌI trận
            // (~12 920/14 650 ms), và đã THUA HẲN MỘT TRẬN vì thế: m-15250 hoà
            // tuyệt đối cả ba tiêu chí đầu với đội B (9 loại / 90 TC2 / 690 phần
            // — đúng 100% trần kho, không còn gì để lấy) rồi thua vì chậm hơn
            // 1 743 ms trên cả trận, tức 174 ms/ngày.
            //
            // MÀ THỜI GIAN ĐÓ LÀ THỪA: đo 2026-09-09, cho bot gấp 12 lần ngân
            // sách (1 505 -> 18 266 vòng LNS/ngày) thì điểm KHÔNG ĐỔI (302 ->
            // 297 loại). LNS hội tụ từ rất lâu trước khi hết giờ.
            //
            // Thêm bằng chứng từ đối thủ: team-A ở m-15252 chỉ dùng 5 774 ms/ngày
            // — nhanh gấp đôi bot — mà vẫn được 700 phần so với 708 của bot.
            //
            // NGƯỠNG THEO TỈ LỆ, không phải hằng số: chờ thêm `kTiLeChoCaiThien`
            // phần trăm ngân sách LNS kể từ lần cải thiện cuối. Bản đồ khó thì
            // LNS còn cải thiện liên tục nên nó chạy tiếp; bản đồ dễ hội tụ sớm
            // thì thoát sớm. Không có hằng số mili giây nào phải chỉnh tay.
            const auto bayGio = std::chrono::steady_clock::now();
            if (bayGio - lanCuoiCaiThien > kienNhanLns) break;
        }
    }

    // ĐÃ THỬ VÀ BÁC BỎ (2026-09-10) — PHA CẮT ĐOẠN ĐI VÒNG VÀO QUÁN ĐÃ CẠN.
    //
    // Ý tưởng: sau khi chốt bộ lộ trình, quán nào có nhiều xe ghé hơn kho thì bỏ
    // nó khỏi tuyến MỘT xe rồi dựng lại tuyến đó từ tập quán còn lại; chỉ nhận
    // khi điểm toàn đội tăng. Nhắm vào 14-33 lượt ghé phí mỗi trận, trong đó
    // 48-71% là xe ĐI VÒNG vào chứ không phải quán nằm sẵn trên đường.
    //
    // ĐO RA HỎNG — lượt phí TĂNG ở 3/4 bản đồ (truoc -> sau):
    //     m-22640  33 -> 29   phan 361 -> 355
    //     m-22618   8 -> 10   phan 344 -> 336   LOAI 300 -> 285
    //     m-15257  32 -> 36   phan/loai khong doi
    //     m-15250  21 -> 22   phan/loai khong doi
    //
    // VÌ SAO: bỏ một quán khỏi tuyến rồi dựng lại làm ĐỔI TOÀN BỘ tuyến đó (nó
    // chọn lại thứ tự ghé theo tập mới), nên các quán khác cũng xê dịch và có
    // thể va vào xe khác ở chỗ mới. Cắt một chỗ chồng lấn lại đẻ ra chỗ khác.
    // Muốn làm đúng thì phải tối ưu ĐỒNG THỜI cả đội, tức chính là bài toán mà
    // B&B/LNS đang giải — không phải một pha vá cục bộ.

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
    // LOI MU LOAI, sua 2026-09-07: hai pha cuoi duong ong (2e vet cuoi ngay va
    // 2f luoi an toan) dung `team.distinctTypesToday` lam tap "loai da phu hom
    // nay". Nhung tap do la trang thai LUC BAT DAU LAP KE HOACH — gan nhu luon
    // RONG, vi ke hoach ca ngay duoc lap trong mot lan. Nen `stepToNext(true)`
    // (nhanh "chi lay loai moi" cua rolloutNode) tuong MOI loai deu con thieu va
    // chi di toi quan GAN NHAT, thay vi di toi loai THAT SU con thieu.
    //
    // Do duoc bang `HEX_DBG_BOSOT` (cot LOAI_VOI_TOI) tren m-11585: nhieu ngay
    // con 5-6 loai chua phu ma xe VAN voi toi duoc bang buoc va xang con thua —
    // dung phan ma hai pha nay le ra phai nhat.
    std::set<int> everSauKH = team.distinctTypesEver;
    std::set<int> todaySauKH = team.distinctTypesToday;
    if (!patrolIdx.empty())
        for (int pi : patrolIdx)
            for (int b : best.routes[pi].brands) {
                everSauKH.insert(b);
                todaySauKH.insert(b);
            }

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
                            everSauKH,
                            todaySauKH,
                            stepsToday,
                            agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            agentProtectFuture(team.agents[pi].fuel),
                            perAgentDeadline,
                            reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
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

    // ---- 2e'. CẮT VỀ ĐIỂM AN TOÀN CUỐI CÙNG ----
    //
    // VẤN ĐỀ (đo 2026-08-27 bằng HEX_DBG_CHON trên fixture m-4232):
    //   ngay=1 xe=1 xangDau=32 xangCuoi=3  ready=0 duTruVeHub=22 phan=5
    //   ngay=1 xe=6 xangDau=64 xangCuoi=17 ready=0 duTruVeHub=20 phan=5
    // Xe vào ngày với THỪA xăng để về trạm (xe 6 có 64, cần 20) nhưng lộ trình
    // được chọn kết thúc ở chỗ không về nổi. Ngày hôm sau nó không đi đâu được
    // nữa, và cứ thế nằm chết tới hết trận: m-4232 mất 25 lượt xe-ngày,
    // m-4183 mất 8 — trên tổng 70.
    //
    // `readyHere` đã được xếp TRÊN `pieces` trong routeScore khi protectFuture
    // bật, nên lẽ ra không bao giờ chọn tuyến không an toàn khi có tuyến an
    // toàn. Việc nó vẫn xảy ra nghĩa là ở khâu chốt cuối, tuyến an toàn KHÔNG
    // CÒN trong tay để mà chọn. Bước này lấy lại nó bằng cách rẻ nhất: giữ
    // nguyên tuyến, chỉ CẮT BỚT đuôi cho tới điểm còn đủ xăng về trạm.
    //
    // Cắt thì mất vài phần HÔM NAY, nhưng xe sống để làm việc những ngày SAU.
    // Chỉ áp khi `protectFuture` bật (tức còn nhiều ngày phía trước); ngày cuối
    // không áp, cứ dốc toàn lực.
    //
    // Dùng lại đúng replayPrefix/finalizeNode đã có, không thêm thuật toán mới.
    if (!patrolIdx.empty() && !lastDay) {
        std::vector<int> ledgerAll = team.stock;
        for (int pi : patrolIdx)
            for (int s : best.routes[pi].collected) --ledgerAll[s];
        for (int pi : patrolIdx) {
            RouteResult& cur = best.routes[pi];
            if (cur.ready) continue;
            if (!agentProtectFuture(team.agents[pi].fuel)) continue;
            if (cur.collected.empty()) continue;
            std::vector<int> ledger = ledgerAll;
            for (int s : cur.collected) ++ledger[s];
            BeamContext ctx{match,
                            router,
                            spotCell,
                            spotAt,
                            everSauKH,
                            todaySauKH,
                            stepsToday,
                            agentFuelFloor(team.agents[pi].fuel),
                            lastDay,
                            true,
                            deadline,
                            reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
            // Thử các độ dài giảm dần: giữ được càng nhiều phần càng tốt.
            for (size_t giu = cur.collected.size(); giu-- > 0;) {
                if (std::chrono::steady_clock::now() >= deadline) break;
                BeamNode nut = replayPrefix(ctx, team.agents[pi], cur, giu, ledger);
                RouteResult ngan = finalizeNode(ctx, ledger, nut);
                if (!ngan.ready) continue;
                if (!routeValidForAgent(pi, ngan.actions)) continue;
                cur = std::move(ngan);
                break;
            }
            for (int s : cur.collected) --ledger[s];
            ledgerAll = std::move(ledger);
        }
    }

    // ---- 2e''. XE TÊ LIỆT THÌ ĐI NẠP XĂNG ----
    //
    // TÁC DỤNG PHỤ CỦA 2e' Ở TRÊN, đo trên trận thật m-4347: bản cắt lộ trình
    // xoá được cảnh cả đội nằm chết, nhưng đẩy xe sang trạng thái mới — SỐNG MÀ
    // TÊ LIỆT. Cột xăng đầu ngày:
    //   ngày 4 | [20, 28, 15, 20, 43, 16, 64, 12]
    //   ngày 5 | [18, 19, 15, 20, 14, 16, 64, 41]
    //   ngày 7 | [18, 19, 24, 20, 28, 16, 64, 44]
    // Xe 0 đứng nguyên 18, xe 1 nguyên 19, xe 3 nguyên 20 — nhiều ngày liền
    // không đổi một giọt. 17/70 lượt xe-ngày bỏ không.
    //
    // Vì sao: `ready` chỉ đòi "CÒN ĐỦ XĂNG VỀ TỚI TRẠM". Đứng yên cũng thoả điều
    // kiện đó, nên xe không có động lực nào để đi nạp. Nó an toàn tuyệt đối và
    // vô dụng tuyệt đối.
    //
    // ĐÃ THỬ Ở CHỖ KHÁC VÀ BỊ BÁC BỎ (2026-08-15): nới điều kiện mở nhánh "về
    // hub" ngay trong finalizeNode thành `!readyHere || (pieces == 0 && ...)`.
    // Đo ra +0,57 phần/trận (t=0,21) — vô hiệu. Chú thích tại route_build.hpp
    // ghi rõ hai lý do: chuyến đi nạp tốn trọn một ngày không thu được gì, VÀ
    // nhánh đó chạy thêm một vòng dò hub cho MỌI node không thu được gì, rất tốn
    // thời gian trong vòng lặp nóng.
    //
    // Bản này KHÁC ở hai điểm nên đáng đo lại:
    //  1. Đặt NGOÀI vòng lặp nóng — chỉ chạy một lần cho mỗi xe sau khi đã chốt
    //     kế hoạch, tức O(số xe) chứ không phải O(số node). Cái giá mà chú thích
    //     cũ cảnh báo biến mất hoàn toàn.
    //  2. Điều kiện 2e' ở trên là thứ MỚI TẠO RA trạng thái tê liệt này; phép đo
    //     2026-08-15 làm trong một thế giới mà xe chết hẳn (3,5% lượt đứng im),
    //     còn bây giờ là 24%.
    //
    // BẢNG ĐỘ PHÂN GIẢI CAO CHỈ CHO PHA NÀY [NK-23]. `router` dùng maxLabels=8.
    // Dijkstra ngược duyệt theo SỐ BƯỚC TĂNG DẦN, nên 8 nhãn ĐẾN TRƯỚC (ít bước
    // nhất) chiếm chỗ vĩnh viễn và luật đuổi ở offer() vứt mọi nhãn đến sau có
    // nhiều bước hơn — mà "đi vòng hơn để tốn ít xăng hơn" CHÍNH LÀ nhãn nhiều
    // bước/ít xăng. Nên bảng K=8 BÁO THỪA xăng tối thiểu ở 10-24% cặp (ô, đích),
    // trung bình thừa 4-5 xăng, cá biệt 20 (đo bằng tools/do_nhan.exe).
    //
    // Đúng lớp lỗi đó làm hỏng m-13950: xe 7 đứng chôn ở ô 736 với 17 xăng suốt
    // 6 ngày. Pha này CÓ chạy, CÓ nhận ra xe tê liệt, nhưng router K=8 trả 0
    // phương án tới cả hai hub (xăng tối thiểu bảng báo là 19 > 17), trong khi
    // đường thật chỉ tốn 17 xăng/34 bước. Trận tụt còn 261/320 loại.
    //
    // VÌ SAO KHÔNG NÂNG K TOÀN CỤC: đã đo, K=24 cho cả bot ra -4,70 loại
    // (t=-2,19; 27 cặp, lớp 64/64). Hai bản đồ mất nhiều nhất lại đúng là hai
    // bản đồ bị cắt cụt nhiều nhất — vì lớp chọn tuyến ở route_build.hpp lấy
    // PHƯƠNG ÁN AN TOÀN ĐẦU TIÊN, nên K lớn chỉ tổ đưa cho nó những tuyến "an
    // toàn nhưng dài gấp rưỡi" và xe đốt sạch ngân sách bước để giữ xăng.
    // Ở ĐÂY thì không có chuyện đó: xe đang thu 0 phần, đi nạp là việc duy nhất
    // đáng làm, nên tuyến rẻ xăng nhất đúng là tuyến cần. Bảng riêng cũng chỉ
    // dựng khi THẬT SỰ có xe tê liệt (~2 ms/đích, vài đích) nên gần như miễn phí.
    //
    // BẢNG NÀY DÙNG CHUNG VỚI 2e''' Ở DƯỚI [NK-24]. Cả hai pha đều là "đưa xe về
    // trạm nạp xăng", tức đều cần đúng cái đầu TIẾT KIỆM XĂNG của biên Pareto mà
    // bảng K=8 cắt mất. Dựng lười, chỉ khi thật sự có xe cần.
    std::unique_ptr<RouteTable> routerCuu;
    auto bangCuu = [&]() -> RouteTable& {
        if (!routerCuu) routerCuu.reset(new RouteTable(match, hubs, stepsToday, kNhanCuuTeLiet));
        return *routerCuu;
    };
    if (!patrolIdx.empty() && !lastDay) {
        for (int pi : patrolIdx) {
            RouteResult& cur = best.routes[pi];
            if (cur.pieces > 0) continue;                     // đang làm việc -> để yên
            if (team.agents[pi].fuel >= fuelCap) continue;      // đã đầy -> nạp vô nghĩa
            if (std::chrono::steady_clock::now() >= deadline) break;
            const int startCell = hex::offsetToIndex(team.agents[pi].pos, g.width);
            // CHỈ cứu xe THẬT SỰ TÊ LIỆT [NK-23]. Hai chốt trên quá rộng: xe còn
            // 60/64 xăng mà hôm nay tình cờ thu 0 phần (quán quanh đó đã hết)
            // cũng bị lùa đi nạp, tốn trọn một ngày cho việc vô nghĩa. Đó không
            // phải tê liệt — đó là hết việc.
            //
            // Tê liệt thật là ca m-13950: xăng xe XẤP XỈ ĐÚNG khoản dự trữ về
            // hub (17 và 17), nên `ready` thoả với dư địa BẰNG KHÔNG và mọi
            // tuyến di chuyển đều làm ready=0 — mà `ready` là khoá đầu của
            // routeScore dưới kProtectReadyHard, nên đứng yên thắng tất cả.
            // Dư địa bằng một nước đi địa hình xấu (3 xăng) là đủ để bắt trọn
            // lớp này mà không đụng vào xe chỉ đang hết việc.
            if (!hubReserve.empty() && startCell >= 0 &&
                startCell < static_cast<int>(hubReserve.size())) {
                const int duTru = hubReserve[startCell];
                if (duTru < kInf && team.agents[pi].fuel > duTru + 3) continue;
            }
            const uint32_t mask = bangCuu().activeMask(0);
            RouteResult tot = cur;
            for (const auto& hub : hubs) {
                if (hub.cell < 0 || hub.cell == startCell) continue;
                const auto phuongAn =
                    bangCuu().routes(startCell, team.agents[pi].fuel, mask, hub.cell, stepsToday);
                for (const auto& opt : phuongAn) {
                    if (opt.steps > stepsToday) continue;
                    RouteResult ung;
                    ung.actions.reserve(opt.cells.size());
                    for (int c : opt.cells) ung.actions.push_back(makeMove(c, g.width));
                    ung.endCell = opt.cells.empty() ? startCell : opt.cells.back();
                    ung.endFuel = fuelCap;  // kết thúc tại trạm -> nạp đầy
                    ung.usedSteps = opt.steps;
                    ung.ready = true;
                    if (!routeValidForAgent(pi, ung.actions)) continue;
                    tot = std::move(ung);
                    break;  // phương án ít bước nhất, router trả theo thứ tự tăng dần
                }
                if (tot.ready && tot.endFuel == fuelCap) break;
            }
            if (tot.endFuel > cur.endFuel) {
                cur = std::move(tot);
                ++soLanCuuTeLiet();
            }
        }
    }

    // ---- 2e'''. DÙNG BƯỚC THỪA ĐỂ VỀ NẠP ĐẦY ----
    //
    // BẰNG CHỨNG (đo 2026-08-27 trên fixture m-4183 bằng HEX_DBG_LOAI):
    // xăng đội đầu ngày quyết định số loại phủ được trong ngày, gần như tuyến tính
    //     448/448 xăng -> 32 loại      257 -> 28      208 -> 24
    //     308      -> 28               184 -> 21      155 -> 17
    // Mà bot chỉ giữ được 155-308 trên 448, và chỉ nạp thành công 21 lần trên 70
    // lượt (xe, ngày).
    //
    // Cùng lúc đó nó BỎ KHÔNG 34% SỐ BƯỚC (DUNGBUOC=65,7%). Tức xe thừa bước mà
    // thiếu xăng — đúng thứ đổi được cho nhau: sau khi làm xong việc trong ngày,
    // nếu còn bước thì đi nốt về trạm, kết thúc ngày với BÌNH ĐẦY thay vì với
    // đúng khoản dự trữ tối thiểu.
    //
    // KHÁC 2e'' ở trên: 2e'' THAY THẾ lộ trình của xe không thu được gì. Bước này
    // NỐI THÊM vào cuối lộ trình đang có, nên không mất một phần udon nào — chỉ
    // tiêu số bước vốn đang bỏ phí. Về mặt lý thuyết nó không thể làm xấu đi:
    // số phần hôm nay giữ nguyên, xăng ngày mai tăng.
    if (!patrolIdx.empty() && !lastDay) {
        for (int pi : patrolIdx) {
            RouteResult& cur = best.routes[pi];
            if (cur.endFuel >= fuelCap) continue;              // đã đầy
            if (cur.usedSteps >= stepsToday) continue;         // hết bước
            if (cur.endCell < 0) continue;
            if (std::chrono::steady_clock::now() >= deadline) break;
            const int conBuoc = stepsToday - cur.usedSteps;
            // ĐÃ THỬ VÀ BÁC BỎ (2026-09-08): dùng bảng độ phân giải cao
            // (`kNhanCuuTeLiet`) ở ĐÂY thay cho `router` K=8.
            //
            // Lý lẽ nghe rất vững: pha này là cơ chế nạp xăng cho xe ĐANG LÀM
            // VIỆC — chính lớp xe chết ở m-14355 (xe 3 và xe 7 vẫn thu 3
            // phần/ngày ngay trước khi cạn còn 0-1 xăng, nên pha 2e'' ở trên
            // không bao giờ chạm tới chúng). Mà bảng K=8 báo THỪA xăng tối thiểu
            // ở 10-24% cặp (ô, đích), đúng lúc cạn xăng thì sai số đó quyết định
            // "về được" hay "nằm chết" ([NK-23]).
            //
            // ĐO RA NGƯỢC LẠI — m-14355 hạt 11: CHETXANG 0 -> 4, phần 345 -> 319,
            // loại 294 -> 284.
            //
            // VÌ SAO: chốt duy nhất ở dưới là `opt.endFuel >= 2`. Bảng K=8 cắt
            // cụt đang VÔ TÌNH loại bỏ những chuyến "vừa đủ tới nơi"; bảng chính
            // xác tìm ra chúng, và chuyến nào cũng là canh bạc — tới nơi mà xe
            // tiếp liệu đã đi thì nằm chết ngay tại ô trạm. Đúng cơ chế mà chú
            // thích ngay dưới đã ghi (CHETXANG bật 1 -> 12).
            //
            // Cùng bài học với K=24 toàn cục (-4,70 loại, [NK-23]): nơi gọi bảng
            // KHÔNG BIẾT CÂN NHẮC RỦI RO, nên trần nhãn thấp đang đóng vai bộ lọc
            // rủi ro. Muốn nâng độ chính xác thì phải sửa khâu chấm rủi ro TRƯỚC.
            const uint32_t mask = router.activeMask(cur.usedSteps);
            for (const auto& hub : hubs) {
                if (hub.cell < 0 || hub.cell == cur.endCell) continue;
                if (hub.from > stepsToday) continue;
                bool xong = false;
                for (const auto& opt :
                     router.routes(cur.endCell, cur.endFuel, mask, hub.cell, conBuoc)) {
                    if (opt.steps > conBuoc) continue;
                    if (cur.usedSteps + opt.steps < hub.from) continue;  // tới trước khi trạm mở
                    // KHÔNG ĐÁNH CƯỢC CẢ BÌNH VÀO CHUYẾN VỀ TRẠM.
                    //
                    // Bản đầu đặt thẳng `endFuel = fuelCap`, tức coi như tới nơi
                    // là chắc chắn được nạp. Đo ra `CHETXANG` bật từ 1 lên 12:
                    // khi vì lý do nào đó không nạp được, xe nằm chết ngay tại
                    // ô trạm với 0 xăng — mất trắng những ngày còn lại.
                    //
                    // Nay đòi tới nơi vẫn còn xăng để tự đi tiếp. Chuyến nào
                    // phải vét tới giọt cuối thì không nhận.
                    if (opt.endFuel < 2) continue;
                    RouteResult noiThem = cur;
                    for (int c : opt.cells) noiThem.actions.push_back(makeMove(c, g.width));
                    noiThem.endCell = opt.cells.empty() ? cur.endCell : opt.cells.back();
                    noiThem.endFuel = fuelCap;  // kết thúc tại trạm -> nạp đầy
                    noiThem.usedSteps = cur.usedSteps + opt.steps;
                    noiThem.ready = true;
                    if (!routeValidForAgent(pi, noiThem.actions)) continue;
                    cur = std::move(noiThem);
                    xong = true;
                    break;  // router trả theo thứ tự ít bước dần
                }
                if (xong) break;
            }
        }
    }

    // ĐÃ THỬ VÀ BÁC BỎ [NK-41] (2026-09-10) — VÉT LẠI SAU KHI PHA CẮT CHẠY.
    //
    // KHOẢNG TRỐNG CẤU TRÚC LÀ CÓ THẬT, và vẫn đúng: pha `2e'` cắt cụt đuôi tuyến
    // để xe đủ xăng về trạm, giải phóng hàng chục bước; ba pha sau nó chỉ chữa xe
    // tê liệt / đi nạp xăng / xe trắng tuyến, KHÔNG pha nào vét lại. Còn pha vét
    // `2e` chạy TRƯỚC khi cắt nên không bao giờ thấy trạng thái sau cắt.
    //
    // Đo bằng HEX_DBG_BOSOT trên m-22618 (6 xe, 64 bước/ngày):
    //     ngay=5  xe ranh 6/6  buoc KHONG dung 173/384 = 45%  loai VOI TOI 22
    //     ngay=4  xe ranh 5    buoc KHONG dung 167/384 = 43%  loai VOI TOI 20
    //   `SOT_TU_DO = 0` ở MỌI ngày -> KHÔNG phải ràng buộc `ready`/xăng chặn.
    //
    // BẢN SỬA ĐÃ CÀI: thêm một lượt `replayPrefix` + `rolloutNode` SAU pha cắt,
    // chỉ nhận khi tuyến mới vẫn `ready` VÀ vẫn trên `max(dự trữ về trạm, sàn
    // tích trữ)` — nên không thể tái tạo đúng thứ `2e'` vừa phải cắt.
    //
    // CỔNG CƠ CHẾ MỞ TOANG (m-22618): bước bỏ phí 16% -> 6%, `SOT_READY` 24 -> 6,
    // `LOAI_VOI_TOI` 66 -> 3, phần 318 -> 343. Cơ chế chạy đúng như thiết kế.
    //
    // NHƯNG ĐIỂM KHÔNG THEO. A/B ghép cặp SẠCH (cây không lẫn thay đổi nào khác,
    // 6 bản đồ KHÓ x 5 hạt giống, n=30):
    //     LOAI  -1,93 (t=-1,25)  thang 11 / thua 18
    //     PHAN  +0,87 (t=+0,41)
    // Loại là tiêu chí #2, xếp TRÊN phần -> lỗ ròng.
    //
    // VÌ SAO — VÀ ĐÂY LÀ BÀI HỌC CHUNG CỦA CẢ BẢY THỬ NGHIỆM NGÀY 2026-09-10:
    // xăng KHÔNG reset mỗi ngày (`Match::startDay` chỉ đổ đầy ở currentDay==0) và
    // vị trí kết ngày CHÍNH LÀ vị trí xuất phát ngày mai. Nên mọi thứ bot làm
    // thêm HÔM NAY đều được trả bằng NGÀY MAI: xe lấp đầy bước rảnh sẽ kết ngày ở
    // chỗ xấu hơn với ít xăng hơn. [NK-36] (chia lại quán trong ngày), [NK-37/38]
    // (sửa thước chấm trong ngày), [NK-39/40] (sắp lại tuyến trong ngày), [NK-41]
    // (lấp bước rảnh trong ngày) và [NK-42] (nới giữ xăng cuối trận) — CẢ BẢY đều
    // là cải thiện MỘT NGÀY và cả bảy đều đo ra trung tính hoặc âm.
    //
    // KẾT LUẬN CHO NGƯỜI ĐI SAU: 16% bước bỏ phí là CÓ THẬT nhưng KHÔNG MIỄN PHÍ.
    // Dư địa còn lại không nằm trong ngày — nó nằm ở LẬP KẾ HOẠCH LIÊN NGÀY, thứ
    // planTeamDay hiện không có (mỗi ngày lập độc lập, không mô hình hoá ngày mai).
    // Đừng thử thêm toán tử một-ngày nào nữa trước khi có cái đó.

    // ---- 2f. LƯỚI AN TOÀN: xe không có tuyến nào thì luôn được một tuyến tham lam ----
    //
    // VÌ SAO CẦN: mọi pha ở trên đều dừng theo `deadline`, và `rolloutNode` cũng
    // trả về ngay khi `now >= ctx.deadline`. Nên khi hết giờ, xe chưa kịp được
    // dựng tuyến sẽ nhận tuyến RỖNG và ĐỨNG YÊN TRỌN NGÀY — không phải vì đứng
    // yên là tốt, mà vì không còn nhánh nào chạy nổi để nghĩ ra việc cho nó.
    //
    // Đo trên trận thật (log 2026-08-18):
    //   m-3368 ngày 8: chỉ kịp lập kế hoạch 103ms (ngày 7 và 9 đều 180ms) ->
    //     lệnh ra là [1,23,1,1,1,1,1,1], BẢY trên tám xe đứng yên, cả ngày được
    //     3 phần trong khi các ngày khác 102-122. Trận đó thua đúng 20 điểm loại.
    //   m-3395 ngày 0: cache còn lạnh -> [19,41,15,1,9,21,1,1], được 14 phần và
    //     mới 13 loại, trong khi ba đội kia phủ đủ 32 loại ngay ngày đầu. Thua
    //     đúng 19 điểm loại.
    // Hai trận đó là TOÀN BỘ số trận thua của nhóm 8 xe (2/13).
    //
    // Bước vét 2e ở trên KHÔNG lấp được chỗ này: nó `break` ngay khi hết giờ, và
    // đó chính là lúc lỗi xảy ra. Nên lưới này phải có MỐC THỜI GIAN RIÊNG.
    //
    // Chỉ chạy cho xe có tuyến RỖNG (không phải mọi xe), và chỉ nhận khi tuyến
    // mới thu được phần, giữ đủ dự trữ nhiên liệu và qua validate — nên không
    // bao giờ làm xấu đi so với đứng yên.
    //
    // ĐO: ở ngân sách BÌNH THƯỜNG là trung tính (42 cấu hình thật x 3 seed:
    // +0,61 phần t=0,19) — đúng như mong đợi, vì lúc đủ giờ thì không xe nào bị
    // bỏ rơi (chỉ 2/378 lượt). Nhưng ép ngân sách xuống 120ms để tái tạo cảnh
    // thiếu giờ có thật thì: số lượt (xe,ngày) CÓ VIỆC LÀM tăng 418 -> 634,
    // tức +9,0 lượt/trận (t=+5,66), tốt hơn ở 23/24 trận. Đây là bảo hiểm:
    // không tốn gì khi không cần, trả rất nhiều khi cần.
    if (!patrolIdx.empty()) {
        // Phần dôi ra ngoài ngân sách: 2% ngân sách ngày, tối thiểu 5ms. Nhỏ hơn
        // hẳn khoản đệm mà client trừ sẵn khỏi hạn nộp, nên không có nguy cơ nộp
        // trễ; và cái giá phải trả nếu KHÔNG chạy là mất trọn một ngày.
        const auto netDeadline =
            std::chrono::steady_clock::now() +
            std::chrono::milliseconds(std::max(5, opts.timeBudgetMs / 50));

        std::vector<int> ledgerNet = team.stock;
        for (int pi : patrolIdx)
            for (int s : best.routes[pi].collected) --ledgerNet[s];

        for (int pi : patrolIdx) {
            if (!best.routes[pi].actions.empty()) continue;  // đã có việc rồi
            if (std::chrono::steady_clock::now() >= netDeadline) break;
            // CỐ Ý dùng tập loại CŨ ở đây, khác hẳn pha vét 2e ([NK-18]).
            //
            // Lưới này chỉ chạy cho xe KHÔNG CÓ TUYẾN NÀO và chỉ được ~2% ngân
            // sách ngày. Việc của nó là "cho xe đang đứng im một việc gì đó
            // bằng mọi giá", không phải tối ưu. Đưa tập loại đúng vào đây làm
            // `stepToNext(onlyNewBrand)` bỏ qua quán GẦN để đuổi theo một loại
            // còn thiếu ở XA — mà với ngân sách vài mili-giây thì nó không tới
            // nơi. Bắt được bằng test_planner ("lưới an toàn phải giúp cả ngân
            // sách tí hon (5ms) chạm trần 71 phần": tụt còn 70).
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
                            netDeadline,
                            reservePtr(),
                            giaTriMaiPtr,
                            bienAnToanXang,
                            truongQuanPtr};
            RouteResult saved = harvestTour(ctx, team.agents[pi], ledgerNet, opts);
            if (saved.pieces > 0 &&
                saved.endFuel >= requiredFuelReserve(ctx, saved.endCell) &&
                routeValidForAgent(pi, saved.actions)) {
                for (int s : saved.collected) --ledgerNet[s];
                best.routes[pi] = std::move(saved);
            }
        }
    }

    // ĐÃ THỬ VÀ BÁC BỎ [NK-40] (2026-09-10) — SẮP LẠI THỨ TỰ BẰNG DP CHÍNH XÁC
    // Ở CUỐI ĐƯỜNG ỐNG.
    //
    // Ý tưởng: tập quán đã chốt nên bài toán thu về một TSP đường mở nhỏ (k<=12),
    // giải CHÍNH XÁC bằng DP tập con rồi dựng lại tuyến theo thứ tự đó; bước tiết
    // kiệm được chảy vào `rolloutNode` để vét thêm quán.
    //
    // ĐO TRÊN m-22640: 57 lần thử, **2 lần được nhận**. Nhật ký từng lần cho thấy
    // DP đúng là ngắn hơn nhiều (buoc 64->30, 63->43, 64->46) nhưng số quán thu
    // được KHÔNG đổi (5->5, 4->4) hoặc GIẢM, và điểm toàn đội không tăng.
    //
    // HAI LÝ DO, cả hai đều đã có bằng chứng sẵn trong cây mã:
    //  (a) BƯỚC VÀ XĂNG ĐỐI NGHỊCH (xem chú thích dài trong localSearchSpotOrder):
    //      đường bộ 1 bước/2 xăng, đồng bằng 2 bước/1 xăng. Tuyến ngắn hơn theo
    //      bước thường ĐẮT HƠN theo xăng, nên `fuelSum` trong composeScore tụt và
    //      điểm hoà-hoặc-kém. Ma trận MỘT CHIỀU theo bước không thể làm thước.
    //  (b) Bước tiết kiệm được KHÔNG TỚI ĐƯỢC quán nào: bộ đếm HEX_DBG_BOSOT trên
    //      cùng bản đồ cho SOT_KHONG chiếm gần hết còn SOT_READY=0-1, tức sau khi
    //      chốt kế hoạch hầu như không còn quán nào vừa với tới vừa giữ được
    //      `ready`. Một lượt ghé tốn ~11 bước mà tiết kiệm được ~8-10.
    //
    // KẾT LUẬN CHO NGƯỜI ĐI SAU: 12-14% "bước phí" đo được bằng TSP ngoại tuyến là
    // CÓ THẬT nhưng KHÔNG QUY ĐỔI ĐƯỢC thành phần. Muốn ăn khoản đó thì phải chọn
    // TẬP quán khác ngay từ đầu (bài toán orienteering toàn cục), không phải sắp
    // lại tập đã chốt.

    // ---- CHẨN ĐOÁN (HEX_DBG_BOSOT): PHẦN MIỄN PHÍ BỊ BỎ LẠI ----
    //
    // Với mỗi xe đã chốt kế hoạch mà còn thừa bước, hỏi đúng ba câu mà mọi pha ở
    // trên lẽ ra đã phải trả lời: còn quán nào CHƯA ghé mà đội vẫn còn kho không,
    // ghé được trong số bước/xăng còn lại không, và ghé xong có phá `ready` không.
    //
    //   SOT_READY  ghé được mà VẪN giữ ready -> LỖI TÌM KIẾM thuần tuý
    //   SOT_TU_DO  ghé được nhưng mất ready  -> giá của ràng buộc kết thúc ngày
    //   SOT_KHONG  không tới nổi             -> giới hạn vật lý
    //
    // Đây là bộ đếm đã chỉ ra [NK-16]: m-11585 có SOT_READY=17/30 và
    // SOT_TU_DO=0, tức phần bỏ lại KHÔNG do `ready` chặn. Giữ lại vì mọi bản sửa
    // nhắm vào tiêu chí #3 đều phải làm SOT_READY giảm. Không bật thì không tốn gì.
    // [NK-39] ĐÈN ĐO CƠ CHẾ: tuyến chốt lại dùng bao nhiêu bước so với TSP CHÍNH
    // XÁC trên đúng tập quán nó thu được. Chỉ bật khi đo — DP 2^k nên chặn k<=12.
    if (std::getenv("HEX_DBG_VONG") && truongQuanPtr && !patrolIdx.empty()) {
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

    if (std::getenv("HEX_DBG_BOSOT") && !patrolIdx.empty()) {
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
        // ... va cau hoi QUYET DINH cho tieu chi #2: nhung LOAI con thieu hom nay
        // co xe nao voi toi bang so buoc/xang CON THUA khong?
        //   LOAI_VOI_TOI > 0 -> con cho de tim kiem an diem (vet them la duoc)
        //   LOAI_VOI_TOI = 0 -> muon them loai phai doi CA CAU TRUC lo trinh,
        //                       khong phai vet them; moi ban sua kieu "tim ky
        //                       hon" deu se do ra trung tinh.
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

    // Ghi nghiệm ra để lần gọi sau trong CÙNG ngày nối tiếp được.
    if (ghiRa) {
        ghiRa->routes = best.routes;
        ghiRa->day = match.currentDay;
        ghiRa->agents = team.agents.size();
        ghiRa->chiPhiPassMs = chiPhiPassMs;
        ghiRa->passDaChay = passDaChay;
        ghiRa->passTong = totalPasses;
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
    // CHẨN ĐOÁN (bật bằng biến môi trường HEX_DBG_CHON) — in ra LỘ TRÌNH ĐƯỢC
    // CHỌN cho từng xe, để tìm chính xác ngày và xe vượt "điểm không thể quay
    // lại". Không bật thì không tốn gì.
    if (std::getenv("HEX_DBG_CHON")) {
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
