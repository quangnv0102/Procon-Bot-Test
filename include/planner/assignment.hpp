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
#include "day_plan.hpp"

namespace hexplanner {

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

    // ---- CHỌN XE TIẾP LIỆU BẰNG k-MEDIAN THAM LAM, KHÔNG PHẢI TOP-k CỦA 1-MEDIAN ----
    //
    // BUG THẬT (2026-09-01). Bản cũ lấy `refuels` xe đầu bảng `central`, tức
    // lấy k nghiệm tốt nhất của bài toán MỘT điểm hẹn. Đúng khi k=1, SAI hẳn
    // khi k>=2: k xe trung tâm nhất gần như luôn CHỤM VÀO NHAU quanh trọng tâm
    // bản đồ, nên hai điểm hẹn trùng chỗ = gần như chỉ có một.
    //
    // Đo trên chính fixture thật:
    //   m-4183: hai xe trung tâm nhất ở ô 368 và 370 — CÁCH NHAU 2 Ô
    //   m-4556: ô 714 và 789 — cách nhau 12 ô
    // trong khi bản đồ 32x32 cần hai điểm hẹn cách nhau ~21-32 ô mới phủ được
    // hai vùng. Khoảng cách trung bình giữa các điểm xuất phát là 15-18 ô, tức
    // luật cũ chọn ra cặp GẦN NHAU HƠN cả cặp ngẫu nhiên.
    //
    // Hậu quả về mặt ĐO ĐẠC (nghiêm trọng hơn cả hậu quả trong trận): mọi phép
    // A/B so "1 xe tiếp liệu" với "2 xe tiếp liệu" đều thử phương án 2 xe ở
    // DẠNG TỆ NHẤT của nó, nên kết luận "2 xe tệ hơn" không có giá trị. Đúng
    // trận m-4183 có một đội dùng 6 tuần tra + 2 tiếp liệu và đạt 311/320 tiêu
    // chí #2, trong khi ta được 134.
    //
    // Thay bằng k-median tham lam chuẩn: mỗi lượt chọn xe làm GIẢM NHIỀU NHẤT
    // tổng khoảng cách từ mỗi quán tới điểm hẹn GẦN NHẤT. Với k=1 nó cho đúng
    // xe mà luật cũ cho (cùng là 1-median) nên KHÔNG đổi hành vi ở cấu hình đã
    // kiểm chứng; chỉ k>=2 mới khác.
    auto kindsFor = [&](int refuels) {
        std::vector<hexsim::VehicleType> kinds(agents, hexsim::VehicleType::Patrol);
        const int maxPick = std::min(refuels, std::max(0, agents - 1));
        std::vector<long long> nearest(destinations.size(),
                                       std::numeric_limits<long long>::max() / 4);
        for (int r = 0; r < maxPick; ++r) {
            int pick = -1;
            long long pickSum = std::numeric_limits<long long>::max();
            for (int i = 0; i < agents; ++i) {
                if (kinds[i] == hexsim::VehicleType::Refuel) continue;
                long long sum = 0;
                for (size_t d = 0; d < destinations.size(); ++d)
                    sum += std::min(nearest[d], static_cast<long long>(
                                                    hex::hexDistance(starts[i], destinations[d].pos)));
                if (sum < pickSum) {
                    pickSum = sum;
                    pick = i;
                }
            }
            if (pick < 0) break;
            kinds[pick] = hexsim::VehicleType::Refuel;
            for (size_t d = 0; d < destinations.size(); ++d)
                nearest[d] = std::min(nearest[d], static_cast<long long>(hex::hexDistance(
                                                      starts[pick], destinations[d].pos)));
        }
        return kinds;
    };
    (void)central;  // giữ lại bảng để dễ đối chiếu khi gỡ lỗi; k-median ở trên không dùng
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
    // ---- HAI XE TIẾP LIỆU KHI MỘT HUB KHÔNG PHỦ NỔI BẢN ĐỒ ----
    //
    // Công thức trên chỉ bao giờ trả về 0 hoặc 1, và chú thích ngay trên đã ghi
    // rõ giới hạn đó: "giả định 1 xe tiếp liệu là đủ biến nhiên liệu thành vô
    // hạn cho mọi xe thu — đúng khi mọi xe ghé được hub, chưa kiểm chứng trên
    // bản đồ CỰC RỘNG với quán rải rác... cách đúng là kiểm HÌNH HỌC (quán có
    // nằm trong tầm fuelCap/2 của hub không), KHÔNG phải dùng lại mô phỏng rẻ."
    //
    // Đây đúng là ca đó. Phép thử: với điểm hẹn tốt nhất có thể chọn, ĐẾM SỐ
    // LOẠI không có quán nào nằm trong tầm `fuelCap/2` bước. Đo trên 32 setup
    // thật (2026-09-07) nó tách sạch, có cả khoảng trống tự nhiên giữa 2 và 4:
    //
    //     0 loại ngoài tầm  -> TC2 94-100%  (16 trận: mọi trận 100/100, 64/128,
    //                                        64/192, và 64/64 ít loại)
    //     1-2 loại          -> hỗn hợp      (bản đồ nhỏ / ít xe)
    //     >=4 loại          -> TC2 78-93%   (11 trận, KHÔNG trận nào đạt trần —
    //                                        toàn bộ là lớp 64/64 với 32 loại)
    //
    // Đếm theo LOẠI chứ không theo QUÁN: tiêu chí #2 đếm loại, và tỉ lệ quán
    // phủ được KHÔNG tách được lớp này (bản đồ 8 quán/64 xăng cũng chỉ phủ 88%
    // mà đã kịch trần — thêm xe tiếp liệu ở đó chỉ tổ mất phần).
    //
    // ĐIỀU KIỆN SỐ TÁC NHÂN: chỉ áp khi đội có >= 8. Bớt một xe thu là mất
    // 1/7 năng lực; ở đội 5 xe thì mất 1/4 — m-11567 có 4 loại ngoài tầm nhưng
    // chỉ 5 tác nhân, và luật này cố ý KHÔNG đụng tới nó.
    //
    // Chi phí: |quán| lượt Dijkstra bán kính fuelCap/2, chạy MỘT LẦN trước
    // trận. Bộ chọn cũ từng mô phỏng trọn cả trận cho mỗi phương án, nên đây
    // rẻ hơn nhiều bậc.
    if (minRefuels == 1 && agents >= 8 && !destinations.empty()) {
        const int banKinh = std::max(0, fuelCapacity) / 2;
        std::map<int, std::vector<int>> quanTheoLoai;
        for (const auto& d : destinations)
            quanTheoLoai[d.franchiseId].push_back(hex::offsetToIndex(d.pos, grid.width));
        int itNhat = std::numeric_limits<int>::max();
        for (const auto& d : destinations) {
            const int c = hex::offsetToIndex(d.pos, grid.width);
            detail::StepField f = detail::stepDijkstra(grid, c, banKinh + 1);
            int ngoai = 0;
            for (const auto& [loai, quan] : quanTheoLoai) {
                (void)loai;
                bool trong = false;
                for (int q : quan)
                    if (f.dist[q] <= banKinh) { trong = true; break; }
                if (!trong) ++ngoai;
            }
            itNhat = std::min(itNhat, ngoai);
            if (itNhat == 0) break;  // đã có hub phủ đủ -> không cần thử tiếp
        }
        // Ngưỡng 3 nằm giữa khoảng trống 2..4 của dữ liệu; mọi trận kịch trần
        // đều có 0, mọi trận thiếu loại đều có >= 4.
        if (itNhat >= 3) minRefuels = 2;
    }

    (void)simulate;  // không còn dùng để xếp hạng
    return kindsFor(std::min(minRefuels, std::max(0, agents - 1)));
}

}  // namespace hexplanner
