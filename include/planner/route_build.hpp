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
#include "fields.hpp"
#include "traffic.hpp"

namespace hexplanner {
namespace detail {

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
    int protectFuture;  // 0/1/2 — xem composeScore
    std::chrono::steady_clock::time_point deadline;
    // Xăng tối thiểu để từ mỗi ô về tới hub gần nhất (minFuelToNearestHub).
    // nullptr khi đội KHÔNG có xe tiếp liệu — khi đó quay về dùng fuelFloor.
    const std::vector<int>* hubReserve = nullptr;
    // Đ4: bảng giá trị ngày mai (nullptr = không dùng, giữ khoá `fuel` cũ).
    const BangGiaTriMai* giaTriMai = nullptr;
    // [NK-26] BIÊN AN TOÀN cộng thêm vào khoản dự trữ, CHỈ khi chấm lộ trình đã
    // hoàn tất (finalizeNode) — KHÔNG áp lúc cắt tỉa tầng trung gian. Xem chú
    // thích tại chỗ dùng. 0 = hành vi cũ.
    int bienAnToan = 0;
    // [NK-39] Trường bước từ MỖI quán ra toàn bản đồ, dựng một lần mỗi ngày
    // (xem planTeamDay). Chỉ dùng để XẾP HẠNG ứng viên đổi thứ tự trong
    // `localSearchSpotOrder` — không thay thước đo. nullptr = hành vi cũ.
    const std::vector<StepField>* truongQuan = nullptr;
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

// ĐÃ THỬ VÀ BÁC BỎ (2026-08-17): siết nghĩa `ready` từ "đủ xăng về tới hub"
// thành "còn làm việc được ngày mai" (>= 25% ngân sách bước ngày quy ra xăng),
// chỉ áp ở finalizeNode chứ không áp khi cắt tỉa beam.
//
// Nhắm vào một ca CÓ THẬT: m-2893 xe PT#0 tụt 119 -> 11 -> 9 -> 7 -> 5 xăng rồi
// từ ngày 6 tới hết trận chỉ nhích 4 bước/ngày nhặt 1 quán, vì thước đo xếp số
// phần TRÊN xăng nên "nhích 4 bước lấy 1 phần" luôn thắng "đi nạp đầy bình".
//
// Đo ra VÔ HIỆU: 76 setup thật +0,12 phần/trận (t=0,13); arena 60 map -43 phần
// (trần điểm 91,01% -> 90,84%). Ngay cả nhóm xăng eo hẹp (xăng = bước/ngày,
// n=59) cũng chỉ +0,10 — không hơn nhóm xăng dư dả.
//
// (Lần thử đầu còn gộp ngưỡng vào requiredFuelReserve nên nó áp cả khi CẮT TỈA
// beam, làm beam ưu tiên nhánh nhiều xăng ở mọi tầng -> tuyến nông đi, hỏng
// ngay: m-2893 538->532, m-2160 448->439, m-2885 1293->1284. Tách ra chỉ áp ở
// khâu kết thúc thì hết hại nhưng cũng hết lợi.)
//
// BÀI HỌC QUAN TRỌNG HƠN: ca m-2893 thật ra KHÔNG phải lỗi định giá xăng. Trận
// đó ngày dài 1 GIÂY nên ngân sách nghĩ chỉ ~200-500ms, mà đo lại chính bản đồ
// đó cho thấy bot đạt 371-394 phần ở 200-400ms so với 546 phần ở 4300ms. Xe cạn
// xăng chỉ là TRIỆU CHỨNG của việc lập kế hoạch quá vội. Mọi phép đo tối ưu
// trong phiên này đều chạy ở 4300ms — sai chế độ.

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
        // ĐÃ THỬ VÀ BÁC BỎ (2026-08-27): đưa `pieces` LÊN TRƯỚC cờ giữ-xăng.
        //
        // Lý lẽ nghe rất vững: 8/10 trận thua với đối thủ thật là HOÀ KỊCH TRẦN
        // tiêu chí loại rồi thua ở số phần (m-4062 −48, m-4182 −51, m-4185 −42).
        // Khi loại đã phủ đủ, hai thành phần đầu bằng nhau, nên thứ tự hiện tại
        // xếp "giữ xăng" TRÊN "thu thêm phần" — nghe như phanh đúng lúc cần tăng
        // tốc. Sàn xăng lại rất cao: graduatedFuelFloor đòi giữ ~83% lượng xăng
        // HIỆN CÓ, tức mỗi lộ trình chỉ được tiêu ~17%.
        //
        // ĐO GHÉP CẶP (cùng binary, bật/tắt bằng biến môi trường, 2 bản đồ thua
        // ở số phần x 3 hạt giống): TỔNG −47 phần.
        //   m-4062: +10, −11, +12  -> +11 (nhiễu)
        //   m-4185: −37, −13, −8   -> −58 (nhất quán xấu)
        // Nên cái phanh này KHÔNG phải chỗ nghẽn — nó đang có ích thật. Khoảng
        // cách 3-7% ở số phần nằm ở chỗ khác, đừng thử lại hướng này.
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

// ĐÃ THỬ VÀ BÁC BỎ (2026-08-28): thêm ĐIỂM VỊ TRÍ KẾT THÚC vào ô cuối thước đo
// — hai lộ trình hoà mọi tiêu chí thì chọn cái kết thúc gần quán hơn.
//
// Lý lẽ: thể lệ cho kho MỌI QUÁN hồi đầy vào đầu mỗi ngày, nên chỗ xe đứng lúc
// hết ngày quyết định năng suất hôm sau; mà bot lập kế hoạch từng ngày rời rạc,
// vị trí kết thúc chỉ bị ràng buộc bởi dự trữ xăng chứ không hề được chấm điểm.
// Đặt ở ô CUỐI CÙNG nên về lý thuyết không đánh đổi mất gì.
//
// ĐO GHÉP CẶP (cùng binary, bật/tắt bằng biến môi trường, 3 bản đồ x 3 hạt
// giống, ngân sách 4000ms): −16 +5 −9 −30 +44 +12 −16 −30 +45
//   TỔNG +5 trên 4950 phần = +0,1%. Bốn cặp dương, năm cặp âm.
// Vô hiệu. Nhiễu một cặp tới ±45 nên phép đo này chỉ phân biệt được hiệu ứng
// lớn hơn ~2%; nếu có lợi ích thì nó nhỏ hơn thế.
// `endCell` = ô xe dừng lại. Cần cho Đ4 (giá trị ngày mai phụ thuộc VỊ TRÍ, chứ
// không chỉ lượng xăng còn); truyền -1 nếu nơi gọi không biết.
inline Score routeScore(const BeamContext& ctx, int newMatch, int newDaily, int pieces, bool ready,
                        int fuel, int t, int endCell = -1) {
    if (ctx.lastDay) return {newMatch, newDaily, pieces, -t, 0, 0};
    // Đ4: khoá "để dành cho ngày mai" đo bằng SỐ LOẠI với tới được từ chỗ dừng,
    // thay vì bằng lượng xăng thô. Cùng đơn vị với tiêu chí #2.
    if (ctx.giaTriMai && endCell >= 0) fuel = ctx.giaTriMai->giaTri(endCell, fuel);
    if (!(ctx.protectFuture & kProtectOn))
        return {newMatch, newDaily, pieces, ready ? 1 : 0, fuel, -t};

    // ---- [NK-07] KHA THI NHIEN LIEU LA RANG BUOC, KHONG PHAI SO HANG ----
    //
    // `ready` = "ket thuc ngay o cho con du xang ve toi diem hen". Trong moi
    // cong thuc chuan cua lop bai toan nay (multiple-depot fuel-constrained VRP
    // arXiv:1508.05968, Green VRP with alternative fuel stations, FCURP-MRS
    // arXiv:1805.04417) dieu kien "khong xe nao can xang tren duong di" la RANG
    // BUOC CUNG cua bai toan, khong bao gio la mot so hang trong ham muc tieu.
    //
    // O day no dang la khoa xep hang, va nam DUOI `newDaily`. Hau qua do duoc
    // tren tran that m-9540: ngay 3 xe 7 di tu o 94 (29 xang) toi o 825, ket
    // thuc voi 1 XANG o noi can 9 xang moi ve duoc hub, roi NAM CHET NGAY 4->9.
    // Doi mot loai hom nay lay ~20-25 diem tieu chi #2 cua nhung ngay sau.
    // Cung dau vet o m-9551 (xe 7 bon ngay, xe 3 hai ngay).
    //
    // Xep `ready` LEN DAU BANG bien no thanh rang buoc cung theo dung nghia tu
    // dien: moi lo trinh kha thi thang moi lo trinh bat kha thi, bat ke no phu
    // them bao nhieu loai. Va no TU CO DUONG LUI — khi xe khong con lo trinh
    // kha thi nao thi ca hai deu ready=0 va thu tu cu tiep tuc phan xu, khong
    // can code loc rieng, khong the lam xe dung im vi "khong tim duoc gi hop le".
    //
    // KHONG dung o beamScore (cat tia tang trung gian): lan thu 2026-08-17 da
    // gop nguong vao requiredFuelReserve nen no ap ca luc cat tia, lam beam uu
    // tien nhanh nhieu xang o MOI tang -> tuyen nong di -> hong ngay (m-2893
    // 538->532, m-2160 448->439). Chi ap o khau KET THUC lo trinh.
    if (ctx.protectFuture & kProtectReadyHard) {
        // ---- [NK-29] `ready` KHÔNG ĐƯỢC PHỦ QUYẾT MỘT LOẠI MỚI ----
        //
        // [NK-07] xếp `ready` lên đầu bảng và đo ra thắng thật (+3,87 tới +6,29
        // loại). Nhưng nó xếp TUYỆT ĐỐI: một tuyến ghé quán CHƯA AI PHỦ mà kết
        // thúc ở chỗ không về nổi trạm sẽ thua sạch một tuyến an toàn KHÔNG thêm
        // loại nào.
        //
        // ĐO TRÊN 6 TRẬN THẬT (2026-09-09), lớp 32 quán/32 loại (mỗi quán một
        // loại, nên "quán trùng" = mất trắng 1 điểm tiêu chí #2):
        //   319 lượt xe ĐI VÒNG tới quán đã có xe khác phủ
        //   trong đó 228 (71%) xảy ra khi VẪN CÒN quán chưa ai phủ trong tầm với
        //   -> ~38 lượt bỏ lỡ mỗi trận, trong khi khoảng thiếu tới 320 chỉ ~24
        // Tức lãng phí LỚN HƠN khoảng thiếu: 93% không phải trần.
        //
        // Cân lại cho đúng giá: mất một loại là mất CHẮC CHẮN 1 điểm tiêu chí #2;
        // kết thúc không an toàn chỉ là RỦI RO, và đã có hai lớp chặn khác —
        // biên an toàn [NK-26] ở finalizeNode, và pha cứu xe tê liệt 2e''
        // [NK-23]. Nên khoá đầu đổi từ `ready` thành `ready HOẶC phủ thêm loại
        // mới trong ngày`: tuyến an toàn và tuyến mở thêm loại cùng ở hạng nhất,
        // rồi mới so tiếp bằng newMatch/newDaily.
        //
        // ĐO RA XẤU, ĐÃ GỠ (2026-09-09). Bản thử: khoá đầu = `ready || newDaily>0`.
        // Thử nhanh 5 bản đồ (loại/ngày luỹ kế): 304->292, 293->292, 303->298,
        // 296->296, 297->302 — tổng −13.
        //
        // VÌ SAO LẬP LUẬN SAI: con số "228/319 lượt bỏ lỡ" dẫn ở trên tính tầm
        // với bằng SỐ BƯỚC, KHÔNG tính xăng. Mà ràng buộc thật của xe là *còn đủ
        // xăng về trạm*, không phải còn đủ bước. Nên phần lớn 228 lượt đó là
        // những lượt đi tới sẽ làm xe MẮC KẸT — đúng thứ [NK-07] chặn và đã đo ra
        // +3,87 tới +6,29 loại. Nới `ready` là undo [NK-07].
        //
        // Muốn đào lại hướng này thì phải đo lại tầm với theo XĂNG (minFuelTo tới
        // quán chưa phủ + minFuelToNearestHub từ đó), không phải theo bước.
        return {ready ? 1 : 0, newMatch, newDaily, pieces, fuel, -t};
    }
    return {newMatch, newDaily, ready ? 1 : 0, pieces, fuel, -t};
}

// Đánh giá một node như một lộ trình hoàn chỉnh: hoặc dừng tại chỗ, hoặc (nếu
// nhiên liệu dưới sàn) nối thêm chặng quay về hub để được nạp đầy cho ngày sau.
inline RouteResult finalizeNode(const BeamContext& ctx, const std::vector<int>& ledger,
                                const BeamNode& node) {
    uint32_t mask = ctx.router.activeMask(node.t);
    bool atHub = ctx.router.isHubCell(node.cell, mask);
    // ---- [NK-26] BIÊN AN TOÀN CHO ĐIỀU KIỆN KẾT THÚC NGÀY ----
    //
    // Bất biến cũ là `xăng cuối >= dự trữ`, biên BẰNG 0. Đo trên 1152 lượt
    // (xe, ngày) của 19 trận thật: 10% số lượt kết thúc với dư <= 2 xăng. Mỗi
    // lượt như thế là một lần tung đồng xu — khoản dự trữ tính theo điểm hẹn
    // HÔM NAY, mà điểm hẹn dựng lại mỗi ngày và dời chỗ tự do.
    //
    // Vết ở m-14355: xe 3 kết thúc ngày 3 với 12 xăng, dự trữ tại đó là 10 ->
    // `ready` thoả với dư đúng 2. Sang ngày 4 điểm hẹn dời, dự trữ tại CHÍNH ô
    // đó thành 17 -> 12 < 17, kẹt vĩnh viễn. Xe 7 y hệt. Trận còn 83% trong khi
    // cùng cấu hình bình thường đạt 95-98%; 3/6 xe nằm chết 5-6 ngày = mất 25%
    // năng lực đội. 4/19 trận dính lớp lỗi này.
    //
    // VÌ SAO CÁI GIÁ BỊ CHẶN: cũng trên 1152 lượt đó, bot NGHẼN BƯỚC chứ không
    // nghẽn xăng — thừa 0,0 bước và thừa 36,6 xăng mỗi lượt; 85% số lượt kết
    // thúc còn dư xăng nhưng hết sạch bước. Nên biên an toàn chỉ ràng buộc ~15%
    // số lượt đang thực sự eo hẹp, phần còn lại không bị chạm tới.
    //
    // VÌ SAO ĐẶT Ở ĐÂY chứ không trong `requiredFuelReserve`: lần thử
    // 2026-08-17 siết ngưỡng ngay trong `requiredFuelReserve` nên nó áp CẢ lúc
    // cắt tỉa tầng trung gian của beam, làm beam ưu tiên nhánh nhiều xăng ở mọi
    // tầng -> tuyến nông đi -> hỏng ngay (m-2893 538->532, m-2160 448->439).
    // `beamScore` gọi thẳng `requiredFuelReserve`, nên đặt biên ở finalizeNode
    // giữ nguyên khâu cắt tỉa và chỉ đổi cách chấm lộ trình ĐÃ HOÀN TẤT.
    bool readyHere = atHub || node.fuel >= requiredFuelReserve(ctx, node.cell) + ctx.bienAnToan;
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
                            node.t, node.cell);

