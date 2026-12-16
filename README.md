# HEXUDON bot C++ — Procon Việt Nam 2026

Bot điều khiển xe tuần tra và xe tiếp liệu trên lưới lục giác even-r để thu udon. Viết bằng C++17 header-only,
không phụ thuộc thư viện ngoài: hình học lục giác, tìm đường Pareto (bước ↔ nhiên liệu), mô phỏng luật, bộ lập
kế hoạch, TLS và WebSocket đều tự viết.

Thứ tự tiêu chí thắng mà bot tối ưu theo: **số loại udon cả trận > tổng số loại mỗi ngày > tổng số phần >
thời gian phản hồi**.

## Yêu cầu

- Windows (TLS dùng Schannel, mạng dùng Winsock).
- `g++` hỗ trợ C++17 (MinGW).
- `curl.exe` trong `PATH` cho các lời gọi HTTP.
- Git Bash để chạy `build.sh`.

## Build và test

```bash
./build.sh          # client + arena vào build/
./build.sh tests    # biên dịch 8 bộ test rồi chạy luôn
```

Biên dịch tay client:

```bash
g++ -std=c++17 -O3 -Isrc -static-libgcc -static-libstdc++ -o build/client.exe src/client/main.cpp -lws2_32 -lsecur32 -lcrypt32
```

## Thi đấu

Tạo `.env` từ file mẫu rồi điền token của đội (xem ở trang "Trận của tôi"):

```bash
cp .env.example .env
```

Chạy một trận:

```bash
./build/client.exe MATCH_ID
```

Trên Windows có thể dùng `run.bat MATCH_ID` để biên dịch rồi thi luôn. Log ghi vào
`logs/match-MATCH_ID.jsonl`.

Một trận diễn ra như sau:

1. Chờ trận mở, lấy `setup`, chọn số xe tiếp liệu (0–2) theo xăng, số bước và tầm phủ của bản đồ, rồi gửi đội
   hình.
2. Mỗi ngày nhận trạng thái, nộp một bản kế hoạch nhanh, sau đó nộp bản cải thiện nếu thật sự tốt hơn.
3. Mọi gói tin được kiểm tra trước khi gửi. Lỗi đường truyền thì gửi lại; bị máy chủ bác thì nộp bản đứng yên.

Tuỳ chọn dòng lệnh:

| Tuỳ chọn | Mặc định | Ý nghĩa |
|---|---|---|
| `--transport ws\|http` | `ws` | Đường truyền cho vòng ngày; không tự chuyển sang đường còn lại |
| `--budget-ms N` | `30000` | Trần thời gian lập kế hoạch mỗi ngày; ngày ngắn thì tự co theo hạn nộp |
| `--refuel-count N` | `-1` | `-1` là tự chọn, `0`/`1`/`2` là ép số xe tiếp liệu |
| `--poll-ms N` | `250` | Chu kỳ gọi máy chủ, tối thiểu `200` |
| `--log FILE` | `logs/match-ID.jsonl` | File log |
| `--base-url URL`, `--token TOKEN` | đọc từ `.env` | Ghi đè cấu hình |

## Chạy khô

Không cần mạng hay tài khoản:

```bash
./build/client.exe --dry-run examples/dry_run_official.jsonl --budget-ms 400
```

Dòng đầu của file JSONL là `setup`, mỗi dòng sau là trạng thái một ngày. Stdout in đội hình trước, sau đó là
kế hoạch của từng ngày.

## Đấu thử offline

```bash
./build/arena.exe --matches 10 --seed 1 --budget-ms 300                     # đấu với baseline greedy
./build/arena.exe --matches 10 --seed 1 --budget-ms 300 --verbose --only 3  # soi một trận theo ngày
./build/arena.exe --matches 6  --seed 7 --budget-ms 300 --mirror            # bộ lập kế hoạch đấu chính nó
./build/arena.exe --matches 20 --seed 1 --budget-ms 300 --jobs 4            # chạy song song
```

Ngân sách tính theo đồng hồ thực và phần tìm kiếm có ngẫu nhiên, nên hai lần chạy cùng đầu vào có thể cho kết
quả khác nhau.

## Cấu trúc

Mọi `#include` là đường dẫn từ `src/` (biên dịch với `-Isrc`).

```
src/game/     hex_grid pathfinding simulator     hình học even-r, chi phí di chuyển, mô phỏng luật
src/proto/    json wire                          JSON, định dạng gói tin HEXUDON, bản sao trạng thái trận
src/net/      tls ws                             TLS (Schannel) và WebSocket (RFC 6455)
src/plan/     planner day_plan assignment strategy
  common/     options score fields traffic validate     dùng chung
  route/      route_table beam rollout local            dựng lộ trình một xe
  day/        context hubs passes repair lns finish     lập kế hoạch một ngày, theo từng pha
              assemble diagnostics recombine
src/client/   main bot prematch session_ws session_http dry_run ...
src/arena/    arena.cpp                          đấu thử offline
tests/        8 bộ test
examples/     dữ liệu mẫu để chạy khô
```

## Gỡ lỗi bộ lập kế hoạch

Đặt biến môi trường `HEX_DBG_PHA=1` để in một dòng sau mỗi pha (thời gian, số phần, số loại, xăng). Các biến
gỡ lỗi khác xem `DebugFlags` trong `src/plan/common/options.hpp`.
