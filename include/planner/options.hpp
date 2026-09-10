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
    // Phần trăm thời gian LNS tối đa được phép dành cho BEAM (100 = không giới
    // hạn, tức luôn chạy beam — hành vi cũ trước 2026-08-14).
    //
    // VÌ SAO CẦN: profile thật cho thấy beam ăn 93% thời gian mỗi vòng lặp,
    // khiến cả ngày chỉ chạy được 42-94 vòng LNS. Ba toán tử còn lại
    // (harvest/SISR/2-opt) cộng lại chỉ ~5%, nên vòng lặp bỏ beam rẻ hơn cả chục
    // lần và tổng số vòng tăng vọt (42 -> 353/ngày). Đổi chất lượng mỗi vòng lấy
    // số lượng vòng là lời lớn ở bản đồ NHIỀU QUÁN TRÊN MỖI XE: đo trên 72 bản
    // đồ thật, 3 seed (n=216), +6,32 phần/trận toàn cục (t=+4,92), riêng 8 xe/32
    // quán +67,3 và 5 xe/32 quán +23,8.
    //
    // VÌ SAO ĐIỀU KHIỂN THEO THỜI GIAN, KHÔNG THEO XÁC SUẤT CỐ ĐỊNH: bản đầu
    // dùng xác suất cố định 6% và LỖ ở m-2161 — âm 10/10 seed, -10,2 phần/trận.
    // Bản đồ đó chỉ 3,7 quán mỗi xe (26 quán/7 xe) nên tuyến rất ngắn và beam
    // vốn đã rẻ sẵn; cắt nó đi chỉ mất chất lượng mà không đổi lấy thêm vòng lặp
    // nào đáng kể. Điều khiển theo THỜI GIAN THẬT tự xử lý cả hai chế độ mà
    // không cần nhận dạng bản đồ: beam đắt thì tự chạy thưa, beam rẻ thì tự chạy
    // dày. 50 chọn theo profile — tại mức xác suất 6% (mức tốt nhất đo được ở
    // nhóm nhiều quán) beam chiếm khoảng 49% thời gian, nên 50 tái tạo đúng chế
    // độ đó ở nơi nó đã được kiểm chứng, đồng thời tự nới ở nơi beam rẻ.
    //
    // Lưu ý phương pháp: mọi so sánh mức phải đo TRONG CÙNG MỘT LÔ. Đo khác lô
    // (tranh chấp CPU khác nhau) từng cho ra hai kết luận trái ngược nhau về
    // cùng một nhóm bản đồ, cả hai đều sai.
    int lnsBeamTimeShare = 50;

    // Mốc chia ngân sách một ngày (phần trăm của timeBudgetMs):
    //   [0, passTimeShare)            = các lượt pass (beam)
    //   [passTimeShare, repairTimeShare) = vá phủ loại + tái tổ hợp B&B
    //   [repairTimeShare, lnsEndShare)   = LNS
    //   [lnsEndShare, 100]               = dàn quân + vét cuối ngày
    // LNS chỉ ăn phần THỪA của hai pha đầu, nên khi pha đầu chạy hết hạn (bản đồ
    // khó) LNS gần như không chạy được vòng nào. Ba số này để đo lại tỉ lệ đó.
    //
    // 30/50 (khong phai 55/85): do tren 78 ban do THAT, 1 seed, cung binary.
    //   ngan sach 400ms: +35,4 phan/tran (se=10,3, t=3,44), loai TRUNG TINH
    //                    (+0,40, t=0,29) -> khong danh doi tieu chi #1/#2.
    //   ngan sach 4300ms: +0,46 phan (t=0,34), loai -0,01 -> KHONG hoi quy o
    //                     cau hinh that.
    // Ly do: hai pha dau khong dung het khoang cua no, no chi CHAN LNS. Cat bot
    // chi co tac dung tren ban do KHO (noi pha dau chay den han); ban do de xong
    // som nen khong doi gi. Da thu cat sau hon (25/45, 20/40, 15/30): lai bao
    // hoa tu ~25/45 nhung phuong sai tang (se 9,4 -> 13,5) nen khong lay.
    // lnsEndShare GIU 88: phan sau moc do la buoc "vet cuoi ngay" (2e), da do
    // duoc la ban sua THANG; 40/60/92 nhinh hon o mot phep do nhung lan vao dung
    // cho do nen bo.


    int passTimeShare = 30;
    int repairTimeShare = 50;
    int lnsEndShare = 88;

    // Ngưỡng "giữ sức" (agentProtectFuture): bật chế độ giữ nhiên liệu khi
    //     xăng_xe * protectDen  <  bước_còn_lại_cả_trận * protectNum
    // Mặc định 3/5 GIỮ NGUYÊN hành vi đã kiểm chứng bằng hai bug thật (m-0305,
    // m-0682) — đây chỉ là biến hằng số vốn nằm rải trong code thành tham số ĐO
    // ĐƯỢC, không đổi mặc định.
    //
    // VÌ SAO CẦN ĐO: ở lớp trận 64 bước / xăng 64 / 32 quán, ngưỡng này BẬT ở
    // MỌI ngày không phải ngày cuối (64*5=320 < 640*3=1920 ngay từ ngày 0), nên
    // nó là một hằng số chứ không còn là cơ chế phân biệt. Hệ quả đo được trên
    // 4 fixture thật (m-4344/4358/4475/4556, ngân sách thật 14,65s/ngày):
    //
    //   ngày CUỐI (protect TẮT vì lastDay)  phủ 32/32 loại với 244-282 xăng
    //   ngày GIỮA (protect BẬT)             phủ 22-29 loại với 199-372 xăng
    //
    // tức nhiều ngày giữa có NHIỀU xăng hơn ngày cuối mà phủ ÍT loại hơn. Cơ
    // chế: protect bật thì composeScore/routeScore xếp `ready` ("còn đủ xăng về
    // tới hub") LÊN TRÊN `pieces`, nên beam bỏ tuyến phủ thêm loại để lấy tuyến
    // kết thúc gần hub. Chênh lệch ~5-12 loại/ngày x 8 ngày = 40-100 điểm tiêu
    // chí #2 — đúng cỡ khoảng cách tới đối thủ đạt 311/320 ở m-4183.
    //
    // ĐÃ THỬ VÀ BÁC BỎ (2026-09-01): NỚI ngưỡng xuống 1/10 (tức gần như tắt
    // chế độ giữ xăng ở hai phần ba cuối trận), đúng theo suy luận "ngày cuối
    // làm được thì ngày giữa cũng làm được".
    //   tools/ab.sh, 8 fixture 64 bước THẬT (m-4183..4556) x 3 seed, ghép cặp,
    //   ngân sách thật 14,65s/ngày, n=24 cặp:
    //     LOẠI/ngày  −40,7 (t=−7,37)  B thắng 3 / thua 21
    //     PHẦN       −72,6 (t=−8,41)  B thắng 2 / thua 22
    // Sập đúng như lo ngại: xe tiêu sạch rồi nằm chết, mất luôn những ngày sau.
    //
    // CÙNG ĐỢT, cũng ĐÃ THỬ VÀ BÁC BỎ: nâng lên 2 xe tiếp liệu (đối thủ đạt
    // 311/320 ở m-4183 dùng đội hình 6+2, nên đây là giả thuyết có căn cứ).
    //   cùng bàn đo, n=24 cặp:
    //     LOẠI/ngày  +5,6 (t=+1,64)  → KHÔNG đủ bằng chứng
    //     PHẦN      −34,2 (t=−8,11)  → chắc chắn tệ hơn
    //
    // KẾT LUẬN của hai phép đo đó: khoảng trống 40-100 điểm tiêu chí #2 KHÔNG
    // lấy được bằng cách chỉnh lượng xăng (nới ngưỡng) hay đổi số xe tiếp liệu.
    // Nó nằm ở RÀNG BUỘC KẾT THÚC NGÀY: ngày cuối bot phủ 32/32 chỉ vì không
    // phải kết thúc trong tầm với của hub. Mà xe tiếp liệu — thứ tạo ra ràng
    // buộc đó — chỉ dùng 8% ngân sách bước của nó (đo trên m-4556: 54/640 bước,
    // đứng im trọn 6/10 ngày) DÙ DI CHUYỂN KHÔNG TỐN XĂNG. Hướng còn lại chưa
    // thử: cho xe tiếp liệu ĐI GẶP xe tuần tra (điểm hẹn di động, §6.4 của
    // HEXUDON_BOT_SPEC.md) thay vì bắt xe tuần tra quay về chỗ nó đậu.
    int protectNum = 3;
    int protectDen = 5;


    // CHO DAT DIEM HEN: dat theo TRONG TAM NHIEN LIEU CUA DOI thay vi 1-median
    // co trong so kho.
    //
    // Cong thuc cu bi so hang `sum(kho_quan * khoang_cach)` ap dao: 32 quan x
    // trong so ~5 x ~15 buoc ~ 2400, trong khi so hang keo ve phia xe tuan tra
    // chi 7 x 15 x 3 = 315 (13%). Ma kho HOI DAY MOI NGAY nen so hang do gan
    // nhu KHONG DOI ca tran -> diem hen dung yen. Do tren m-11584: xe tiep lieu
    // chon o 623 tu ngay 1 va KHONG NHUC NHICH 9 ngay lien, dung 8/640 buoc.
    //
    // Viec cua diem hen la ROT XANG, khong phai dung gan kho. Ban nay cham theo
    // dung viec do: tong XANG ma ca doi phai tieu de bo toi no.
    bool hubNearFleet = false;

    // Đ4 — GIÁ TRỊ NGÀY MAI thay cho `fuel` trong thước đo.
    //
    // Thước đo chấm một ngày bằng "hôm nay được gì", còn cả tương lai gói trong
    // đúng một bit `ready` cộng một khoá `fuel`. `fuel` là proxy cho "mai làm
    // được bao nhiêu" nhưng nó MÙ VỚI VỊ TRÍ: hai xe cùng còn 30 xăng, một đứng
    // giữa vùng dày quán, một ở góc bản đồ — thước đo hiện tại coi như nhau.
    //
    // Bật cờ này thì khoá đó thành `số LOẠI xe với tới được từ chỗ nó đứng với
    // lượng xăng nó còn` (xem `dungBangGiaTriMai` ở fields.hpp) — cùng đơn vị
    // với tiêu chí #2, và là thứ mà `fuel` vốn chỉ xấp xỉ.
    bool tomorrowValue = false;

    // Đ2 — KHOẢN DỰ TRỮ TÍNH TỚI TẦM VỚI CỦA XE TIẾP LIỆU, không tới ĐÚNG Ô nó đậu.
    //
    // Đo trên 18 trận thật (phantich/a6): khoản dự trữ — xăng mỗi xe phải giữ để
    // bò về được chỗ xe tiếp liệu — là 73-107 ở MỌI cấu hình, tức nó là thuộc
    // tính của HÌNH HỌC BẢN ĐỒ chứ không phải của bình xăng. Nhưng tính theo tỉ
    // lệ trên lượng xăng đội đang có:
    //     bình  64 -> 43-46% bị cầm -> TC2 78-83%
    //     bình 128 -> 16%           -> TC2 97%
    //     bình 192 -> 10%           -> TC2 100%
    // Đơn điệu hoàn hảo trên cả 18 trận. Đây là biến số duy nhất giải thích được
    // toàn bộ bảng, nên nó mới là đại lượng phải làm giảm.
    //
    // Dời điểm hẹn KHÔNG cắt được nó (đo: dự trữ 95 -> 109, xấu hơn — xem
    // `hubNearFleet`). Cách còn lại là sửa chính ĐỊNH NGHĨA: xe không cần bò tới
    // ĐÚNG ô xe tiếp liệu đậu, nó chỉ cần tới được chỗ mà mai xe tiếp liệu VỚI
    // TỚI. Mà xe tiếp liệu có `stepsToday` bước mỗi ngày, đi KHÔNG TỐN XĂNG, và
    // đo trên m-11584 nó dùng 8/640 bước cả trận.
    //
    // Số này là bán kính (theo BƯỚC của xe tiếp liệu) coi như nó sẽ đi tới.
    // 0 = hành vi cũ. Đặt vừa phải: xe tiếp liệu chỉ gặp được ~3-4 xe mỗi ngày
    // nên không được coi như nó với tới tất cả.
    int reserveSlackSteps = 0;

    // [NK-26] BIÊN AN TOÀN cộng vào khoản dự trữ khi chấm lộ trình ĐÃ HOÀN TẤT
    // (finalizeNode). 0 = hành vi cũ. Xem chú thích dài tại chỗ dùng: bất biến
    // cũ cho phép kết thúc ngày với dư ĐÚNG 0 xăng, và 10% lượt (xe,ngày) trên
    // 19 trận thật kết thúc với dư <= 2 — mỗi lượt là một lần tung đồng xu với
    // việc điểm hẹn dời chỗ. Cái giá bị chặn tự nhiên vì bot nghẽn BƯỚC chứ
    // không nghẽn xăng (thừa 36,6 xăng, thừa 0,0 bước mỗi lượt).
    //
    // QUÉT GIÁ TRỊ, ghép cặp 13 bản đồ x 3 hạt (n=39), cùng một binary chỉ khác
    // biến môi trường — LOẠI (B-A) và t:
    //     biên  6:  -0,18  (t=-0,18)   <-- MIỄN PHÍ, chốt ở đây
    //     biên  8:  -2,10  (t=-2,50)
    //     biên 10:  -2,44  (t=-3,28)
    //     biên 14:  -7,23  (t=-4,55)
    // Ở biên 6 cổng cơ chế MỞ mà không mất điểm: lượt nạp +1,08 (t=3,17), bước
    // dùng +0,83 (t=3,39), xăng cấp +3,23 (t=1,75); loại/phần trung tính.
    //
    // HẰNG SỐ TUYỆT ĐỐI, không co giãn theo dung tích bình — 13 bản đồ trên đã
    // trải từ 64 tới 128 xăng và 6 miễn phí trên cả dải. Ở bình rất lớn (200+)
    // nó thành không đáng kể, tức vô hại chứ không hại. Muốn cho co giãn thì
    // phải đo riêng, đừng suy ra.
    int bienAnToanXang = 6;

    // [NK-34] THOÁT SỚM KHI LNS ĐÃ HỘI TỤ — phần trăm ngân sách ngày dùng làm
    // "kiên nhẫn": nếu chừng ấy thời gian trôi qua mà nghiệm tốt nhất không khá
    // hơn thì dừng LNS và nộp luôn. 100 = không bao giờ thoát sớm (hành vi cũ).
    //
    // VÌ SAO CẦN: tiêu chí #4 chấm tổng thời gian phản hồi và phân định khi ba
    // tiêu chí trên hoà. Bot đốt trọn ngân sách MỌI ngày và đã THUA HẲN MỘT TRẬN
    // vì thế (m-15250: hoà tuyệt đối 9 loại/90 TC2/690 phần, thua vì chậm
    // 1 743 ms). Mà thời gian đó thừa — gấp 12 lần ngân sách không đổi điểm.
    int kienNhanLnsPhanTram = 20;

    // [NK-07] Xep `ready` ("con du xang ve toi diem hen") LEN DAU thuoc do lo
    // trinh — bien kha thi nhien lieu tu SO HANG thanh RANG BUOC. Xem cat nghia
    // day du tai routeScore va muc NK-07 trong NHAT_KY_TOI_UU.md.
    // BAT MAC DINH 2026-09-04 sau ba phep do doc lap, khong cai nao am:
    //   5 tran moi co xe nam chet (n=15) : LOAI +3,87 (t=3,59), phan trung tinh
    //   8 ban do 64 buoc cu    (n=24)    : LOAI +6,29 (t=2,43), PHAN +7,42 (t=2,08)
    //   4 tran da kich tran    (n=12)    : LOAI 0,00 (12/12 cap giong het) — khong dong toi
    // Xem [NK-07] trong NHAT_KY_TOI_UU.md. Dat false de quay lai hanh vi cu.
    bool hardFuelFeasible = true;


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
    //
    // SÀN 2 (không phải 1) khi đội có từ 2 xe tuần tra: ruinMax=1 làm
    // `pickCount` trong LNS suy biến thành phân phối [1,1], nên MỌI vòng lặp
    // chỉ tháo đúng 1 xe — trong khi cơ chế "đổi quán giữa 2 xe" (xe A buông
    // quán xa, xe B đang cùng bị tháo nhặt lại) chỉ tồn tại khi >=2 xe cùng
    // trống một lượt. Với ruinMax=1 cả một lớp lời giải bị loại vĩnh viễn bất
    // kể chạy bao lâu. round(patrolCount/3) tụt về 1 ở patrolCount<=4 — đúng
    // cấu hình 5 xe (4 tuần tra + 1 tiếp liệu) của 5 trận thật thua toàn bộ
    // m-2167/2169/2172/2173/2174, nơi số phần/ngày đứng im ~58% trần bất kể
    // trần hôm đó cao hay thấp (chữ ký của giới hạn cấu trúc, không phải
    // thiếu thời gian). Với patrolCount>=6 công thức cũ đã >=2 nên sàn này
    // KHÔNG đổi gì (patrolCount=7 -> 2, =8 -> 3, như cũ).
    opts.ruinMax = patrolCount >= 2
                       ? std::max(2, static_cast<int>(std::lround(patrolCount / 3.0)))
                       : 1;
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
    // Số vòng lặp LNS thật sự chạy được trong ngày (chỉ để ĐO, không tham gia
    // quyết định). Cần vì "thêm thời gian có giúp không" và "vòng lặp có đắt
    // quá không" là hai câu hỏi khác nhau — không đo thì chỉ đoán.
    long long lnsIterations = 0;
};

}  // namespace hexplanner
