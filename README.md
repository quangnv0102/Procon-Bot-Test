# HEXUDON bot C++ — Procon Việt Nam 2026

Bot tự chứa hoàn toàn (chỉ cần `g++` và `curl` có sẵn trên máy), gồm: hình học
lục giác even-r, tìm đường Pareto (bước ↔ nhiên liệu), simulator đúng thể lệ,
planner beam search đa chặng + hub tiếp liệu + vá phủ loại, adapter wire format
chính thức và client HTTP.

## Build

```bash
cd bot-cpp
./build.sh          # client + arena vào build/
./build.sh tests    # 7 bộ test, chạy luôn
./build.sh tools    # selfplay_setup, fuel_trace, do_nhan, kiem_doihinh, tls_probe, ws_probe, ws_echo
./build.sh all
```

Biên dịch tay: `g++ -std=c++17 -O3 -Isrc ... src/client/main.cpp -lws2_32 -lsecur32 -lcrypt32` (xem `run.bat`).

## Thi đấu thật

Đã đối chiếu với tài liệu API chính thức của BTC (transport HTTP) — khớp hoàn
toàn, không cần chỉnh gì thêm:

- Base URL: `https://procon.ptit.edu.vn`, prefix `/api/v1/matches/{id}`.
- 6 endpoint: `GET setup`, `POST assignment`, `GET start` (425 nếu chưa mở),
  `GET state`, `POST actions`, `GET result`. Client tự retry khi gặp 425 ở cả
  setup/assignment/start.
- Header `Authorization: Bearer <token>`.
- `pos = row*width + col`; `map.cells` là mảng 2D (0 đất, 1 đường, 2 núi, 3 ao)
  — không có sẵn danh sách ô kề, bot tự tính hình học even-r.
- Ngày đầu tiên = 0.
- Hướng 0–5 (0=trên-trái, 1=trên-phải, 2=phải, 3=dưới-phải, 4=dưới-trái,
  5=trái, thuận kim đồng hồ) — **đã kiểm chứng bằng test hình học độc lập**
  (`test_wire.cpp::testDirectionLabelsMatchOfficialDoc`), không chỉ suy đoán.
- Mã lỗi `E_NOT_ADJACENT / E_POND / E_STEP_OVERFLOW / E_NO_FUEL / E_BAD_FORMAT
  / E_RATE_LIMIT` — client nhận diện mọi mã bắt đầu bằng `E_` là bị từ chối.

