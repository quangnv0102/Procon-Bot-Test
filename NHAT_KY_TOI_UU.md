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