    // ĐÃ THỬ VÀ BÁC BỎ (2026-08-15): nới điều kiện thành
    // `!readyHere || (node.pieces == 0 && node.fuel < fuelCapacity)` để xe RẢNH
    // cũng cân nhắc chuyến đi nạp xăng.
    //
    // Cơ chế là CÓ THẬT và đã xác nhận bằng đọc code + log: `readyHere` nghĩa là
    // "còn đủ xăng để VỀ TỚI hub", nên nhánh dưới đây chỉ mở khi xe ĐÃ KHÔNG CÒN
    // về nổi — tức quá muộn. Khi xe còn vừa đủ để về (trạng thái phổ biến), lựa
    // chọn đi nạp không bao giờ được đưa lên bàn cân. Đo trên log thật: xe PT#0
    // ở m-2161 giữ đúng 17 xăng và ĐỨNG IM TRỌN 6 NGÀY (ngày 3-8), bỏ phí 64
    // bước mỗi ngày, trong khi hub chỉ cách 12 xăng. Trên 72 trận đã lưu log,
    // 121/3423 = 3,5% số lượt (xe,ngày) là đứng im TRONG KHI còn quán có kho —
    // dồn đậm ở bản đồ có dung tích xăng ĐÚNG BẰNG ngân sách bước/ngày
    // (m-1646/1648/1656 tới 86% số lượt).
    //
    // NHƯNG SỬA XONG ĐO RA VÔ HIỆU: +0,57 phần/trận (t=0,21; thắng 16, thua 15,
    // hoà 9 trên 10 bản đồ có lãng phí thật x 4 seed). Lý do: chuyến đi nạp tốn
    // trọn một ngày không thu được gì, mà lượng xăng thêm không quy đổi thành đủ
    // phần ở các ngày sau — những xe đứng im thường nằm xa phần kho còn lại, mà
    // chỗ đó các xe khác đã phủ. Bỏ, vì nhánh này chạy thêm một vòng dò hub cho
    // MỌI node không thu được gì, tốn thời gian trong vòng lặp nóng mà không đổi
    // lấy điểm. Ghi lại để không thử lại lần nữa.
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
    // Chi xet du tru khi doi THAT SU co diem nap va con ngay mai de lo. Khong co
    // `hubReserve` thi `requiredFuelReserve` roi ve `fuelFloor` (~91% xang hien
    // co) va moi phuong an deu bi coi la khong an toan -> uu tien suy bien.
    const bool xetDuTru = ctx.hubReserve != nullptr && !ctx.lastDay;

