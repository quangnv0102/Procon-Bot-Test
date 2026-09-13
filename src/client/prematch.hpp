#pragma once
// Pha TRƯỚC TRẬN: chờ máy chủ mở, nhận setup, gửi đội hình. Dùng chung cho cả hai transport.
//
// Đo trên máy chủ thi (m-0019..m-0057, đều có startsAt): WS bị 425 tới đúng giờ bắt đầu, và lúc mở thì
// setup + day_state ngày 0 tới cùng lúc, nên đội hình gửi qua WS luôn tới sau khi ngày 0 chạy và bị bác
// (E_BAD_FORMAT, còn HTTP thì E_STALE_DAY). Thể lệ nói đội hình chọn TRƯỚC giờ bắt đầu, tài liệu API nói
// /setup và /assignment trả 425 "khi bản đồ chưa mở". Vì vậy trong lúc chờ, gõ cả /setup HTTP lẫn bắt tay
// WS luân phiên dưới MỘT nhịp (>= pollMs, sau 429 lùi hẳn); cửa nào mở trước thì gửi đội hình ở đó.
// Vòng ngày sau đó chạy đúng một transport (session_ws / session_http), không lui về đường kia.

#include <algorithm>
#include <string>

#include "client/bot.hpp"
#include "client/http_client.hpp"
#include "net/ws.hpp"

