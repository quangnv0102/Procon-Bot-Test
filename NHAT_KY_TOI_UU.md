# Nhật ký tối ưu bot HEXUDON

Sổ ghi **triệu chứng → truy nguyên → nguyên nhân → bản sửa → kết quả đo**.

## Cách dùng file này

**Code giữ gì:** chú thích trong code chỉ trả lời *"dòng này làm gì và tại sao
phải viết như vậy"*, ngắn, và trỏ về đây bằng mã mục (ví dụ `[NK-07]`).

**File này giữ gì:** lịch sử. Giả thuyết nào đã thử, đo ra bao nhiêu, tại sao
nhận hay bỏ. Đừng chép lại vào code — đọc code mà thấy một đoạn lịch sử dài thì
chuyển nó về đây.

**Mỗi mục phải có đủ:**

1. **Triệu chứng** — số đo, trận nào, ngày nào. Không có số thì không phải triệu chứng.
2. **Truy nguyên** — làm thế nào tìm ra, để lần sau lặp lại được.
3. **Nguyên nhân** — chỗ nào trong code, và *tại sao* nó sai (không chỉ "sai ở đâu").
4. **Bản sửa** — làm gì, hoặc "chưa sửa".
5. **Kết quả đo** — số, cỡ mẫu, t. Nếu chưa đo thì ghi rõ **CHƯA ĐO**.
6. **Trạng thái** — `ĐANG DÙNG` / `ĐÃ BÁC BỎ` / `CHƯA ĐO` / `ĐANG TREO`.

**Quy tắc bất di bất dịch:** không ghi kết luận nào mà không có số kèm cỡ mẫu.
"Có vẻ tốt hơn" là thứ đã làm mất nhiều ngày của dự án này.

---

## Giao thức đo — đọc trước khi kết luận bất cứ điều gì

**Nhiễu của bàn đo rất lớn.** Cùng một fixture, cùng seed, cùng cấu hình, chạy
hai lần cho **586 và 664 phần**. Ngân sách tính theo đồng hồ thực nên số vòng
LNS mỗi lần một khác. Hệ quả bắt buộc:

- **Một hoặc hai lượt chạy KHÔNG kết luận được gì.** Đã có lần hai lượt thử cho
  +24 và +11, chạy đủ 24 cặp thì ra −0,3.
- Dùng `tools/ab.sh` — ghép cặp, ≥3 seed, ≤4 tiến trình. Không tự viết bash tại chỗ.
- Ngưỡng: `|t| < 2` là **không đủ bằng chứng**, không được đọc thành "hơi tốt hơn".
- Đo **cả tiêu chí LOẠI lẫn PHẦN**. Nâng phần mà hạ loại là bản sửa tệ.
- Đo **cả nhóm đối chứng**, không chỉ nhóm đang bệnh. Một bản sửa lãi ở lớp cấu
  hình này có thể lỗ nặng ở lớp khác — xem [NK-06].

**Bàn đo:** `examples/setups2026/` (12 fixture từ log trận thật, có đúng cấu hình
đang yếu). Bộ `examples/setups/` cũ toàn m-16xx và **không chứa** cấu hình 64 bước
/ 32 quán — mọi phép đo nhắm vào nó trước đây đều mù.

**Mẹo tiết kiệm giờ:** đo **cơ chế** trước, **kết quả** sau. Bộ đếm cơ chế (xăng
được cấp, số lần nạp, bước đợi, xăng mỗi loại) gần như tất định — một lượt chạy
2 phút là biết ý tưởng có làm dịch chuyển nó không. Chỉ khi cơ chế dịch chuyển
mới bỏ 30 phút ra đo kết quả.

---

## Trạng thái hiện tại

> **Cập nhật 2026-09-07:** cây làm việc hơn mốc `c10668a` — LOẠI +2,97 (t=+2,13),
> PHẦN +8,94 (t=+2,84), n=36 cặp. Bảng dưới là số của trận THẬT trước đợt sửa;
> chẩn đoán mới nhất ở [NK-13], bản sửa đã thắng ở [NK-16].

| Lớp cấu hình | Kết quả | Đánh giá |
|---|---|---|
| 100 / 200 bước, 32 quán | 320/320 | kịch trần |
| 75 bước, 32 quán | 319-320/320 | gần kịch trần |
| 64 bước, xăng ≥128 | 314-318/320 | gần kịch trần |
| **64 bước, xăng = bước** | **86-93%** | **đang hỏng — [NK-07] vá được một phần** |
| Trận cả hai đội cùng 320/320 | thua 42-51 phần | thiếu ~4% hiệu suất tuyến |

**Lưu ý khi đọc bảng xếp hạng:** đối thủ trong log thử nghiệm là **bot của BTC**,
không phải đội người thật. Người thật mạnh hơn nhiều. Thắng hạng 1 ở đó **không
phải** bằng chứng bot mạnh. Mốc gần trình độ thật nhất hiện có: m-4062/4182/4185,
nơi đối thủ kịch trần 320/320 rồi hơn ta 42-51 phần.

---

## Mục lục