    auto stepToNext = [&](bool onlyNewBrand) -> bool {
        if (std::chrono::steady_clock::now() >= ctx.deadline) return false;
        uint32_t mask = ctx.router.activeMask(node.t);
        int bestSpot = -1;
        double bestSteps = kInf;
        bool bestAnToan = false;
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
            // KIỂM MỐC DỪNG THEO TỪNG QUÁN, không chỉ ở đầu lượt gọi.
            //
            // Vòng này chạy tới 128 quán, và lượt `routes()` ĐẦU TIÊN cho mỗi
            // cặp (mask, đích) mới phải dựng cả một bảng Dijkstra đa nhãn — đắt
            // hơn nhiều so với 2,7 µs của một truy vấn đã có bảng. Kiểm một lần
            // ở đầu `stepToNext` rồi chạy trọn vòng có thể vượt hạn rất xa.
            //
            // Đo thật (m-3678, ngân sách bản nhanh 200ms + lưới an toàn 50ms):
            // lập kế hoạch mất 359ms và 298ms ở hai ngày, tức vượt ~130ms. Trước
            // đây lưới an toàn chỉ có 5ms nên mức vượt chìm trong nhiễu; khi nới
            // lên 50ms thì nó lộ ra và ăn vào đúng khoảng lề mỏng nhất của ngày
            // 1 giây.
            //
            // Đây là CÙNG bài học đã ghi ở beamSearchPatrol bên dưới ("kiểm
            // deadline theo TỪNG NODE, không chỉ đầu mỗi tầng"), chỉ là chưa
            // được áp cho vòng này.
            if (std::chrono::steady_clock::now() >= ctx.deadline) break;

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
            // ---- GIU KHOAN DU TRU NGAY TRONG LUC GAT ----
            //
            // Buoc gat tham lam von MU voi khoan du tru: no di toi quan gan
            // nhat bat ke toi noi co con bo ve duoc diem hen khong. Chi toi
            // `finalizeNode` moi phat hien, va luc do CA lan vet bi vut — vi noi
            // goi (pha 2e) doi `endFuel >= requiredFuelReserve`. Tuc MOT nuoc di
            // tham lam sai lam hong TOAN BO phan vet, ke ca khi co mot quan khac
            // vua an toan vua ghe duoc.
            //
            // Do bang `HEX_DBG_BOSOT` tren m-11585 ([NK-13]): 17/30 luot xe-ngay
            // con thua buoc VAN con quan ghe duoc ma khong pha `ready`.
            //
            // Nay quet ca bien Pareto va uu tien TUYET DOI phuong an con giu
            // duoc du tru; het cach an toan moi roi ve hanh vi cu (nen xe khong
            // bao gio dung im chi vi can than). Do [NK-16], n=18:
            //   LOAI +5,33 (t=+2,87)  PHAN +6,83 (t=+1,82)  XANGCAP +5,44 (t=+2,10)
            const auto& options = ctx.router.routes(node.cell, node.fuel, mask, ctx.spotCell[s], ctx.budgetSteps);
            const PathOption* chon = nullptr;
            bool chonAnToan = false;
            for (const auto& opt : options) {
                if (node.t + opt.steps > ctx.budgetSteps) continue;
                const bool anToan =
                    !xetDuTru || opt.endFuel >= requiredFuelReserve(ctx, ctx.spotCell[s]);
                if (!chon || (anToan && !chonAnToan)) {
                    chon = &opt;
                    chonAnToan = anToan;
                }
                if (chonAnToan) break;  // options xep theo buoc tang dan
            }
            if (chon) {
                double score = chon->steps - ledger[s] * 2.0;
                if ((chonAnToan && !bestAnToan) || (chonAnToan == bestAnToan && score < bestSteps)) {
                    bestSteps = score;
                    bestSpot = static_cast<int>(s);
                    bestOpt = *chon;
                    bestAnToan = chonAnToan;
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

// DỰNG TUYẾN TỪ MỘT *TẬP* QUÁN (không phải một DÃY) — dùng cho khâu vá phủ loại.
//
// VÌ SAO CẦN [NK-27]: `buildRouteFromSpotOrder` ở trên bám CỨNG thứ tự đưa vào,
// và quán nào không tới nổi trong ngân sách thì `continue` — ÂM THẦM RỤNG. Nên
// chèn một quán vào giữa dãy đẩy cả đuôi vượt ngân sách và đuôi rụng theo. Đo
// được (ghi tại pha 2b, 2026-08-28): chèn 1 quán làm xe ĐÁNH RƠI 2 quán khác,
// nên tổng loại toàn đội GIẢM và phép chèn bị từ chối — khâu vá thử 5-16 loại
// mỗi ngày mà chỉ chèn nổi 0-5.
//
// Mà với tiêu chí #2 thì THỨ TỰ KHÔNG QUAN TRỌNG, chỉ TẬP QUÁN ghé được mới
// quan trọng. Nên ở đây mỗi bước tự chọn quán CÒN LẠI ít bước nhất (nearest-next
// trên tập) thay vì bám dãy. Không còn "đuôi" để mà rụng.
//
// Rẻ hơn bản cũ chứ không đắt hơn: pha 2b trước phải thử k+1 vị trí chèn, mỗi vị
// trí dựng lại cả tuyến (12 lần dựng cho tuyến 11 quán). Bản này dựng ĐÚNG MỘT
// LẦN cho mỗi (xe, quán). Chi phí O(k^2) lần TRA BẢNG (~2,7 µs) với k~6-8 là
// không đáng kể so với một lần dựng tuyến.
inline RouteResult buildRouteFromSpotSet(const BeamContext& ctx,
                                         const hexsim::AgentState& agent,
                                         const std::vector<int>& want,
                                         const std::vector<int>& ledger) {
    BeamNode node;
    node.cell = hex::offsetToIndex(agent.pos, ctx.match.grid.width);
    node.fuel = agent.fuel;
    node.t = 0;
    // SÀNG BẰNG KHOẢNG CÁCH LỤC GIÁC TRƯỚC KHI TRA BẢNG. Bản đầu gọi
    // `router.routes()` cho MỌI quán còn lại ở MỖI bước (k^2/2 lần) và chậm thảm
    // hại — vì `routes()` không phải luôn ~2,7 µs: gặp cặp (mask, đích) MỚI thì
    // nó phải DỰNG BẢNG (~2 ms). Test ngân sách 5 ms tụt 71 -> 4 phần.
    // Nay chỉ tra bảng cho vài ứng viên gần nhất theo khoảng cách lục giác (rẻ,
    // không cần Dijkstra), nên số lần tra về mức tuyến tính như bản cũ.
    constexpr int kUngVienMoiBuoc = 3;
    std::vector<char> xong(want.size(), 0);
    const int W = ctx.match.grid.width;
    for (;;) {
        const uint32_t mask = ctx.router.activeMask(node.t);
        const auto oHienTai = hex::indexToOffset(node.cell, W);
        std::vector<std::pair<int, int>> gan;  // (khoảng cách lục giác, index)
        for (size_t i = 0; i < want.size(); ++i) {
            if (xong[i]) continue;
            const int spot = want[i];
            if (spot < 0 || spot >= static_cast<int>(ctx.spotCell.size())) { xong[i] = 1; continue; }
            if (spot < 128 && node.visited.test(spot)) { xong[i] = 1; continue; }
            if (ledger[spot] <= 0) { xong[i] = 1; continue; }
            gan.emplace_back(
                hex::hexDistance(oHienTai, hex::indexToOffset(ctx.spotCell[spot], W)),
                static_cast<int>(i));
        }
        if (gan.empty()) break;
        if (gan.size() > static_cast<size_t>(kUngVienMoiBuoc))
            std::partial_sort(gan.begin(), gan.begin() + kUngVienMoiBuoc, gan.end());
        else
            std::sort(gan.begin(), gan.end());

        int chonIdx = -1, chonSteps = std::numeric_limits<int>::max();
        PathOption chonOpt;
        const size_t thu = std::min<size_t>(gan.size(), kUngVienMoiBuoc);
        for (size_t j = 0; j < thu; ++j) {
            const int i = gan[j].second;
            const auto& options = ctx.router.routes(node.cell, node.fuel, mask,
                                                    ctx.spotCell[want[i]], ctx.budgetSteps);
            for (const auto& opt : options) {  // xếp theo bước tăng dần
                if (node.t + opt.steps > ctx.budgetSteps) continue;
                if (opt.steps < chonSteps) {
                    chonSteps = opt.steps;
                    chonIdx = i;
                    chonOpt = opt;
                }
                break;
            }
        }
        if (chonIdx < 0) {
            // Không ứng viên gần nào tới nổi -> loại chúng rồi thử lớp tiếp theo.
            for (size_t j = 0; j < thu; ++j) xong[gan[j].second] = 1;
            continue;
        }
        xong[chonIdx] = 1;
        collectAlongPath(ctx, ledger, node, chonOpt);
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

    // ĐÃ THỬ VÀ BÁC BỎ (2026-08-28): thay 12 nước bốc ngẫu nhiên dưới đây bằng
    // HẠ DỐC THẬT — dựng ma trận chi phí quán–quán một lần mỗi ngày (|quán| lượt
    // Dijkstra, ~3ms) rồi quét trọn lân cận (2-opt + Or-opt) bằng ma trận, chỉ
    // dựng lại tuyến thật để kiểm ứng viên tốt nhất mỗi vòng.
    //
    // Lý lẽ rất vững: với tuyến 7 quán, lân cận có 63 nước, nên 12 nước ngẫu
    // nhiên chỉ là lấy mẫu 19% một lượt — không phải tìm kiếm cục bộ. Và chú
    // thích ngay dưới đã đo được tuyến của bot dài GẤP ~4 LẦN mức lý thuyết.
    //
    // ĐO TRÊN BÀN ĐO CHUẨN (nhóm bệnh 2 bản đồ x 3 hạt giống, đối chứng 4 bản đồ):
    //   mốc               LOAI 1577  phần 1977 | đối chứng phần 1923
    //   ma trận theo BƯỚC LOAI 1494  phần 1825 | đối chứng phần 1935  CHETXANG 0->12
    //   ma trận theo XĂNG LOAI 1580  phần 1978 | đối chứng phần 1904
    // Không phương án nào lãi.
    //
    // LÝ DO GỐC, đáng nhớ hơn cả kết quả: TRONG GAME NÀY BƯỚC VÀ XĂNG ĐỐI NGHỊCH
    // NHAU. Bảng 1 cho đường bộ 1 bước/2 xăng còn đồng bằng 2 bước/1 xăng — đường
    // đi NHANH nhưng TỐN XĂNG GẤP BỐN. Nên tuyến ngắn nhất theo bước lại đắt nhất
    // theo xăng, và ngược lại. Một ma trận vô hướng duy nhất KHÔNG thể làm xấp xỉ
    // cho hàm mục tiêu thật; theo bước thì giết bản đồ eo hẹp xăng, theo xăng thì
    // mất lợi ở bản đồ dư xăng.
    //
    // Đó cũng là lý do bản gốc dùng thẳng bộ định tuyến (vốn xử lý cả hai chiều)
    // thay vì ma trận khoảng cách — lựa chọn thiết kế đó ĐÚNG, không phải làm ẩu.
    // Muốn đi tiếp thì phải là xấp xỉ HAI CHIỀU (bước và xăng), không phải một số.
    // ĐÃ THỬ VÀ BÁC BỎ [NK-39] (2026-09-10) — QUÉT TRỌN LÂN CẬN BẰNG MA TRẬN BƯỚC.
    //
    // Ý tưởng (nghe rất vững, và chú thích ngay trên còn tự gợi ý): 12 nước bốc
    // ngẫu nhiên chỉ là lấy mẫu 19% lân cận của tuyến 7 quán, mà mỗi nước lại
    // phải DỰNG LẠI TUYẾN THẬT. Thay bằng: dựng một ma trận bước quán-quán mỗi
    // ngày (|quán| lượt Dijkstra, ~1-3 ms), quét TRỌN 63 nước 2-opt/Or-opt bằng
    // ma trận (~450 phép cộng), rồi chỉ dựng thật 3 ứng viên tốt nhất, lặp 4
    // vòng, có nhận cả nước đi ngang bình nguyên (điểm hoà mà ít bước hơn).
    //
    // ĐO A/B GHÉP CẶP, 10 bản đồ x 3 seed:
    //     LOAI  -1,13 (t=-1,26)   PHAN +0,87 (t=0,36)   CHETXANG 0 -> 1
    // Loại là tiêu chí #2, xếp TRÊN phần — nên đây là lỗ ròng.
    //
    // VÌ SAO HỎNG, đúng như chú thích 2026-08-28 ngay dưới đã cảnh báo: ma trận
    // MỘT CHIỀU theo BƯỚC thiên vị tuyến TỐN XĂNG (đường bộ 1 bước/2 xăng, đồng
    // bằng 2 bước/1 xăng). Xếp hạng bằng nó thì ba ứng viên được dựng thật đều
    // là loại tốn xăng, `fuelSum` tụt, và ở bản đồ eo hẹp thì đẻ ra xe chết xăng.
    //
    // BA PHÉP ĐO ĐI KÈM, đáng nhớ hơn cả kết quả A/B (đèn đo HEX_DBG_VONG, còn
    // giữ trong day_plan.hpp):
    //   1. Tuyến bot dài hơn TSP CHÍNH XÁC trên cùng tập quán 12-14% — có thật.
    //   2. Nhưng sắp lại chính xác cũng không đổi được thành phần: xem [NK-40].
    //   3. Bot đã đi 1,80-1,97 bước/nước đi (sàn đồng bằng là 2,0) và dùng đường
    //      bộ gấp 1,2-3,5 lần tỉ lệ có trên bản đồ. Không còn gì để vắt ở đây.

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
        // ĐÃ BỎ (2026-08-26): nạp xăng GIỮA LÚC ĐANG RỜI ô, tức
        //     if (mc.steps >= 2 && hubFromAt(node.cell) <= node.t + mc.steps - 1)
        //
        // Thể lệ mục 53 đòi "ở CÙNG Ô trong MỘT HOẶC NHIỀU BƯỚC"; xe đang giữa
        // một nước đi thì không thoả. Bằng chứng đầy đủ (m-4182 ngày 9, xe 2,
        // bước 114) ghi ở hexwire::validateEncodedPlan.
        //
        // PHẢI bỏ ở ĐÂY nữa, không chỉ ở validator: nếu bộ dựng lộ trình vẫn tin
        // luật cũ thì nó sinh ra tuyến mà chính validator của ta loại — bản cải
        // thiện bị vứt và ta rơi về bản nhanh, tệ hơn cả trước khi sửa.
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
            //
            // ĐÃ THỬ VÀ BÁC BỎ (2026-09-10) — thêm chốt `&& !ctx.lastDay`.
            //
            // Lý lẽ: xăng còn lại sau ngày cuối đáng ĐÚNG BẰNG 0 (trận kết thúc
            // ngay sau đó), mà chuyến về trạm tốn BƯỚC — thứ duy nhất thật sự
            // khan hiếm (đo được: thừa 0,0 bước và thừa 36,6 xăng mỗi lượt
            // xe-ngày). Và bốn pha nạp xăng khác (2c, 2e'', 2e''', bể tuyến theo
            // vùng) đều đã có chốt lastDay, chỉ nhánh này thiếu. Triệu chứng có
            // thật: m-15270 ngày cuối tổng xăng đội tuần tra TĂNG 2213 -> 2280,
            // tức có xe đi nạp đầy rồi hết trận.
            //
            // ĐO RA: -0,94 loại (t=-0,92), -0,11 phần — trung tính, dấu âm.
            // n=36 (12 bản đồ x 3 hạt giống).
            //
            // VÌ SAO LẬP LUẬN ĐÚNG MÀ BẢN SỬA HỎNG: nhánh này KHÔNG CHỈ để nạp
            // xăng — dọc đường tới hub xe vẫn thu udon ở mọi quán đi ngang qua
            // (collectAlongPath). Chốt lastDay xoá CẢ LỰA CHỌN TUYẾN chứ không
            // phải chỉ xoá động cơ nạp. Muốn làm đúng thì giữ nhánh nhưng bỏ
            // phần thưởng "đầy bình" ở ngày cuối, chứ không chặn nhánh.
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
        // ĐÃ THỬ VÀ BÁC BỎ [NK-43] (2026-09-10) — cắt tỉa beam theo `requiredFuelReserve
        // + bienAnToan` cho khớp với chuẩn `ready` mà finalizeNode dùng.
        //
        // Lý lẽ: `beamScore` xếp cờ "còn đủ xăng" TRÊN số phần nhưng dùng ngưỡng
        // TRẦN, trong khi `ready` đòi thêm +6 — nên beam dẫn đường tới nhánh
        // "trông an toàn" mà lúc chốt lại bị đánh dấu không ready, rồi pha 2e'
        // chặt cụt. Đo được 15-19 nhát chặt mỗi trận, mỗi nhát lấy 26-46 bước và
        // tới 3 quán (có ca `buoc 16->0 quan 2->0`: xe không làm gì cả ngày).
        //
        // CỔNG CƠ CHẾ KHÔNG MỞ: số nhát chặt 19->12 (m-24936), 15->15 (m-24942),
        // 3->4 (m-24949). Vì `beamScore` chỉ XẾP HẠNG anh em cùng tầng chứ không
        // loại bỏ; siết ngưỡng thì cả tầng cùng rớt cờ và thứ tự lại rơi về số
        // phần như cũ. Muốn có tác dụng phải LOẠI HẲN nhánh không an toàn — đúng
        // thứ đã hỏng ở thời m-0638 (xe đứng im vì quá cẩn thận).
        //
        // KẾT LUẬN: nhát chặt của 2e' là ĐÚNG — tuyến đó thật sự không về nổi
        // trạm. Không vá được bằng cách siết tìm kiếm (NK-43) cũng không vá được
        // bằng cách vét lại sau khi chặt (NK-41). Muốn hết chặt thì vị trí ĐIỂM
        // HẸN và các TUYẾN phải được quyết cùng lúc, chứ không phải tuần tự như
        // hiện nay (pass 0 lập tuyến theo hub cũ -> pass 1 dời hub -> tuyến thành
        // không an toàn -> 2e' chặt).
        if (static_cast<int>(children.size()) > opts.beamWidth) children.resize(opts.beamWidth);
        for (const auto& child : children) {
            RouteResult candidate = finalizeNode(ctx, ledger, child);
            if (candidate.score > best.score) best = candidate;
        }
        frontier = std::move(children);
    }
    return best;
}

}  // namespace detail

}  // namespace hexplanner
