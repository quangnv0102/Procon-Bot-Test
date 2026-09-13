#pragma once
// planTeamDay: lập kế hoạch một ngày cho cả đội. Chỉ điều phối; mỗi pha là một hàm trong plan/day/:
//   hubs      1   trạm nạp          passes   2, 2a', 2a''   sinh lộ trình
//   repair    2b, 2b', 2c            lns      2d
//   finish    2e, 2e', 2e'', 2e''', 2f        assemble 3
// Bật HEX_DBG_PHA=1 để in vết điểm số sau từng pha.

#include "plan/day/context.hpp"
#include "plan/day/hubs.hpp"
#include "plan/day/passes.hpp"
#include "plan/day/repair.hpp"
#include "plan/day/lns.hpp"
#include "plan/day/finish.hpp"
#include "plan/day/diagnostics.hpp"
#include "plan/day/assemble.hpp"

namespace hexplanner {

inline DayPlan planTeamDay(const hexsim::Match& match, int teamIdx,
                           const PlannerOptions& opts = {},
                           const DayIncumbent* khoiDau = nullptr,
                           DayIncumbent* ghiRa = nullptr) {
    using namespace detail;
    DayContext c(match, teamIdx, opts);
    initRouting(c);
    tracePhase(c, "1 tram nap");

    phasePasses(c, khoiDau);       tracePhase(c, "2 pass");
    phaseTerritoryPool(c);         tracePhase(c, "2a'' be tuyen vung");
    phaseHarvestPool(c);           tracePhase(c, "2a' gat day");
    phaseBrandRepair(c);           tracePhase(c, "2b va loai");
    phaseRecombine(c);             tracePhase(c, "2b' B&B");
    phaseReposition(c);            tracePhase(c, "2c dan quan");
    phaseLns(c);                   tracePhase(c, "2d LNS");
    phaseFreezeBrands(c);
    phaseTopUp(c);                 tracePhase(c, "2e vet");
    phaseCutToSafe(c);             tracePhase(c, "2e' cat an toan");
    phaseRescueParalyzed(c);       tracePhase(c, "2e'' cuu te liet");
    phaseSpareStepsRefill(c);      tracePhase(c, "2e''' ve nap day");
    phaseSafetyNet(c);             tracePhase(c, "2f luoi an toan");

    debugVong(c);
    debugBoSot(c);
    writeIncumbent(c, ghiRa);
    debugChon(c);
    return assemble(c);
}

}  // namespace hexplanner