namespace hexclient {

struct PreMatch {
    bool coSetup = false;
    bool doiHinhDaGui = false;       // đã gửi ở một kênh nào đó
    bool doiHinhDuocNhan = false;    // máy chủ đã xác nhận valid=true
    bool doiHinhQuaHttp = false;
    bool wsMo = false;
    std::string headerWs;
    // Hiệu chỉnh đồng hồ cho đường HTTP (từ phản hồi /assignment).
    long long calibDayStartMs = -1;
    int calibDay = -1;
    long long worstOneWayMs = 0;
    // Kế hoạch ngày 0 lập sẵn khi ngày <= 2 s (không đủ giờ lập trong ngày).
    hexplanner::DayIncumbent mocNgay0;
    bool coMocNgay0 = false;
    bool daThuLapTruoc = false;
};

inline int dayMsDau(const Bot& bot) {
    return bot.setup.daySeconds.empty() ? 0 : bot.setup.daySeconds[0] * 1000;
}

// Lập trước ngày 0 nếu trận có ngày <= 2 s. Gọi khi chắc chắn ngày 0 chưa mở (xem nơi gọi).
inline void lapTruocNgay0(Bot& bot, PreMatch& pm) {
    const int dayMs = dayMsDau(bot);
    if (pm.daThuLapTruoc || dayMs <= 0 || dayMs > 2000) return;
    pm.daThuLapTruoc = true;
    pm.coMocNgay0 = bot.precomputeDay0(pm.mocNgay0, std::min(3000, dayMs * 3));
}

struct WsDiaChi {
    std::string host, port, path, headerXacThuc;
    bool baoMat = true;
};

inline WsDiaChi wsDiaChiTu(const Config& config) {
    WsDiaChi d;
    std::string host = config.baseUrl;
    d.baoMat = host.rfind("https://", 0) == 0 || host.rfind("wss://", 0) == 0;
    const size_t sep = host.find("://");
    if (sep != std::string::npos) host = host.substr(sep + 3);
    while (!host.empty() && host.back() == '/') host.pop_back();
    d.port = d.baoMat ? "443" : "80";
    const size_t colon = host.find(':');
    if (colon != std::string::npos) { d.port = host.substr(colon + 1); host = host.substr(0, colon); }
    d.host = host;
    d.path = "/ws/v1/matches/" + config.matchId + "?token=" + config.token;
    d.headerXacThuc = "Authorization: Bearer " + config.token + "\r\nUser-Agent: hexudon-bot-cpp/1.0\r\n";
    return d;
}

// Một lần bắt tay WS, có ghi log và phân loại mã trả về. true = đã lên WS.
inline bool thuBatTayWs(hexws::WebSocket& ws, const WsDiaChi& dc, Logger& logger, RateGate& gate,
                        std::string* headerRa, int* maRa) {
    gate.wait();
    std::string err, header;
    const bool ok = ws.connect(dc.host, dc.port, dc.path, &err, dc.baoMat, dc.headerXacThuc, &header);
    *maRa = ws.maBatTay();
    if (ok) {
        if (headerRa) *headerRa = header;
        logger.log("ws_connected", json::Value(json::Object{{"host", json::Value(dc.host)},
                                                            {"port", json::Value(dc.port)},
                                                            {"header_phan_hoi", json::Value(header)}}));
        return true;
    }
    logger.log("ws_connect_failed", json::Value(json::Object{{"reason", json::Value(err)},
                                                             {"ma", json::Value(*maRa)}}));
    if (*maRa == 429) gate.lui(2000);
    else if (*maRa == 0 || *maRa >= 500) gate.lui(1000);   // TLS/DNS/503: nghỉ một giây rồi thử tiếp
    return false;
}

// Gửi đội hình qua HTTP; trả về true khi máy chủ đã trả lời hẳn hoi (nhận, hoặc bác vì trận đã chạy).
inline bool guiDoiHinhHttp(HttpClient& http, Bot& bot, Logger& logger, PreMatch& pm, int dayMsSetup) {
    auto assignment = hexwire::encodeAssignment(bot.kinds);
    logger.log("output_assignment", assignment);
    for (int lan = 0; lan < 5; ++lan) {
        auto ar = http.post("/assignment", assignment);
        logger.log("assignment_result", json::Value(json::Object{{"status", json::Value(ar.status)},
                                                                 {"body", ar.body}}));
        if (ar.status == 425) return false;                   // bản đồ chưa mở, lát nữa gõ lại
        if (HttpClient::loiDuongTruyen(ar.status)) continue;  // gửi lại cùng bản
        pm.doiHinhDaGui = true;
        pm.doiHinhQuaHttp = true;
        pm.doiHinhDuocNhan = ar.status >= 200 && ar.status < 300 && !looksRejected(ar.body);
        if (pm.doiHinhDuocNhan && dayMsSetup > 0) {
            const json::Value& src = unwrap(ar.body, "response_ms");
            if (src["response_ms"].isNumber() && src["day"].isNumber()) {
                long long r = src["response_ms"].asInt(-1);
                int d = static_cast<int>(src["day"].asInt(-1));
                if (r >= 0 && r <= dayMsSetup && d >= 0) {
                    const long long motChieu = std::max<long long>(0, ar.recvAtMs - ar.sentAtMs) / 2;
                    pm.calibDayStartMs = (ar.sentAtMs + motChieu) - r;
                    pm.calibDay = d;
                    pm.worstOneWayMs = std::max(pm.worstOneWayMs, motChieu);
                }
            }
        }
        if (!pm.doiHinhDuocNhan)
            logger.log("doi_hinh_bi_bac", json::Value(json::Object{
                                              {"note", json::Value("may chu khong nhan doi hinh -> tran chay voi loai xe may chu gan")}}));
        return true;
    }
    return false;
}

// Chờ tới khi vào được trận. `ws` = nullptr khi transport là http.
// Trả về false khi không thể tiếp tục (sai token/trận, hoặc trận đã kết thúc theo lịch).
inline bool choTranMo(const Config& config, Logger& logger, Bot& bot, RateGate& gate, HttpClient& http,
                      hexws::WebSocket* ws, PreMatch& pm) {
    const WsDiaChi dc = wsDiaChiTu(config);
    const bool httpDuoc = shellSafe(config.baseUrl) && shellSafe(config.token) &&
                          shellSafe(config.matchId) && shellSafe(config.apiPrefix);
    if (!ws && !httpDuoc) {
        logger.log("http_khong_dung_duoc", json::Value(json::Object{
                                               {"note", json::Value("base-url/token/match-id co ky tu la")}}));
        return false;
    }
    logger.log("cho_tran_mo", json::Value(json::Object{{"transport", json::Value(ws ? "ws" : "http")},
                                                       {"go_http", json::Value(httpDuoc)}}));

    int dayMsSetup = 0;
    long long startsAtMs = 0;
    int soLanCam = 0;          // 401/403 liên tiếp
    bool luotWs = true;        // luân phiên: WS, HTTP, WS, ...
    long long lanBaoCho = 0;

    auto nhanSetup = [&](const json::Value& body) {
        if (pm.coSetup) return true;
        logger.log("input_setup", body);
        if (!bot.init(body)) return false;
        pm.coSetup = true;
        if (!bot.setup.daySeconds.empty()) dayMsSetup = bot.setup.daySeconds[0] * 1000;
        if (bot.setup.startsAt > 0) startsAtMs = bot.setup.startsAt * 1000;
        return true;
    };

    while (true) {
        // Xa giờ bắt đầu thì gõ thưa (mỗi giây), trong 30 s cuối gõ theo nhịp tối thiểu.
        const long long now = nowMs();
        gate.khoangMs = (startsAtMs > 0 && now < startsAtMs - 30000) ? 1000 : config.pollMs;
        if (startsAtMs > 0 && now > startsAtMs + 3600000) {
            logger.log("tran_da_qua_gio", json::Value(json::Object{{"startsAt", json::Value(bot.setup.startsAt)}}));
            return false;
        }
        if (startsAtMs > 0 && now - lanBaoCho > 30000) {
            lanBaoCho = now;
            logger.log("dang_cho_gio", json::Value(json::Object{{"con_giay", json::Value((startsAtMs - now) / 1000)},
                                                                {"doi_hinh_da_gui", json::Value(pm.doiHinhDaGui)}}));
        }

        // Việc HTTP còn phải làm: lấy setup, rồi gửi đội hình.
        const bool httpConViec = httpDuoc && (!pm.coSetup || !pm.doiHinhDaGui);
        const bool thuWs = ws && !pm.wsMo && (luotWs || !httpConViec);
        luotWs = !luotWs;

        if (thuWs) {
            int ma = 0;
            if (thuBatTayWs(*ws, dc, logger, gate, &pm.headerWs, &ma)) {
                pm.wsMo = true;
                return true;   // setup (và có thể day_state) sẽ tới trên WS, session_ws xử lý
            }
            if (ma == 401 || ma == 403) { if (++soLanCam >= 10) break; } else soLanCam = 0;
            continue;
        }
        if (!httpConViec) {
            if (!ws) return true;   // http: đã có setup và đã gửi đội hình -> session_http chờ /start
            continue;
        }
        if (!pm.coSetup) {
            auto r = http.get("/setup");
            if (r.status == 200 && r.body.isObject()) {
                if (!nhanSetup(r.body)) return false;
            } else {
                logger.log("setup_retry", json::Value(json::Object{{"status", json::Value(r.status)}}));
                if (r.status == 401 || r.status == 403) { if (++soLanCam >= 10) break; } else soLanCam = 0;
                if (r.status == 0 || r.status >= 500) gate.lui(1000);
                continue;
            }
        }
        if (pm.coSetup && !pm.doiHinhDaGui) {
            // startsAt = 0 (trận luyện): máy chủ chờ đội hình rồi mới mở ngày 0, lập trước như cũ.
            if (startsAtMs == 0) lapTruocNgay0(bot, pm);
            guiDoiHinhHttp(http, bot, logger, pm, dayMsSetup);
            // Trận có lịch: chỉ lập trước khi còn cách giờ bắt đầu đủ xa (đồng hồ máy lệch ~2 s ở m-0031..0044).
            if (pm.doiHinhDaGui && startsAtMs > 0 && nowMs() + 8000 < startsAtMs) lapTruocNgay0(bot, pm);
        }
    }
    logger.log("bi_tu_choi_lien_tiep", json::Value(json::Object{
                                           {"note", json::Value("401/403 nhieu lan -> kiem tra token va match id")}}));
    return false;
}

}  // namespace hexclient