Copy `.env.example` thành `.env` rồi điền token thật (xem token ở trang "Trận
của tôi"):

```bash
cp .env.example .env
```

Chạy một trận:

```bash
./build/client.exe MATCH_ID --log logs/match-MATCH_ID.jsonl
```

Client sẽ: lấy `setup` → tự chọn loại agent bằng mô phỏng và nộp `[0,1,...]` →
chờ `/start` → mỗi ngày nhận `state`, lập kế hoạch, nộp mảng hướng 0–5 phủ ĐÚNG
tổng số bước → bị từ chối thì tự nộp lại phương án đứng-yên (luôn hợp lệ) →
cuối trận lấy `result`.

Tuỳ chọn hay dùng:

```
--budget-ms 4000        trần TRÊN ngân sách lập kế hoạch mỗi ngày — chỉ có tác
                        dụng khi daySeconds đủ rộng; ngày ngắn vẫn tự co theo
                        deadline thật (đo được: chi phí 1 lượt gọi mạng chỉ
                        ~120-140ms, đệm 350ms là đủ, xem README mục dưới)
--refuel-count -1       -1 = tự chọn số xe tiếp liệu bằng mô phỏng; 0/1/2 = ép
--poll-ms 250           chu kỳ poll (BTC bắt >= 200ms, quá nhanh nhận E_RATE_LIMIT/429)
```

## Chạy khô (không cần mạng / tài khoản)

```bash
./build/client.exe --dry-run examples/dry_run_official.jsonl --budget-ms 400
```

File JSONL: dòng đầu là setup, mỗi dòng sau là state một ngày (bỏ dòng `#`).
In ra stdout: dòng 1 = assignment, mỗi dòng sau = payload actions của một ngày.
Ngày mai nhận được payload thật của BTC thì dán vào file này để test trước khi
vào trận.

## Đấu thử offline & xem bot hoạt động

```bash
./build/arena.exe --matches 10 --seed 1 --budget-ms 300 --verbose        # đấu baseline
./build/arena.exe --matches 10 --seed 1 --budget-ms 300 --verbose --only 3  # soi 1 trận theo ngày
./build/arena.exe --matches 6  --seed 7 --budget-ms 300 --mirror --verbose  # planner đấu chính nó
```

## Test

```bash
./build.sh tests
```

6 bộ: hex_grid (hình học even-r đối chiếu bảng parity), pathfinding (chi phí
theo ô nguồn), simulator (giao thông/kho/nạp liệu/tiêu chí thắng), strategy
(baseline), planner (đa chặng/hub/kho/validator/assignment), wire (bảng hướng
0–5 roundtrip, parse ví dụ chính thức, đệm đúng số bước, né đậu trên đường).

### Kiểm tra lại quyết định số xe tiếp liệu trên setup thật

`examples/real_setup_m0305_stranding_bug.jsonl` là setup THẬT lấy từ trận
`m-0305` (BTC, 2026-07-24) — trận này lộ ra bug thật: bot chọn 0 xe tiếp liệu
cho map 32×32/8 xe/bình 200/10 ngày, khiến 4/8 xe hết xăng và mất hẳn nửa sau
trận đấu (167 phần vs đối thủ 278–307). Đã sửa (xem `acceptRefuelCandidate` +
`protectFuture` theo tỉ lệ trong `planner.hpp`). Kiểm tra lại bất cứ khi nào
sửa `chooseAssignment`/`protectFuture`:

```bash
./build/client.exe --dry-run examples/real_setup_m0305_stranding_bug.jsonl 2>&1 >/dev/null | grep setup_ok
# Phải luôn ra refuels >= 1 (thường 1 hoặc 2, có nhiễu do beam theo đồng hồ —
# không bao giờ được là 0).
```

### Kiểm tra lại việc chia ngân sách thời gian công bằng giữa các xe

`examples/real_setup_m0314_agent_starvation_bug.jsonl` là setup+state ngày 0
THẬT lấy từ trận `m-0314` (BTC, 2026-07-24) — lộ ra bug: `beamSearchPatrol`
chỉ kiểm tra hết giờ ở ĐẦU mỗi tầng tìm kiếm, không phải từng node. Trên map
32×32/bình 400 (401 mức nhiên liệu), xe dẫn đầu được chia 117ms nhưng chạy hết
1398ms — một mình "ăn" gần hết ngân sách của cả lượt — khiến 6/7 xe sau đó
nhận deadline đã trôi qua, đứng yên cả ngày dù còn 15 điểm chưa ai ghé (pieces
rơi từ 19 xuống 4). Đã sửa bằng cách thêm kiểm tra deadline ngay trong vòng
lặp node (không chỉ đầu mỗi tầng) trong `planner.hpp`. Không dựng được test tự
động nhanh tái hiện đúng độ trễ Dijkstra thật (map tổng hợp trong test hội tụ
quá nhanh trên máy dev) nên đây là cách kiểm tra đáng tin cậy duy nhất:

```bash
./build/client.exe --dry-run examples/real_setup_m0314_agent_starvation_bug.jsonl \
  --budget-ms 1500 --refuel-count 1
# Phải có >= 6/8 xe với mảng hành động THẬT (không phải chỉ [-200]), và
# "pieces" phải >= 15 (đo được: 19 sau khi sửa, chỉ 4 nếu bug tái xuất hiện).
```

## Cấu trúc

```
src/net/      tls.hpp ws.hpp                     TLS (Schannel) và WebSocket tự viết
src/proto/    json.hpp wire.hpp                  JSON, định dạng dây HEXUDON, mirror
src/game/     hex_grid pathfinding simulator     hình học even-r, Bảng 1, mô phỏng luật
src/plan/     planner.hpp (umbrella)  day_plan.hpp (điều phối pha)  assignment.hpp  strategy.hpp
  common/     options(+DebugFlags) score fields traffic validate     dùng chung
  route/      route_table beam rollout local                          dựng lộ trình MỘT xe
  day/        context (DayContext) hubs passes repair lns finish      lập kế hoạch MỘT ngày,
              diagnostics assemble recombine                         mỗi pha một hàm phaseX(DayContext&)
src/client/main.cpp -lws2_32 -lsecur32 -lcrypt32` (xem `run.bat`).

## Thi đấu thật

Đã đối chiếu với tài liệu API chính thức của BTC (transport HTTP) — khớp hoàn
toàn, không cần chỉnh gì thêm:

- Base URL: `https://procon.ptit.edu.vn`, prefix `/api/v1/matches/{id}`.
- 6 endpoint: `GET setup`, `POST assignment`, `GET start` (425 nếu chưa mở),
  `GET state`, `POST actions`, `GET result`. Client tự retry khi gặp 425 ở cả
  setup/assignment/start.
- Header `Authorization: Bearer <token>`.
- `pos = row*width + col`; `map.cells` là mảng 2D (0 đất, 1 đường, 2 núi, 3 ao)
  — không có sẵn danh sách ô kề, bot tự tính hình học even-r.
- Ngày đầu tiên = 0.
- Hướng 0–5 (0=trên-trái, 1=trên-phải, 2=phải, 3=dưới-phải, 4=dưới-trái,
  5=trái, thuận kim đồng hồ) — **đã kiểm chứng bằng test hình học độc lập**
  (`test_wire.cpp::testDirectionLabelsMatchOfficialDoc`), không chỉ suy đoán.
- Mã lỗi `E_NOT_ADJACENT / E_POND / E_STEP_OVERFLOW / E_NO_FUEL / E_BAD_FORMAT
  / E_RATE_LIMIT` — client nhận diện mọi mã bắt đầu bằng `E_` là bị từ chối.

Copy `.env.example` thành `.env` rồi điền token thật (xem token ở trang "Trận
của tôi"):

```bash
cp .env.example .env
```

Chạy một trận:

```bash
./build/client.exe MATCH_ID --log logs/match-MATCH_ID.jsonl
```

Client sẽ: lấy `setup` → tự chọn loại agent bằng mô phỏng và nộp `[0,1,...]` →
chờ `/start` → mỗi ngày nhận `state`, lập kế hoạch, nộp mảng hướng 0–5 phủ ĐÚNG
tổng số bước → bị từ chối thì tự nộp lại phương án đứng-yên (luôn hợp lệ) →
cuối trận lấy `result`.

Tuỳ chọn hay dùng:

```
--budget-ms 4000        trần TRÊN ngân sách lập kế hoạch mỗi ngày — chỉ có tác
                        dụng khi daySeconds đủ rộng; ngày ngắn vẫn tự co theo
                        deadline thật (đo được: chi phí 1 lượt gọi mạng chỉ
                        ~120-140ms, đệm 350ms là đủ, xem README mục dưới)
--refuel-count -1       -1 = tự chọn số xe tiếp liệu bằng mô phỏng; 0/1/2 = ép
--poll-ms 250           chu kỳ poll (BTC bắt >= 200ms, quá nhanh nhận E_RATE_LIMIT/429)
```

## Chạy khô (không cần mạng / tài khoản)

```bash
./build/client.exe --dry-run examples/dry_run_official.jsonl --budget-ms 400
```

File JSONL: dòng đầu là setup, mỗi dòng sau là state một ngày (bỏ dòng `#`).
In ra stdout: dòng 1 = assignment, mỗi dòng sau = payload actions của một ngày.
Ngày mai nhận được payload thật của BTC thì dán vào file này để test trước khi
vào trận.

## Đấu thử offline & xem bot hoạt động

```bash
./build/arena.exe --matches 10 --seed 1 --budget-ms 300 --verbose        # đấu baseline
./build/arena.exe --matches 10 --seed 1 --budget-ms 300 --verbose --only 3  # soi 1 trận theo ngày
./build/arena.exe --matches 6  --seed 7 --budget-ms 300 --mirror --verbose  # planner đấu chính nó
```

## Test

```bash
./build.sh tests
```

6 bộ: hex_grid (hình học even-r đối chiếu bảng parity), pathfinding (chi phí
theo ô nguồn), simulator (giao thông/kho/nạp liệu/tiêu chí thắng), strategy
(baseline), planner (đa chặng/hub/kho/validator/assignment), wire (bảng hướng
0–5 roundtrip, parse ví dụ chính thức, đệm đúng số bước, né đậu trên đường).

### Kiểm tra lại quyết định số xe tiếp liệu trên setup thật

`examples/real_setup_m0305_stranding_bug.jsonl` là setup THẬT lấy từ trận
`m-0305` (BTC, 2026-07-24) — trận này lộ ra bug thật: bot chọn 0 xe tiếp liệu
cho map 32×32/8 xe/bình 200/10 ngày, khiến 4/8 xe hết xăng và mất hẳn nửa sau
trận đấu (167 phần vs đối thủ 278–307). Đã sửa (xem `acceptRefuelCandidate` +
`protectFuture` theo tỉ lệ trong `planner.hpp`). Kiểm tra lại bất cứ khi nào
sửa `chooseAssignment`/`protectFuture`:

```bash
./build/client.exe --dry-run examples/real_setup_m0305_stranding_bug.jsonl 2>&1 >/dev/null | grep setup_ok
# Phải luôn ra refuels >= 1 (thường 1 hoặc 2, có nhiễu do beam theo đồng hồ —
# không bao giờ được là 0).
```

### Kiểm tra lại việc chia ngân sách thời gian công bằng giữa các xe

`examples/real_setup_m0314_agent_starvation_bug.jsonl` là setup+state ngày 0
THẬT lấy từ trận `m-0314` (BTC, 2026-07-24) — lộ ra bug: `beamSearchPatrol`
chỉ kiểm tra hết giờ ở ĐẦU mỗi tầng tìm kiếm, không phải từng node. Trên map
32×32/bình 400 (401 mức nhiên liệu), xe dẫn đầu được chia 117ms nhưng chạy hết
1398ms — một mình "ăn" gần hết ngân sách của cả lượt — khiến 6/7 xe sau đó
nhận deadline đã trôi qua, đứng yên cả ngày dù còn 15 điểm chưa ai ghé (pieces
rơi từ 19 xuống 4). Đã sửa bằng cách thêm kiểm tra deadline ngay trong vòng
lặp node (không chỉ đầu mỗi tầng) trong `planner.hpp`. Không dựng được test tự
động nhanh tái hiện đúng độ trễ Dijkstra thật (map tổng hợp trong test hội tụ
quá nhanh trên máy dev) nên đây là cách kiểm tra đáng tin cậy duy nhất:

```bash
./build/client.exe --dry-run examples/real_setup_m0314_agent_starvation_bug.jsonl \
  --budget-ms 1500 --refuel-count 1
# Phải có >= 6/8 xe với mảng hành động THẬT (không phải chỉ [-200]), và
# "pieces" phải >= 15 (đo được: 19 sau khi sửa, chỉ 4 nếu bug tái xuất hiện).
```

## Cấu trúc

```
src/net/      tls.hpp ws.hpp                     TLS (Schannel) và WebSocket tự viết
src/proto/    json.hpp wire.hpp                  JSON, định dạng dây HEXUDON, mirror
src/game/     hex_grid pathfinding simulator     hình học even-r, Bảng 1, mô phỏng luật
src/plan/     planner.hpp (umbrella) options(+DebugFlags) score fields traffic route_table
              recombine validate assignment strategy
  route/      beam.hpp rollout.hpp local.hpp        dựng lộ trình MỘT xe (route_build.hpp gom cả ba)
  day/        context.hpp (DayContext: trạng thái chung + thước đo) hubs passes repair lns
              finish diagnostics assemble          mỗi pha một hàm phaseX(DayContext&)
              day_plan.hpp                          chỉ điều phối thứ tự pha, ~50 dòng
src/client/   config http_client bot session_ws session_http dry_run main.cpp
src/arena/    arena.cpp                          đấu thử offline
tests/ tools/ mã nguồn test và công cụ đo (ab.sh, selfplay_setup, do_nhan, ...)
build/        mọi .exe (gitignore); build/old giữ các bản cũ
docs/         NHAT_KY_TOI_UU.md và tài liệu thiết kế
examples/     fixture JSONL (setups2026 là bàn đo chuẩn)
```

Gỡ lỗi planner: `HEX_DBG_PHA=1` in một dòng sau mỗi pha (phần, loại, ready, xăng, ms);
các đèn đo khác xem `DebugFlags` trong `src/plan/options.hpp`.

Mọi `#include` dùng đường dẫn từ `src/` (biên dịch với `-Isrc`). Chú thích trong
code chỉ mô tả việc dòng đó làm; lịch sử thí nghiệm nằm ở `docs/NHAT_KY_TOI_UU.md`.