| Mã | Nội dung | Trạng thái |
|---|---|---|
| [NK-23](#nk-23) | **Trần nhãn của bảng tra cắt cụt biên Pareto ở đầu TIẾT KIỆM XĂNG** — bảng báo thừa xăng tối thiểu ở 10-24% cặp ô/đích; đã đóng băng một xe suốt 6 ngày ở m-13950 | **ĐÃ SỬA (khoanh vùng)** |
| [NK-22](#nk-22) | **Bộ chọn đội hình không bao giờ trả về 2 + luật phạt đẩy hai hub ra xa** — lớp yếu 83% -> 96% | **ĐÃ SỬA** |
| [NK-21](#nk-21) | **Nổ ứng viên điểm hẹn khi có xe kẹt — thua m-12312 từ hạng 1 xuống HẠNG BÉT** | **ĐÃ SỬA** |
| [NK-20](#nk-20) | **KHOẢN DỰ TRỮ LÀ THUẾ HÌNH HỌC, KHÔNG GỠ ĐƯỢC** — trả lời "thiếu xăng hay thiếu bước" | **PHÂN TÍCH (mốc)** |
| [NK-19](#nk-19) | Đặt điểm hẹn theo trọng tâm nhiên liệu của đội thay vì 1-median kho | ĐÃ BÁC BỎ (cổng cơ chế không mở) |
| [NK-18](#nk-18) | Pha vét cuối ngày MÙ với loại đã phủ — sửa đúng nhưng điểm trung tính | ĐANG DÙNG (không tính là thắng) |
| [NK-17](#nk-17) | Đảo thứ tự hai tầng (Đ5): phân vùng loại cho xe rồi mới dựng tuyến | ĐÃ BÁC BỎ (trung tính) |
| [NK-16](#nk-16) | **Bước gặt tham lam giữ khoản dự trữ trong lúc đi** — LOẠI +5,33 (t=+2,87) | **ĐANG DÙNG** |
| [NK-15](#nk-15) | Kho di động (lịch xe tiếp liệu nhiều điểm đỗ) — **cổng cơ chế KHÔNG mở** | ĐÃ BÁC BỎ (bản này) |
| [NK-14](#nk-14) | `RouteTable` biết THỜI GIAN: bỏ `mask`, nhãn mang mốc nạp | ĐÃ GỠ (lưu ở `phantich/kho_di_dong.patch`) |
| [NK-13](#nk-13) | Chẩn đoán 2026-09-07: **xăng vô hạn → TC2 kịch trần ngay, TC3 +33-40%** — toàn bộ khoảng cách còn lại là HẬU CẦN | **PHÂN TÍCH (mốc)** |
| [NK-12](#nk-12) | Điểm hẹn theo quỹ đạo: nạp **+66%** mà điểm KHÔNG đổi → nút thắt là **VỊ TRÍ**, không phải lượng xăng | **ĐÃ BÁC BỎ (kết luận quan trọng)** |
| [NK-11](#nk-11) | Rà soát toàn bộ code: 3 lỗi thật ở chỗ đặt điểm hẹn — sửa xong đo ra TRUNG TÍNH | ĐANG TREO |
| [NK-10](#nk-10) | Xe tiếp liệu dừng nghỉ ở quán trên đường đi | ĐÃ BÁC BỎ |
| [NK-09](#nk-09) | Điểm hẹn di động (bản đi cứu xe kẹt) | ĐÃ BÁC BỎ |
| [NK-08](#nk-08) | Vì sao CHỈ hỏng ở 64 bước — số học ngân sách ngày, loại trừ 5/6 hướng | **PHÂN TÍCH** |
| [NK-07](#nk-07) | Xe nằm chết vì khả thi nhiên liệu là *số hạng* chứ không phải *ràng buộc* | **ĐANG DÙNG** |
| [NK-06](#nk-06) | Xăng xếp trên số phần — lãi ở trận bước ít, lỗ nặng ở trận đã kịch trần | ĐANG TREO |
| [NK-05](#nk-05) | Chọn xe tiếp liệu bằng top-k của 1-median (lỗi thật) | ĐÃ SỬA |
| [NK-04](#nk-04) | Kiểm định bộ mô phỏng đối chiếu máy chủ | ĐANG DÙNG |
| [NK-03](#nk-03) | Bốn giả thuyết về sinh lộ trình — đều vô hiệu | ĐÃ BÁC BỎ |
| [NK-02](#nk-02) | Hai xe tiếp liệu | ĐÃ BÁC BỎ |
| [NK-01](#nk-01) | Nới ngưỡng giữ xăng | ĐÃ BÁC BỎ |

---

<a name="nk-23"></a>
## [NK-23] Trần nhãn bảng tra cắt cụt biên Pareto đúng ở đầu tiết kiệm xăng

**Ngày:** 2026-09-08 · **Trạng thái:** ĐÃ SỬA (khoanh vùng pha 2e'') · **Code:** `RouteTable::offer` (route_table.hpp) + pha 2e'' (day_plan.hpp)

### Triệu chứng

m-13950 tụt xuống **261/320 loại (82%)** trong khi các trận cùng lớp cấu hình
(64 bước / 64 xăng / 32 loại) đạt 95-98%. Replay theo ngày cho thấy sụp đổ dồn
vào ngày 1-7 (loại 25, **13**, 26, 26, 24, 28, 24), 16-48% bước bị phí, và
**xe số 7 đứng chôn chân ở ô 736 với đúng 17 xăng suốt 6 ngày liền**.

### Truy nguyên

`minFuelToNearestHub[736] == 17` và xăng xe `== 17` — **bằng nhau khít**. Vì
`ready` là khoá đầu tiên của `routeScore` dưới `kProtectReadyHard`, đứng yên
(ready=1, 0 phần) thắng mọi tuyến di chuyển (ready=0). Xe tự khoá mình.

Đường ống ĐÃ CÓ SẴN pha 2e'' ("xe tê liệt thì đi nạp xăng") để cứu đúng ca này.
Nó **có chạy** (còn 3599 ms), **có nhận ra** xe tê liệt, qua hết mọi chốt chặn —
rồi `router.routes(736, 17 xăng, → hub 493, 64 bước)` trả về **0 phương án**.
Trong khi tính tay thì có đúng một cách: **34 bước, 17 xăng**, thừa sức trong ngày.

Hỏi lại bảng với **bình đầy** thì lòi ra: hub 493 có đúng **8** phương án — bằng
đúng `maxLabels_ = 8`. Xăng cần của chúng: 29, 28, 24, 23, 22, 21, 20, **19**.
Xe có 17, nên bị lọc sạch. Nhãn (34 bước, 17 xăng) **không nằm trong bảng**.

### Nguyên nhân

```cpp
// route_table.hpp, offer()
if (aliveCount >= maxLabels_) {
    if (worstIdx < 0 || worstSteps <= lab.steps) return;  // nhãn mới nhiều bước hơn -> VỨT
    list[worstIdx].alive = false;
}
```

Dijkstra ngược duyệt theo **số bước tăng dần**, nên `maxLabels_` nhãn **đến
trước** (ít bước nhất) chiếm chỗ vĩnh viễn, và mọi nhãn đến sau có nhiều bước
hơn đều bị vứt thẳng. Mà **"đi vòng hơn để tốn ít xăng hơn" CHÍNH LÀ nhãn nhiều
bước / ít xăng**. Nên trần nhãn không cắt cụt ngẫu nhiên: nó cắt **đúng cái đầu
tiết kiệm xăng** của biên Pareto — đúng cái đầu mà bot đang chết vì thiếu.

Luật xét trội thì đúng, không phải thủ phạm. Chỉ luật đuổi mới thiên vị.

### Đo cơ chế (`tools/do_nhan.exe`, dựng bảng K=8 và K=24 trên cùng bản đồ)

Tỉ lệ cặp (ô nguồn, đích) mà bảng K=8 **báo thừa** xăng tối thiểu:

| bản đồ | bước/xăng | cặp | K=8 báo thừa | thừa TB | thừa max |
|---|---|---|---|---|---|
| m-11575 | 64/64 | 8125 | **22,8%** | 5,24 | 18 |
| m-11584 | 64/64 | 8145 | **19,1%** | 4,60 | 18 |
| m-12336 | 64/64 | 7990 | 16,1% | 4,25 | 18 |
| m-11570 | 64/64 | 8095 | 15,7% | 3,30 | 12 |
| m-12312 | 64/64 | 8001 | 15,0% | 4,93 | 20 |
| m-11587 | 100/100 | 8176 | 11,2% | 5,18 | 15 |
| m-12308 | 64/64 | 8104 | 10,3% | 5,00 | 19 |
| m-11580 | 100/100 | 8152 | **24,0%** | 4,20 | 15 |

Trên bình 64, thừa 5 xăng ≈ 8% bình; thừa 20 ≈ 31% bình.

**K=24 gần như bằng "không cắt cụt"**: K=64 cho kết quả y hệt K=24 tới từng chữ
số (m-11575: 1851 ô, thừa TB 5,24 — cả hai). Biên Pareto thật hiếm khi rộng quá
24. Giá thời gian cũng nhỏ: 1,44 ms/bảng ở K=8 → 1,97 ms ở K=24 (+37%), và K=48
thì **không đắt hơn K=24** — đúng như dự đoán từ độ rộng biên.

### Nâng K TOÀN CỤC: đã đo, ĐÃ BÁC BỎ

`maxLabels` 8 → 24 cho cả bot, lớp 64/64, 9 bản đồ × 3 hạt giống (n=27 cặp):

| chỉ số | trung bình B−A | t |
|---|---|---|
| loại | **−4,70** | **−2,19** |
| phần | −4,67 | −1,59 |
| xăng cấp | −1,63 | −0,80 |

Và không phải nhiễu: **hai bản đồ mất nhiều nhất lại đúng là hai bản đồ bị cắt
cụt nhiều nhất** — m-11584 (−24,3 loại, cắt cụt 19,1%) và m-11575 (−10,7 loại,
cắt cụt 22,8%).

**Vì sao độ chính xác lại làm bot yếu đi:** lớp chọn tuyến [NK-16] ở
`route_build.hpp::stepToNext` quét biên Pareto và lấy **phương án an toàn ĐẦU
TIÊN, dài bao nhiêu cũng nhận**:

```cpp
if (!chon || (anToan && !chonAnToan)) { chon = &opt; chonAnToan = anToan; }
```

Với K=8 phần lớn trường hợp **không có** phương án nào an toàn, nên xe cứ đi
đường ngắn nhất. Với K=24 thì có — nhưng dài 34 bước thay vì 25. Xe đốt sạch
ngân sách bước chỉ để giữ xăng. Độ chính xác thêm vào bị lớp trên **tiêu sai
chỗ**. Bảng cắt cụt vô tình đang che một khuyết điểm của lớp chọn tuyến.

### Bản sửa

Không đổi toàn cục. Pha 2e'' dựng **bảng riêng K=24 của nó**, chỉ khi thật sự có
xe tê liệt (`std::unique_ptr` dựng lười, ~2 ms/đích, vài đích/ngày):

```cpp
if (!routerCuu) routerCuu.reset(new RouteTable(match, hubs, stepsToday, kNhanCuuTeLiet));
```

Ở đây tuyến rẻ xăng nhất **đúng là** tuyến cần: xe đang thu 0 phần, đi nạp là
việc duy nhất đáng làm, nên không có chuyện "đốt bước để giữ xăng".

Kết quả trên chính ca hỏng: xe 7 được cứu ngay, đi 34 bước về hub 493. Dry-run
m-13950 từ 306 → **312 phần**.

### Lỗi thứ hai lòi ra khi đo: chốt chặn của pha 2e'' quá rộng

Bản sửa trên, đo lớp 64/64, ra **−1,33 loại (t=−0,72)** rồi **−3,11 (t=−1,27)**
ở đợt hạt giống thứ hai. Dưới ngưỡng bằng chứng nhưng dấu âm lặp lại hai lần.

Đếm tần suất (`CUUTELIET=` trong selfplay_setup) cho biết vì sao không phân giải
được: pha này chỉ nổ **0-2 lượt mỗi trận 10 ngày** (~3% lượt xe-ngày). Không cách
nào nhìn thấy 2 sự kiện trước nhiễu LNS ±10-40 loại/trận.

Nhưng khi đọc lại chốt chặn thì thấy lỗi thật:

```cpp
if (cur.pieces > 0) continue;                     // đang làm việc -> để yên
if (team.agents[pi].fuel >= fuelCap) continue;    // đã đầy -> nạp vô nghĩa
```

**Bất kỳ** xe nào thu 0 phần và chưa đầy bình đều bị lùa đi nạp — kể cả xe còn
60/64 xăng chỉ đang *hết việc* vì quán quanh đó đã cạn. Nó tốn trọn một ngày cho
một chuyến đi vô nghĩa. Đó không phải tê liệt.

Tê liệt thật có dấu hiệu riêng, chính là dấu hiệu của m-13950: **xăng xe xấp xỉ
đúng khoản dự trữ về hub** (17 và 17), nên `ready` thoả với dư địa bằng không và
mọi tuyến di chuyển đều làm `ready=0`. Thêm chốt `fuel <= hubReserve[ô] + 3`
(dư địa bằng một nước đi địa hình xấu).

### Kết quả đo bản chốt (lớp 64/64, 9 bản đồ × 6 hạt giống, n=54)

| chỉ số | trung bình B−A | t |
|---|---|---|
| loại | **+0,07** | +0,05 |
| phần | +1,02 | +0,47 |
| xăng cấp | +0,91 | +0,43 |
| chết xăng | +0,04 | +0,23 |

**Trung tính** — và dấu âm của bản chốt rộng biến mất hoàn toàn, xác nhận cái hại
là việc lùa xe *hết việc* đi nạp chứ không phải bảng K=24.

Giữ bản sửa vì: (1) không tốn gì đo được, (2) chữa một ca hỏng đã chứng minh được
quan hệ nhân quả trực tiếp — trận tệ nhất của lớp, một xe đứng chôn 6 ngày. Đây
là loại lỗi mà bộ đo tự chơi **không đủ độ phân giải** để thấy; đòi nó phải cho
số dương là đòi sai công cụ.

### Hướng còn mở (chưa đo)

Đặt **trần đường vòng** cho phương án an toàn ở `stepToNext` (`HEX_VONG`, mặc
định −1 = không giới hạn = hành vi cũ) rồi nâng K chính (`HEX_NHAN`). Nếu trần
đường vòng chữa được đúng cơ chế đã làm K=24 phản tác dụng, thì mở khoá được cả
10-24% độ chính xác xăng nói trên — đòn bẩy lớn hơn hẳn bản sửa khoanh vùng này.
Hai cần gạt đã có sẵn trong code, chỉ việc quét.

---

<a name="nk-22"></a>
## [NK-22] Hai lỗi khoá nhau ở đội hình 2 xe tiếp liệu

**Ngày:** 2026-09-07 · **Trạng thái:** ĐÃ SỬA · **Code:** `chooseAssignment` (assignment.hpp) + `computeHubs` (day_plan.hpp)

### Lỗi A — bộ chọn đội hình KHÔNG BAO GIỜ trả về 2

```cpp
minRefuels = fuelCap * kMaxStepsPerFuel >= totalSteps ? 0 : 1;   // chi 0 hoac 1
```

Bot về mặt cấu trúc **không thể** tự chọn 2 xe tiếp liệu, bất kể bản đồ. Và chú
thích ngay dưới đã ghi đúng giới hạn này cùng cách sửa: *"giả định 1 xe tiếp liệu
là đủ... chưa kiểm chứng trên bản đồ CỰC RỘNG với quán rải rác... cách đúng là
kiểm HÌNH HỌC (quán có nằm trong tầm fuelCap/2 của hub không), KHÔNG phải dùng
lại mô phỏng rẻ."*

### Lỗi B — luật phạt đẩy hai hub ra xa (chỉ sống khi k>=2)

```cpp
for (const auto& hub : new_hubs)
    if (fromC.dist[hub.cell] < g.width * 2)
        score += 10000.0 * (g.width*2 - dhub);       // ep hai hub cach >= 64 buoc
```

[NK-11] đã đo được nó áp đảo gấp 7 lần cơ chế chống trùng đúng đắn
(`alreadyU2Covered`) nhưng để lại vì *"bot luôn chọn 1 xe nên nó bằng 0"*. Ba
trận thật 6+2 (m-12344/12345/12346) cho thấy nó **đang tác động**: hai điểm hẹn
cách nhau 48/54/42 bước — đều dưới ngưỡng 64.

**Hai lỗi khoá nhau:** A khiến không ai chọn 2 xe, nên B không bao giờ lộ; và
mọi phép đo "6+2 tệ hơn" ([NK-02]: phần −34,2 với t=−8,11) đều đo một phương án
**đã bị B làm hỏng sẵn** — đúng cái sai lầm [NK-05] từng ghi.

### Phép thử hình học — đo trên 32 setup thật

Số **LOẠI** không có quán nào trong tầm `fuelCap/2` của điểm hẹn tốt nhất:

```
0 loai ngoai tam  -> TC2 94-100%  (16 tran: moi tran 100/100, 64/128, 64/192,
                                   va 64/64 voi <=16 loai)
1-2 loai          -> hon hop      (ban do nho / it xe)
>=4 loai          -> TC2 78-93%   (11 tran, KHONG tran nao dat tran — toan bo
                                   la lop 64/64 voi 32 loai)
```

Khoảng trống tự nhiên giữa 2 và 4; ngưỡng đặt ở **3**. Đếm theo LOẠI chứ không
theo QUÁN: tỉ lệ quán phủ được KHÔNG tách được lớp này (bản đồ 8 quán/64 xăng
cũng chỉ phủ 88% mà đã kịch trần). Thêm điều kiện **đội >= 8 tác nhân** để không
đụng đội nhỏ (m-11567 có 4 loại ngoài tầm nhưng chỉ 5 xe).

Kiểm trên toàn bộ 35 fixture: chọn 6+2 ở **đúng 13/13** bản đồ 64/64 có 32 loại,
giữ 7+1 ở mọi bản đồ khác.

### Kết quả đo

Gỡ luật phạt, cả hai nhánh ép 6+2, 9 bản đồ × 3 seed (**n=27**):

```
LOAI +6,93 (t=+2,74)  thang 21 / thua 4      PHAN +6,15 (t=+1,72)
```

Đầu-cuối (bộ chọn tự quyết), 13 bản đồ × 3 seed (**n=39**), bóc theo nhóm:

```
LOP YEU (7+1 -> 6+2)  n=27   LOAI +10,19   PHAN −25,59
DOI CHUNG (giu 7+1)   n=12   LOAI  +0,92   PHAN  −1,08   <- nhieu, khong bi cham
```

**Đây là ĐÁNH ĐỔI, không phải thắng thuần:** +10,2 loại đổi lấy −25,6 phần. Thể
lệ xếp #2 trên #3 nên có lợi — nhưng CHỈ đúng khi chưa kịch trần #2. Nếu sau này
lớp này chạm 320/320 thì phải xét lại, vì lúc đó #3 mới phân thắng bại.

### Trận thật

```
lop 64/64, 32 loai:
  moc ban dau (m-11584/11575/11585)      78%  82%  83%
  + gat tham lam giu du tru [NK-16]      88%  88%  89%  89%  93%
  + tu chon 6+2 [NK-22]                  95%  96%     (m-12654, m-12642)
```

Cả hai trận tự-chọn đều **vá kế hoạch 0 lần**; m-12654 có ngày một xe xuống **1
xăng** mà đội không sập.

### Bài học — lần thứ BA trong cùng một ngày

Ba lỗi tìm được hôm nay ([NK-21], và hai lỗi ở mục này) đều cùng một dạng:
**chú thích mô tả vấn đề rất kỹ, kèm số đo, kèm cả cách sửa — nhưng code chưa bao
giờ được sửa.** Và cả ba đều nằm quanh xe tiếp liệu. Khi đọc file này, đừng coi
một khối chú thích dài là bằng chứng rằng việc đã làm; kiểm code bên dưới nó.

---

<a name="nk-21"></a>
## [NK-21] Nổ ứng viên điểm hẹn khi có xe kẹt — chú thích nói đã sửa, code thì chưa

**Ngày:** 2026-09-07 · **Trạng thái:** ĐÃ SỬA · **Code:** `computeHubs` trong `day_plan.hpp`

### Triệu chứng — một trận thua sạch

Trận thật **m-12312** (64 bước / 64 xăng / 32 quán / 32 loại / 10 ngày, 7+1):

```
hạng 4/4   TC2 156/320 = 49%   phần 186 (0,87x đội nhì)
```

Thấp hơn **mọi** trận từng ghi trong dự án, kể cả trước mọi bản sửa. Hai trận
liền trước đó cùng lớp cấu hình: m-12308 hạng 1 (298/320), m-12310 hạng 1 (284/320).

### Truy nguyên

Xăng thấp nhất của đội và ô xe tiếp liệu, theo ngày:

```
ngày 2   một xe tụt xuống 16 xăng   hub 598
ngày 3   1 xe về 0                  hub NHẢY -> 787   (xe tiếp liệu đi 14 nước/ngày)
ngày 4   4 xe dưới 20 xăng          hub -> 470
ngày 5   6 xe dưới 20               hub -> 472
ngày 7-9 4/7 xe = 0 xăng, thu 0 phần
```

Và client phải **vá kế hoạch 7 lần** vì hết xăng giữa chừng — trong khi **28
trận khác chỉ vá 0-1 lần**. Đó là dấu vân tay của lỗi này.

### Nguyên nhân

```cpp
if (!fuelPoor.empty())                                    // hễ có MỘT xe kẹt
    for (int i = 0; i < g.width * g.height; ++i)          // nổ ứng viên điểm hẹn
        if (fromRefuel.dist[i] <= stepsToday) candidates.push_back(i);
```

Điểm hẹn được phép nhảy tới **bất kỳ ô nào**, kể cả ô trống không có quán. Hệ
quả là vòng luẩn quẩn mà chính [NK-11] đã mô tả: hub rời cụm quán → nạp xăng
thành chuyến đi riêng thay vì "tiện đường ghé quán" → xe bỏ qua → thêm xe kẹt →
`fuelPoor` càng đông → hub càng bị kéo xa. Cộng thêm: hub xa thì xe tiếp liệu
tiêu gần trọn ngày để **đi tới đó**, nên nó gần như không bao giờ ĐỨNG ở điểm
hẹn — điểm hẹn hầu như không mở lúc nào.

### Chỗ này đáng nhớ hơn cả bản sửa

**Khối chú thích `[NK-11] GIU DIEM HEN TREN QUAN` nằm NGAY TRÊN đoạn code đó, mô
tả đúng bản sửa này, và kết thúc bằng "O cua xe ket VAN nam trong candidates...
chi bo di hang tram o trong khong co quan nao" — nhưng code bên dưới chưa bao
giờ được sửa.** [NK-11] còn kết luận vòng luẩn quẩn "không còn kích hoạt nữa nhờ
[NK-07]" rồi đo ra trung tính trên 39 cặp. Kết luận đó SAI: 26 trận hồi đó chỉ
tình cờ không trận nào chạm ngòi.

Bài học: **chú thích nói "đã sửa" không phải bằng chứng là đã sửa**, và "đo ra
trung tính trên n=39" không loại trừ được một lỗi chỉ nổ ở đuôi phân phối.

### Bản sửa và kết quả đo

Gỡ hẳn vòng nổ. Ô của xe kẹt VẪN nằm trong `candidates` (đẩy vào ngay trên) nên
việc đi cứu không mất; chỉ bỏ hàng trăm ô trống.

`ab.py`, 12 bản đồ × 3 seed, **n=36**:

```
LOẠI  +0,61 (t=+0,56)    PHẦN +2,22 (t=+0,76)     -> trung tính, đúng mong đợi
CHẾT XĂNG  thắng 3 / THUA 0 / hoà 33               -> giảm ở đúng chỗ nó nhắm
```

### Trận thật sau bản vá — 5/5 sạch

| trận | cấu hình | TC2 | phần | ×nhì | vá kế hoạch | hạng |
|---|---|---|---|---|---|---|
| m-12336 | 64/64 | 89% | 383 | 1,77× | **0** | 1 |
| m-12337 | 64/64 | 88% | 360 | 1,74× | **0** | 1 |
| m-12338 | 64/64 | 88% | 367 | 1,99× | **0** | 1 |
| m-12340 | 100/100 | **100%** | 688 | 2,23× | **0** | 1 |
| m-12341 | 64/128 | **100%** | 469 | 1,62× | **0** | 1 |
| m-12342 | 64/128 | **100%** | 442 | 1,58× | **0** | 1 |

Xăng thấp nhất của đội tụt xuống **8-11** ở m-12337/12338 mà điểm hẹn **không
nhúc nhích** — ở m-12312 chỉ cần một xe xuống 16 là nó nhảy ngay và cả đội sập.
Và bản vá KHÔNG làm điểm hẹn cứng đờ: m-12340 vẫn dời chỗ 5 lần khi cần.

Ngoại tuyến **không tái hiện được** vòng luẩn quẩn (cả bản cũ lẫn mới đều chết
xăng = 0 trên chính bản đồ m-12312), nên bàn đo không thể xác nhận bản sửa —
chỉ trận thật mới xác nhận được. Đó cũng là lý do lỗi này sống sót lâu như vậy.

---

<a name="nk-20"></a>
## [NK-20] Thiếu xăng hay thiếu bước? — Cả hai đều KHÔNG. Là thuế hình học.

**Ngày:** 2026-09-07 · **Trạng thái:** PHÂN TÍCH (mốc — đọc trước mọi đề xuất cho lớp yếu)

### Ba đối chứng loại trừ

**Không thiếu bước.** Cùng 64 bước/ngày, cùng 7+1, cùng 32 loại, chỉ khác bình:

```
bình  64  ->  TC2 78-83%,  bỏ phí 21-26% bước
bình 128  ->  TC2 97%,     bỏ phí  8%
bình 192  ->  TC2 100%,    bỏ phí  6%
```

**Không thiếu tổng xăng.** Đội đốt ~210/ngày, được rót 175-213/ngày — gần cân.
Và chặn dưới để phủ đủ 32 loại chỉ là **119-128** ([NK-17]).

**Thiếu cái này:** khoản xăng mỗi xe phải giữ để bò về được chỗ xe tiếp liệu.
Đo trên 18 trận thật (`phantich`, cột `duTru`):

| trận | bình | xăng đội còn | dự trữ | **% bị cầm** | TC2 |
|---|---|---|---|---|---|
| m-11584 | 64 | 221 | 101 | **46%** | 78% |
| m-11585 | 64 | 218 | 94 | **43%** | 83% |
| m-11575 | 64 | 225 | 96 | **43%** | 82% |
| m-11582 | 128 | 558 | 92 | **16%** | 97% |
| m-11583 | 192 | 953 | 98 | **10%** | 100% |

Cột `dự trữ` gần như **KHÔNG ĐỔI (73-107)** ở mọi cấu hình — nó là thuộc tính của
**hình học bản đồ**, không phải của bình xăng. Nhưng tính theo tỉ lệ trên lượng
xăng đội đang có thì bình nhỏ trả thuế nặng gấp bốn. Tương quan với TC2 **đơn
điệu trên cả 18 trận** — không biến nào khác trong dự án này làm được vậy.

### Và thuế đó KHÔNG GỠ ĐƯỢC — bốn cách đều đã đo

| cách | kết quả |
|---|---|
| thêm xe tiếp liệu (1→2→3→4) | **xăng rót GIẢM** 213→186→150→124; loại 292→296→274→249. Thêm kho không tạo thêm xăng, chỉ bớt xe đi lấy |
| dời điểm hẹn về trọng tâm đội ([NK-19]) | dự trữ **95 → 109**, xấu hơn |
| xe tiếp liệu chạy lịch trình ([NK-15]) | cổng cơ chế đóng; trần lý thuyết chỉ +15% lượng rót |
| **nới định nghĩa dự trữ** (Đ2, `reserveSlackSteps`) | xem dưới |

Nới dự trữ ra "tầm với của xe tiếp liệu" thay vì "đúng ô nó đậu" — m-11585, seed 11:

```
slack (bước)     0      2      4      6      8     16     24
chết xăng        0      4     15      0     13     15     15
LOẠI           296    265    194    171    115    105    125
PHẦN           370    298    220    194    138    125    147
```

**Nới dù chỉ HAI bước đã chết 4 lượt xe-ngày và mất 31 điểm loại.** Khoản dự trữ
không phải lãng phí — nó đang **gánh việc thật**.

### Kết luận, và giới hạn của kết luận

Ở cấu hình `bước = xăng = 64, 32 loại, 32×32, một xe tiếp liệu`, khoản thuế hình
học ~95 xăng/ngày là **không tránh được**, và nó chiếm 43-46% lượng xăng đội có.
Đó là lý do — và là lý do DUY NHẤT còn lại — mà lớp này dừng ở TC2 78-88%.

Bộ tìm kiếm **không phải** chỗ nghẽn: bỏ giới hạn bình (giữ nguyên 7 xe, nguyên
thuật toán, nguyên số giây) cho **320/320 ngay lập tức** ([NK-13]).

**Cái này KHÔNG chứng minh là bất khả thi.** Nó chứng minh bốn hướng đã thử đều
hỏng. Hai thứ chưa đo:

1. **Nới dự trữ CỘNG cho xe tiếp liệu thật sự đi cứu.** Từng nửa đã đo và hỏng
   riêng lẻ; cặp thì chưa. Muốn làm phải sửa `fuelPoor` trong `computeHubs` —
   hiện nó chỉ kích hoạt khi xe không với tới QUÁN NÀO (quá muộn), phải đổi
   thành "không với tới ĐIỂM HẸN".
2. **Khoảng cách ngoại tuyến ↔ trận thật: 294/320 so với 266/320 = 28 điểm**,
   cùng bộ mã cùng bản đồ. Lớn hơn mọi thứ tìm được bên trong bộ lập kế hoạch.

---

<a name="nk-19"></a>
## [NK-19] Đặt điểm hẹn theo TRỌNG TÂM NHIÊN LIỆU của đội

**Ngày:** 2026-09-07 · **Trạng thái:** ĐÃ BÁC BỎ · **Cờ:** `opts.hubNearFleet` (TẮT)

### Triệu chứng có thật

`computeHubs` chấm ứng viên bằng `Σ (trọng số kho × khoảng cách)` cộng vài số
hạng phụ. Số hạng kho áp đảo: 32 quán × trọng số ~5 × ~15 bước ≈ **2400**, còn số
hạng kéo về phía xe tuần tra chỉ `7 × 15 × 3 = 315` (**13%**). Mà kho **hồi đầy
mỗi ngày** nên số hạng đó gần như KHÔNG ĐỔI cả trận. Hệ quả đo trên log thật
m-11584 — ô xe tiếp liệu đứng đầu mỗi ngày:

```
427, 623, 623, 623, 623, 623, 623, 623, 623, 623
```

Chọn ô 623 từ ngày 1 rồi **không nhúc nhích 9 ngày liền**, dùng 8/640 bước.

### Bản sửa và kết quả

Chấm theo đúng việc mà điểm hẹn phải làm — **rót xăng**: tổng xăng cả đội phải
tiêu để bò tới nó (`Σ_xe minFuel(chỗ xe kết thúc → c)`), ứng viên vẫn chỉ là các ô
QUÁN nên "đỗ trên quán" được bảo đảm sẵn.

**Cổng cơ chế KHÔNG MỞ** (m-11585, seed 11, ngân sách thật):

```
                XANGCAP   DUNGBUOC
1-median kho      221       90,5%
trọng tâm đội     179       82,8%   <- ngược chiều
```

### Vì sao — và đây là điều đáng nhớ

Trọng tâm của **chỗ xe vừa kết thúc hôm nay** là dự đoán TỆ HƠN cho **chỗ xe sẽ
làm việc ngày mai**, so với trọng tâm của KHO. Kho hồi đầy mỗi ngày nên nó chính
là bản đồ công việc của ngày mai; vị trí kết thúc chỉ là tàn dư của hôm nay.

Nói cách khác: **điểm hẹn đứng yên KHÔNG phải lỗi** — nó đứng yên vì công việc
đứng yên. Đừng sửa "điểm hẹn không chịu di chuyển" nữa; đó là triệu chứng đúng
của một mô hình đúng.

---

<a name="nk-18"></a>
## [NK-18] Pha vét cuối ngày MÙ với loại đã phủ

**Ngày:** 2026-09-07 · **Trạng thái:** ĐANG DÙNG (sửa đúng, nhưng điểm TRUNG TÍNH
— không tính vào cột thắng)

### Lỗi

Hai pha cuối đường ống — **2e** (vét cuối ngày) và **2f** (lưới an toàn) — dựng
`BeamContext` với `team.distinctTypesToday` làm tập "loại đã phủ hôm nay". Nhưng
tập đó là trạng thái **lúc BẮT ĐẦU lập kế hoạch**, và vì cả ngày được lập trong
một lần nên nó gần như **luôn rỗng**.

Hệ quả: nhánh `stepToNext(onlyNewBrand=true)` của `rolloutNode` tưởng MỌI loại
đều còn thiếu, nên nó chỉ đi tới **quán gần nhất** thay vì tới loại **thật sự**
còn thiếu. Cùng lớp lỗi với [NK-16]: bộ SINH mù với thứ mà khâu CHẤM lại tính.

### Đo — cơ chế mở, điểm không

Bộ đếm `LOAI_VOI_TOI` (số loại chưa phủ mà một xe VẪN với tới được bằng bước và
xăng còn thừa, giữ nguyên `ready`), m-11585 seed 11, cộng cả 10 ngày:

```
trước: 20        sau: 8   (còn lại dồn vào đúng một ngày đói giờ)
xe-ngày còn rảnh: 27  ->  23
```

A/B ghép cặp, 12 bản đồ × 3 seed, **n=36**:

```
LOẠI  +0,39 (t=+0,48)   thắng 10 / thua 6 / hoà 20
PHẦN  −0,33 (t=−0,19)
```

**Giữ Ở PHA 2e/2e', KHÔNG áp cho lưới an toàn 2f.** Áp cả 2f thì `test_planner`
đỏ ngay ("lưới an toàn phải giúp cả ngân sách tí hon (5ms) chạm trần 71 phần":
tụt còn 70): lưới đó chỉ chạy cho xe KHÔNG có tuyến nào và chỉ được ~2% ngân
sách, nên việc của nó là cho xe một việc gì đó bằng mọi giá, không phải đuổi
theo một loại còn thiếu ở xa mà nó không tới nổi. **Không tính là thắng.**

### Bài học

Đây là lần thứ hai trong ngày mà cổng cơ chế mở đẹp còn điểm thì không nhúc
nhích (lần đầu: [NK-12], nạp +66% mà điểm không đổi). Cả hai lần lý do giống
nhau: **đại lượng cơ chế đo đúng thứ mình sửa, nhưng thứ đó không phải chỗ
nghẽn.** Cổng cơ chế lọc được ý tưởng chết, nó KHÔNG dự đoán được điểm.

---

<a name="nk-17"></a>
## [NK-17] Đảo thứ tự hai tầng — phân vùng loại cho xe rồi mới dựng tuyến

**Ngày:** 2026-09-07 · **Trạng thái:** ĐÃ BÁC BỎ (trung tính) — đây là **Đ5** của
`THIET_KE_BOT_V2.md`

### Căn cứ — con số mạnh nhất trong cả phiên

Chặn dưới lượng xăng để chạm **đủ mọi loại** trong một ngày (cây khung nhỏ nhất
trên tập quán đại diện, trừ 6 cạnh dài nhất để tách thành 7 đường, cộng chi phí
mỗi xe đi tới cụm của nó — đây là chặn dưới THẬT cho mọi cách phủ):

```
              chặn dưới   bot ĐỐT   bot PHỦ
m-11584          128        209     24,5/32
m-11585          119        213     26,5/32
```

**Bot đốt 1,7 lần chặn dưới mà vẫn thiếu 6-8 loại.** Xăng thừa đủ để phủ hết. Và
lý do lộ ra khi đọc lại đường ống: **không pha nào nhắm vào việc PHỦ ĐỦ.** Mọi
pha tối ưu tham lam giá trị của TỪNG xe trên một sổ kho dùng chung rồi hy vọng
hợp lại thành phủ đủ — không có bước phân vùng lãnh thổ nào.

### Hai bản đã thử

**(a) Tự định tuyến bằng chèn tham lam theo xăng.** Ứng viên chỉ phủ **15-30**
loại (đường ống cũ phủ 27-31) nên **không ngày nào được nhận**. Vì sao: tham lam
không biết ghé điểm hẹn giữa chừng, mà mỗi xe chỉ có ~30 xăng đầu ngày và phải
chừa ~18 làm dự trữ — hết sau 1-2 quán.

**(b) Chỉ phân vùng, để BEAM định tuyến.** Gán mỗi loại cho một xe theo khoảng
cách xăng, cân tải trần `ceil(loại/xe)`, rồi cho beam chạy trên sổ kho đã che
theo lãnh thổ, sau đó bỏ che để vét. Ứng viên phủ **24-31** — vẫn thua đường ống
cũ (28-31) nên vẫn `nhan=0` mọi ngày. Đo A/B (n=24, nó vẫn góp vào hồ lộ trình
cho B&B nên không phải hoàn toàn vô hiệu):

```
LOẠI  −1,17 (t=−0,78)   PHẦN +1,46 (t=+0,50)
```

Trung tính. **Gỡ** vì nó ăn một lượt beam đầy đủ trong khoang thời gian vá.

### Kết luận — quan trọng hơn kết quả

**Bộ tìm kiếm hiện tại đã tự phân vùng TỐT HƠN một phép gán cân tải.** Lý do suy
ra được: phân vùng cứng cấm một xe nhặt loại ở ngay cạnh nó chỉ vì loại đó thuộc
xe khác; tham lam tuần tự trên sổ kho dùng chung không có ràng buộc đó nên tự
điều chỉnh theo địa hình. Ai muốn thử lại phải cho phép **vượt biên có điều
kiện**, chứ không phải che cứng.

Và số 24,5/32 ở trên đến từ **log trận thật**; đo lại ngoại tuyến thì bot phủ
**28-31/32** mỗi ngày. Chênh lệch đó là chi phí của trận thật (hai bản nộp, cache
lạnh ngày 0, đối thủ chiếm đường) — đừng lấy số ngoại tuyến làm mốc cho tiêu
chí #2.

---

<a name="nk-16"></a>
## [NK-16] Bước gặt tham lam GIỮ KHOẢN DỰ TRỮ ngay trong lúc đi

**Ngày:** 2026-09-07 · **Trạng thái:** ĐANG DÙNG (không có cờ — đã vào thẳng)
· **Code:** `rolloutNode::stepToNext` trong `route_build.hpp`

### Triệu chứng

Bộ đếm `HEX_DBG_BOSOT` (cuối `planTeamDay`) hỏi ba câu cho mỗi xe còn thừa bước.
m-11585, bản nộp cuối, 10 ngày:

```
SOT_READY = 17/30 lượt xe-ngày rảnh -> còn quán ghé được mà VẪN giữ ready
SOT_TU_DO =  0                       -> không lượt nào bị `ready` chặn
SOT_KHONG = 13                       -> thật sự không tới nổi
```

17 lượt đó là phần **miễn phí** bị bỏ lại: đủ bước, đủ xăng, không phá ràng buộc
nào — bot chỉ đơn giản không tìm ra.

### Nguyên nhân

`rolloutNode` (bộ gặt tham lam, dùng ở harvest / LNS / vét cuối ngày 2e / lưới
an toàn 2f) đi tới **quán gần nhất theo số bước**, hoàn toàn MÙ với khoản dự trữ.
Tới nơi mới phát hiện là không còn bò về điểm hẹn được — và lúc đó nơi gọi (2e)
đòi `extended.endFuel >= requiredFuelReserve(...)` nên **vứt CẢ lần vét**, kể cả
khi có một quán khác vừa an toàn vừa ghé được.

Tức **một nước đi tham lam sai làm hỏng toàn bộ phần vét.** Đây là lỗi cùng lớp
với [NK-07] nhưng ở khâu SINH chứ không ở khâu CHẤM: NK-07 biến khả thi nhiên
liệu thành ràng buộc ở `routeScore`, còn bộ sinh thì vẫn tự lái vào chỗ chết.

### Bản sửa

Quét cả biên Pareto của `routes()` thay vì lấy `options.front()`, ưu tiên **tuyệt
đối** phương án còn giữ được dự trữ; hết cách an toàn mới rơi về hành vi cũ (nên
xe không bao giờ đứng im chỉ vì cẩn thận). Chỉ áp khi đội thật sự có điểm nạp và
không phải ngày cuối — không có `hubReserve` thì `requiredFuelReserve` rơi về
`fuelFloor` (~91% xăng hiện có) và mọi phương án đều bị coi là không an toàn.

### Kết quả đo

`ab.py`, ghép cặp, cùng một binary bật/tắt bằng cờ, 6 bản đồ × 3 seed, ngân sách
thật, **n=18**:

```
LOẠI    +5,33 (t=+2,87)   thắng 11 / thua 3 / hoà 4
PHẦN    +6,83 (t=+1,82)   thắng 13 / thua 4
XANGCAP +5,44 (t=+2,10)   thắng 13 / thua 5
bước    +1,07 (t=+1,26)   CHẾT XĂNG không đổi
```

**Đo chốt so với `c10668a`** (bản này + tối ưu "lọc Pareto trước, dựng đường
sau" ở `RouteTable::buildQuery`), 8 bản đồ × 3 seed, **n=24**:

```
LOẠI   +6,42 (t=+3,12)   thắng 15 / thua 4 / hoà 5
PHẦN  +14,96 (t=+2,83)   thắng 17 / thua 5
BƯỚC   +2,07 (t=+2,18)   CHẾT XĂNG không đổi
```

**Trận THẬT — 9 trận, 8 hạng 1.** Lớp yếu (64 bước / 64 xăng / 32 quán / 32 loại):

```
                  TC2         TC3
m-11584 (trước)  251/320=78%  288
m-11575 (trước)  263/320=82%  326
m-11585 (trước)  266/320=83%  344
------------------------------------
m-12308 (SAU)    298/320=93%  374
m-12310 (SAU)    284/320=89%  385
m-12336 (SAU)    284/320=89%  383
m-12337 (SAU)    283/320=88%  360
m-12338 (SAU)    283/320=88%  367
```

Hai dải **rời hẳn nhau** ở cả TC2 lẫn TC3. Các lớp khác cũng lên: 64/128 từ 97%
lên **100% (2/2 trận)**, 100/100 giữ **100%**.

Trận thua duy nhất (m-12312, hạng bét) là một lỗi KHÁC, có sẵn từ trước — xem
[NK-21].

Cổng cơ chế xác nhận đúng chuỗi nhân quả đã dự đoán — `HEX_DBG_BOSOT` trên
m-11585 seed 11: **SOT_READY 17/30 → 8/23**, số lượt xe-ngày rảnh 30 → 23. Gặt an
toàn hơn → phần vét không bị vứt → xe kết thúc ngày còn về được điểm hẹn → nạp
được nhiều hơn (XANGCAP) → hôm sau đi xa hơn.

### ĐÃ THỬ CÙNG ĐỢT VÀ BÁC BỎ: áp cùng bản sửa cho `buildRouteFromSpotOrder`

Hàm anh em (dựng tuyến đi qua các quán theo THỨ TỰ cho trước) cũng lấy
`options.front()` một cách mù quáng. Áp đúng bản sửa trên, `n=24`:

```
LOẠI  −2,54 (t=−0,98)   thắng 6 / thua 9
PHẦN  −7,54 (t=−0,88)   thắng 8 / thua 15
```

Không đủ bằng chứng nhưng nhất quán âm, nên **không nhận**. Vì sao khác kết quả
với `rolloutNode`: hàm này chạy chủ yếu ở pha VÁ PHỦ LOẠI (2b), nơi thứ tự quán
là **cho trước** và mục tiêu là chèn cho được một loại còn thiếu. Ép chặng phải
an toàn xăng làm quán chèn vào không tới nổi, cả đuôi tuyến rụng theo — đúng cơ
chế "chèn thêm 1 quán làm rơi 2 quán khác" đã ghi ở chú thích trong pha 2b. Ở
`rolloutNode` thì ngược lại: nó tự CHỌN quán, nên có quán an toàn để đổi sang.

### ĐÃ THỬ CÙNG ĐỢT VÀ BÁC BỎ: beam đào sâu khi còn sót loại

Giả thuyết dựa trên một quan sát sắc: cùng bản đồ m-11584, **ngày 5 vào ngày với
316 xăng, đốt 228, phủ 26/32; ngày 9 vào ngày với 199 xăng, đốt 222, phủ 32/32.**
Ít xăng hơn, đốt như nhau, phủ đủ. Khác biệt duy nhất là `lastDay` tắt
`protectFuture` — trong đó có việc `beamScore` xếp cờ sàn-nhiên-liệu TRÊN
`pieces` lúc CẮT TỈA. Sàn đòi giữ ~91% xăng hiện có, nên một nhánh phải "đầu tư"
xăng để với tới loại ở xa bị loại từ tầng nông, trước khi kịp chạm loại đó.

Bản sửa: xếp `pieces` lên trên cờ sàn CHỈ khi còn sót loại (`beamPiecesFirstWhenShort`).

```
LOẠI  −2,78 (t=−1,23)   thắng 4 / thua 9
PHẦN  +2,33 (t=+0,46)
```

Không có tín hiệu. **Bài học:** quan sát "ngày cuối làm được" lại một lần nữa
không dẫn tới bản sửa dùng được — đúng như [NK-01] đã cảnh báo. Ngày cuối phủ đủ
vì nó **không phải trả giá cho ngày mai** (kết thúc ở đâu cũng được), chứ không
phải vì thước đo ngày giữa quá dè dặt. Đừng dựng giả thuyết thứ ba trên cùng
quan sát này.

### ĐÃ THỬ CÙNG ĐỢT VÀ BÁC BỎ: xăng trên phần khi còn sót loại

Bản **có điều kiện** mà [NK-06] để ngỏ: xếp `fuel` trên `pieces` CHỈ khi kế hoạch
đang chấm còn sót loại (`brandsShort > 0`), để không tái diễn thảm hoạ mất 144
phần ở lớp đã kịch trần. Cài ở cả `routeScore` lẫn `composeScore`, cờ
`opts.fuelWhenShort`.

```
LOẠI  +0,56 (t=+0,17)   thắng 5 / thua 11
PHẦN −10,83 (t=−1,42)   thắng 4 / thua 14
```

Không có tín hiệu ở tiêu chí #2 mà mất phần. **Vì sao lý lẽ trượt:** "xăng đổi
được thành loại" chỉ đúng nếu chỗ nghẽn là LƯỢNG xăng. Đo ở [NK-13] cho thấy
không phải: bot đã đốt 1,7 lần chặn dưới lý thuyết mà vẫn thiếu loại. Tiết kiệm
thêm xăng chỉ làm tuyến nông đi, không đổi được thành loại. Giữ code, cờ TẮT.

---

<a name="nk-15"></a>
## [NK-15] Kho di động — lịch xe tiếp liệu nhiều điểm đỗ

**Ngày:** 2026-09-07 · **Trạng thái:** ĐÃ BÁC BỎ (bản này; hướng thì chưa đóng)
· **Cờ:** `opts.mobileDepot` (mặc định TẮT) · **Code:** `include/planner/rendezvous.hpp`

### Ý tưởng và vì sao nó có vẻ đúng

[NK-13] cho thấy nút thắt là hậu cần, và số học của kho TĨNH nói nó không thể
đủ: xe rời điểm hẹn bình đầy (64 xăng ≈ 102 bước ở 1,6 bước/xăng), trung vị
quán→hub 26 bước nên khứ hồi ăn 52 — còn 49% là làm việc. Nên cho xe tiếp liệu
một **lịch trình**: dãy điểm đỗ có cửa sổ `[from, until)`, chốt **TRƯỚC** khi lập
lại lộ trình (đúng chỗ [NK-12] làm ngược). Chỗ hẹn ưu tiên là nơi xe tuần tra
**đang nằm không** — lớp yếu bỏ phí 21-26% bước, phần lớn là nghỉ cuối ngày, nên
gặp ở đó vừa rẻ nhất vừa rót được nhiều nhất.

### Cổng cơ chế: KHÔNG MỞ

Ngân sách ép 600ms, m-11585, seed 11 (chỉ đếm sự kiện, không so điểm):

```
                 XANGCAP   DUNGBUOC
hub tĩnh           215      80,6%
lịch 3-4 điểm đỗ    93      37,8%     <- ngược chiều
```

### Vì sao trượt — hai lỗi, cả hai đều đáng nhớ

**(a) Kho di động thì lúc ĐANG ĐI là ĐÓNG CỬA.** Lịch sinh ra có dạng
`559[0,6) 504[20,het)`: điểm đỗ giữa chỉ mở 6 bước, và cả khoảng `[6,20)` không
ô nào nạp được vì xe tiếp liệu đang trên đường. Hub tĩnh mở **trọn 64 bước**.
Trên bản đồ 32×32 với ngày 64 bước, đi giữa hai điểm đỗ ăn 20-40 bước, nên lịch
nhiều điểm đỗ tự bóp thời gian mở của chính nó xuống dưới một nửa.

**(b) Hàm mục tiêu đếm nhầm thứ.** Nó cộng xăng rót được trên các quỹ đạo ĐÃ
ĐÓNG BĂNG của lượt pass trước. Nhưng giá trị thật của hub tĩnh **không** nằm ở
những cuộc gặp đó — nó nằm ở chỗ xe tuần tra sẽ **lập lại lộ trình để đi qua
đó**. Đo theo quỹ đạo cũ thì hub tĩnh được ~0 điểm, nên bộ chọn vui vẻ đổi một
điểm mở 64 bước lấy ba cửa sổ 6 bước. Ghi rõ: **đừng chấm một phương án hậu cần
bằng số cuộc gặp trên lộ trình sắp bị thay.**

### Đối chiếu: trần của hướng này thấp hơn tưởng

Giải TỐI ƯU CHÍNH XÁC cho xe tiếp liệu (quy hoạch động trên chuỗi điểm hẹn) trên
đúng quỹ đạo thật của m-11584/11585:

```
hub tĩnh (thật)          175-179 xăng/ngày
xe tiếp liệu chạy tối ưu 204-207 xăng/ngày   +15%
cần để dùng hết bước     ~300
```

Nên kể cả làm hoàn hảo, **lắp điểm hẹn di động lên lộ trình có sẵn chỉ được
+15%**. Muốn hơn thì phải là ĐỒNG THIẾT KẾ thật (lộ trình xe tuần tra đổi theo
lịch), và bản này chưa chứng minh được điều đó.

### Giữ hay bỏ

**Giữ code, cờ TẮT.** `rendezvous.hpp` (gom khoảng đứng + beam chọn dãy điểm đỗ)
và hạ tầng cửa sổ thời gian ([NK-14]) là điều kiện cần cho mọi bản sau. Hai
hướng còn mở, theo thứ tự đáng thử:

1. **Tối đa 2 điểm đỗ, mỗi điểm mở ≥ 40% ngày** — nhắm thẳng vào lỗi (a).
2. **Chấm theo KHẢ DỤNG, không theo trùng khớp**: giá trị một điểm đỗ ≈ (thời
   gian mở) × (số xe với tới được trong tầm xăng), thay vì số cuộc gặp trên quỹ
   đạo cũ — nhắm vào lỗi (b).

---

<a name="nk-14"></a>
## [NK-14] `RouteTable` biết THỜI GIAN — bỏ `mask`, nhãn mang mốc nạp

**Ngày:** 2026-09-07 · **Trạng thái:** ĐÃ GỠ khỏi cây làm việc
· **Lưu ở:** `phantich/kho_di_dong.patch` (`git apply` để dựng lại)

> **Đo được so với `c10668a`, n=18: LOẠI −7,17 (t=−2,29), PHẦN −10,44 (t=−2,03).**
> Vượt ngưỡng theo chiều XẤU. Vì [NK-15] (thứ duy nhất cần tới hạ tầng này) cũng
> không qua cổng cơ chế, nên gỡ hẳn thay vì giữ một bản refactor nửa vời. **Phần
> DUY NHẤT được giữ lại** là tối ưu "lọc Pareto trước, dựng đường sau" — nó độc
> lập với mọi thứ khác và đo riêng ra trung tính-đến-dương (n=24: LOẠI −0,88
> t=−0,54, PHẦN +7,25 t=+1,57, BƯỚC +1,52 t=+1,84) trong khi cho LNS **+40%
> vòng/ngày**.
>
> Chưa truy được phần ngữ nghĩa nào gây hồi quy: đã thử lùi
> `hubActiveDuring` → `hubActiveAt` và còn xấu hơn (−7,17 so với −3,67). Ai dựng
> lại thì phải bisect tiếp, đừng tin là chỉ cần bật lên.

### Món nợ được trả

`HubWindow` chỉ có `from`, và `activeMask(t0)` chốt tập điểm nạp tại **lúc bắt
đầu truy vấn**. Hệ quả: hễ có cửa sổ hữu hạn là sinh lộ trình lạc quan → bị
`routeValidForAgent` loại hàng loạt (m-9540 sập 271 → 89 loại, [NK-12] mục b).
Đây là món nợ 1 ghi ở [NK-11].

### Bản sửa

Nhãn ngược vốn đã mang `steps`. Thêm `postSteps` (số bước từ ô nạp tới đích) và
`refillCell`, thì thời điểm nạp tuyệt đối = `t0 + (steps − postSteps)` — kiểm
cửa sổ **chính xác** ngay lúc truy vấn, không cần mask. Bảng nay khoá theo ĐÍCH
thay vì (mask, đích).

Hai chi tiết bắt buộc, cả hai đều tìm ra bằng đo:

1. **So trội chỉ trong cùng "họ"** (cùng ô nạp / cùng là loại không nạp). Một
   bảng nay phục vụ mọi thời điểm, mà nhãn nạp luôn có `need` nhỏ hơn nên nó sẽ
   giết sạch nhãn không nạp — truy vấn ngoài cửa sổ hết đường đi.
2. **Lọc Pareto TRƯỚC, dựng đường SAU.** Bản đầu dựng đường cho mọi nhãn rồi mới
   vứt đi; với nhiều họ thì số nhãn quét tăng theo số điểm đỗ. Đo được: LNS tụt
   **1790 → 1313 vòng/ngày** (m-11575). Dựng lười thì lên **2469** — tức nhanh
   hơn cả bản gốc **+40%**, vì bảng cũng ít hơn (bỏ chiều mask).

### Một thay đổi ngữ nghĩa ĐÃ THỬ VÀ LÙI

Đặt `napTaiCho = hubActiveDuring(ô, t, hết ngày)` — đúng luật hơn (xe đứng yên
tới hết ngày thì xe tiếp liệu ghé lúc nào cũng nạp được). Đo A/B ghép cặp, 6 bản
đồ × 3 seed, n=18:

```
LOẠI    −3,67 (t=−1,61)   B thắng 5 / thua 10
PHẦN   −10,83 (t=−1,85)   B thắng 5 / thua 12
XANGCAP −10,67 (t=−1,87)
```

Chưa đủ bằng chứng theo ngưỡng |t|<2, nhưng **cả bốn cột cùng chiều âm** nên
không nhận. Cơ chế suy ra được: nó làm MỌI tuyến kết thúc trên ô điểm hẹn đều
báo `endFuel = fuelCap`, nên khoá `fuel` trong thước đo mất hết độ phân giải —
bộ tìm kiếm không còn phân biệt "về tới nơi sớm còn nhiều xăng" với "về tới nơi
lúc kiệt". Giữ mốc chặt (`hubActiveAt` tại đúng bước dừng).

---

<a name="nk-13"></a>
## [NK-13] Chẩn đoán 2026-09-07 — hậu cần là nút thắt DUY NHẤT còn lại

**Ngày:** 2026-09-07 · **Trạng thái:** PHÂN TÍCH (mốc để mọi bản sau đối chiếu)
· **Dữ liệu:** 26 trận thật m-11562..11587, fixture ở `examples/setups115/`

### Phép thử quyết định

`selfplay_setup`, ĐÚNG đội hình 7+1 (`--refuel-count 1`), đúng bộ tìm kiếm, đúng
ngân sách — chỉ đổi `fuelLimits`:

| trận | xăng 64 | xăng ∞ |
|---|---|---|
| m-11575 | TC2 **269**/320 · 329 phần | TC2 **320**/320 · **436** phần |
| m-11585 | TC2 **284**/320 · 350 phần | TC2 **320**/320 · **486** phần |

Bỏ giới hạn bình là TC2 **kịch trần ngay** và TC3 tăng **33-40%**. Nên khoảng
cách còn lại của lớp yếu KHÔNG nằm ở beam/LNS/B&B, cũng không ở thứ tự thước đo.

### Cán cân nhiên liệu (phát lại bản nộp cuối của 26 trận)

```
m-11584: đội đốt 209 xăng/ngày · được rót 175 · cần ~300 để dùng hết 448 bước
mỗi bước đi đâu:  13% rơi vào quán và thu được phần · 61% di chuyển · 26% đứng im
```

### Vì sao sập đúng ở "32 loại" — cùng 64 bước/64 xăng/7+1

```
 8 loại  -> 6,2-8,0 lần nạp/ngày, bỏ phí 2-4% bước   (m-11569, m-11572, m-11577)
32 loại  -> 3,1     lần nạp/ngày, bỏ phí 21-26% bước (m-11584, m-11585, m-11575)
```

Phủ 32 loại **ép xe tản ra**; tản ra thì hub tĩnh nằm ngoài tầm. Số học một chu
kỳ: rời hub bình đầy = 64 xăng ≈ 102 bước; khứ hồi 2×26 = 52 bước → **49% là làm
việc**. Khớp đúng mức sử dụng bước đo được.

### `ready` KHÔNG phải thủ phạm chính — sửa lại kết luận cũ

Bộ đếm `HEX_DBG_BOSOT` (cuối `planTeamDay`) hỏi ba câu cho mỗi xe còn thừa bước.
m-11585, bản nộp cuối, 10 ngày:

```
SOT_READY = 17/30 lượt xe-ngày rảnh -> còn quán ghé được mà VẪN giữ ready
SOT_TU_DO =  0                       -> KHÔNG lượt nào bị ràng buộc ready chặn
SOT_KHONG = 13                       -> thật sự không tới nổi
```

Ở mép biên, ràng buộc kết thúc ngày không chặn gì. Nó là **hệ quả** của thiếu
xăng chứ không phải nguyên nhân. 17 lượt kia là **lỗi tìm kiếm thuần tuý** — phần
miễn phí bỏ lại, phần lớn thuộc loại đã phủ nên là mất TC3, không phải TC2.

### Cách dựng lại mọi con số

```bash
python phantich/01_bang_tong_hop.py          # bảng 26 trận
tools/selfplay_setup.exe examples/setups115/m-11585.jsonl --lns-seed 11
HEX_DBG_BOSOT=1 tools/selfplay_setup.exe examples/setups115/m-11585.jsonl --lns-seed 11
# xăng ∞: chép fixture, đặt "fuelLimits":100000, chạy với --refuel-count 1
```

---

<a name="nk-12"></a>
## [NK-12] Nguyên nhân gốc — đội xe chỉ chạy 76% công suất vì thiếu xăng

**Ngày:** 2026-09-06 · **Trạng thái:** ĐANG ĐO · **Cờ:** `opts.rendezvous`
(mặc định TẮT) · **Code:** `include/planner/rendezvous.hpp`

### Nguyên nhân gốc, bằng phép bảo toàn

Hai con số vốn đã nằm sẵn trong code, chưa ai đặt cạnh nhau:

```
fuelLimits = 64      (cả 4 fixture 64 bước: m-9540/9550/4183/4556)
40 xăng / 64 bước    (đo m-3370 — chú thích "bước/2" ở day_plan.hpp)
```

Bình xăng vừa đúng **một ngày rưỡi**. Bảo toàn cả trận, đội 7+1 × 10 ngày:

| | |
|---|---|
| xăng ban đầu | 7 × 64 = **448** |
| tổng xăng đo được | ~**2.126** (3,3 lượt nạp/ngày) |
| công việc mua được | 2.126 ÷ 40 ≈ **53 ngày-xe** |
| công việc có sẵn | 7 × 10 = **70 ngày-xe** |

→ **đội xe chạy ở 76% công suất.** Một phần tư số ngày-xe nằm không, thuần túy
vì hết xăng. Cân bằng cần **~5,2 lượt nạp/ngày**; bản gốc đạt **3,3**.

Nghĩa là beam/LNS/B&B tối ưu **cách tiêu** một nguồn lực mà **tổng cung** do một
công thức chấm điểm chỉnh tay quyết định và **không vòng tìm kiếm nào chạm tới**.
[NK-09], [NK-10], [NK-11] đều nhắm vào công thức đó. Nhắm sai chỗ.

### Điều luật chơi thật sự nói

`simulator.hpp:230-234` kiểm **mỗi bước**, ở **bất kỳ ô nào**:

```cpp
bool refuelPresent = any_of(... other.type == Refuel && other.pos == agent.pos ...);
if (refuelPresent) agent.fuel = fuelCapacity;
```

**Luật không có khái niệm "hub".** `HubWindow`/`bestCell`/`computeHubs` là cấu
trúc dữ liệu bot tự bịa, và nó tự áp một ràng buộc trò chơi không có: *xăng chỉ
tồn tại ở một ô cố định, xe nào muốn thì tự đi tới lấy*. Hệ quả: chi phí đi nạp
đổ hết lên **bước xe tuần tra** — nguồn lực khan hiếm nhất, chính là thứ quyết
định tiêu chí #2 — trong khi **bước xe tiếp liệu miễn phí** và bỏ không 92%.

### Bản sửa

Sau khi lộ trình xe tuần tra đã **đóng băng**, phát lại chúng để biết xe nào ở ô
nào tại bước nào, rồi cho xe tiếp liệu **đi cắt ngang quỹ đạo ấy**. Chọn dãy điểm
hẹn bằng **quy hoạch động trên bitmask** (≤12 xe → tối ưu chính xác), hai ràng
buộc cứng: đi kịp giữa hai điểm hẹn, và **về đúng `bestCell` trước khi hết ngày**.

Ràng buộc thứ hai là cố ý: `refreshHubReserve` tính khoản dự trữ `ready` theo hub
còn sống tới cuối ngày, nên giữ `bestCell` làm chỗ dừng cuối thì ngữ nghĩa
`ready` **không đổi** và lớp an toàn [NK-07] không thể bị phá.

Ba điều bản này **không** làm, và đó là lý do nó an toàn:

1. không lập lại lộ trình xe tuần tra — chúng là **đầu vào đã chốt**;
2. không động vào `hubs` một chút nào;
3. không tin suy luận của chính nó — đổi xong thì **kiểm lại toàn bộ** bằng
   `validatePlan` (trọng tài đúng luật, dựng mốc nạp từ **quỹ đạo thật** của xe
   tiếp liệu). Hỏng một cái là lùi về nguyên bản.

### Hai lỗi thiết kế của chính bản sửa, tìm ra bằng đo

**(a) Đặt ở pass 1 thì lời hẹn thành lạc hậu.** Bản đầu gọi ngay sau
`computeHubs(true)`. Lịch hẹn chốt theo lộ trình pass 0, rồi harvest/vá-phủ/B&B/
LNS (6.000-10.000 vòng) đổi lộ trình sau đó — tới điểm hẹn thì xe đã đi chỗ khác.
Đúng lớp ghép nối đồng bộ mà **Drexl 2012** cảnh báo. **Sửa: chuyển xuống cuối
đường ống**, nơi lộ trình đã đóng băng nên lời hẹn là chính xác.

**(b) Nhét cửa sổ điểm hẹn vào `hubs` làm sập bot.** `RouteTable` chốt `mask` tại
lúc truy vấn (món nợ 1 của [NK-11]), cửa sổ điểm hẹn lại hẹp → sinh lộ trình lạc
quan → `routeValidForAgent` loại hàng loạt. Đo trên m-9540:

```
A (bản cũ)             NAP 3,3/ngày   loại/ngày lũy kế 271
B (hẹn + cửa sổ)       NAP 2,2        loại  89   <-- SẬP
C (hẹn, không cửa sổ)  NAP 3,1        loại 265
```

**Sửa: không đụng vào `hubs`.** Chỉ thay `plans[ri]`; `validatePlan` vẫn nhìn
thấy các lần nạp qua quỹ đạo thật nên cái lợi không mất.

### Bài học đo lường: `--budget-ms 400` KHÔNG dùng để so điểm được

Lượt đo đầu ở 400ms cho m-9550 loại **120** cho nhánh B; chạy lại đúng seed đó
cho **219**. Ba lượt lặp cùng seed: A = 217/212/207, B = 221/206/218.

Ở ngân sách ép 400ms, số vòng LNS phụ thuộc **tốc độ đồng hồ thực**, nên cùng
seed vẫn ra kết quả khác nhau — biên độ nhiễu **nuốt trọn** mọi hiệu ứng cần đo.
**Ngân sách ép chỉ dùng để kiểm CƠ CHẾ (số lượt nạp), tuyệt đối không dùng để so
điểm.** So điểm phải chạy ở `daySeconds` thật của từng trận.

### Công tơ cơ chế

Thêm `TeamState::refuelEvents` (`simulator.hpp`) — đếm lần xe tuần tra **thực sự**
được nạp thêm (bỏ qua lần gặp khi bình đã đầy). In ra dòng `NAP=` của
`selfplay_setup`. Mục đích: kiểm một bản sửa hậu cần bằng **một lượt chạy** thay
vì A/B 30 phút. Mốc cân bằng cho 7+1 ở 64 bước/xăng 64 là **~5,2 lượt/ngày**.

### Cổng cơ chế: ĐÃ QUA

Ngân sách ép 400ms, seed 11, sau khi sửa cả (a) và (b):

```
             m-9540      m-4183      m-4556      m-9550
A (cũ)       3,5/ngày    3,1         3,4         3,7
B (hẹn)      6,5         6,3         5,7         6,2
```

Vượt mốc 5,2 trên cả bốn bản đồ. Cơ chế **chạy**.

### Cổng điểm số: KHÔNG QUA — và nó bác bỏ chính giả thuyết gốc

Ngân sách **thật**, ghép cặp, 4 bản đồ × 3 seed, **n=12**:

```
nạp/ngày   3,89 -> 6,47   (+66%)   12/12 cặp tăng
LOẠI       −3,58  (t=−1,49)        B thắng 3 / thua 8 / hoà 1
PHẦN       −6,25  (t=−1,09)        B thắng 5 / thua 7
```

**Cơ chế thắng tuyệt đối, điểm số không nhúc nhích.** Đó là bằng chứng mạnh nhất
có thể rằng **tổng cung xăng KHÔNG phải nút thắt**.

Số học "76% công suất" ở trên **SAI**: nó lấy con số *40 xăng/64 bước* đo trên
**m-3370** rồi ngoại suy cho lớp 64 bước. Đo thẳng trên chính các bản đồ đó:

```
XANGCON  = 53-57%   xe kết thúc ngày còn HƠN NỬA BÌNH
CHETXANG = 0        không xe nào chết xăng, kể cả bản gốc
DUNGBUOC = 81-88%   còn thừa 12-19% ngân sách bước
```

Đừng lặp lại lỗi này: **số đo nhiên liệu của một lớp bản đồ không suy ra được cho
lớp khác.**

### Cách đọc thứ hai cũng bị bác bỏ

Giả thuyết: nửa bình còn lại là do **chính sách `hubReserve` ép để dành**, không
phải thừa — nếu vậy [NK-01] (nới ngưỡng giữ xăng) sập chỉ vì hồi đó thiếu hậu cần
đỡ, mà nay có 6,5 lượt nạp/ngày thì nới được.

Đo (2 bản đồ × 3 seed, ngân sách thật, **B = chỉ hẹn**, **C = hẹn + ngưỡng 2/5**):

```
LOẠI  −7,50 (t=−1,51)   C thắng 2 / thua 4
PHẦN  −14,0 (t=−1,27)
CHETXANG  0 -> 6  va  6 -> 12
```

Nới ngưỡng **vẫn làm xe chết xăng dù đã 6,5 lượt nạp/ngày**. Cộng với [NK-01]
(−40,7, t=−7,37) thì hướng "nới giữ xăng" coi như đóng, có hay không có điểm hẹn.

### Kết luận thật, và nó chỉ đúng một hướng

Bốn dữ kiện đặt cạnh nhau:

| dữ kiện | nguồn |
|---|---|
| xăng **vô hạn** → 320/320 với đúng đội 7+1 | đo trước, 4 fixture |
| xăng thật **+66%** → không đổi gì | NK-12, n=12 |
| xe còn **hơn nửa bình**, **0 chết xăng** | XANGCON/CHETXANG |
| **ngày cuối** (tắt `protect`) phủ **32/32**; ngày giữa 22-29 | `options.hpp` |

Ràng buộc không phải **LƯỢNG** xăng — mà là **VỊ TRÍ**: mọi ngày không phải ngày
cuối, lộ trình buộc phải **kết thúc trong tầm với của điểm hẹn**. Đó là ràng buộc
hình học, và nó cắt nhỏ vùng khả dĩ. Ngày cuối không có nó nên kịch trần ngay.

**Và bản NK-12 đã cố ý thiết kế bỏ đúng chỗ đó đi:** để giữ ngữ nghĩa `ready`
không đổi (an toàn), nó ép xe tiếp liệu **bắt buộc về `bestCell` cuối ngày**. Tức
là nó tăng lượng xăng — thứ không thiếu — và giữ nguyên ràng buộc vị trí — thứ
đang siết. Cẩn thận quá tay thành vô hiệu.

**Hướng còn lại, chưa thử:** đảo chiều — thay vì *"xe tuần tra phải kết thúc gần
điểm hẹn"*, cho **xe tiếp liệu kết thúc ở nơi xe tuần tra kết thúc**. Nó đi không
tốn xăng nên tới đâu cũng được; hạ tầng phát-lại-quỹ-đạo và QHD bitmask của
NK-12 dùng lại được nguyên vẹn. Nhưng nó **đổi ngữ nghĩa `ready`**, tức chạm vào
đúng lớp an toàn [NK-07] — phải làm cẩn thận và có cổng kiểm riêng.

### Giữ hay bỏ

**Giữ, cờ TẮT.** Bản thân điểm hẹn không làm bot mạnh lên, nhưng:
`rendezvous.hpp` (phát lại quỹ đạo + QHD bitmask) là hạ tầng cho hướng đảo chiều
ở trên; công tơ `NAP=` kiểm được mọi bản sửa hậu cần bằng một lượt chạy; và
`patrolStops` là bản sao đúng-từng-dòng của `validatePlan`, dùng lại được.

---

<a name="nk-11"></a>
## [NK-11] Rà soát toàn bộ code — ba lỗi thật ở chỗ đặt điểm hẹn

**Ngày:** 2026-09-05 · **Trạng thái:** ĐANG TREO (đã sửa, đo ra trung tính, cờ tắt)

Đọc toàn bộ `include/` + `src/client.cpp` (trừ `ws/tls/json` hạ tầng và
`arena.cpp`). Ba lỗi thật, đều ở khâu đặt điểm hẹn.

### Lỗi 1 — `client.cpp` giữ bản sao thứ ba của luật chọn xe tiếp liệu

`client.cpp:269` vẫn là top-k của 1-median, chú thích ghi *"(như planner)"* —
sai từ khi [NK-05] sửa `assignment.hpp` và `tools/selfplay_setup.cpp` mà bỏ sót
bản này. Hệ quả: ép `--refuel-count` trong trận thật chạy **luật khác** với luật
công cụ đo đang dùng. **ĐÃ SỬA, không cần cờ** — đây là sửa cho nhất quán.

### Lỗi 2 — hễ có xe kẹt xăng, ứng viên đặt hub nổ ra toàn bản đồ

```cpp
if (!fuelPoor.empty())
    for (int i = 0; i < g.width * g.height; ++i)
        if (fromRefuel.dist[i] <= stepsToday) candidates.push_back(i);
```

Hai hậu quả: (a) hub rời khỏi quán, mà đo được **hub trên quán → nạp xăng miễn
phí** (0-1% số bước) còn ngoài quán → chuyến đi riêng (7%); m-9540 là trận duy
nhất hub ngoài quán 6/10 ngày, cũng là trận tệ nhất. (b) mỗi ứng viên chạy một
`stepDijkstra` toàn bản đồ → hàng trăm Dijkstra trong đường nóng.

### Lỗi 3 — số hạng đẩy hai hub ra xa vừa thừa vừa áp đảo

`alreadyU2Covered` đã là bước tham lam k-median đúng đắn. Chồng lên nó là
`10000 × (64 − d)`: ở khoảng cách tối ưu cho **290.000** so với thưởng phủ quán
**40.000** — gấp 7 lần. Đo trên m-9540: cặp hub tối ưu cách 35 bước cho trung vị
quán→hub **16 bước**; luật phạt ép cách ≥64 bước cho **26 bước**, tức **dài hơn
59%** và rơi lại đúng vùng 80% ngân sách ngày.

### Kết quả đo — TRUNG TÍNH

`tools/ab.sh`, 13 fixture thật, 3 seed, **n=39 cặp**, ngân sách thật:

```
LOẠI  −0,21 (t=−0,14)  B thắng 11 / thua 18 / hoà 10
PHẦN  |t| < 2          B thắng 16 / thua 22
```

Mẫu lớn nên đây là "không có tác dụng" chắc chắn, không phải thiếu lực.

**Vì sao — và nó nhất quán:** lỗi 2 chỉ kích hoạt khi `fuelPoor` không rỗng, mà
**[NK-07] đã chặn đúng chỗ đó**. Xe không tự kẹt nữa nên hub không bị kéo khỏi
quán nữa. Bản sửa đến sau và không còn gì để sửa — **trùng lặp, không phải sai**.

Lỗi 3 chỉ có nghĩa khi k≥2 mà bot luôn chọn 1 xe tiếp liệu, nên nó **bằng 0** ở
cấu hình đang chạy.

**Giữ hay bỏ:** giữ. Lỗi 1 là nhất quán bắt buộc; lỗi 2 bỏ được hàng trăm
Dijkstra thừa; lỗi 3 là điều kiện cần nếu sau này thử lại 6+2. Nhưng **không
tính vào cột thắng** — chúng không làm bot mạnh lên.

### CHƯA ĐO: 6+2 với cả ba nhiễu đã gỡ

[NK-02] đo 6+2 khi còn **cả ba** nhiễu (top-k, đẩy xa, chưa có NK-07). Phép đo
lại đã dựng nhưng bị dừng giữa chừng. Đây là câu hỏi cấu hình cuối cùng còn mở,
và có chứng cứ thực tế: đối thủ dùng 6+2 đạt **311/320** ở m-4183.

**NHƯNG** lưu ý quan trọng: 7 xe thu **trội hơn 6 xe ở CẢ HAI tiêu chí** — phủ
32 quán dễ hơn (4,6 so với 5,3 quán/xe) và trần số phần cao hơn (155 so với
145/ngày). Nên **6+2 chỉ là phương án chữa cháy cho riêng lớp 64 bước**; sửa được
hậu cần cho 7+1 thì nó thành vô nghĩa ở mọi cấu hình. Và con số 311 của đối thủ
**không phải trần** — một đội có hậu cần tốt với 7+1 phải làm hơn.

### Hai món nợ tự tạo, phải trả TRƯỚC khi bật cờ tương ứng

1. **`RouteTable` đánh khoá bảng theo `(mask, đích)`**, mà `mask` chốt tại thời
   điểm BẮT ĐẦU truy vấn. Với ngữ nghĩa cũ (`from` only) là an toàn; với `until`
   hữu hạn thì route có thể được tính nạp tại hub **sẽ đóng cửa trước khi xe
   tới** → route lạc quan về xăng, đúng lớp lỗi mất 3 ngày ở m-3515. Vô hại hôm
   nay vì `mobileHub` tắt (mọi hub `until = vô cùng`). **Phải sửa trước khi bật
   bất cứ thứ gì tạo cửa sổ hữu hạn.**
2. **Chặn trên của B&B trong `recombineRoutePools`** gọi `composeScore` với
   `brandsShort` lạc quan nhất; khi `fuelOverPieces` bật, `brandsShort` **đổi thứ
   tự các khoá** nên "chặn trên" không còn chắc trội — có thể cắt nhầm nhánh tốt.
   Vô hại hôm nay (cờ tắt).

### Một nghi vấn đã được giải oan

m-9543 chỉ dùng 2226 ms cho cả 10 ngày — **không phải lỗi**. Đó là logic "không
nộp lại bản trùng byte" (thêm sau khi thua m-4064 vì tiêu chí #4). Bản đồ 8
quán/200 bước thì bản nhanh đã kịch trần nên bản cải thiện trùng và bị bỏ đúng.

---

<a name="nk-10"></a>
## [NK-10] Xe tiếp liệu dừng nghỉ ở quán nằm trên đường đi

**Ngày:** 2026-09-04 · **Trạng thái:** ĐÃ BÁC BỎ

Ý tưởng: xe tiếp liệu đi đúng đường cũ, chỉ **dừng nghỉ ở quán nằm sẵn trên
đường** rồi đi tiếp — chi phí thêm bằng 0 theo cấu tạo, mà cả ngày có hai điểm
nạp thay vì một.

**Đo (n=15 cặp):** LOẠI **+0,33 (t=0,26)**, PHẦN không đủ bằng chứng. 8/15 cặp
hoà y hệt.

**Vì sao trượt:** phần lớn các ngày **xe tiếp liệu không đi đâu cả** — nó đã
đứng sẵn ở `bestCell` từ hôm trước (m-4556: hub chỉ đổi chỗ 4 lần trong 10 ngày,
xe tiếp liệu dùng 54/640 bước). Không có "đường đi" nào để dừng nghỉ trên đó, nên
bản sửa nằm im 6/10 ngày.

**Bài học:** một lượt chạy đơn lẻ cho +22 trên m-9540; 3 seed cho +2,7. Lại một
lần nữa bị nhiễu lừa.

---

<a name="nk-09"></a>
## [NK-09] Điểm hẹn di động — bản đi cứu xe kẹt

**Ngày:** 2026-09-04 · **Trạng thái:** ĐÃ BÁC BỎ (hạ tầng `until` thì GIỮ)

Cho xe tiếp liệu ghé một chỗ sớm cạnh xe nghèo xăng nhất rồi mới về ô trung tâm.

**Cổng cơ chế KHÔNG MỞ:** tỉ lệ lượt-nạp đi từ 43% lên **44%** (ngưỡng tự đặt là
trên 85%). Dừng ngay, không chạy A/B — đúng quy trình.

**Vì sao trượt:** hẹn **nơi** mà không hẹn **giờ**. Xe nghèo xăng không đứng yên
tại ô đó — nó có xăng (nhờ [NK-07]) nên đi làm việc ngay; xe tiếp liệu tới nơi
thì chỗ đó trống.

**GIỮ LẠI phần hạ tầng:** `HubWindow` nay có `until`, và 5 chỗ tiêu thụ đã tôn
trọng khoảng [from, until). Mô hình cũ **không diễn đạt nổi việc xe tiếp liệu rời
đi** — cùng lớp lỗi đã làm mất 3 ngày ở m-3515. Xem món nợ 1 ở [NK-11].

---

<a name="nk-08"></a>
## [NK-08] Vì sao CHỈ hỏng ở 64 bước — số học ngân sách ngày

**Ngày:** 2026-09-04 · **Trạng thái:** PHÂN TÍCH (chưa có bản sửa)

Mục này tồn tại để **không ai đi lại năm hướng đã bị số học loại trừ**. Đọc nó
trước khi đề xuất bất cứ điều gì cho lớp 64 bước.

### Ba đẳng thức quyết định

**(1) Cung bằng cầu, với MỌI số xe.** Ở cấu hình xăng = số bước, xe đốt đúng một
bình mỗi 2 ngày:

```
cầu/ngày           = số xe × (bước/2)          = số xe × 32
cung tối đa/ngày   = (số xe / 2) × bình        = số xe × 32
```

Đổi đội hình làm cả hai vế cùng giảm. **Thêm xe tiếp liệu KHÔNG tạo thêm xăng** —
lợi ích duy nhất của nó là rút ngắn quãng đường tới điểm hẹn. Đây là lý do [NK-02]
đo ra 6+2 chỉ +5,25 loại (t=1,45): ta đổi đội hình mà không đổi cấu trúc lộ trình.

**(2) Khối lượng phủ quán gần như cố định, nhưng ngân sách ngày thì không.**
Phủ 32 quán tốn ~26 nước đi mỗi xe, bất kể ngày dài bao nhiêu:

| bước/ngày | xe đi được | phủ quán chiếm | **còn dư để đi nạp** | kết quả |
|---|---|---|---|---|
| 100 | 50 nước | 26 | 24 | 320/320 |
| 75 | 37 nước | 26 | 11 | 319/320 |
| **64** | **32 nước** | **26** | **6** | **275/320** |

**(3) Xe tuần tra KHÔNG THỂ đi tới điểm hẹn ở 64 bước.** Đo thật (khoảng cách
theo BƯỚC từ hub tới các quán, ngày 5):

```
m-9540 (64 bước) : trung vị 26 bước → khứ hồi MỘT quán = 52 bước = 81% cả ngày
                   quán xa nhất     → khứ hồi          = 98 bước = 153% — BẤT KHẢ THI
m-9548 (75 bước) : trung vị 22 bước → khứ hồi          = 44 bước = 59% cả ngày
```

**81% so với 59% chính là vách đá giữa 64 và 75 bước.**

### Hệ quả: năm hướng bị loại trừ

| hướng | vì sao KHÔNG THỂ ra kết quả |
|---|---|
| Thêm xe tiếp liệu | đẳng thức (1) — bớt xe thu thì bớt cả hai vế |
| Nới ngưỡng giữ xăng | cho tiêu nhiều hơn → chết nhanh hơn ([NK-01] đo −40,7 loại) |
| Sửa khâu sinh lộ trình (hub, quạt, Pareto) | xăng vô hạn đã cho 320/320 → khâu đó không hỏng ([NK-03]) |
| **Quỹ đạo cánh hoa neo tại hub** | **đẳng thức (3) — 81% ngân sách chỉ để đi về. BẤT KHẢ THI.** |
| Ràng buộc cứng ([NK-07]) | có tác dụng (+4 đến +6) nhưng chỉ ngăn xe tự sát, **không tạo ra xăng** |

### Hướng duy nhất còn lại: ĐIỂM HẸN DI ĐỘNG

Xe tuần tra không đi tới xe tiếp liệu được, nên **xe tiếp liệu phải đi tới xe
tuần tra**. Nó làm được:

- có **64 bước/ngày**, bằng xe tuần tra;
- **di chuyển không tốn xăng** — bước là tài nguyên duy nhất nó tiêu;
- đang dùng **8%** (m-4556: 54/640 bước, đứng im trọn 6/10 ngày);
- **không cần khứ hồi** — chỉ đi từ xe này sang xe kia. Ba cuộc gặp ≈ hai chặng
  15-25 bước ≈ 30-50 bước, **vừa ngân sách 64**.

Xe tuần tra trả **52 bước** cho một lần gặp; xe tiếp liệu trả **15-25 bước** cho
MỖI lần gặp. Chênh lệch đó là toàn bộ bài toán.

Đây là §6.4 của `HEXUDON_BOT_SPEC.md`, đánh dấu `[P1][KHÓ NHẤT]`, **chưa ai làm** —
code hiện chỉ có bản rút gọn "kho đứng yên".

**Rủi ro đã biết:** bài toán đồng bộ hai chiều (tuyến xe tiếp liệu phụ thuộc nơi
xe tuần tra kết thúc, và ngược lại). Drexl (2012) khảo sát đúng lớp này và cảnh
báo LNS ngây thơ sẽ liên tục sinh nghiệm bất khả thi. Phần dễ: số cuộc hẹn mỗi
ngày ≤ 7 nên chọn thứ tự gặp giải TỐI ƯU CHÍNH XÁC bằng quy hoạch động trên
bitmask, tức thời.

**Kiểm chứng bằng CƠ CHẾ trước, một lượt chạy 2 phút** (đừng bỏ 30 phút A/B ngay):
tỉ lệ lượt-nạp phải đi từ **47% lên trên 85%**, tổng xăng cấp từ **155 lên trên
200/ngày**. Không nhúc nhích thì dừng, đừng đo tiếp.

### Phụ lục — chết xăng thật sự, đếm trên 13 trận

Định nghĩa: xe đi ≤ 8 bước trong ngày VÀ xăng < lượng cần để về tới điểm hẹn
(tức không tự đi nạp được nữa → chết vĩnh viễn).

| trận | quán | bước | xăng | lượt xe-ngày chết | bước mất trắng |
|---|---|---|---|---|---|
| m-9551 | 16 | 64 | 64 | **8 / 70** | 512 |
| m-9540 | 32 | 64 | 64 | **6 / 70** | 384 |
| m-9549 | 32 | 75 | 150 | 1 / 70 | 75 |
| *10 trận còn lại* | | | | **0** | 0 |

Chết xăng CHỈ xảy ra ở 64 bước với xăng 64. Nâng xăng lên 128 hoặc nới bước lên
75 thì về 0.

**CẢNH BÁO VỀ CÔNG CỤ:** bộ đếm `CHETXANG` trong `selfplay_setup` chỉ đếm
`fuel <= 0`. Xe 7 ở m-9540 nằm im 6 ngày với **1 xăng** — bộ đếm đó coi là "còn
sống". Ranh giới đúng là **"còn ít hơn lượng cần để bò tới xe tiếp liệu"**, không
phải "hết xăng". Đây là lý do lỗi này lọt lưới suốt thời gian dài.

**Chưa giải thích hết:** m-9550 (24 quán, 64/64) có **0 xe chết** mà vẫn chỉ
223/240. Nên ngoài chết xăng còn một khoản hao nữa — nhiều khả năng là xe đứng im
TỪNG PHẦN mỗi ngày vì không đủ xăng tiêu hết ngày, chưa tới mức chết hẳn.

---

<a name="nk-07"></a>
## [NK-07] Xe nằm chết vì khả thi nhiên liệu là *số hạng* chứ không phải *ràng buộc*

**Ngày:** 2026-09-03 (sửa 2026-09-04) · **Trạng thái:** ĐANG DÙNG

### Triệu chứng

Ở 64 bước với xăng bằng số bước, bot không bao giờ kịch trần tiêu chí #2:

| trận | quán | bước | xăng | DTS/trần | bước đợi | xe nằm chết |
|---|---|---|---|---|---|---|
| m-9540 | 32 | 64 | 64 | 275/320 = 86% | 966 | xe 7, **6 ngày liền** |
| m-9551 | 16 | 64 | 64 | 139/160 = 87% | **1339** | xe 7 (4), xe 3 (2), xe 4 |
| m-9550 | 24 | 64 | 64 | 223/240 = 93% | 181 | không |
| m-9548 | 32 | 75 | 75 | 319/320 = 99,7% | ~200 | không |

**Phi đơn điệu:** 16 quán (87%) tệ hơn 24 quán (93%). Nếu nút thắt là "quá nhiều
việc cho quá ít bước" thì tỉ lệ phải giảm đều theo số quán. Nó không — nên nút
thắt là thứ khác. Ít quán hơn nghĩa là quán **thưa hơn** → chặng dài hơn → dễ kẹt hơn.

Số ngày-xe bị bỏ rơi tương quan trực tiếp với mức trượt trần. Ba trận trượt đều
có xe nằm chết; hai trận gần kịch trần thì không có xe nào.

### Truy nguyên (lặp lại được)

Công cụ trong thư mục nháp phiên 2026-09-03, nên dựng lại nếu cần:

1. Phát lại log, đếm **bước ĐI / bước ĐỢI** từng xe từng ngày. Xe đợi nhiều mà
   `chết xăng = 0` là dấu hiệu: nó *còn* xăng nhưng không đi.
2. Với xe đợi, tính `minFuelToNearestHub[ô nó đứng]`. Nếu xăng < khoản đó thì
   nó **không về được hub** — đã kẹt vĩnh viễn.
3. Tính lại điểm `computeHubs` cho ô xe tiếp liệu đang đứng và ô xe kẹt, **tách
   theo từng số hạng**. Đây là bước cho ra câu trả lời.

### Nguyên nhân — hai lỗi khoá vào nhau

**(a) Bot tự lái xe vào chỗ chết.** `routeScore` xếp
`{loại mới cả trận, loại mới trong ngày, ready, số phần, xăng, −t}`.
`ready` = *"còn đủ xăng về tới hub"* nhưng nó là **khoá xếp hạng, không phải bộ
lọc**, và nằm **dưới** `newDaily`. Nên lộ trình phủ thêm **một** loại hôm nay mà
kết thúc ngoài tầm xăng về hub vẫn **thắng** lộ trình an toàn.

Truy vết m-9540 ngày 3: xe 7 ở ô 94 với **29 xăng** → đi ô 825 tiêu 28 → kết thúc
**1 xăng** ở nơi cần **9 xăng** mới về được hub. Nằm chết ngày 4→9.

- Được: ≤ 1 loại hôm nay.
- Mất: 6 ngày × 64 bước ≈ 20-25 điểm tiêu chí #2.
- **Hàm mục tiêu định giá sai khoảng 20 lần.**

**(b) Xe tiếp liệu không đi cứu, và số hạng cứu chia tỉ lệ ngược.**

```cpp
for (const auto& fp : fuelPoor)
    if (fp.minFuel[c] > fp.fuel)
        score += fp.minFuel[c] * 1000.0;   // tỉ lệ với KHOẢNG CÁCH tới xe kẹt
```

Xe kẹt càng **gần** thì phạt càng **nhỏ** → lực kéo yếu nhất đúng lúc cứu rẻ nhất.

Tính lại điểm, m-9540 ngày 5 (xe 7 kẹt ở 825 với 1 xăng; xe tiếp liệu ở 753,
**cách 18 bước** trên ngân sách 64):

```
ô 753 (ngồi yên) : TỔNG −42538 | thưởng phủ quán U/2 −55000 | phạt bỏ rơi +9000
ô 825 (đi cứu)   : TỔNG −21489 | thưởng phủ quán U/2 −26500 | phạt bỏ rơi     0
```

Số hạng cứu (**9.000**) chưa bằng một nửa chênh lệch thưởng phủ quán (**28.500**).
Bỏ rơi một xe cách 18 bước là lựa chọn **tối ưu theo đúng thước đo đang có**.

### Vì sao điều này giải thích mọi thứ đã đo

| Quan sát | Giải thích |
|---|---|
| xăng 64 → 86%, xăng 128 → 98% | bình lớn thì không bao giờ tụt xuống mức kẹt |
| 75 bước/xăng 75 → 99,7% | dư ~5 bước/xe/ngày đủ để không ai kẹt |
| 16 quán tệ hơn 24 quán | quán thưa → chặng dài → dễ kẹt |
| xăng vô hạn → 320/320 (cả 4 fixture, đội hình 7+1) | không thể kẹt |
| tham lam tầm thường phủ 282 so với bot 258 | nó dừng khi không đủ xăng đi tiếp → **không bao giờ tự kẹt** |

### Đối chiếu tài liệu

Trong mọi công thức chuẩn của lớp bài toán này — multiple-depot fuel-constrained
VRP (arXiv:1508.05968), Green VRP with alternative fuel stations, FCURP-MRS
(Maini et al., arXiv:1805.04417) — điều kiện *"không xe nào cạn xăng trên đường
đi"* là **ràng buộc cứng của bài toán**, không bao giờ là số hạng trong hàm mục
tiêu. Bot đang đặt nó làm số hạng, xếp dưới lợi ích một ngày.

**Đây là lỗi ở mức phát biểu bài toán, không phải lỗi cài đặt** — nên không test
nào bắt được, log không báo đỏ, bot chạy trơn tru và về nhì.

### Bản sửa đã làm — phòng bệnh (2026-09-04)

**Cách làm:** xếp `ready` **lên đầu bảng** trong `routeScore` (cờ
`opts.hardFuelFeasible`, bit `kProtectReadyHard`).

Xếp đầu theo thứ tự từ điển **chính là** ràng buộc cứng: mọi lộ trình khả thi
thắng mọi lộ trình bất khả thi, bất kể nó phủ thêm bao nhiêu loại. Và nó **tự có
đường lui** — khi xe không còn lộ trình khả thi nào thì cả hai đều `ready = 0`,
thứ tự cũ tiếp tục phân xử. Không cần code lọc riêng, không thể làm xe đứng im vì
"không tìm được gì hợp lệ".

**Chỉ áp ở khâu KẾT THÚC lộ trình, KHÔNG áp lúc cắt tỉa beam.** Lần thử
2026-08-17 gộp ngưỡng vào `requiredFuelReserve` nên nó áp cả khi cắt tỉa, làm
beam ưu tiên nhánh nhiều xăng ở mọi tầng → tuyến nông đi → hỏng ngay (m-2893
538→532, m-2160 448→439).

### Kết quả đo

**Nhóm mục tiêu** (m-9540/9550/9551 có xe nằm chết + m-9548/9542 đối chứng gần,
3 seed, n=15 cặp):

```
LOẠI/ngày  +3,87 mỗi lượt  t=+3,59  thắng 11 / thua 1 / hoà 3   OK
PHẦN       |t| < 2, không đủ bằng chứng (thắng 7 / thua 6)
```

Phân bố theo bản đồ khớp đúng dự đoán của chẩn đoán:

| bản đồ | tình trạng | Δ LOẠI | Δ PHẦN |
|---|---|---|---|
| m-9550 | hỏng (223/240) | **+8,3** | +2,0 |
| m-9551 | hỏng (139/160) | **+4,7** | +9,0 |
| m-9540 | hỏng (275/320) | **+3,3** | −6,3 |
| m-9548 | gần trần (319/320) | +3,0 | +3,0 |
| m-9542 | **đã kịch trần 320/320** | **0,0** | +3,0 |

Độ lệch chuẩn chỉ **4,2** (các thí nghiệm ở [NK-03] là 13-27) — dấu hiệu bản sửa
nhắm trúng chứ không khuấy động cả bộ tìm kiếm.

**Nhóm đối chứng** (m-4062/4182/4184/4185 — ba trận thua đối thủ 42-51 phần sau
khi cả hai kịch trần loại, n=12 cặp):

```
LOẠI  0,00 — cả 12/12 cặp GIỐNG HỆT nhau. Bản sửa không chạm vào chỉ số này.
PHẦN  |t| < 2  (+1,0 / −10,0 / −2,7 / +11,7 — nhiễu quanh 0)
```

Đúng như thiết kế: khi mọi lộ trình đều khả thi, xếp `ready` lên đầu không đổi
thứ tự gì.

**Cơ chế xác nhận** (m-9540, cùng seed, chỉ khác cờ):

```
tắt : dùng bước 82,2%   số lần nạp 28   DTS 264
bật : dùng bước 86,5%   số lần nạp 31   DTS 285
```

Bước bỏ phí giảm → số lần nạp tăng → số loại tăng. Đúng chuỗi nhân quả đã dự
đoán, không phải trùng hợp thống kê.

### Giới hạn — đọc kỹ trước khi coi là xong

**+3,87 loại/lượt là NHỎ so với khoảng cách 45 điểm của m-9540.** Bản sửa này chỉ
vá phần thiệt hại do xe TỰ kẹt; nó **không** giải quyết toàn bộ vấn đề của lớp 64
bước. Hai phương án còn lại vẫn để ngỏ:

- **Chữa bệnh.** Đổi số hạng cứu xe kẹt từ *khoảng cách* sang *giá trị mất đi*
  (`số ngày còn lại × bước mỗi ngày`). Phải lớn hơn biên độ thưởng phủ quán
  (~28.500 đo ở m-9540 ngày 5).
- **Chia ngày cho xe tiếp liệu.** Nó đang dùng **8% ngân sách bước** (m-4556:
  54/640, đứng im 6/10 ngày) dù di chuyển không tốn xăng. Cần thêm mốc kết thúc
  cho `HubWindow`; `wire.hpp` vốn đã mô hình hoá xe tiếp liệu di động theo khoảng
  thời gian nên phía kiểm tra không phải sửa.

---

<a name="nk-06"></a>
## [NK-06] Xăng xếp trên số phần

**Ngày:** 2026-09-02 · **Trạng thái:** ĐANG TREO (cài sẵn, mặc định tắt)

**Giả thuyết:** thước đo xếp `số phần` trên `xăng`, mà xăng mới là tài nguyên
khan hiếm của đội, nên xe tiêu xăng vô tội vạ để nhặt phần.

**Bản sửa:** thêm mức 2 cho `protectFuture` — xăng xếp trên số phần, **giữ nguyên**
lưới an toàn `ready`. Cờ `opts.fuelOverPieces` / `--fuel-over-pieces`.

**Đo (ab.sh, ngân sách thật, n=24 cặp):**

| nhóm | LOẠI | PHẦN |
|---|---|---|
| 8 fixture 64 bước | **+10,42 (t=+3,94)** thắng 17/thua 7 | −13,50 (t=−2,89) |
| m-4062 (đã kịch 320/320) | 320 → 320, **không đổi** | **675 → 525/537, mất ~144** |

**Kết luận:** đúng chiều ở lớp chưa kịch trần, **thảm hoạ** ở lớp đã kịch trần —
vì ở đó tiêu chí #2 không còn gì để tăng nên chỉ mất phần mà không được gì.

**Bản có điều kiện (chưa đo):** chỉ hạ giá `pieces` khi **kế hoạch đang chấm còn
để sót loại** (`brandsShort > 0`). Quy tắc này dẫn từ luật, không có hằng số:
xăng không có điểm, nó chỉ đổi được thành điểm; còn sót loại thì xăng đổi được
thành tiêu chí #2 (đo được ~6,0 xăng một loại) mà #2 xếp trên #3; phủ đủ rồi thì
xăng đổi được 0 điểm #2, nên phần thắng xăng.

**Cảnh báo khi đọc lại:** một bản trước đó dùng cờ "hụt phủ loại" nhìn **lịch sử
cả trận** (dính một lần là bật vĩnh viễn). Đó là chắp vá, đã bỏ.

---

<a name="nk-05"></a>
## [NK-05] Chọn xe tiếp liệu bằng top-k của 1-median

**Ngày:** 2026-09-01 · **Trạng thái:** ĐÃ SỬA

**Lỗi:** `chooseAssignment::kindsFor` lấy `k` xe *trung tâm nhất*, tức lấy k nghiệm
tốt nhất của bài toán **một** điểm hẹn. Đúng khi k=1, sai hẳn khi k≥2: k xe trung
tâm nhất luôn chụm vào nhau.

Đo trên fixture thật: m-4183 chọn hai xe **cách nhau 2 ô**; m-4556 cách 12 ô —
trong khi bản đồ 32×32 cần hai điểm hẹn cách ~21-32 ô mới phủ hai vùng. Khoảng
cách trung bình giữa các điểm xuất phát là 15-18, tức luật cũ chọn ra cặp **gần
nhau hơn cả cặp ngẫu nhiên**.

**Hậu quả nghiêm trọng nhất là về ĐO ĐẠC:** mọi phép A/B "1 xe vs 2 xe" đều thử
phương án 2 xe ở **dạng tệ nhất của nó**.

**Bản sửa:** k-median tham lam chuẩn. k=1 cho đúng xe cũ nên không đổi hành vi đã
kiểm chứng. Sau sửa, hai xe cách nhau 16-19 ô. Phải sửa **cả** `assignment.hpp`
lẫn bản sao trong `tools/selfplay_setup.cpp` — công cụ đo không được dùng luật
chọn khác bot thật.

---

<a name="nk-04"></a>
## [NK-04] Kiểm định bộ mô phỏng đối chiếu máy chủ

**Ngày:** 2026-09-02 · **Trạng thái:** ĐANG DÙNG

**Cách làm:** máy chủ báo xăng + vị trí từng xe mỗi đầu ngày. Chạy lại lệnh đã
nộp của ngày N qua mô hình, so với trạng thái máy chủ báo ở ngày N+1.

**Kết quả: 27/27 lượt chuyển ngày khớp CHÍNH XÁC từng xe** trên m-4556, m-4475,
m-4185 — gồm cả sự kiện tiếp nhiên liệu. Mô hình xăng/di chuyển/nạp **đúng**.

**Cũng kiểm và loại trừ:** đường bộ **94-100% luôn thông thoáng** trong trận thật,
nên việc công cụ mô phỏng đối thủ bằng greedy yếu không gây sai lệch đáng kể ở
lớp cấu hình này.

**Kết luận:** sai lệch của công cụ không nằm ở *mô phỏng*, mà từng nằm ở *sinh
phương án* — xem [NK-05].

---

<a name="nk-03"></a>
## [NK-03] Bốn giả thuyết về sinh lộ trình

**Ngày:** 2026-09-01/02 · **Trạng thái:** ĐÃ BÁC BỎ

Tất cả đều nhắm vào khâu **sinh lộ trình**. Đều vô hiệu — và sau đó phép thử
"xăng vô hạn" cho **320/320 trên cả 4 fixture với đúng đội hình 7+1**, chứng minh
bộ tìm kiếm vốn đã đủ mạnh để kịch trần. **Sửa khâu sinh lộ trình là đào nhầm chỗ.**

| Giả thuyết | LOẠI | PHẦN | n |
|---|---|---|---|
| Trọng số "gánh nặng dự trữ" khi đặt hub (`hubReserveWeight`) | +1,4 (t=0,38) | −2,6 (t=−0,45) | 14 |
| Chia lãnh thổ theo quạt (`sweepPasses`) | +2,88 (t=1,08) | +3,46 (t=0,71) | 24 |
| Trải nhánh trên biên Pareto (`spreadBranch`) | −0,29 (t=−0,15) | −8,79 (t=−2,55) | 24 |
| Quy tắc U/2 theo xăng thay vì bước (`hubU2Fuel`) | chưa đo riêng | | |

**Bài học phương pháp:** hai lượt chạy đầu của `spreadBranch` cho **+24 và +11**,
đủ 24 cặp thì ra **−0,3**. Đừng tin lượt chạy đơn lẻ.

---

<a name="nk-02"></a>
## [NK-02] Hai xe tiếp liệu

**Ngày:** 2026-09-01 · **Trạng thái:** ĐÃ BÁC BỎ

**Căn cứ giả thuyết:** ở m-4183 một đội dùng **6 tuần tra + 2 tiếp liệu** đạt
**311/320** trên đúng cấu hình ta chỉ đạt 236-275.

**Số học ủng hộ:** 7 xe cần 224 xăng/ngày và chỉ có 1 nguồn cấp (179/ngày cho một
xe tiếp liệu); 6 xe cần 192 và có 2 nguồn (77/ngày mỗi xe). Thêm một xe thu vừa
tăng 17% nhu cầu vừa bỏ mất nửa năng lực cấp, đổi lại chỉ nâng trần số phần từ
145 lên 155 — trong khi ta chỉ lấy ~36/ngày.

**Đo (n=24 cặp):**

| cách đặt | LOẠI | PHẦN |
|---|---|---|
| top-k trung tâm (sai, xem [NK-05]) | +5,6 (t=1,64) | −34,2 (t=−8,11) |
| k-median (đúng) | +5,25 (t=1,45) | −34 |

**Kết luận:** kể cả khi đặt đúng, `|t| < 2` ở tiêu chí #2 và thua rõ ở #3. **Giữ
1 xe tiếp liệu.** Khoảng cách tới 311 không lấy được bằng cách đổi số xe tiếp liệu.

---

<a name="nk-01"></a>
## [NK-01] Nới ngưỡng giữ xăng

**Ngày:** 2026-09-01 · **Trạng thái:** ĐÃ BÁC BỎ

**Căn cứ:** ngày CUỐI (chế độ giữ xăng tắt vì `lastDay`) phủ **32/32 với 244-282
xăng**, còn ngày GIỮA phủ 22-29 với 199-372 xăng — nhiều ngày giữa có *nhiều* xăng
hơn mà phủ *ít* hơn.

**Bản sửa:** nới ngưỡng `protectNum/protectDen` từ 3/5 xuống 1/10.

**Đo (n=24 cặp):** LOẠI **−40,7 (t=−7,37)**, PHẦN **−72,6 (t=−8,41)**. Sập nặng.

**Vì sao căn cứ ban đầu SAI:** ngày cuối phủ được 32/32 vì nó **tiêu sạch khoản
tích luỹ** — thứ không ngày nào ở giữa làm được mà không phá hỏng ngày sau. Số
phủ bám theo **xăng ĐỐT trong ngày** (~8-9 xăng một loại), nên ngày cuối đúng quy
luật chứ không phải ngoại lệ chứng minh chính sách sai.

**Bài học:** một quan sát tương quan mạnh vẫn có thể có lời giải thích tầm thường.
Kiểm lời giải thích tầm thường trước khi dựng giả thuyết lên trên nó.

---

## Phụ lục — dữ liệu tham chiếu (13 trận, 2026-09-03)

Đối thủ là bot BTC. Đội ta luôn 7 tuần tra + 1 tiếp liệu, 10 ngày, bản đồ 32×32.

| trận | quán | bước | xăng | giây | DTS ta | trần | phần ta | DTS đội nhì |
|---|---|---|---|---|---|---|---|---|
| m-9539 | 8 | 64 | 64 | 15 | 80 | 80 ✓ | 254 | 65 |
| **m-9540** | 32 | 64 | 64 | 15 | **275** | 320 ✗ | 329 | 205 |
| m-9541 | 8 | 100 | 100 | 15 | 80 | 80 ✓ | 338 | 73 |
| m-9542 | 32 | 100 | 100 | 15 | 320 | 320 ✓ | 704 | 252 |
| m-9543 | 8 | 200 | 200 | 5 | 80 | 80 ✓ | 270 | 80 |
| m-9544 | 32 | 200 | 200 | 5 | 320 | 320 ✓ | 1177 | 290 |
| m-9545 | 32 | 64 | 128 | 5 | 314 | 320 ✗ | 407 | 263 |
| m-9546 | 32 | 64 | 192 | 5 | 318 | 320 ✗ | 488 | 287 |
| m-9547 | 32 | 64 | 192 | 8 | 316 | 320 ✗ | 436 | 291 |
| **m-9548** | 32 | 75 | 75 | 5 | **319** | 320 ✗ | 525 | 228 |
| m-9549 | 32 | 75 | 150 | 5 | 320 | 320 ✓ | 494 | 285 |
| **m-9550** | 24 | 64 | 64 | 5 | **223** | 240 ✗ | 307 | 147 |
| **m-9551** | 16 | 64 | 64 | 5 | **139** | 160 ✗ | 234 | 109 |

**Bất thường chưa truy:** m-9543 dùng **2226 ms** cho cả 10 ngày trong khi ngày dài
5 giây (ngân sách ~4650 ms/ngày). Các trận khác dùng ~41.000 ms. Bot tự dừng khi
mới tiêu <5% ngân sách thời gian. Chưa biết vì sao.

**Cảnh báo đã ghi trong log m-9551:** bộ vá nội bộ phải sửa kế hoạch trước khi nộp
vì hết xăng giữa chừng (`xe 0 bước 49: còn 0, cần 2`). Bản nộp sau khi vá sạch và
được chấp nhận, nhưng đây là dấu hiệu bot lập kế hoạch vượt quá lượng xăng thực có
— cùng gốc với [NK-07].
