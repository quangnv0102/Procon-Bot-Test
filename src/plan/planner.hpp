#pragma once
// Điểm vào tầng lập kế hoạch. Bố cục:
//   common/  options (tham số + DebugFlags), score, fields, traffic, validate   dùng chung
//   route/   route_table, beam, rollout, local                                   dựng lộ trình MỘT xe
//   day/     context + các pha hubs/passes/repair/lns/finish/assemble, recombine  lập kế hoạch MỘT ngày
//   day_plan.hpp điều phối các pha; assignment.hpp chọn đội hình trước trận; strategy.hpp baseline.

#include "plan/common/options.hpp"
#include "plan/common/score.hpp"
#include "plan/common/fields.hpp"
#include "plan/common/traffic.hpp"
#include "plan/route/route_table.hpp"
#include "plan/route/beam.hpp"
#include "plan/route/rollout.hpp"
#include "plan/route/local.hpp"
#include "plan/day/recombine.hpp"
#include "plan/common/validate.hpp"
#include "plan/day_plan.hpp"
#include "plan/assignment.hpp"
