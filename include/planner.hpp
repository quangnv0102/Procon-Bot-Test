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

#include "planner/options.hpp"
#include "planner/score.hpp"
#include "planner/fields.hpp"
#include "planner/traffic.hpp"
#include "planner/route_build.hpp"
#include "planner/recombine.hpp"
#include "planner/validate.hpp"
#include "planner/day_plan.hpp"
#include "planner/assignment.hpp"
