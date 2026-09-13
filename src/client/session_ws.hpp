#pragma once
// Vòng đời một trận qua WebSocket: chờ trận mở (prematch), mỗi ngày nộp bản nhanh rồi bản cải thiện,
// đọc action_result theo submission_id, đưa vào mirror bản máy chủ đã nhận, nối lại WS nếu đứt.
// Không bao giờ chuyển sang HTTP cho vòng ngày.

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#include "client/ack.hpp"
#include "client/bot.hpp"
#include "client/http_client.hpp"
#include "client/prematch.hpp"
#include "net/ws.hpp"

namespace hexclient {

int runLiveWs(Config config, Logger& logger) {
    if (config.baseUrl.empty() || config.token.empty()) {
        std::cerr << "Thieu HEXUDON_BASE_URL hoac HEXUDON_TOKEN (.env hoac --base-url/--token)\n";
        return 1;
    }
    RateGate gate;
    gate.khoangMs = config.pollMs;
    HttpClient http(config, logger, gate);
    Bot bot(config, logger);
    hexws::WebSocket ws;
    PreMatch pm;
    if (!choTranMo(config, logger, bot, gate, http, &ws, pm)) return 1;
    const WsDiaChi dc = wsDiaChiTu(config);

    std::vector<bool> daNop;
    std::vector<SoNgay> so;
    long long dayMsHienTai = 5000;
    auto khoiTaoSo = [&]() {
        daNop.assign(bot.setup.daySteps.size(), false);
        so.assign(bot.setup.daySteps.size(), SoNgay{});
        if (dayMsDau(bot) > 0) dayMsHienTai = dayMsDau(bot);
    };
    if (pm.coSetup) khoiTaoSo();

    int ngayDangMo = -1;
    bool doiHinhQuaWs = false;         // đội hình gửi trên WS và đang chờ máy chủ đáp
    int soLanGuiDoiHinh = 0;
    bool nhanKetQua = false;
    auto daNopNgayCuoi = [&]() { return !daNop.empty() && daNop.back(); };

    // Đưa vào mirror bản máy chủ đã nhận của ngày d. Gọi trước khi lập ngày kế tiếp và khi hết trận.
    auto chotNgay = [&](int d) {
        if (d < 0 || d >= static_cast<int>(so.size())) return;
        SoNgay& s = so[d];
        if (s.daCommit || s.banDaGui.empty()) return;
        bot.commitDay(s.banChot());
        s.daCommit = true;
    };

    // Nối lại đúng URL WS. Thử theo nhịp chung (lỗi mạng lùi 1 s, 429 lùi 2 s) tới khi hết trận theo lịch.
    auto noiLaiWs = [&]() {
        ws.close();
        const int soNgay = static_cast<int>(daNop.size());
        const long long conLaiMs =
            ngayDangMo >= 0 ? (soNgay - ngayDangMo) * dayMsHienTai + 60000 : 600000;
        const long long han = nowMs() + std::max<long long>(120000, conLaiMs);
        int soLanCam = 0;
        for (int lan = 1; nowMs() < han; ++lan) {
            int ma = 0;
            std::string header;
            if (thuBatTayWs(ws, dc, logger, gate, &header, &ma)) {
                logger.log("ws_noi_lai_duoc", json::Value(json::Object{{"lan", json::Value(lan)},
                                                                       {"ngay_dang_mo", json::Value(ngayDangMo)}}));
                return true;
            }
            if (ma == 401 || ma == 403) { if (++soLanCam >= 10) break; } else soLanCam = 0;
        }
        logger.log("ws_bo_noi_lai", json::Value(json::Object{{"ngay_dang_mo", json::Value(ngayDangMo)}}));
        return false;
    };

    // Gửi một kế hoạch cho sổ ngày `s`; kênh hỏng thì nối lại rồi gửi lại cùng bản một lần (kế hoạch gửi lại được).
    auto guiKeHoach = [&](SoNgay& s, const json::Value& payload, const hexplanner::DayPlan& plan,
                          const char* ten) {
        const std::string goi = payload.dump();
        for (int lan = 0; lan < 2; ++lan) {
            if (ws.sendText(goi)) {
                s.gui(plan, goi);
                return true;
            }
            logger.log("ws_gui_that_bai", json::Value(json::Object{{"khung", json::Value(ten)},
                                                                   {"lan", json::Value(lan + 1)}}));
            if (lan > 0 || nowMs() >= s.han || !noiLaiWs()) break;
        }
        return false;
    };

    auto guiDoiHinhWs = [&]() {
        auto assignment = hexwire::encodeAssignment(bot.kinds);
        logger.log(soLanGuiDoiHinh == 0 ? "output_assignment" : "ws_gui_lai_doi_hinh", assignment);
        ++soLanGuiDoiHinh;
        if (!ws.sendText(assignment.dump()))
            logger.log("ws_gui_that_bai", json::Value(json::Object{{"khung", json::Value("doi hinh")}}));
        pm.doiHinhDaGui = true;
        doiHinhQuaWs = true;
    };

    while (true) {
        std::string msg;
        bool hetGio = false;
        int opKhung = -1;
        int choMs;
        if (doiHinhQuaWs)
            choMs = 1500;                     // chờ máy chủ đáp lại đội hình
        else if (ngayDangMo < 0)
            choMs = 600000;                   // chờ ngày 0 mở
        else
            choMs = static_cast<int>(std::clamp<long long>(dayMsHienTai * 5, 60000, 300000));

        if (!ws.recvText(&msg, choMs, &hetGio, &opKhung)) {
            if (doiHinhQuaWs && hetGio && soLanGuiDoiHinh < 3) {
                guiDoiHinhWs();
                continue;
            }
            doiHinhQuaWs = false;
            logger.log("ws_mat_ket_noi", json::Value(json::Object{{"het_gio", json::Value(hetGio)},
                                                                  {"cho_ms", json::Value(choMs)},
                                                                  {"ngay_dang_mo", json::Value(ngayDangMo)},
                                                                  {"con_mo", json::Value(ws.isOpen())}}));
            if (daNopNgayCuoi()) break;       // đã nộp ngày cuối: máy chủ đóng kênh khi hết trận
            if (!noiLaiWs()) break;
            continue;
        }
        bool ok = false;
        json::Value v = json::tryParse(msg, &ok);
        if (!ok || !v.isObject()) {
            logger.log("ws_khung_la", json::Value(json::Object{{"opcode", json::Value(opKhung)},
                                                               {"so_byte", json::Value(static_cast<int>(msg.size()))},
                                                               {"raw", json::Value(msg.substr(0, 300))}}));
            continue;
        }

        // (1) setup — lần đầu, hoặc lặp lại sau khi nối lại / đã có từ HTTP.
        const json::Value& body = unwrap(v, "map");
        if (body.contains("map") || body.contains("daySteps")) {
            if (!pm.coSetup) {
                logger.log("input_setup", body);
                if (!bot.init(body)) return 1;
                pm.coSetup = true;
                khoiTaoSo();
            } else {
                logger.log("ws_setup_lap_lai", json::Value(json::Object{{"ngay_dang_mo", json::Value(ngayDangMo)}}));
            }
            if (!pm.doiHinhDaGui) {
                if (bot.setup.startsAt <= 0) {
                    // Trận luyện: máy chủ chờ đội hình rồi mới mở ngày 0 (đo trên ~200 trận), lập trước như cũ.
                    lapTruocNgay0(bot, pm);
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                guiDoiHinhWs();
            }
            continue;
        }
        doiHinhQuaWs = false;                 // máy chủ đã đáp sau đội hình

        // (2) kết quả cuối trận
        const json::Value& res = unwrap(v, "standings");
        if (res.contains("standings")) {
            chotNgay(ngayDangMo);
            logger.log("match_result", res);
            nhanKetQua = true;
            break;
        }

        // (3) trạng thái ngày
        const json::Value& st = unwrap(v, "agents");
        if (st.contains("agents") && st.contains("day")) {
            const long long khungToiLuc = nowMs();
            if (!pm.coSetup) {
                logger.log("ws_ngay_truoc_setup", json::Value());
                continue;
            }
            auto state = hexwire::parseDayState(st);
            if (!state || state->day < 0 || state->day >= static_cast<int>(daNop.size()) || daNop[state->day])
                continue;
            chotNgay(ngayDangMo);
            logger.log("input_day_state", st);

            const int dayMs = state->day < static_cast<int>(bot.setup.daySeconds.size())
                                  ? bot.setup.daySeconds[state->day] * 1000
                                  : 5000;
            const long long le = std::clamp<long long>(dayMs / 10, 80, 400);
            auto conLai = [&]() { return dayMs - (nowMs() - khungToiLuc) - le; };

            ngayDangMo = state->day;
            dayMsHienTai = dayMs;
            SoNgay& s = so[state->day];
            s.ngay = state->day;
            s.soXe = state->agents.size();
            s.han = khungToiLuc + dayMs - le;

            const int budget = static_cast<int>(
                std::min<long long>(config.budgetMs, std::max<long long>(50, conLai())));
            const bool dungMocNgay0 = pm.coMocNgay0 && state->day == 0;
            const hexplanner::DayIncumbent* khoiDauNgay = dungMocNgay0 ? &pm.mocNgay0 : nullptr;

            hexplanner::DayIncumbent moc;
            auto [quickPayload, quickPlan] =
                bot.planDay(*state, std::max(20, std::min(200, budget)), khoiDauNgay, &moc);
            if (khoiDauNgay)
                logger.log("warm_day0", json::Value(json::Object{
                                            {"pieces", json::Value(quickPlan.plannedPieces)},
                                            {"daily_brands", json::Value(quickPlan.plannedDailyBrands)},
                                            {"valid", json::Value(quickPlan.valid)}}));
            logger.log("output_day_actions", quickPayload);
            guiKeHoach(s, quickPayload, quickPlan, "ban nhanh");

            auto boBanCaiThien = [&](const char* lyDo, long long conMs) {
                logger.log("ws_bo_ban_cai_thien", json::Value(json::Object{{"ngay", json::Value(state->day)},
                                                                           {"ly_do", json::Value(lyDo)},
                                                                           {"con_lai_ms", json::Value(conMs)},
                                                                           {"budget_ms", json::Value(budget)}}));
            };

            const int realBudget = static_cast<int>(std::max<long long>(0, conLai()));
            if (dungMocNgay0) {
                boBanCaiThien("ngay 0 dung ke hoach lap truoc", conLai());
            } else if (realBudget <= 50) {
                boBanCaiThien("khong du gio", realBudget);
            } else {
                auto [payload2, finalPlan] = bot.planDay(*state, realBudget, &moc);
                const long long conMs = conLai();
                if (conMs <= 0) {
                    boBanCaiThien("het gio sau khi tinh xong, giu ban nop som", conMs);
                } else if (Bot::rank(finalPlan) < Bot::rank(quickPlan)) {
                    boBanCaiThien("ban cai thien TE HON, giu ban nop som", conMs);
                } else if (payload2.dump() == quickPayload.dump()) {
                    boBanCaiThien("ban cai thien TRUNG HET voi ban nhanh", conMs);
                } else if (auto sach = bot.kiemVaVa(*state, quickPlan, finalPlan, payload2)) {
                    logger.log("output_day_actions", *sach);
                    guiKeHoach(s, *sach, finalPlan, "ban cai thien");
                } else {
                    boBanCaiThien("va xong van khong hop le", conMs);
                }
            }
            daNop[state->day] = true;
            continue;
        }

        // (4) action_result: phân loại theo submission_id, KHÔNG theo trường day.
        const json::Value& ar = unwrap(v, "valid");
        const json::Value boc(json::Object{{"status", json::Value(200)}, {"body", ar}});
        if (!ar.contains("valid") && !ar.contains("submission_id")) {
            logger.log("ws_khung_la", json::Value(json::Object{{"raw", json::Value(msg.substr(0, 300))}}));
            continue;
        }
        const AckInfo a = docAck(ar);
        if (a.loai == AckInfo::DoiHinh) {
            logger.log("assignment_result", boc);
            pm.doiHinhDuocNhan = a.hopLe;
            continue;
        }
        if (a.loai == AckInfo::La) {
            // Vd đội hình gửi sau khi ngày 0 đã mở: bị bác với submission_id rỗng. Không phải kế hoạch ngày.
            logger.log(a.hopLe ? "ws_ack_khong_ro" : "ws_bac_khong_phai_ke_hoach", boc);
            continue;
        }
        logger.log(a.hopLe ? "action_accepted" : "action_rejected", boc);
        if (a.ngay < 0 || a.ngay >= static_cast<int>(so.size())) continue;
        SoNgay& s = so[a.ngay];
        if (s.daCommit) {
            logger.log("ws_ack_tre", json::Value(json::Object{{"ngay", json::Value(a.ngay)},
                                                              {"note", json::Value("ngay da dua vao mirror")}}));
            continue;
        }
        // Bị bác vì gửi quá dày: gửi lại ĐÚNG gói tin đó, không coi là kế hoạch hỏng.
        if (!a.hopLe && a.lyDo.rfind("E_RATE_LIMIT", 0) == 0 &&
            s.soAck < static_cast<int>(s.banDaGui.size()) && nowMs() + 300 < s.han) {
            const size_t i = static_cast<size_t>(s.soAck);
            const hexplanner::DayPlan plan = s.banDaGui[i];
            const std::string goi = s.goiTin[i];
            std::this_thread::sleep_for(std::chrono::milliseconds(config.pollMs));
            logger.log("ws_gui_lai_rate_limit", json::Value(json::Object{{"ngay", json::Value(a.ngay)}}));
            if (ws.sendText(goi)) s.gui(plan, goi);
        }
        if (s.nhanAck(a.hopLe, nowMs())) {
            s.daCuu = true;
            const int steps = bot.setup.daySteps[static_cast<size_t>(a.ngay)];
            auto cuu = hexwire::allWaitPlan(s.soXe, steps);
            logger.log("ws_cuu_ngay", json::Value(json::Object{
                                          {"ngay", json::Value(a.ngay)},
                                          {"con_lai_ms", json::Value(s.han - nowMs())},
                                          {"note", json::Value("moi ban deu bi tu choi -> nop phuong an dung yen")}}));
            hexplanner::DayPlan dungYen;
            dungYen.actions.assign(s.soXe, {});
            guiKeHoach(s, cuu, dungYen, "cuu ngay");
        }
    }

    ws.close();
    chotNgay(ngayDangMo);
    if (!nhanKetQua && daNopNgayCuoi() && shellSafe(config.baseUrl) && shellSafe(config.token) &&
        shellSafe(config.matchId) && shellSafe(config.apiPrefix)) {
        // Máy chủ đóng kênh mà chưa đẩy standings: lấy kết quả một lần qua /result (trận đã xong).
        for (int i = 0; i < 30; ++i) {
            auto rr = http.get("/result");
            if (rr.status == 200 && rr.body.isObject() && rr.body.size() > 0) {
                logger.log("match_result", rr.body);
                nhanKetQua = true;
                break;
            }
        }
    }
    return (nhanKetQua || daNopNgayCuoi()) ? 0 : 1;
}

}  // namespace hexclient
