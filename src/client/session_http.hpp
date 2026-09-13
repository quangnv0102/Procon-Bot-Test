#pragma once
// Vòng đời một trận qua HTTP polling: chờ trận mở (prematch), /start, rồi mỗi ngày poll /state, nộp bản nhanh
// và bản cải thiện qua /actions. Hạn nộp hiệu chỉnh theo response_ms. Không bao giờ chuyển sang WS.
//
// Phân biệt hai loại thất bại khi nộp:
//   - lỗi đường truyền (curl không nhận được phản hồi, 429, 5xx, E_RATE_LIMIT): gửi LẠI cùng gói tin;
//   - máy chủ trả lời và bác (valid=false, E_...): mới thay bằng bản khác.
// Trước đây lỗi đường truyền bị coi là bị bác và bản đứng yên được nộp đè lên bản tốt có thể đã tới nơi.

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "client/bot.hpp"
#include "client/http_client.hpp"
#include "client/prematch.hpp"

namespace hexclient {

int runLive(Config config, Logger& logger) {
    if (config.baseUrl.empty() || config.token.empty()) {
        std::cerr << "Thieu HEXUDON_BASE_URL hoac HEXUDON_TOKEN (.env hoac --base-url/--token)\n";
        return 1;
    }
    if (!shellSafe(config.baseUrl) || !shellSafe(config.token) || !shellSafe(config.matchId) ||
        !shellSafe(config.apiPrefix)) {
        std::cerr << "base-url/token/match-id chua ky tu khong an toan cho dong lenh\n";
        return 1;
    }
    RateGate gate;
    gate.khoangMs = config.pollMs;
    HttpClient http(config, logger, gate);
    Bot bot(config, logger);
    PreMatch pm;
    if (!choTranMo(config, logger, bot, gate, http, nullptr, pm)) return 1;

    long long calibDayStartMs = pm.calibDayStartMs;   // mốc bắt đầu (đồng hồ máy) của ngày calibDay
    int calibDay = pm.calibDay;
    long long worstOneWayMs = pm.worstOneWayMs;       // độ trễ MỘT CHIỀU tệ nhất đã thấy

    while (true) {
        auto rstart = http.get("/start");
        logger.log("start_poll", json::Value(json::Object{{"status", json::Value(rstart.status)}}));
        if (rstart.status == 425 || HttpClient::loiDuongTruyen(rstart.status)) continue;
        break;
    }

    std::vector<bool> submitted(bot.setup.daySteps.size(), false);
    const int lastDay = static_cast<int>(bot.setup.daySteps.size()) - 1;
    long long idleLoops = 0;
    long long nextDayStartMs = -1;

    while (true) {
        if (nextDayStartMs > 0) {
            long long waitMs = nextDayStartMs + 50 - nowMs();
            const long long tranNgu = bot.setup.daySeconds.empty()
                                          ? 60000
                                          : std::max<long long>(1000, bot.setup.daySeconds[0] * 1000LL);
            if (waitMs > 0 && waitMs < tranNgu) std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
            nextDayStartMs = -1;
        }
        auto rs = http.get("/state");
        if (rs.status == 200 && rs.body.isObject()) {
            auto state = hexwire::parseDayState(unwrap(rs.body, "agents"));
            if (state && state->day >= 0 && state->day < static_cast<int>(submitted.size()) &&
                !submitted[state->day]) {
                logger.log("input_day_state", rs.body);
                const long long dayMs = state->day < static_cast<int>(bot.setup.daySeconds.size())
                                            ? static_cast<long long>(bot.setup.daySeconds[state->day]) * 1000
                                            : 5000;
                const long long margin = std::clamp<long long>(dayMs / 2, 400, 1200);
                const bool daHieuChinh = calibDayStartMs >= 0;

                auto deadlineLocalMs = [&]() -> long long {
                    if (daHieuChinh)
                        return calibDayStartMs + static_cast<long long>(state->day - calibDay + 1) * dayMs;
                    return state->endsAt > 0 ? state->endsAt * 1000 : nowMs() + config.budgetMs + margin;
                };
                const long long calibMargin = std::clamp<long long>(worstOneWayMs * 2 + 150, 200, margin);
                const long long coldMargin = dayMs <= 2000 ? std::min<long long>(margin, 250) : margin;
                const long long useMargin = daHieuChinh ? calibMargin : coldMargin;

                long long leftMs = deadlineLocalMs() - nowMs() - useMargin;
                if (state->endsAt <= 0 && !daHieuChinh) leftMs = config.budgetMs;
                const int budget =
                    static_cast<int>(std::min<long long>(config.budgetMs, std::max<long long>(100, leftMs)));
                const long long hanGui = deadlineLocalMs() - (daHieuChinh ? calibMargin : 150);

                enum KetQua { Nhan, Bac, KhongRo };
                // Nộp một gói tin; lỗi đường truyền thì gửi lại cùng gói tin tới khi sát hạn.
                auto nop = [&](const json::Value& payload) -> KetQua {
                    logger.log("output_day_actions", payload);
                    for (int lan = 1;; ++lan) {
                        auto pr = http.post("/actions", payload);
                        const bool rateLimit =
                            unwrap(pr.body, "reason")["reason"].asString().rfind("E_RATE_LIMIT", 0) == 0;
                        if (!HttpClient::loiDuongTruyen(pr.status) && !rateLimit) {
                            const bool ok = pr.status >= 200 && pr.status < 300 && !looksRejected(pr.body);
                            logger.log(ok ? "action_accepted" : "action_rejected",
                                       json::Value(json::Object{{"status", json::Value(pr.status)},
                                                                {"body", pr.body}}));
                            if (ok) {
                                const json::Value& src = unwrap(pr.body, "response_ms");
                                long long r = src["response_ms"].isNumber() ? src["response_ms"].asInt(-1) : -1;
                                if (r >= 0 && r <= dayMs) {
                                    const long long motChieu = std::max<long long>(0, pr.recvAtMs - pr.sentAtMs) / 2;
                                    calibDayStartMs = (pr.sentAtMs + motChieu) - r;
                                    calibDay = state->day;
                                    worstOneWayMs = std::max(worstOneWayMs, motChieu);
                                }
                            }
                            return ok ? Nhan : Bac;
                        }
                        logger.log("http_gui_lai_ke_hoach", json::Value(json::Object{
                                                                {"lan", json::Value(lan)},
                                                                {"status", json::Value(pr.status)},
                                                                {"con_lai_ms", json::Value(hanGui - nowMs())}}));
                        if (lan >= 4 || nowMs() + config.pollMs >= hanGui) return KhongRo;
                    }
                };

                const bool dungMocNgay0 = pm.coMocNgay0 && state->day == 0;
                const auto quickStart = std::chrono::steady_clock::now();
                hexplanner::DayIncumbent mocNgay;
                const hexplanner::DayIncumbent* khoiDauNgay = dungMocNgay0 ? &pm.mocNgay0 : nullptr;
                auto [quickPayload, quickPlan] =
                    bot.planDay(*state, std::max(20, std::min(200, budget)), khoiDauNgay, &mocNgay);
                if (khoiDauNgay)
                    logger.log("warm_day0", json::Value(json::Object{
                                                {"pieces", json::Value(quickPlan.plannedPieces)},
                                                {"daily_brands", json::Value(quickPlan.plannedDailyBrands)},
                                                {"valid", json::Value(quickPlan.valid)}}));

                hexplanner::DayPlan dungYen;
                dungYen.actions.assign(state->agents.size(), {});
                // Bản sẽ đưa vào mirror: bản máy chủ nhận; không rõ (không có phản hồi) thì tin bản gửi sau cùng.
                hexplanner::DayPlan chot = quickPlan;
                const KetQua kqNhanh = nop(quickPayload);
                const bool coBanDung = kqNhanh != Bac;
                if (kqNhanh == Bac) {
                    logger.log("fallback_wait", json::Value(json::Object{{"note", json::Value("ban nhanh bi bac -> nop dung yen")}}));
                    nop(hexwire::allWaitPlan(state->agents.size(), bot.setup.daySteps[state->day]));
                    chot = dungYen;
                }

                const long long quickElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                     std::chrono::steady_clock::now() - quickStart).count();
                const int realBudget = static_cast<int>(std::max<long long>(0, budget - quickElapsedMs));
                if (realBudget > 50 && !dungMocNgay0) {
                    auto [payload, finalPlan] = bot.planDay(*state, realBudget, &mocNgay);
                    const long long remainMs =
                        daHieuChinh ? deadlineLocalMs() - nowMs()
                                    : (state->endsAt > 0 ? state->endsAt * 1000 - nowMs() : 100000);
                    const long long lateGuard = daHieuChinh ? calibMargin : 400;
                    const bool trungBanCu = payload.dump() == quickPayload.dump();
                    if (remainMs < lateGuard) {
                        logger.log("skip_improved_submit", json::Value(json::Object{
                                                               {"remain_ms", json::Value(remainMs)},
                                                               {"note", json::Value("khong du gio, giu ban nop som")}}));
                    } else if (coBanDung && (Bot::rank(finalPlan) < Bot::rank(quickPlan) || trungBanCu)) {
                        logger.log("skip_worse_improved", json::Value(json::Object{
                            {"quick_pieces", json::Value(quickPlan.plannedPieces)},
                            {"final_pieces", json::Value(finalPlan.plannedPieces)},
                            {"note", json::Value(trungBanCu ? "ban cai thien TRUNG HET voi ban nhanh"
                                                            : "ban cai thien TE HON, giu ban nop som")}}));
                    } else if (auto sach = bot.kiemVaVa(*state, quickPlan, finalPlan, payload)) {
                        const KetQua kq = nop(*sach);
                        if (kq != Bac) chot = finalPlan;
                    }
                }
                submitted[state->day] = true;
                bot.commitDay(chot);
                if (daHieuChinh || calibDayStartMs >= 0)
                    nextDayStartMs = calibDayStartMs + static_cast<long long>(state->day - calibDay + 1) * dayMs;
                if (state->day >= lastDay) break;
            }
        }
        ++idleLoops;
        if ((!submitted.empty() && submitted[lastDay]) || idleLoops % 20 == 0) {
            auto rr = http.get("/result");
            if (rr.status == 200 && rr.body.isObject() && rr.body.size() > 0) {
                logger.log("match_result", rr.body);
                return 0;
            }
        }
    }
    for (int i = 0; i < 30; ++i) {
        auto rr = http.get("/result");
        if (rr.status == 200 && rr.body.isObject() && rr.body.size() > 0) {
            logger.log("match_result", rr.body);
            break;
        }
    }
    return 0;
}

}  // namespace hexclient
