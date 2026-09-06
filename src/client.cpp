// Client thi đấu HEXUDON. Hai transport, chọn bằng `--transport`:
//   ws   (mặc định) máy chủ ĐẨY state qua WebSocket — tự viết trong include/ws.hpp
//                   và include/tls.hpp, không thư viện ngoài
//   http            bot thăm dò `/state` qua curl.exe có sẵn trên máy
// Hoặc chạy khô từ file để kiểm tra mà không cần máy chủ.
//
//   Thi thật:   client.exe MATCH_ID [tuỳ chọn]
//   Chạy khô:   client.exe --dry-run FILE [tuỳ chọn]
//               (FILE: JSON mỗi dòng — dòng đầu setup, các dòng sau state từng ngày)
//
// Tuỳ chọn (mặc định đọc .env: HEXUDON_TOKEN, HEXUDON_BASE_URL):
//   --transport T         ws (mặc định) hoặc http
//   --base-url URL        máy chủ, ví dụ https://procon.example.vn
//   --token TOKEN         token của đội
//   --api-prefix P        mặc định /api/v1/matches — đổi nếu tài liệu API khác
//   --budget-ms N         trần TRÊN cho ngân sách lập kế hoạch mỗi ngày (mặc định
//                         30000 — chỉ là chốt an toàn, thực tế luôn dùng gần hết
//                         thời gian còn lại thật tới endsAt, tự co giãn theo
//                         daySeconds bất kỳ BTC đặt)
//   --assign-budget-ms N  ngân sách mô phỏng chọn loại agent (mỗi ngày mô phỏng,
//                         mặc định 500 — chạy 1 lần trước trận, không tốn ngân
//                         sách thi đấu thật)
//   --refuel-count N      ép số xe tiếp liệu; -1 = tự chọn bằng mô phỏng (mặc định)
//   --poll-ms N           chu kỳ poll, tối thiểu 200 theo thể lệ (mặc định 250)
//   --log FILE            ghi log JSONL
//
// Luồng theo thể lệ mục 7 (Tiến trình một trận): lấy setup -> nộp loại agent
// -> mỗi ngày: nhận state, lập kế hoạch, nộp trong thời gian phản hồi; câu trả
// lời hợp lệ cuối cùng được áp dụng; bị từ chối thì nộp phương án đứng-yên (an
// toàn tuyệt đối) để không mất quyền hợp lệ cả ngày.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "../include/wire.hpp"
#include "../include/ws.hpp"

#ifdef _WIN32
#define POPEN _popen
#define PCLOSE _pclose
#else
#define POPEN popen
#define PCLOSE pclose
#endif

namespace {

struct Config {
    std::string matchId;
    std::string dryRunFile;
    std::string baseUrl;
    std::string token;
    std::string apiPrefix = "/api/v1/matches";
    std::string logFile;
    // "ws" = uu tien WebSocket (mac dinh; chi lui ve HTTP khi CHUA vao tran);
    // "http" = ep dung HTTP polling nhu cu.
    std::string transport = "ws";
    // Trần TRÊN cho ngân sách lập kế hoạch mỗi ngày — chỉ là chốt chặn an toàn
    // (đề phòng server gửi endsAt bất thường), KHÔNG phải mốc mục tiêu. Ngân
    // sách THẬT SỰ dùng luôn là `leftMs` (xem vòng lặp ngày trong runLive:
    // budget = min(config.budgetMs, leftMs)), tính từ endsAt thật của server
    // trừ đệm 350ms — nên tự co giãn đúng theo daySeconds bất kỳ (5s/10s/15s/
    // ...) BTC đặt cho từng trận, không cần biết trước. Bug thật tìm thấy ở
    // trận m-0319/m-0320 (BTC, 2026-07-24, daySeconds=5000ms): trần CŨ (1500,
    // rồi 4000) thấp hơn nhiều so với thời gian thực có, bot tự bỏ phí phần
    // lớn ngân sách được phép mỗi ngày. Đặt trần cao (30s) để leftMs — không
    // phải trần — luôn là yếu tố quyết định với mọi daySeconds thực tế; có
    // trần chỉ để không bao giờ vượt quá xa mức "an toàn tuyệt đối" nào đó dù
    // server có cho daySeconds cực lớn.
    int budgetMs = 30000;
    // Quyết định số xe tiếp liệu chạy planTeamDay đầy đủ (beam+B&B+dàn quân)
    // MƯỜI LẦN nội bộ (một cho mỗi ngày mô phỏng) ở mỗi phương án số xe tiếp
    // liệu -> ngân sách thấp làm nó bị "đói" giống hệt ngày 0 thật (cache
    // lạnh). Đo thực nghiệm trên setup thật của m-0305 (32x32, 8 xe, 200 xăng,
    // 10 ngày): 150-350ms/ngày mô phỏng ra sai kết quả (0 xe tiếp liệu -> hết
    // xăng giữa trận, mất nửa sau trận đấu thật); 400ms+ mới ra đúng (2 xe).
    // Không tốn ngân sách thi đấu thật vì đây là quyết định TRƯỚC trận, còn dư
    // dả thời gian; tổng ~10-15s cho quyết định này là chấp nhận được.
    int assignBudgetMs = 500;
    int refuelCount = -1;
    int pollMs = 250;
};

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

struct Logger {
    std::ofstream file;
    void open(const std::string& path) {
        if (!path.empty()) file.open(path, std::ios::app);
    }
    void log(const std::string& event, json::Value data = {}) {
        json::Object o;
        o["time_ms"] = json::Value(nowMs());
        o["event"] = json::Value(event);
        o["data"] = std::move(data);
        std::string line = json::Value(std::move(o)).dump();
        std::cerr << line << "\n";
        if (file.is_open()) {
            file << line << "\n";
            file.flush();
        }
    }
};

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n\"'");
    size_t b = s.find_last_not_of(" \t\r\n\"'");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

void loadDotenv(Config& config) {
    std::ifstream env(".env");
    std::string line;
    while (std::getline(env, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#') continue;
        std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (key == "HEXUDON_TOKEN" && config.token.empty()) config.token = value;
        if (key == "HEXUDON_BASE_URL" && config.baseUrl.empty()) config.baseUrl = value;
    }
}

// Chỉ cho ký tự an toàn vào dòng lệnh curl (chống lỗi quoting/injection).
bool shellSafe(const std::string& s) {
    for (char c : s) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '-' || c == '_' || c == '.' || c == ':' || c == '/' || c == '=' || c == '~';
        if (!ok) return false;
    }
    return true;
}

struct HttpResponse {
    int status = 0;  // 0 = lỗi mạng/curl
    json::Value body;
    std::string raw;
    // Mốc (đồng hồ local) NGAY TRƯỚC khi gói tin thật sự rời máy, tức SAU khi
    // đã ngủ đủ `pollMs`, và mốc lúc phản hồi về. Cần cho hiệu chỉnh đồng hồ:
    // `response_ms` của server đo từ lúc NÓ NHẬN, nên muốn quy về đồng hồ mình
    // thì phải biết gói tin rời máy lúc nào và mất bao lâu để tới.
    long long sentAtMs = 0;
    long long recvAtMs = 0;
};

class HttpClient {
public:
    HttpClient(const Config& config, Logger& logger)
        : config_(config), logger_(logger),
          bodyPath_("hexudon_body_" + config.matchId + ".json") {}

    HttpResponse get(const std::string& path) { return request("GET", path, nullptr); }
    HttpResponse post(const std::string& path, const json::Value& body) {
        return request("POST", path, &body);
    }

private:
    HttpResponse request(const std::string& method, const std::string& path,
                         const json::Value* body) {
        // Thể lệ: poll >= 200ms, quá nhanh nhận HTTP 429.
        long long since = nowMs() - lastRequestMs_;
        if (since < config_.pollMs)
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.pollMs - since));
        lastRequestMs_ = nowMs();

        std::string url = config_.baseUrl + config_.apiPrefix + "/" + config_.matchId + path;
        std::ostringstream cmd;
        // --max-time 3 (trước là 8): một lượt gọi treo 8 giây DÀI HƠN CẢ MỘT
        // NGÀY THI ĐẤU (daySeconds thường 5s), nên đủ sức làm lỡ trọn một ngày
        // — đúng thứ đã xảy ra ở trận m-1191 (xem chú thích ở vòng lặp ngày).
        // Thà để một lượt gọi hỏng nhanh rồi thử lại còn hơn kẹt mất cả ngày;
        // đo thật trên máy này một lượt gọi bình thường chỉ ~113-137ms nên 3s
        // vẫn rất rộng rãi.
        cmd << "curl -sS --max-time 3 -X " << method << " -H \"Accept: application/json\""
            << " -H \"Authorization: Bearer " << config_.token << "\"";
        if (body) {
            std::ofstream out(bodyPath_, std::ios::trunc);
            out << body->dump();
            out.close();
            cmd << " -H \"Content-Type: application/json\" --data-binary @" << bodyPath_;
        }
        cmd << " -w \"\\n__STATUS__:%{http_code}\" \"" << url << "\" 2>&1";

        HttpResponse response;
        // ĐO Ở ĐÂY, không phải ở nơi gọi: mốc này nằm SAU khoản ngủ `pollMs`
        // phía trên, nên nó là lúc gói tin thật sự bắt đầu đi.
        response.sentAtMs = nowMs();
        FILE* pipe = POPEN(cmd.str().c_str(), "r");
        if (!pipe) { response.recvAtMs = nowMs(); return response; }
        char buffer[4096];
        std::string output;
        while (size_t n = std::fread(buffer, 1, sizeof(buffer), pipe)) output.append(buffer, n);
        PCLOSE(pipe);
        response.recvAtMs = nowMs();

        size_t marker = output.rfind("\n__STATUS__:");
        if (marker == std::string::npos) {
            logger_.log("http_error", json::Value(json::Object{
                                          {"method", json::Value(method)},
                                          {"path", json::Value(path)},
                                          {"output", json::Value(output.substr(0, 300))}}));
            return response;
        }
        response.status = std::atoi(output.c_str() + marker + 12);
        response.raw = output.substr(0, marker);
        response.body = json::tryParse(response.raw);
        return response;
    }

    const Config& config_;
    Logger& logger_;
    std::string bodyPath_;
    long long lastRequestMs_ = 0;
};

// Bóc lớp bọc {data|payload|setup|state|result: {...}} nếu server dùng envelope.
const json::Value& unwrap(const json::Value& v, const char* marker) {
    if (v.contains(marker)) return v;
    for (const char* key : {"data", "payload", "setup", "state", "result"}) {
        const json::Value& inner = v[key];
        if (inner.isObject() && inner.contains(marker)) return inner;
    }
    return v;
}

bool looksRejected(const json::Value& v) {
    if (v["valid"].isBool() && !v["valid"].asBool(true)) return true;
    if (v["accepted"].isBool() && !v["accepted"].asBool(true)) return true;
    const std::string& reason = v["reason"].asString();
    if (reason.rfind("E_", 0) == 0) return true;
    for (const char* key : {"action_result", "result", "error", "data"})
        if (v[key].isObject() && looksRejected(v[key])) return true;
    return false;
}

// ---- Lõi dùng chung cho cả live lẫn dry-run ----
struct Bot {
    Config config;
    Logger& logger;
    hexwire::Setup setup;
    std::vector<hexsim::VehicleType> kinds;
    hexsim::Match mirror;

    Bot(const Config& config, Logger& logger) : config(config), logger(logger) {}

    bool init(const json::Value& setupJson) {
        std::string error;
        auto parsed = hexwire::parseSetup(unwrap(setupJson, "map"), &error);
        if (!parsed) {
            logger.log("setup_parse_failed", json::Value(json::Object{{"reason", json::Value(error)}}));
            return false;
        }
        setup = std::move(*parsed);

        if (config.refuelCount >= 0) {
            kinds.assign(setup.starts.size(), hexsim::VehicleType::Patrol);
            // k-MEDIAN THAM LAM — phai GIONG HET chooseAssignment::kindsFor.
            //
            // Ban cu o day lay k xe "trung tam nhat", tuc k nghiem tot nhat cua
            // bai toan MOT diem hen. Dung khi k=1, sai han khi k>=2: o m-4183 no
            // chon hai xe CACH NHAU 2 O. [NK-05] da sua o assignment.hpp va
            // tools/selfplay_setup.cpp nhung BO SOT ban sao nay — nghia la ep
            // --refuel-count trong tran that se chay mot luat KHAC voi luat ma
            // cong cu do dang do. Xem NHAT_KY_TOI_UU.md [NK-05].
            const int maxPick =
                std::min(config.refuelCount, static_cast<int>(setup.starts.size()) - 1);
            std::vector<long long> nearest(setup.destinations.size(),
                                           std::numeric_limits<long long>::max() / 4);
            for (int r = 0; r < maxPick; ++r) {
                int pick = -1;
                long long pickSum = std::numeric_limits<long long>::max();
                for (size_t i = 0; i < setup.starts.size(); ++i) {
                    if (kinds[i] == hexsim::VehicleType::Refuel) continue;
                    long long sum = 0;
                    for (size_t d = 0; d < setup.destinations.size(); ++d)
                        sum += std::min(nearest[d],
                                        static_cast<long long>(hex::hexDistance(
                                            setup.starts[i], setup.destinations[d].pos)));
                    if (sum < pickSum) { pickSum = sum; pick = static_cast<int>(i); }
                }
                if (pick < 0) break;
                kinds[pick] = hexsim::VehicleType::Refuel;
                for (size_t d = 0; d < setup.destinations.size(); ++d)
                    nearest[d] = std::min(nearest[d],
                                          static_cast<long long>(hex::hexDistance(
                                              setup.starts[pick], setup.destinations[d].pos)));
            }
        } else {
            // NGÂN SÁCH MÔ PHỎNG THỬ = ĐÚNG BẰNG NGÂN SÁCH NGÀY THẬT (trong
            // giới hạn cửa sổ trước trận). Bug thật, đo trên 4 bản đồ THẬT
            // (BTC, 2026-07-29/30, bằng tools/selfplay_setup.exe):
            //
            //   ngân sách mô phỏng |  1 xe tiếp liệu | 2 xe tiếp liệu | chọn
            //          500ms       |       167       |      205       |  2 SAI
            //         1000ms       |       216       |      289       |  2 SAI
            //         2000ms       |       341       |      347       |  2 SAI
            //         3000ms       |       359       |      348       |  1 đúng
            //   4500ms (thật)      |       375       |      358       |  1 đúng
            //
            // Mô phỏng RẺ cho kết quả NGƯỢC HẲN trận thật: khi thời gian eo
            // hẹp, phương án nhiều xe tuần tra hơn bị chia thời gian mỏng hơn
            // nên bị chấm thấp OAN. Hậu quả rất đắt vì luật "mỗi xe chỉ lấy 1
            // phần/quán/ngày" khiến mỗi xe tiếp liệu HẠ TRẦN ĐIỂM của đội đi
            // min(kho, số xe tuần tra): ở m-1398 chọn 2 thay vì 1 làm trần
            // tụt 380 -> 360 và mất 17 phần — đủ để thua đội nhất (371).
            // Đo lại 4/4 bản đồ thật: 1 xe tiếp liệu đều thắng cả 0 lẫn 2.
            //
            // Server CHỜ ta nộp đội hình rồi mới bắt đầu (đo thật: state ngày
            // 0 tới chỉ 0,6s sau khi nộp), và cho tối đa 5 phút. Trước đây ta
            // chỉ dùng 66-69s trong đó — phí hơn 3 phút. Nay chia đều một
            // ngân sách tổng an toàn cho số lượt mô phỏng tối đa, và KHÔNG
            // BAO GIỜ vượt ngân sách ngày thật (mô phỏng kỹ hơn trận thật thì
            // vô nghĩa).
            // ĐÃ THỬ VÀ HOÀN TÁC (BTC, 2026-08-04, trận thật m-1482): cho mô
            // phỏng chạy ở ngân sách ngày THẬT (3600ms) để xếp hạng đúng —
            // đúng về lý thuyết nhưng THẢM HOẠ trong trận thật. Hai lý do:
            //   (a) Ước lượng 5 lượt mô phỏng là SAI: nhánh chạy lại phân xử
            //       trong acceptRefuelCandidate lặp thêm cho TỪNG phương án,
            //       nên thực tế mất 227 GIÂY -> trận bắt đầu mà bot chưa nộp
            //       xong đội hình -> MẤT TRẮNG NGÀY 0.
            //   (b) Hệ quả dây chuyền: đội hình nộp muộn bị server trả
            //       `E_STALE_DAY: trận đã bắt đầu`, `valid:false` -> server
            //       dùng mặc định TOÀN XE TUẦN TRA, nhưng bot vẫn tưởng mình
            //       có xe tiếp liệu nên lập lộ trình dựa vào hub KHÔNG TỒN
            //       TẠI -> cạn xăng -> server từ chối kế hoạch 9/10 ngày với
            //       E_NO_FUEL, chỉ được 68 phần. (Phần lệch mô hình này đã
            //       được sửa riêng: applyDayState nay đồng bộ cả LOẠI XE từ
            //       server — xem chú thích ở đó.)
            // Giữ công thức cũ: đo thật cho kết quả tốt nhất từng có
            // (m-1483: 400 phần = ĐÚNG 100% trần của 6 xe tuần tra, 80/80
            // loại, 0 lần bị từ chối).
            //
            // CẢNH BÁO cho ai muốn nới lại: thể lệ KHÔNG ghi mốc thời gian
            // nào cho khâu trước trận. Số liệu thật đã biết: 16s và 66-69s
            // thì an toàn, 227s thì MẤT NGÀY 0. Ngưỡng thật nằm đâu đó ở giữa
            // và CHƯA AI ĐO. Đừng nới nếu chưa đo.
            hexplanner::PlannerOptions refOpts = hexplanner::deriveOptions(
                setup.grid, setup.daySteps, setup.fuelLimit,
                static_cast<int>(setup.starts.size()));
            int scaledAssignBudget = static_cast<int>(std::clamp(
                config.assignBudgetMs * (96.0 / std::max(1, refOpts.beamWidth)), 200.0, 2000.0));
            kinds = hexplanner::chooseAssignment(setup.grid, setup.destinations, setup.starts,
                                                 setup.daySteps, setup.fuelLimit,
                                                 scaledAssignBudget, setup.players,
                                                 setup.busyThreshold, setup.jammedThreshold);
        }
        mirror = hexwire::buildMirror(setup, kinds);

        int refuels = 0;
        for (auto k : kinds) refuels += k == hexsim::VehicleType::Refuel ? 1 : 0;
        logger.log("setup_ok", json::Value(json::Object{
                                   {"cells", json::Value(setup.width * setup.height)},
                                   {"spots", json::Value(setup.destinations.size())},
                                   {"agents", json::Value(setup.starts.size())},
                                   {"days", json::Value(setup.daySteps.size())},
                                   {"fuel_limit", json::Value(setup.fuelLimit)},
                                   {"refuels", json::Value(refuels)}}));
        return true;
    }

    // Trả (payload, plan) cho một ngày; payload luôn hợp lệ (fallback đứng yên).
    std::pair<json::Value, hexplanner::DayPlan> planDay(const hexwire::DayState& state,
                                                        int budgetMs,
                                                        const hexplanner::DayIncumbent* khoiDau = nullptr,
                                                        hexplanner::DayIncumbent* ghiRa = nullptr) {
        // Mirror bắt kịp ngày server đang hỏi (bỏ lỡ ngày nào thì kho/loại của
        // ngày đó coi như không thu — không đoán mò).
        while (mirror.currentDay < state.day) mirror.startDay();
        hexwire::applyDayState(mirror, state);

        // KHÔNG áp thêm trần cứng ở đây — `budgetMs` truyền vào đã là ngân
        // sách CHÍNH XÁC còn lại tới endsAt thật (xem runLive), tự co giãn
        // theo daySeconds bất kỳ. Từng có trần phụ 4000ms ở đây "để thắng
        // tiêu chí phụ (response time)" — nhưng response time chỉ là tiêu chí
        // #4 (chỉ xét khi #1/#2/#3 hoà tuyệt đối), trong khi tổng số phần
        // (#3) mới là thứ quyết định thắng thua thật (xem mọi trận log: #1/#2
        // luôn hoà, #3 luôn khác nhau) — trần phụ đó âm thầm xén mất phần lớn
        // ngân sách mỗi khi daySeconds > ~4.3s, đổi một lợi ích không đáng kể
        // lấy một thiệt hại lớn. Bỏ hẳn, để đúng 1 nơi (runLive) quyết định
        // ngân sách ngày.
        // beamWidth/pathBranch/poolCap/ruinMax tự suy theo quy mô THẬT của
        // trận (deriveOptions, BTC 2026-07-28) thay vì hardcode beamWidth=256
        // áp dụng vô điều kiện cho mọi trận bất kể quy mô — bản đồ/nhiên liệu
        // nhỏ hơn quy mô đã kiểm chứng thì được rà quét rộng hơn 256; lớn hơn
        // thì tự thu hẹp để không vượt ngân sách thời gian.
        int patrolCount = 0;
        for (auto k : kinds)
            if (k == hexsim::VehicleType::Patrol) ++patrolCount;
        hexplanner::PlannerOptions opts = hexplanner::deriveOptions(
            mirror.grid, mirror.stepsPerDay, mirror.fuelCapacity, patrolCount);
        opts.timeBudgetMs = budgetMs;
        auto plan = hexplanner::planTeamDay(mirror, 0, opts, khoiDau, ghiRa);

        int stepsToday = mirror.stepsPerDay[mirror.currentDay];
        auto payload =
            hexwire::encodeDayActions(mirror.grid, state.agents, plan.actions, stepsToday);
        if (!plan.valid || !payload) {
            logger.log("plan_fallback_wait",
                       json::Value(json::Object{{"note", json::Value(plan.note)}}));
            return {hexwire::allWaitPlan(state.agents.size(), stepsToday), plan};
        }
        return {*payload, plan};
    }

    // ---- LẬP TRƯỚC KẾ HOẠCH NGÀY 0, TRONG CỬA SỔ TRƯỚC TRẬN ----
    //
    // Thể lệ mục 8 nói rõ trạng thái đầu Ngày 1 KHÔNG có gì phải chờ server báo:
    // tác nhân ở đúng vị trí cấu hình, nhiên liệu đầy, mọi đường thông thoáng,
    // kho đầy. Code cũng đã cài đúng vậy: `applyRoadStateForDay` đặt mọi ô đường
    // về Clear khi `currentDay == 0`, và `startDay` nạp đầy nhiên liệu xe tuần
    // tra. Nên `mirror` sau ĐÚNG MỘT lượt `startDay()` CHÍNH LÀ trạng thái ngày
    // 0 — suy được từ setup + đội hình ta vừa chọn, không cần hỏi ai.
    //
    // VÌ SAO CẦN (đo trên 34 trận thật, 2026-08-20):
    //   - Trận daySeconds=1: ngày 0 chỉ kịp MỘT bản nộp, 14/14 trận. Ba lượt gọi
    //     HTTP nối tiếp (mỗi lượt chiếm trọn một khe >= pollMs=250) nuốt 730ms
    //     của một ngày dài 1000ms, còn ~260ms để lập kế hoạch.
    //   - Trận daySeconds>=3: ngày 0 kịp HAI bản nộp, 13/13 trận. Không có bệnh.
    //   Hậu quả ở nhóm 1 giây: ngày 0 thành xổ số — 9/14 trận được 93-118 phần,
    //   5/14 trận được 8-33 phần (m-3366: 8, m-3395: 14, m-3512: 22, m-3633: 30,
    //   m-3364: 33) trong khi các ngày sau đều 103-124.
    //   Mất ngày 0 = mất ~7 điểm tiêu chí #2 = mất trận: đối thủ mạnh nhất nhóm
    //   này rất ổn định ở 316-317, còn ta 313 khi hụt ngày 0 và 319-320 khi
    //   không hụt. Đúng ranh giới thắng thua, không phải chuyện làm đẹp.
    //
    // KHÁC HẲN hai bản sửa ngày 0 ĐÃ THỬ VÀ HOÀN TÁC (bỏ lượt gọi /start; nới
    // quickBudget lên 300ms — chú thích đầy đủ ở runLive): cả hai giành thời gian
    // BÊN TRONG trận nên làm lệch nhịp của cả 9 ngày còn lại, và trận thật cho
    // 268/320/193 điểm. Bản này KHÔNG dịch một mốc nào của vòng lặp ngày — nó chỉ
    // dùng thời gian TRƯỚC khi server bấm giờ, vốn đang ngồi không.
    bool precomputeDay0(hexplanner::DayIncumbent& ghiRa, int budgetMs) {
        // Bản SAO: server còn có thể bác đội hình (E_STALE_DAY) và bắt ta dùng
        // toàn xe tuần tra, nên không được đụng vào `mirror` thật ở đây.
        hexsim::Match m = mirror;
        if (m.currentDay < 0) m.startDay();
        if (m.currentDay != 0) return false;

        int patrolCount = 0;
        for (auto k : kinds)
            if (k == hexsim::VehicleType::Patrol) ++patrolCount;
        hexplanner::PlannerOptions opts = hexplanner::deriveOptions(
            m.grid, m.stepsPerDay, m.fuelCapacity, patrolCount);
        opts.timeBudgetMs = budgetMs;

        auto plan = hexplanner::planTeamDay(m, 0, opts, nullptr, &ghiRa);
        const bool ok = plan.valid && ghiRa.day == 0 && !ghiRa.routes.empty() &&
                        ghiRa.routes.size() == m.teams[0].agents.size();
        logger.log("precompute_day0",
                   json::Value(json::Object{
                       {"budget_ms", json::Value(budgetMs)},
                       {"valid", json::Value(plan.valid)},
                       {"planned_pieces", json::Value(plan.plannedPieces)},
                       {"routes", json::Value(static_cast<int>(ghiRa.routes.size()))},
                       {"usable", json::Value(ok)}}));
        return ok;
    }

    // Sau khi nộp thành công: mô phỏng ngày trong mirror để theo dõi kho/loại
    // (server sẽ ghi đè vị trí/nhiên liệu vào đầu ngày sau nên không sợ lệch).
    void commitDay(const hexplanner::DayPlan& plan) {
        for (size_t ai = 0; ai < plan.actions.size(); ++ai)
            mirror.queueActions(0, static_cast<int>(ai), plan.actions[ai]);
        mirror.executeDay();
        logger.log("day_committed",
                   json::Value(json::Object{
                       {"day", json::Value(mirror.currentDay)},
                       {"types_ever", json::Value(mirror.teams[0].distinctTypesEver.size())},
                       {"pieces", json::Value(mirror.teams[0].totalPortionsCollected)},
                       {"planned_pieces", json::Value(plan.plannedPieces)},
                       {"note", json::Value(plan.note)}}));
    }
};

// ---- ĐƯỜNG CHẠY WEBSOCKET ----
//
// Lý do chọn WS ghi ở đầu include/ws.hpp, không chép lại ở đây. Điều cần biết
// khi đọc hàm này: hạn ngày đo bằng THỜI GIAN TRÔI QUA kể từ lúc khung tới, chứ
// không bằng mốc tuyệt đối nào — nên không có đồng hồ nào để mà lệch, và cả bộ
// máy hiệu chỉnh của đường HTTP (`calibDayStartMs`, `endsAt`, `nextDayStartMs`)
// đều không cần ở đây.
//
// Mốc đó chính xác tới đâu, đo trên chính log: khung `day_state` tới tay bot khi
// ngày mới chạy được 9-57ms (m-3719, m-4068), so với 192-608ms của HTTP vốn phải
// chờ hết một nhịp thăm dò.
//
// Thời gian dùng được mỗi ngày, trận ngày 1 giây, bản nộp cuối rơi vào:
//   WS   m-4068: 848-893ms, trung bình 868
//   HTTP m-3676: 734-783ms, trung bình 753  |  m-3679: trung bình 761
// Chênh ~110ms/ngày, và WS đều tay hơn hẳn. (Bản đầu của chú thích này ghi
// "HTTP ~440ms, WS ~940ms" — cả hai đều SAI và chưa từng đo. Đã thay bằng số thật.)
//
// GIỮ NGUYÊN chiến lược nộp bài (bản nhanh rồi bản cải thiện) — đổi ĐÚNG MỘT
// thứ là transport, để nếu kết quả đổi thì biết chắc do đâu.
//
// ĐƯỜNG LUI CHỈ CÓ TRƯỚC KHI VÀO TRẬN, KHÔNG CÓ GIỮA TRẬN.
//
// Trả 0 khi trận đã chơi TRỌN (nhận được standings, hoặc đã nộp xong ngày cuối);
// khác 0 khi hỏng. `daVaoTran` bật ngay khi nhận khung `day_state` đầu tiên.
//
// Vì sao chia đúng ở mốc đó — hai tình huống hỏng có giá khác hẳn nhau:
//
//   CHƯA vào trận (bắt tay hỏng, máy chủ không đáp sau đội hình): chưa đánh ngày
//   nào, nên lui về HTTP là chạy lại từ đầu một cách sạch sẽ. Đã cứu 8 trận thật
//   (6 `ws_lui_ve_http` + 2 `ws_connect_failed`). Giữ.
//
//   ĐANG đánh dở: `runLive` dựng `Bot` MỚI nên nó chạy lại `precomputeDay0`
//   (tiêu tới 3000ms giữa lúc đang thi đấu — trận ngày 1 giây là mất 3 ngày) và
//   nộp lại `/assignment` (tài liệu ghi loại agent "cố định cả trận", mà
//   `chooseKinds` không tất định nên có thể ra đội hình khác). Chữa một sự cố
//   chưa từng xảy ra bằng hai tác dụng phụ chắc chắn xảy ra. Bỏ.
//
// Muốn chạy HTTP từ đầu thì gọi thẳng `--transport http`.
int runLiveWs(Config config, Logger& logger, bool* daVaoTran) {
    *daVaoTran = false;
    bool xongTran = false;
    // Tách host từ baseUrl (dạng https://host hoặc http://host).
    std::string host = config.baseUrl;
    // CỔNG PHẢI SUY TỪ LƯỢC ĐỒ, không mặc định 80.
    //
    // Bug thật (m-3700): mặc định 80 rồi vẫn bắt tay TLS -> Schannel đọc phải
    // dữ liệu HTTP trần và trả SEC_E_INVALID_TOKEN (0x80090308). Nhìn thì
    // tưởng "máy chủ không hỗ trợ TLS 1.3", thật ra chỉ là gõ nhầm cổng.
    // Lớp TLS hoàn toàn bình thường: probe tới đúng máy chủ đó ở cổng 443 nhận
    // được HTTP/1.1 200 OK.
    const bool baoMat = host.rfind("https://", 0) == 0 || host.rfind("wss://", 0) == 0;
    const size_t sep = host.find("://");
    if (sep != std::string::npos) host = host.substr(sep + 3);
    while (!host.empty() && host.back() == '/') host.pop_back();
    std::string port = baoMat ? "443" : "80";
    const size_t colon = host.find(':');
    if (colon != std::string::npos) { port = host.substr(colon + 1); host = host.substr(0, colon); }

    const std::string path = "/ws/v1/matches/" + config.matchId + "?token=" + config.token;

    hexws::WebSocket ws;
    std::string err;
    // PHẢI kèm `Authorization: Bearer` — token trong query đủ để BẮT TAY, nhưng
    // không đủ để máy chủ xử lý các khung sau đó.
    //
    // Đo được (m-3702 so với bộ dò Python trên m-3703, cùng máy chủ, cùng khung
    // `[0,0,0,0,1,0,0,0]` mảng trần):
    //   C++ KHÔNG có header: bắt tay OK, nhận `setup` OK, gửi đội hình
    //                        -> IM LẶNG 265 giây, trận không bao giờ bắt đầu
    //   Python CÓ header   : bắt tay OK, gửi đội hình
    //                        -> `action_result valid=true` sau 8ms, rồi `day_state` ngay
    // Nên định dạng khung vốn đã đúng từ đầu; thứ thiếu là header xác thực.
    // `User-Agent` cũng phải có: so byte-với-byte yêu cầu bắt tay của bộ dò
    // Python (CHẠY ĐƯỢC trên máy chủ thật) với của ta (im lặng), hai bên chỉ
    // khác đúng hai dòng — `User-Agent` và `Sec-WebSocket-Extensions`.
    // Thêm dòng rẻ và vô hại trước; `permessage-deflate` thì chưa quảng cáo
    // được vì ta chưa cài giải nén (quảng cáo mà không giải nén được thì đọc
    // khung máy chủ sẽ hỏng).
    const std::string headerXacThuc = "Authorization: Bearer " + config.token + "\r\n"
                                      "User-Agent: hexudon-bot-cpp/1.0\r\n";
    std::string headerPhanHoi;
    if (!ws.connect(host, port, path, &err, baoMat, headerXacThuc, &headerPhanHoi)) {
        logger.log("ws_connect_failed",
                   json::Value(json::Object{{"reason", json::Value(err)},
                                            {"header_phan_hoi", json::Value(headerPhanHoi)}}));
        return 1;
    }
    logger.log("ws_connected",
               json::Value(json::Object{{"host", json::Value(host)},
                                        {"port", json::Value(port)},
                                        {"header_phan_hoi", json::Value(headerPhanHoi)}}));

    Bot bot(config, logger);
    // Chỉ dùng cho `/result` ở CUỐI trận nếu máy chủ không đẩy standings. Không
    // đụng gì tới vòng lặp ngày — đường WS vẫn tự chủ hoàn toàn khi đang thi đấu.
    HttpClient http(config, logger);
    bool coSetup = false;
    bool daNhanSauDoiHinh = false;   // máy chủ đã đáp lại sau khi ta gửi đội hình chưa
    int soLanGuiDoiHinh = 1;         // đã gửi lần đầu ngay sau `setup`
    std::vector<bool> daNop;

    // ---- SỔ THEO DÕI TỪNG NGÀY, để CỨU NGÀY khi máy chủ từ chối ----
    //
    // Đường HTTP biết ngay một bản nộp bị từ chối (mã trả về của `POST /actions`)
    // nên nó nộp `allWaitPlan` cứu ngày. Qua WS thì `action_result` tới BẤT ĐỒNG
    // BỘ, sau khi ta đã đi tiếp, nên phải ghi sổ mới biết ngày nào còn đang hở.
    //
    // Thể lệ mục "Định dạng kế hoạch": *submission không hợp lệ sẽ KHÔNG được áp
    // dụng — đội đợi cả ngày*. Nên một ngày bị từ chối mà không cứu là mất trắng.
    std::vector<int>  choDuyet;        // số bản đã gửi mà chưa nhận action_result
    std::vector<bool> coBanDuocNhan;   // đã có ít nhất một bản được chấp nhận
    std::vector<bool> daCuuNgay;       // đã gửi bản đứng-yên cứu ngày rồi
    int ngayDangMo = -1;               // ngày mà cửa sổ nộp đang mở
    int soXeHienTai = 0;
    long long hanNgayDangMo = 0;       // hạn chót (đồng hồ local) của ngày đó
    long long dayMsHienTai = 5000;     // để tính hạn chờ khung giữa hai ngày

    hexplanner::DayIncumbent mocNgay0;
    bool coMocNgay0 = false;
    bool nhanKetQua = false;

    while (true) {
        std::string msg;
        bool hetGio = false;
        // PHẢI PHỦ CẢ TRƯỜNG HỢP "KẾT NỐI ĐƯỢC RỒI MỚI IM LẶNG".
        //
        // Bug thật (m-3702): WS bắt tay xong, nhận `setup`, gửi đội hình — rồi
        // máy chủ im lặng 265 GIÂY, bot ngồi chờ tới hết trận, phải tự tay dừng.
        // Gốc rễ hoá ra là `sendText` không gửi một byte nào khi chạy TLS, nhưng
        // triệu chứng thì y hệt một máy chủ không đáp.
        //
        // Trước khi máy chủ đáp lần đầu: chờ ngắn rồi GỬI LẠI đội hình, tối đa
        // 3 lần, rồi dừng hẳn với mã lỗi — mốc đo được là Python nhận
        // `action_result` sau 8ms, nên im quá 1,5 giây là bất thường thật.
        //
        // Vì sao gửi lại thay vì đoán tiếp: đã loại được TẤT CẢ các giả thuyết
        // khác bằng đo đạc — TLS đúng (nói chuyện được với nginx), bắt tay 101
        // đúng, khung WS ta mã hoá đúng (máy chủ echo cục bộ nhận và trả về
        // nguyên vẹn), định dạng mảng trần đúng (Python xác nhận trên máy chủ
        // thật), header Authorization đã có. Khác biệt duy nhất còn lại là
        // THỜI ĐIỂM: C++ đáp sau 2ms, Python sau 94ms. Nếu đó là một cuộc đua
        // (máy chủ chưa sẵn sàng nhận khung ngay sau khi đẩy `setup`) thì gửi
        // lại sẽ trúng, mà không cần biết chính xác ngưỡng là bao nhiêu.
        // Thể lệ cho phép gửi lại trong thời hạn.
        // BA GIAI ĐOẠN, BA HẠN CHỜ — vì ba giai đoạn có nhịp khác hẳn nhau:
        //   - Chờ máy chủ đáp đội hình: mốc đo được là 8ms (bộ dò Python) và
        //     130ms (m-3719). 1,5 giây đã rất rộng.
        //   - Chờ trận mở: m-4065 chờ 33,6 giây, và tài liệu cho cửa sổ trước
        //     trận tới 5 phút. Phải rộng tay, nếu không sẽ bỏ cuộc oan.
        //   - Chờ ngày kế tiếp: máy chủ đẩy đều đặn mỗi `dayMs`, nên im quá vài
        //     nhịp là hỏng thật, dừng sớm để log còn ghi lại được hiện trường.
        int choMs;
        if (!daNhanSauDoiHinh)
            choMs = 1500;                     // chờ máy chủ đáp lại đội hình
        else if (ngayDangMo < 0)
            choMs = 600000;                   // chờ trận mở — rộng tay, 10 phút
        else
            choMs = static_cast<int>(         // chờ ngày kế tiếp — theo nhịp ngày
                std::clamp<long long>(dayMsHienTai * 5, 60000, 300000));
        int opKhung = -1;
        if (!ws.recvText(&msg, choMs, &hetGio, &opKhung)) {
            if (!daNhanSauDoiHinh && hetGio && coSetup && soLanGuiDoiHinh < 3) {
                ++soLanGuiDoiHinh;
                auto lai = hexwire::encodeAssignment(bot.kinds);
                logger.log("ws_gui_lai_doi_hinh",
                           json::Value(json::Object{{"lan", json::Value(soLanGuiDoiHinh)}}));
                if (!ws.sendText(lai.dump()))
                    logger.log("ws_gui_that_bai", json::Value(json::Object{{"khung", json::Value("doi hinh (gui lai)")}}));
                continue;
            }
            if (!daNhanSauDoiHinh) {
                logger.log("ws_im_lang_sau_doi_hinh",
                           json::Value(json::Object{
                               {"cho_ms", json::Value(choMs)},
                               {"so_lan_gui", json::Value(soLanGuiDoiHinh)},
                               {"note", json::Value("may chu khong dap sau doi hinh -> dung")}}));
                ws.close();
                return 1;
            }
            // Hết giờ chờ khung. Nếu đã vào trận thì dừng hẳn tại đây (không
            // tiếp quản bằng HTTP); nếu chưa thì `main` chạy lại từ đầu bằng
            // HTTP. Log ghi đủ `cho_ms` và `ngay_dang_mo` để biết đứt ở đâu.
            logger.log("ws_ket_thuc", json::Value(json::Object{
                                          {"het_gio", json::Value(hetGio)},
                                          {"cho_ms", json::Value(choMs)},
                                          {"ngay_dang_mo", json::Value(ngayDangMo)},
                                          {"con_mo", json::Value(ws.isOpen())}}));
            break;
        }
        bool ok = false;
        json::Value v = json::tryParse(msg, &ok);
        if (!ok || !v.isObject()) {
            logger.log("ws_khung_la",
                       json::Value(json::Object{{"opcode", json::Value(opKhung)},
                                                {"so_byte", json::Value(static_cast<int>(msg.size()))},
                                                {"raw", json::Value(msg.substr(0, 300))}}));
            continue;
        }
        // Tài liệu: "Message KHÔNG có trường `type` — phân biệt theo trường có mặt."
        const json::Value& body = unwrap(v, "map");

        // (1) setup
        if (!coSetup && (body.contains("map") || body.contains("daySteps"))) {
            logger.log("input_setup", body);
            if (!bot.init(body)) return 1;
            coSetup = true;
            const size_t soNgay = bot.setup.daySteps.size();
            daNop.assign(soNgay, false);
            choDuyet.assign(soNgay, 0);
            coBanDuocNhan.assign(soNgay, false);
            daCuuNgay.assign(soNgay, false);
            if (!bot.setup.daySeconds.empty())
                dayMsHienTai = bot.setup.daySeconds[0] * 1000LL;

            // LẬP TRƯỚC KẾ HOẠCH NGÀY 0 — cùng lý do và ĐÚNG CÙNG VỊ TRÍ như
            // đường HTTP: máy chủ chờ ta nộp đội hình rồi mới bấm giờ, nên đây là
            // khoảng rảnh duy nhất. Xem `Bot::precomputeDay0` để biết số liệu 34
            // trận thật và vì sao trạng thái ngày 0 suy được hoàn toàn từ setup.
            //
            // PHẢI đặt TRƯỚC lượt gửi đội hình, không phải sau. Đo trên m-4068:
            // state ngày 0 tới chỉ 0,1 giây sau khi máy chủ xác nhận đội hình —
            // lập trước ở đó thì 3000ms này ăn thẳng vào ngày 0 (trận 1 giây là
            // mất trắng ba ngày). Đặt trước thì nó chỉ chiếm thời gian máy chủ
            // vốn đang ngồi chờ ta.
            //
            // Khoản trễ này cũng vô tình có lợi cho cuộc đua đã thấy ở m-3702:
            // máy chủ vừa đẩy `setup` xong có thể chưa sẵn sàng nhận khung, và
            // 3000ms thì rộng hơn hẳn khoản nghỉ 100ms bên dưới.
            const int dayMsSetup =
                bot.setup.daySeconds.empty() ? 0 : bot.setup.daySeconds[0] * 1000;
            if (dayMsSetup > 0 && dayMsSetup <= 2000)
                coMocNgay0 = bot.precomputeDay0(mocNgay0, std::min(3000, dayMsSetup * 3));

            auto assignment = hexwire::encodeAssignment(bot.kinds);
            logger.log("output_assignment", assignment);
            // Nhịp nghỉ nhỏ: bot đáp được trong 2ms, nhưng máy chủ vừa đẩy
            // `setup` xong có thể chưa sẵn sàng nhận. Bộ dò Python đáp sau 94ms
            // và được chấp nhận ngay. 100ms là rẻ so với cả trận.
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!ws.sendText(assignment.dump()))
                logger.log("ws_gui_that_bai", json::Value(json::Object{{"khung", json::Value("doi hinh")}}));
            continue;
        }

        // Máy chủ đã đáp sau đội hình -> hết giai đoạn bắt tay, chuyển sang hạn
        // chờ dài của giai đoạn chờ trận mở.
        if (coSetup && !daNhanSauDoiHinh) {
            daNhanSauDoiHinh = true;
            logger.log("ws_dung_duoc", json::Value(json::Object{
                                           {"note", json::Value("may chu da dap sau doi hinh")}}));
        }

        // (3) kết quả cuối trận
        const json::Value& res = unwrap(v, "standings");
        if (res.contains("standings")) {
            logger.log("match_result", res);
            nhanKetQua = true;
            xongTran = true;
            break;
        }

        // (2) trạng thái ngày
        const json::Value& st = unwrap(v, "agents");
        if (st.contains("agents") && st.contains("day")) {
            const long long khungToiLuc = nowMs();
            auto state = hexwire::parseDayState(st);
            if (!state || state->day < 0 ||
                state->day >= static_cast<int>(daNop.size()) || daNop[state->day])
                continue;
            logger.log("input_day_state", st);

            const int dayMs = state->day < static_cast<int>(bot.setup.daySeconds.size())
                                  ? bot.setup.daySeconds[state->day] * 1000
                                  : 5000;
            // Lề chỉ còn phải che thời gian GỬI (đo thật ~15ms qua WS) cộng dự
            // phòng — không phải che lệch đồng hồ như bên HTTP, vì ở đây ta đo
            // thời gian TRÔI QUA trên chính máy mình.
            const long long le = std::clamp<long long>(dayMs / 10, 80, 400);
            auto conLai = [&]() { return dayMs - (nowMs() - khungToiLuc) - le; };

            // Ghi sổ ngày đang mở: dùng cho hạn chờ khung và cho việc cứu ngày
            // khi `action_result` báo bị từ chối (xử lý ở cuối vòng lặp).
            // Từ khoảnh khắc này trở đi KHÔNG còn lui về HTTP nữa: ta đã đánh
            // thật, nên tiếp quản giữa chừng đắt hơn là dừng hẳn.
            *daVaoTran = true;
            ngayDangMo = state->day;
            soXeHienTai = static_cast<int>(state->agents.size());
            dayMsHienTai = dayMs;
            hanNgayDangMo = khungToiLuc + dayMs - le;

            const int budget = static_cast<int>(
                std::min<long long>(config.budgetMs, std::max<long long>(50, conLai())));

            // NGÀY 0 khởi động từ kế hoạch đã lập sẵn TRƯỚC TRẬN thay vì lập lại
            // từ đầu. Không nới một mili-giây ngân sách nào — chỉ đổi ĐIỂM XUẤT
            // PHÁT. Nếu máy chủ bác đội hình thì `applyDayState` đồng bộ lại loại
            // xe rồi `routeValidForAgent` loại thẳng nghiệm không còn hợp lệ, nên
            // đường lui vẫn là hành vi cũ chứ không phải kế hoạch sai.
            const bool dungMocNgay0 = coMocNgay0 && state->day == 0;
            const hexplanner::DayIncumbent* khoiDauNgay = dungMocNgay0 ? &mocNgay0 : nullptr;

            hexplanner::DayIncumbent moc;
            const int quickBudget = std::min(200, budget);
            auto [quickPayload, quickPlan] =
                bot.planDay(*state, std::max(20, quickBudget), khoiDauNgay, &moc);
            if (khoiDauNgay)
                logger.log("warm_day0",
                           json::Value(json::Object{
                               {"pieces", json::Value(quickPlan.plannedPieces)},
                               {"daily_brands", json::Value(quickPlan.plannedDailyBrands)},
                               {"valid", json::Value(quickPlan.valid)}}));
            logger.log("output_day_actions", quickPayload);
            if (ws.sendText(quickPayload.dump()))
                ++choDuyet[state->day];
            else
                logger.log("ws_gui_that_bai", json::Value(json::Object{{"khung", json::Value("ban nhanh")}}));

            // MỌI NHÁNH BỎ BẢN CẢI THIỆN ĐỀU PHẢI ĐỂ LẠI DẤU VẾT.
            //
            // Bản đầu im lặng tuyệt đối ở đây, và đó đúng là thứ khiến m-4065 mất
            // cả buổi mới truy ra: ngày 0 chỉ nộp một bản, không một dòng log nào
            // nói vì sao. Ghi kèm `con_lai_ms` để lần sau nhìn một dòng là biết.
            auto boBanCaiThien = [&](const char* lyDo, long long conMs) {
                logger.log("ws_bo_ban_cai_thien",
                           json::Value(json::Object{{"ngay", json::Value(state->day)},
                                                    {"ly_do", json::Value(lyDo)},
                                                    {"con_lai_ms", json::Value(conMs)},
                                                    {"budget_ms", json::Value(budget)}}));
            };

            hexplanner::DayPlan plan = quickPlan;
            const int realBudget = static_cast<int>(std::max<long long>(0, conLai()));
            if (dungMocNgay0) {
                // Giống hệt đường HTTP: bản lập trước đã tiêu 3000ms, chạy thêm
                // lên trên nó đo được +0 phần / +0 loại (17 bản đồ x 3 hạt giống).
                // Lượt nộp thêm thì không miễn phí — nó vào thẳng tiêu chí #4
                // (tổng thời gian phản hồi), thứ đã làm thua m-4064.
                boBanCaiThien("ngay 0 dung ke hoach lap truoc", conLai());
            } else if (realBudget <= 50) {
                boBanCaiThien("khong du gio", realBudget);
            } else {
                auto [payload2, finalPlan] = bot.planDay(*state, realBudget, &moc);
                auto rank = [](const hexplanner::DayPlan& p) {
                    return std::make_tuple(p.valid ? 1 : 0, p.plannedNewMatchBrands,
                                           p.plannedDailyBrands, p.plannedPieces);
                };
                const long long conMs = conLai();
                if (conMs <= 0) {
                    boBanCaiThien("het gio sau khi tinh xong, giu ban nop som", conMs);
                } else if (rank(finalPlan) < rank(quickPlan)) {
                    boBanCaiThien("ban cai thien TE HON, giu ban nop som", conMs);
                } else if (payload2.dump() == quickPayload.dump()) {
                    // KHÔNG NỘP LẠI MỘT BẢN Y HỆT. Bug thật, thua m-4064: 5/10
                    // ngày bản cải thiện trùng từng byte với bản nhanh mà vẫn
                    // được gửi. Mỗi lần gửi lại đẩy `response_ms` của ngày đó từ
                    // ~0,4s lên ~12,5s, và tiêu chí #4 tính theo bản nộp CUỐI.
                    // Trận đó hoà tuyệt đối loại lẫn phần, thua đúng 4590ms —
                    // trong khi bỏ 5 bản trùng này tiết kiệm 62549ms.
                    boBanCaiThien("ban cai thien TRUNG HET voi ban nhanh", conMs);
                } else {
                    // Cùng chốt chặn như bên HTTP: kiểm ĐÚNG GÓI TIN sắp gửi.
                    const int stepsToday = bot.setup.daySteps[state->day];
                    std::vector<int> xeHong;
                    std::string lyDo;
                    json::Value guiDi = payload2;
                    bool sach = hexwire::validateEncodedPlan(bot.mirror.grid, state->agents, guiDi,
                                                             stepsToday, bot.mirror.fuelCapacity,
                                                             &xeHong, &lyDo);
                    if (!sach) {
                        auto vaLai = finalPlan.actions;
                        for (int ai : xeHong)
                            if (ai >= 0 && static_cast<size_t>(ai) < vaLai.size())
                                vaLai[ai] = static_cast<size_t>(ai) < quickPlan.actions.size()
                                                ? quickPlan.actions[ai]
                                                : std::vector<hexsim::Action>{};
                        auto vaPayload = hexwire::encodeDayActions(bot.mirror.grid, state->agents,
                                                                   vaLai, stepsToday);
                        if (vaPayload &&
                            hexwire::validateEncodedPlan(bot.mirror.grid, state->agents, *vaPayload,
                                                         stepsToday, bot.mirror.fuelCapacity)) {
                            guiDi = *vaPayload;
                            finalPlan.actions = std::move(vaLai);
                            sach = true;
                        }
                        logger.log("va_ban_cai_thien",
                                   json::Value(json::Object{{"ly_do", json::Value(lyDo)},
                                                            {"sach_sau_khi_va", json::Value(sach)}}));
                    }
                    if (sach) {
                        logger.log("output_day_actions", guiDi);
                        if (ws.sendText(guiDi.dump()))
                            ++choDuyet[state->day];
                        else
                            logger.log("ws_gui_that_bai", json::Value(json::Object{{"khung", json::Value("ban cai thien")}}));
                        plan = finalPlan;
                    } else {
                        // Vá xong vẫn hỏng: giữ bản nhanh đã nằm ở máy chủ.
                        boBanCaiThien("va xong van khong hop le", conMs);
                    }
                }
            }
            daNop[state->day] = true;
            bot.commitDay(plan);
            continue;
        }

        // (4) còn lại: action_result (valid/reason/response_ms)
        const json::Value& ar = unwrap(v, "valid");
        const bool hopLe = !ar.contains("valid") || ar["valid"].asBool(true);
        logger.log(hopLe ? "action_accepted" : "action_rejected",
                   json::Value(json::Object{{"status", json::Value(200)}, {"body", ar}}));

        // ---- CỨU NGÀY KHI MÁY CHỦ TỪ CHỐI ----
        //
        // Chỉ gửi bản đứng-yên khi HỘI ĐỦ bốn điều, vì gửi bừa còn tệ hơn không
        // gửi — máy chủ lấy bản hợp lệ CUỐI CÙNG, nên một bản đứng-yên gửi nhầm
        // lúc sẽ GHI ĐÈ lên kế hoạch tốt (đúng kiểu đã mất gần trọn một ngày ở
        // m-2881):
        //   1. mọi bản đã gửi cho ngày này đều đã có phản hồi  -> không còn hy
        //      vọng nào đang bay
        //   2. chưa bản nào của ngày này được chấp nhận
        //   3. chưa cứu ngày này lần nào                       -> không lặp vô hạn
        //   4. vẫn còn trong cửa sổ của chính ngày đó           -> không rơi sang
        //      ngày sau và ghi đè kế hoạch ngày sau
        //
        // Khung `action_result` có mang trường `day`, nhưng máy chủ đánh số 1-BASED
        // ở đó trong khi `day_state` là 0-based (đo trên m-4068: state ngày 0 ->
        // ack "day": 1; m-4062: state ngày 9 -> ack "day": 10). Chấp nhận cả hai
        // quy ước, và nếu ack KHÔNG khớp ngày đang mở thì BỎ QUA hẳn thay vì ghi
        // nhầm sổ — thà lỡ một lần cứu còn hơn gửi bản đứng-yên đè lên kế hoạch
        // tốt của ngày khác.
        bool ackDungNgay = true;
        if (ar["day"].isNumber() && ngayDangMo >= 0) {
            const int d = static_cast<int>(ar["day"].asInt(-1));
            ackDungNgay = (d == ngayDangMo || d - 1 == ngayDangMo);
        }
        if (ackDungNgay && ngayDangMo >= 0 && ngayDangMo < static_cast<int>(daNop.size())) {
            if (choDuyet[ngayDangMo] > 0) --choDuyet[ngayDangMo];
            if (hopLe) coBanDuocNhan[ngayDangMo] = true;
            if (!hopLe && choDuyet[ngayDangMo] == 0 && !coBanDuocNhan[ngayDangMo] &&
                !daCuuNgay[ngayDangMo] && soXeHienTai > 0 && nowMs() < hanNgayDangMo) {
                auto cuu = hexwire::allWaitPlan(static_cast<size_t>(soXeHienTai),
                                                bot.setup.daySteps[ngayDangMo]);
                logger.log("ws_cuu_ngay",
                           json::Value(json::Object{
                               {"ngay", json::Value(ngayDangMo)},
                               {"con_lai_ms", json::Value(hanNgayDangMo - nowMs())},
                               {"note", json::Value("moi ban deu bi tu choi -> nop phuong an dung yen")}}));
                if (ws.sendText(cuu.dump())) {
                    daCuuNgay[ngayDangMo] = true;
                    ++choDuyet[ngayDangMo];
                } else {
                    logger.log("ws_gui_that_bai",
                               json::Value(json::Object{{"khung", json::Value("cuu ngay")}}));
                }
            }
        }
    }

    ws.close();

    // Đã nộp xong ngày cuối thì trận coi như chơi trọn, kể cả khi máy chủ chưa
    // kịp đẩy `standings` — chỉ còn thiếu kết quả để ghi log. Hỏi `/result` qua
    // HTTP đúng như đường HTTP vẫn làm, thay vì bỏ trống `match_result`.
    if (!nhanKetQua && !daNop.empty() && daNop.back()) {
        xongTran = true;
        if (!config.baseUrl.empty() && !config.token.empty() && shellSafe(config.baseUrl) &&
            shellSafe(config.token) && shellSafe(config.matchId) && shellSafe(config.apiPrefix)) {
            for (int i = 0; i < 30; ++i) {
                auto rr = http.get("/result");
                if (rr.status == 200 && rr.body.isObject() && rr.body.size() > 0) {
                    logger.log("match_result", rr.body);
                    break;
                }
            }
        }
    }
    return xongTran ? 0 : 1;
}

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
    HttpClient http(config, logger);
    Bot bot(config, logger);

    // 1. Setup (retry tới khi có).
    json::Value setupJson;
    while (true) {
        auto r = http.get("/setup");
        if (r.status == 200 && r.body.isObject()) {
            setupJson = r.body;
            break;
        }
        logger.log("setup_retry", json::Value(json::Object{{"status", json::Value(r.status)}}));
    }
    logger.log("input_setup", setupJson);
    if (!bot.init(setupJson)) return 1;

    // 2. Nộp loại agent (mục 7: trước trận). Tài liệu API: /setup, /state,
    // /assignment đều có thể trả 425 "chưa tới giờ" trước khi bản đồ mở -> thử
    // lại tới khi được server xác nhận (chấp nhận HOẶC từ chối rõ ràng, không
    // phải 425); nếu bị từ chối vì trận đã bắt đầu thì đi tiếp với mặc định
    // toàn tuần tra (thể lệ mục 3: "Định dạng trả lời loại agent").
    // Mốc hiệu chỉnh đồng hồ. Khai báo ở ĐÂY (không phải trong vòng lặp ngày) để
    // hứng được mẫu hiệu chỉnh SỚM NHẤT — phản hồi của /assignment.
    long long calibDayStartMs = -1;  // mốc bắt đầu (đồng hồ local) của ngày calibDay
    int calibDay = -1;
    long long worstOneWayMs = 0;  // độ trễ MỘT CHIỀU tệ nhất đã thấy (local -> server)
    const int dayMsSetup =
        bot.setup.daySeconds.empty() ? 0 : bot.setup.daySeconds[0] * 1000;

    // Lập trước kế hoạch ngày 0 — xem Bot::precomputeDay0 để biết vì sao trạng
    // thái ngày 0 suy được hoàn toàn từ setup, và số liệu 34 trận thật.
    //
    // ĐẶT Ở ĐÂY, TRƯỚC /assignment, LÀ BẮT BUỘC: server chờ ta nộp đội hình rồi
    // mới bấm giờ (đo thật: state ngày 0 tới chỉ ~0,6s sau khi nộp), nên đây là
    // khoảng duy nhất còn thời gian rảnh. Sau /assignment thì đã trong trận.
    //
    // CHỈ BẬT KHI dayMs <= 2000, và đây là ngưỡng ĐO ĐƯỢC chứ không phải đoán:
    // 14/14 trận daySeconds=1 chỉ kịp một bản nộp ở ngày 0, còn 13/13 trận
    // daySeconds>=3 kịp hai bản — nhóm ngày dài không có bệnh này, nên không
    // đụng vào. Tính "không ảnh hưởng cấu hình khác" ở đây kiểm được bằng ĐỌC.
    //
    // Ngân sách 3x một ngày: cửa sổ trước trận cho tới 5 phút và ta đang dùng
    // 16-69s trong đó, nên thêm ~3s là không đáng kể. CẢNH BÁO cho ai muốn nới:
    // 227s ở đây từng làm MẤT TRẮNG ngày 0 (m-1482) — ngưỡng thật chưa ai đo.
    hexplanner::DayIncumbent mocNgay0;
    bool coMocNgay0 = false;
    if (dayMsSetup > 0 && dayMsSetup <= 2000)
        coMocNgay0 = bot.precomputeDay0(mocNgay0, std::min(3000, dayMsSetup * 3));

    auto assignment = hexwire::encodeAssignment(bot.kinds);
    logger.log("output_assignment", assignment);
    while (true) {
        auto ar = http.post("/assignment", assignment);
        logger.log("assignment_result", json::Value(json::Object{
                                            {"status", json::Value(ar.status)}, {"body", ar.body}}));
        // HIỆU CHỈNH ĐỒNG HỒ NGAY TỪ ĐÂY.
        //
        // Phản hồi của /assignment ĐÃ MANG SẴN `day` và `response_ms` — đúng hai
        // số cần để biết ngày đó bắt đầu lúc nào theo đồng hồ LOCAL. Trước đây
        // client vứt chúng đi và chỉ hiệu chỉnh từ bản nộp NGÀY, nên ngày 0 luôn
        // chạy mù: nó tính hạn nộp bằng `endsAt` (đơn vị GIÂY, theo đồng hồ
        // SERVER) trừ đồng hồ local, và hai đồng hồ lệch nhau bao nhiêu thì sai
        // bấy nhiêu.
        //
        // Bug thật, mất hai trận liên tiếp (m-3631 và m-3632, 2026-08-20): ngày 0
        // bot tưởng còn nhiều giờ nên tiêu 2264ms cho một ngày dài 1000ms, TỤT
        // LẠI SAU MÁY CHỦ HAI NGÀY và mất trắng ngày 1 lẫn ngày 2 -> 269 và 267
        // điểm tiêu chí #2 trong khi đối thủ 317 và 315. Log ghi rõ
        // `remain_ms = -2124` và `-2016`. Cùng code đó hôm trước chỉ lệch
        // 528-731ms, nên mức thiệt hại phụ thuộc hoàn toàn vào độ lệch đồng hồ
        // lúc đó — thứ ta không kiểm soát được, nhưng ĐO được.
        //
        // Bỏ điều kiện `dayMsSetup <= 2000` (2026-08-20): ngày dài cũng cần mẫu
        // này, nếu không thì NGÀY 0 của trận dài vẫn chạy mù bằng `endsAt` và
        // dính đúng m-3640 — mọi ngày sau mới được hiệu chỉnh từ bản nộp đầu
        // tiên. Điều kiện `r <= dayMsSetup` bên dưới vẫn gác: mẫu vô lý thì bỏ.
        if (dayMsSetup > 0 && ar.status >= 200 && ar.status < 300) {
            const json::Value& src = unwrap(ar.body, "response_ms");
            if (src["response_ms"].isNumber() && src["day"].isNumber()) {
                long long r = src["response_ms"].asInt(-1);
                int d = static_cast<int>(src["day"].asInt(-1));
                if (r >= 0 && r <= dayMsSetup && d >= 0) {
                    // Cùng phép hiệu chỉnh như trong vòng lặp ngày: mốc gửi lấy
                    // SAU khoản ngủ pollMs, và bù nửa khứ hồi cho độ trễ mạng.
                    // Xem chú thích đầy đủ ở đó (bug m-3680).
                    const long long khuHoi = std::max<long long>(0, ar.recvAtMs - ar.sentAtMs);
                    const long long motChieu = khuHoi / 2;
                    calibDayStartMs = (ar.sentAtMs + motChieu) - r;
                    calibDay = d;
                    if (motChieu > worstOneWayMs) worstOneWayMs = motChieu;
                }
            }
        }
        if (ar.status != 425) break;
    }

    // 2b. Chờ bắt đầu — endpoint riêng của tài liệu API ("Chờ bắt đầu", GET
    // /start, trả 425 nếu chưa tới giờ). Không bắt buộc cho tính đúng (vòng lặp
    // /state bên dưới cũng tự chờ được), nhưng gọi đúng theo tài liệu để khớp
    // hành vi BTC mong đợi và có log riêng cho mốc "trận đã mở".
    //
    // ĐÃ THỬ VÀ HOÀN TÁC (2026-08-16): bỏ hẳn lượt gọi này ở trận ngày ngắn để
    // thu hồi ~317ms cho ngày 0 (mỗi lượt gọi chiếm trọn một khe >= pollMs, và
    // đo được ngày 0 chỉ có ~400ms dùng được trong khi ngày 1-9 có 713-898ms).
    // Lý lẽ vững, con số đúng, nhưng ĐO TRÊN TRẬN THẬT thì HỎNG: 3 trận trước
    // khi bỏ cho 317/320/320 điểm tiêu chí #2 và 1012-1060 phần; 3 trận sau khi
    // bỏ cho 268/320/193 và 354-754 phần. Lý do: lượt gọi này neo nhịp của toàn
    // bộ vòng lặp ngày phía sau, bỏ nó đi làm lệch pha cả trận chứ không chỉ
    // ngày 0. Giữ nguyên.
    while (true) {
        auto rstart = http.get("/start");
        logger.log("start_poll", json::Value(json::Object{{"status", json::Value(rstart.status)}}));
        if (rstart.status != 425) break;
    }

    // 3. Vòng lặp ngày.
    std::vector<bool> submitted(bot.setup.daySteps.size(), false);
    int lastDay = static_cast<int>(bot.setup.daySteps.size()) - 1;
    long long idleLoops = 0;

    // ---- Hiệu chỉnh đồng hồ theo phản hồi SERVER ----
    //
    // VẤN ĐỀ: `endsAt` là mốc GIÂY của server, còn ta so bằng đồng hồ mili-giây
    // của máy mình. Đo trên 3 trận thật CÙNG CẤU HÌNH (daySeconds=1, 200
    // bước/ngày, 8 xe, 32 quán, 4 đội) cho thấy bot luôn TIN mình còn nhiều thời
    // gian hơn thực tế 668-1158ms, và chính mức sai lệch đó quyết định thắng
    // thua:
    //   m-2845 tin còn 893ms (thực 225ms) -> nộp bản 2 lúc +396ms -> KỊP
    //          -> hạng 1, 1010 phần, 1 lần bị từ chối
    //   m-2839 tin còn 1281ms (thực 188ms) -> nộp bản 2 lúc +729ms -> TRƯỢT
    //          -> hạng 4, 304 phần, 10 lần bị từ chối
    //   m-2846 tin còn 1371ms (thực 213ms) -> nộp bản 2 lúc +813ms -> TRƯỢT
    //          -> hạng 4, 648 phần, 10 lần bị từ chối
    // Tệ hơn: nộp trượt làm bot bận tới quá nửa ngày sau, nên nó thăm dò ngày
    // kế tiếp còn muộn hơn nữa -> VÒNG PHẢN HỒI DƯƠNG, càng ngày càng lệch
    // (m-2839: 605->763ms; m-2846: 581->787ms), trong khi nhánh tốt tự kéo về
    // ổn định (m-2845: 571->225ms). Cùng một bot, cùng cấu hình, kết quả 304
    // hay 1010 phần chỉ do rơi vào nhánh nào.
    //
    // LỜI GIẢI: server đã nói sẵn sự thật trong mỗi phản hồi — `response_ms` là
    // bản nộp rơi vào mili-giây thứ mấy CỦA NGÀY, đo bằng đồng hồ SERVER nên
    // miễn nhiễm lệch đồng hồ. Từ đó suy ra mốc bắt đầu ngày theo đồng hồ LOCAL:
    //     dayStartLocal = (lúc gửi, local) - response_ms
    // Có mốc đó thì hạn chót thật = dayStartLocal + dayMs, không cần tin endsAt.
    // Vì các ngày cách đều nhau đúng dayMs, một lần hiệu chỉnh là suy ra được
    // mốc của MỌI ngày sau.
    //
    // BẬT CHO MỌI ĐỘ DÀI NGÀY (từ 2026-08-20). Bản đầu chỉ bật khi dayMs <= 2000;
    // m-3640 cho thấy ngày dài cũng hỏng đúng như vậy khi đồng hồ trôi đủ xa —
    // lý do đầy đủ ghi tại chỗ khai báo `calibrateClock` trong vòng lặp ngày.
    //
    // LƯU Ý phân biệt hai thứ TỪNG dùng chung một biến, nay tách hẳn:
    //   - NGUỒN hạn chót  -> luôn ưu tiên mốc hiệu chỉnh (khối này)
    //   - ĐỘ LỚN của lề   -> vẫn theo độ dài ngày; ngày >= 3s giữ nguyên 1200ms
    //     ở nhánh CHƯA có mẫu hiệu chỉnh (xem coldMargin).
    // (calibDayStartMs / calibDay / worstOneWayMs khai báo ở trên, ngay trước
    //  lượt nộp /assignment — xem giải thích ở đó.)

    // Mốc (đồng hồ local) dự đoán cho ngày CHƯA nộp kế tiếp; -1 = chưa biết.
    // Dùng để NGỦ đúng tới ranh giới ngày thay vì thăm dò mù — xem chú thích
    // tại chỗ dùng ở đầu vòng lặp.
    long long nextDayStartMs = -1;
    while (true) {
        // NGỦ TỚI SÁT RANH GIỚI NGÀY thay vì thăm dò mù theo nhịp cố định.
        //
        // Thể lệ bắt buộc giãn cách >= 200ms giữa hai lượt gọi (nhanh hơn bị
        // HTTP 429), nên KHÔNG thể hỏi dày hơn để phát hiện ngày mới sớm hơn.
        // Nhưng sau khi đã hiệu chỉnh đồng hồ (xem khối trên), bot BIẾT ngày kế
        // tiếp bắt đầu lúc nào theo đồng hồ của chính nó — nên chỉ cần ngủ đúng
        // tới đó rồi hỏi MỘT lượt. Vừa giảm độ trễ phát hiện, vừa giảm số lượt
        // gọi, và không hề chạm tới giới hạn 200ms.
        //
        // VÌ SAO CẦN: đo trên 2 trận sau khi sửa lệch đồng hồ (m-2847/m-2848),
        // độ trễ phát hiện ngày mới phần lớn đã tốt (~75-145ms) nhưng vẫn vọt
        // lên 234-340-460-613ms ở vài ngày — đúng biên độ một nhịp thăm dò
        // 250ms rơi lệch pha. Hai ngày bị vọt đó ở m-2848 (ngày 8: 340ms, ngày
        // 0: 613ms) là hai ngày DUY NHẤT hụt loại (27/32 và 31/32), làm mất 6
        // điểm tiêu chí #2 và tụt từ hạng 1 xuống hạng 3 dù TỔNG PHẦN cao nhất
        // bảng (906 so với 872 của đội nhất).
        //
        // Ngủ tới `mốc + 50ms` chứ không phải đúng mốc: nếu dự đoán lệch sớm
        // vài chục ms thì lượt hỏi sẽ nhận lại ngày CŨ, và vì giãn cách tối
        // thiểu 200ms nên phải đợi thêm 200ms nữa — đắt hơn nhiều so với 50ms
        // đệm này.
        if (nextDayStartMs > 0) {
            long long waitMs = nextDayStartMs + 50 - nowMs();
            // TRẦN NGỦ PHẢI THEO ĐỘ DÀI NGÀY, không phải hằng số 60000ms.
            //
            // 60 giây trên trận daySeconds=1 là SÁU MƯƠI NGÀY thi đấu — cận trên
            // đó không bảo vệ được gì. Nếu mốc hiệu chỉnh có lúc nào sai (mẫu
            // response_ms lạ, server đổi nhịp), bot có thể ngủ xuyên qua cả trận
            // mà không có gì chặn. Một ngày là trần đúng: quá một ngày nghĩa là
            // dự đoán đã sai, và lúc đó thăm dò mù còn hơn ngủ tiếp.
            const long long tranNgu =
                bot.setup.daySeconds.empty()
                    ? 60000
                    : std::max<long long>(1000, bot.setup.daySeconds[0] * 1000LL);
            if (waitMs > 0 && waitMs < tranNgu)
                std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
            nextDayStartMs = -1;
        }
        auto rs = http.get("/state");
        if (rs.status == 200 && rs.body.isObject()) {
            auto state = hexwire::parseDayState(unwrap(rs.body, "agents"));
            if (state && state->day >= 0 && state->day < static_cast<int>(submitted.size()) &&
                !submitted[state->day]) {
                logger.log("input_day_state", rs.body);
                // LỀ AN TOÀN 1200ms (trước là 500ms). Bug thật, thua một trận
                // (BTC, 2026-08-04, m-1486): với lề 500ms, các bản nộp cải
                // thiện về đích ở 4806-4959ms trên ngân sách 5000ms — tức chỉ
                // còn 41-194ms lề. Hai ngày bị TRƯỢT QUA RANH GIỚI NGÀY: bản
                // nộp rơi sang cửa sổ ngày KẾ TIẾP (log server ghi
                // response_ms = 1 và 4, tức vừa sang ngày mới được 1-4ms), rồi
                // bị kiểm với VỊ TRÍ XE CỦA NGÀY MỚI nên dĩ nhiên không kề ->
                // E_NOT_ADJACENT. Hai ngày đó mất bản cải thiện, phải dùng bản
                // nộp sớm (chỉ tính trong ~200ms) -> mất 9 điểm tiêu chí #2 và
                // tụt xuống hạng bét dù TỔNG PHẦN vẫn hạng 3.
                //
                // Lề 500ms không đủ vì nó phải gánh: mã hoá payload + ghi file
                // body + gọi curl (~113-137ms đo thật, nhưng có lúc lâu hơn) +
                // CHÊNH LỆCH ĐỒNG HỒ giữa máy mình và server (endsAt là mốc
                // giây của server, ta so bằng đồng hồ local — không có gì bảo
                // đảm hai đồng hồ khớp nhau tới từng trăm mili-giây).
                // Đổi 700ms lấy chắc chắn là rất hời: bot vốn đã đạt 98-100%
                // trần điểm, thêm thời gian tìm kiếm gần như không tăng điểm,
                // còn trượt một ngày thì mất cả bản kế hoạch tốt.
                // LỀ PHẢI TỈ LỆ VỚI ĐỘ DÀI NGÀY, không cố định 1200ms. Bug thật
                // (BTC, 2026-08-06): với daySeconds=1 thì `1000 - 1200` âm nên
                // ngân sách rơi thẳng xuống sàn cứng 100ms — tức lề nuốt trọn
                // cả ngày. Đo trên 8 trận daySeconds=1: NGÀY 0 luôn chỉ thu
                // được 2-5 phần (m-1651 được 5/41 ngày 0 rồi 41/41 mọi ngày
                // sau; m-1648 được 2,2,2,1,1,2,1,1,4,2 cả trận), và 6/8 trận
                // đó thua — trong khi 16/16 trận daySeconds>=3 đều hạng 1.
                //
                // Giữ NGUYÊN 1200ms cho daySeconds >= 3 (mốc đã kiểm chứng
                // bằng m-1486: lề 500ms làm 2 ngày trượt sang cửa sổ ngày kế
                // tiếp -> E_NOT_ADJACENT -> tụt hạng bét). Chỉ nới cho ngày
                // ngắn, nơi 1200ms là bất khả thi về mặt số học.
                const long long dayMs =
                    state->day < static_cast<int>(bot.setup.daySeconds.size())
                        ? static_cast<long long>(bot.setup.daySeconds[state->day]) * 1000
                        : 5000;
                const long long margin = std::clamp<long long>(dayMs / 2, 400, 1200);

                // Hiệu chỉnh đồng hồ: BẬT CHO MỌI ĐỘ DÀI NGÀY.
                //
                // Trước 2026-08-20 khối này bị khoá bằng `dayMs <= 2000`, với lý
                // lẽ "ngày dài thì sai lệch vài trăm ms chỉ là vài phần trăm ngân
                // sách, lề 1200ms đã thừa sức che". Lý lẽ đó SAI hai chỗ:
                //   (a) Coi sai số là TỈ LỆ. Vượt ranh giới ngày là hỏng NHỊ
                //       PHÂN — muộn 1ms cũng mất trọn bản nộp, ngày dài hay ngắn
                //       không làm dịu điều đó.
                //   (b) Biến một QUAN SÁT thành một BẢO ĐẢM. "Vài trăm ms" là độ
                //       lệch đồng hồ đo được lúc đó (12-18/08: 0-1476ms). Nhưng
                //       độ lệch là tính chất của CÁI MÁY, không phải của giao
                //       thức, và không có gì chặn trên nó.
                //
                // BUG THẬT, mất trắng một trận (m-3640, 2026-08-20, daySeconds=5):
                // máy chạy Local CMOS Clock chưa từng đồng bộ NTP, đo bằng w32tm
                // thì chậm 2,70s; cộng phần `endsAt` bị cắt cụt xuống giây tròn
                // (-0,74s) thành bot tin thừa 1,96s > lề 1200ms. Hậu quả: 10/10
                // ngày bản cải thiện nộp muộn 254-502ms, rơi sang cửa sổ ngày kế
                // tiếp, bị kiểm với vị trí xe của ngày MỚI -> E_NOT_ADJACENT /
                // E_STEP_OVERFLOW -> 8/20 bản bị loại. Server giữ lại bản nhanh
                // 200ms, mà bản 200ms trên bản đồ đó lập được 0 phần: 6/10 ngày
                // trắng tay, tiêu chí #2 được 116 so với đối thủ 234, hạng 4.
                // Phát lại đúng trạng thái đó với ngân sách thật cho 298 phần so
                // với 89 phần — planner không hề sai, nó chỉ không được nộp.
                //
                // ĐÂY LÀ LẦN THỨ HAI cùng một bug: m-1486 (06/08) cũng trượt 2
                // ngày -> E_NOT_ADJACENT -> hạng bét, và khi đó chữa bằng cách
                // nới lề 500 -> 1200ms. Nới lề là kê cao chân giường; hiệu chỉnh
                // đồng hồ mới là chống lụt (xem giải thích ở deadlineLocalMs).
                //
                // Bằng chứng cơ chế này đúng: 19/08 đồng hồ lệch 1,9-2,7s, nhóm
                // daySeconds=1 (đã bật) thắng 5/5 và KỊCH TRẦN 320/320 cả 5 trận,
                // 0 bản bị loại; nhóm daySeconds=5 (còn khoá) mất m-3640.
                //
                // GIỮ NGUYÊN lề lạnh 1200ms cho ngày dài — xem coldMargin bên
                // dưới. Chỉ đổi NGUỒN hạn chót, không đụng tới cái phao.
                const bool calibrateClock = true;

                // Hạn chót ngày theo đồng hồ LOCAL. Khi đã hiệu chỉnh được, suy
                // ra mốc của ngày HIỆN TẠI từ mốc ngày đã đo (các ngày cách đều
                // đúng dayMs) — nên chỉ cần một mẫu là mọi ngày sau đều đúng.
                auto deadlineLocalMs = [&]() -> long long {
                    if (calibrateClock && calibDayStartMs >= 0)
                        return calibDayStartMs +
                               static_cast<long long>(state->day - calibDay + 1) * dayMs;
                    return state->endsAt > 0 ? state->endsAt * 1000 : nowMs() + config.budgetMs + margin;
                };
                // Lề khi đã có hạn chót ĐÁNG TIN: chỉ cần che độ trễ một chiều
                // (đo thật 5-50ms) cộng dự phòng, thay vì 500ms vốn được đặt để
                // bù cho một hạn chót KHÔNG đáng tin. Chặn trên bằng đúng lề cũ
                // nên không bao giờ mạo hiểm hơn hành vi hiện tại.
                const long long calibMargin =
                    std::clamp<long long>(worstOneWayMs * 2 + 150, 200, margin);
                // Lề khi CHƯA hiệu chỉnh được (ngày 0 của trận ngày ngắn):
                // `dayMs/2` là công thức quá thô ở đây — trên ngày 1000ms nó cho
                // 500ms, mà thời gian THỰC SỰ còn lại lúc nhận trạng thái ngày 0
                // đo được chỉ 311ms. Lề LỚN HƠN CẢ thời gian còn lại nên ngân
                // sách rơi thẳng xuống sàn 100ms, và với 100ms planner chỉ kịp
                // lập tuyến cho 3/8 xe (m-2850 ngày 0: số bước mỗi xe =
                // [14,34,0,0,0,2,0,0] -> 7 phần, 7 loại; trong khi 3 trận cùng
                // cấu hình có budget 463-847ms đều cho đủ 8 xe chạy và 31-32
                // loại). Chính một biến này giải thích toàn bộ dao động
                // 295-320 điểm tiêu chí #2 giữa các trận cùng cấu hình.
                //
                // Đây LÀ CÙNG MỘT LOẠI LỖI đã sửa một lần trước đây (lề 1200ms
                // cố định làm ngân sách sập sàn ở daySeconds=1), chỉ là lần này
                // do `dayMs/2` gây ra. Sửa tận gốc: lề phải phản ánh ĐỘ TRỄ MẠNG
                // thật (đo được 5-50ms một chiều, 78-312ms khứ hồi), không phải
                // một tỉ lệ của độ dài ngày. 250ms che trọn khứ hồi tệ nhất đã
                // thấy, vẫn để lại ~270ms cho planner ở ca xấu nhất đo được.
                //
                // KHÔNG áp cho ngày dài: giữ nguyên lề cũ cho trận daySeconds >= 3,
                // nơi 1200ms đã được kiểm chứng bằng bug thật m-1486 và chiếm chưa
                // tới 1/4 ngày nên không bao giờ nuốt hết ngân sách.
                //
                // ĐIỀU KIỆN NÀY GẮN VÀO ĐỘ DÀI NGÀY, KHÔNG GẮN VÀO `calibrateClock`.
                // Trước 2026-08-20 hai thứ dùng chung một biến, nên khi mở hiệu
                // chỉnh đồng hồ cho ngày dài thì lề lạnh cũng tụt 1200 -> 250ms
                // kèm theo — một thay đổi KHÁC HẲN, không có bằng chứng, và đúng
                // vào nhánh nguy hiểm nhất (chưa có mẫu hiệu chỉnh thì hạn chót
                // vẫn là `endsAt` không đáng tin). Tách ra để mỗi việc một điều
                // kiện: đổi NGUỒN hạn chót là một chuyện, thu hẹp LỀ là chuyện
                // khác và chỉ được làm khi hạn chót đã đáng tin (useMargin bên
                // dưới đã lo đúng như vậy).
                const long long coldMargin =
                    dayMs <= 2000 ? std::min<long long>(margin, 250) : margin;
                const long long useMargin =
                    (calibrateClock && calibDayStartMs >= 0) ? calibMargin : coldMargin;

                long long leftMs = deadlineLocalMs() - nowMs() - useMargin;
                if (state->endsAt <= 0 && !(calibrateClock && calibDayStartMs >= 0))
                    leftMs = config.budgetMs;
                int budget = static_cast<int>(
                    std::min<long long>(config.budgetMs, std::max<long long>(100, leftMs)));

                // Nộp kiểu "anytime" (HEXUDON_BOT_SPEC.md §8.1; thể lệ mục 10:
                // "câu trả lời hợp lệ CUỐI CÙNG được áp dụng"): nộp ngay một kế
                // hoạch AN TOÀN với ngân sách nhỏ trước, để nếu quá trình sau
                // đó bị treo/crash/mất mạng thì ngày này vẫn có gì đó đã nộp —
                // không phải chờ tính xong hết mới nộp lần đầu tiên. Sau đó
                // tính tiếp bằng phần ngân sách còn lại và nộp bản cải thiện —
                // server tự lấy bản cuối, không cần huỷ bản đầu.
                auto submitOnce = [&](const json::Value& payload) {
                    logger.log("output_day_actions", payload);
                    auto pr = http.post("/actions", payload);
                    bool ok = pr.status >= 200 && pr.status < 300 && !looksRejected(pr.body);
                    logger.log(ok ? "action_accepted" : "action_rejected",
                               json::Value(json::Object{{"status", json::Value(pr.status)},
                                                        {"body", pr.body}}));
                    // Hiệu chỉnh đồng hồ (chỉ ngày ngắn — xem khối giải thích ở
                    // đầu vòng lặp ngày). CHỈ lấy mẫu từ bản nộp ĐƯỢC CHẤP NHẬN:
                    // bản bị từ chối vì nộp muộn mang response_ms của NGÀY KHÁC,
                    // dùng nó sẽ làm hỏng luôn phép hiệu chỉnh.
                    if (calibrateClock && ok) {
                        const json::Value& src = unwrap(pr.body, "response_ms");
                        if (src["response_ms"].isNumber()) {
                            long long r = src["response_ms"].asInt(-1);
                            if (r >= 0 && r <= dayMs) {
                                // BUG THẬT, mất 52 điểm (m-3680, hạng 4 dù 0 xe
                                // cạn xăng và 0 bản bị từ chối).
                                //
                                // Công thức cũ `calibDayStartMs = sentAt - r`
                                // sai HAI chỗ, cùng một chiều:
                                //  (a) `sentAt` lấy TRƯỚC khi gọi post(), mà
                                //      post() còn ngủ tới pollMs=250ms bên trong
                                //      trước khi gói tin thật sự đi;
                                //  (b) bỏ qua độ trễ mạng một chiều.
                                // Cả hai đẩy mốc bắt đầu ngày SỚM hơn sự thật,
                                // nên bot tin mọi ngày kết thúc sớm — cắt ngắn
                                // giờ tính, bỏ bản nộp cải thiện, và (từ khi có
                                // chốt chặn bỏ ngày) BỎ NHẦM cả ngày còn nhiều
                                // giờ. Đo thật m-3680: bot tin ngày 7 còn 169ms
                                // trong khi thật ra còn 658ms -> bỏ oan ngày 7
                                // và 8, mất trắng hai ngày.
                                //
                                // Và `oneWay` cũ TỰ QUY CHIẾU:
                                //   (sentAt - r + r) - sentAt == 0, luôn luôn.
                                // Nên `worstOneWayMs` chưa bao giờ khác 0, và
                                // mọi lề suy từ nó thành hằng số câm.
                                //
                                // Nay: mốc gửi lấy NGAY TRƯỚC curl (sau khi đã
                                // ngủ đủ pollMs), và độ trễ một chiều ước lượng
                                // bằng NỬA khứ hồi đo được.
                                const long long khuHoi =
                                    std::max<long long>(0, pr.recvAtMs - pr.sentAtMs);
                                const long long motChieu = khuHoi / 2;
                                calibDayStartMs = (pr.sentAtMs + motChieu) - r;
                                calibDay = state->day;
                                if (motChieu > worstOneWayMs) worstOneWayMs = motChieu;
                            }
                        }
                    }
                    return ok;
                };

                // Đặt mốc dự đoán cho ngày kế tiếp (dùng để ngủ đúng tới ranh
                // giới ngày ở đầu vòng lặp). Chỉ đặt khi ĐÃ hiệu chỉnh được —
                // không có mẫu thì để -1 và vòng lặp quay về thăm dò như cũ.
                auto setNextDayStart = [&]() {
                    if (!calibrateClock || calibDayStartMs < 0) {
                        nextDayStartMs = -1;
                        return;
                    }
                    nextDayStartMs =
                        calibDayStartMs + static_cast<long long>(state->day - calibDay + 1) * dayMs;
                };

                // ĐÃ THỬ VÀ HOÀN TÁC (2026-08-20): chốt chặn "không đủ giờ để
                // giao bản nộp thì BỎ HẲN ngày này, giữ pha".
                //
                // Lý lẽ vẫn đúng và tôi giữ nguyên nhận định đó: nộp muộn tệ hơn
                // không nộp — bỏ một ngày mất tối đa 32 điểm, còn nộp muộn làm
                // lệch pha cả trận (m-3677 mất 5 ngày, 188 điểm).
                //
                // NHƯNG bản cài đặt HỎNG, vì nó đọc `deadlineLocalMs()` — mà mốc
                // đó lúc ấy đang sai sẵn: `calibDayStartMs` tính bằng `sentAt - r`
                // với `sentAt` lấy TRƯỚC khoản ngủ pollMs, nên sớm hơn sự thật
                // 250-490ms. Chốt chặn vì thế khuếch đại cái sai thành mất ngày:
                //   m-3680: bỏ ngày 7 khi bot tin còn 169ms, THẬT RA còn 658ms;
                //           bỏ tiếp ngày 8 -> mất trắng 2 ngày, 52 điểm, trong
                //           một trận có 0 xe cạn xăng và 0 bản bị từ chối.
                //   m-3682: chỉ kịp bắt ngày 8, không cứu được gì.
                // Hồ sơ: chưa cứu được trận nào, đã làm mất một trận.
                //
                // Bài học: một chốt chặn chỉ đáng tin bằng SỐ ĐO mà nó dựa vào.
                // Công thức hiệu chỉnh nay đã sửa (bù khoản ngủ pollMs + nửa khứ
                // hồi), nhưng chốt chặn này KHÔNG được đưa lại cho tới khi có bàn
                // thử chạy được vòng lặp ngày ngoại tuyến — hiện chưa có gì kiểm
                // được nó ngoài trận thật, mỗi trận một mẫu, môi trường nhiễu
                // mạnh (độ trễ một chiều đo được dao động 5-215ms).
                // Bản nộp AN TOÀN: 200ms là đủ, KHÔNG chia thêm cho 6. Chia 6
                // là lỗi thứ hai của chuỗi trên: khi ngân sách đã tụt xuống
                // 100ms thì 100/6 = 16 -> lập kế hoạch bằng 20 MILI GIÂY. Đo
                // trên fixture dựng từ chính các trận đó, chỉ nâng 20ms lên
                // 150-200ms đã cho gấp 2,7-12,8 lần số phần (m-1648 63->282,
                // m-1646 12->154, m-1643 36->97) và bão hoà ngay ở 200ms.
                // Với ngân sách lớn (>=1200ms) `min(200, budget/6)` vốn đã
                // bằng 200, nên đổi thành `min(budget, 200)` KHÔNG làm đổi
                // hành vi ở daySeconds >= 3 — chỉ cứu ngày ngắn.
                //
                // ĐÃ THỬ VÀ HOÀN TÁC (2026-08-16): nới trần này lên 300ms cho
                // ngày chưa hiệu chỉnh (ngày 0), kèm bỏ lượt gọi /start để lấy
                // thêm ~317ms. Lý lẽ đo được và nghe rất vững: ở 200ms chỉ 5/8
                // hạt giống phủ đủ 32 loại, ở 280ms thì 8/8. Nhưng ĐO TRÊN TRẬN
                // THẬT thì HỎNG NẶNG — 3 trận trước khi sửa cho 317/320/320
                // điểm tiêu chí #2 (1012-1060 phần), 3 trận sau khi sửa cho
                // 268/320/193 (354-754 phần), tệ nhất là m-2872 chỉ nộp được
                // 11 lần và tụt hẳn lại sau server.
                //
                // Bài học: hai thay đổi đó dịch chuyển nhịp của TOÀN BỘ vòng
                // lặp ngày, không chỉ ngày 0 — mà nhịp đó là thứ đang giữ cho
                // 9 ngày còn lại chạy tốt. Đổi một khoản lợi nhỏ, chắc chắn ở
                // ngày 0 (thỉnh thoảng 29 thay vì 32 loại) lấy rủi ro làm lệch
                // nhịp cả trận là lỗ nặng. Giữ 200ms.
                // ĐÃ THỬ VÀ HOÀN TÁC (2026-08-20, m-3635): ở ngày 0 đã có kế
                // hoạch lập trước thì cắt ngân sách này xuống 20ms "để nộp sớm,
                // lấy thêm lề an toàn". Lý lẽ nghe vững — chạy tiếp 200ms lên
                // trên bản lập trước đo được ĐÚNG +0 phần / +0 loại (17 bản đồ ×
                // 3 hạt giống), và ở 20ms nghiệm nạp ra y hệt. Nhưng ĐO TRÊN
                // TRẬN THẬT thì KHÔNG ĐỔI GÌ, thậm chí nộp muộn hơn:
                //   m-3634 (200ms): tính 182ms -> server nhận lúc 765/1000ms
                //   m-3635 ( 20ms): tính  22ms -> server nhận lúc 808/1000ms
                //
                // LÝ DO: `HttpClient` tự chặn tối thiểu pollMs=250ms giữa hai
                // lượt gọi. Vừa lấy trạng thái xong là PHẢI chờ đủ 250ms mới
                // được POST. Nên mọi mili-giây lập kế hoạch dưới ~250ms đều
                // MIỄN PHÍ — nó chạy chồng lên quãng chờ bắt buộc. Cắt xuống
                // 20ms chỉ đổi 182ms tính toán lấy 228ms nằm ngủ.
                //
                // Hệ quả rộng hơn, đáng nhớ: nhịp mỗi ngày là
                //   trạng thái -> +250ms -> nộp #1 -> +250ms -> nộp #2.
                // Ngày 0 nhận trạng thái ở ~520ms (ba lượt gọi HTTP nối tiếp)
                // nên nộp #1 rơi vào ~770ms và nộp #2 sẽ là ~1020ms > hạn.
                // NGÀY 0 CHỈ ĐƯỢC MỘT BẢN NỘP LÀ DO CẤU TRÚC CỦA HTTP, không do
                // thiếu tối ưu — đừng đi tìm cách nhét bản nộp thứ hai vào đó.
                //
                // GIỚI HẠN NÀY CHỈ THUỘC VỀ HTTP, đã kiểm: 15/15 trận ngày 1 giây
                // chạy HTTP đều đúng 1 bản ở ngày 0, nhưng m-4068 chạy WS được 2
                // bản (gửi ở +197ms). Vì WS không có nhịp `pollMs` nào để chờ.
                // Đừng đem câu trên áp cho `runLiveWs`.
                // Lề an toàn ~200ms cũng là hằng số của giao thức; muốn nới thì
                // chỗ duy nhất còn lại là hạ pollMs 250 -> 200 (sàn thể lệ), và
                // đó là thay đổi NHỊP TOÀN TRẬN nên phải đo riêng, rất thận
                // trọng (xem hai lần hỏng ở chú thích ngay trên).
                const bool dungMocNgay0 = coMocNgay0 && state->day == 0;
                int quickBudget = std::min(200, budget);
                auto quickStart = std::chrono::steady_clock::now();
                // Nghiệm bắc cầu giữa hai bản nộp trong CÙNG một ngày: bản hai
                // chạy TIẾP từ bản một thay vì lập lại từ đầu. LNS là thuật toán
                // anytime — lập lại từ đầu là vứt đi phần việc đã trả tiền.
                hexplanner::DayIncumbent mocNgay;
                // NGÀY 0 khởi động từ kế hoạch đã lập sẵn TRƯỚC TRẬN thay vì lập
                // lại từ đầu trong ~260ms (xem Bot::precomputeDay0). Không nới
                // một mili-giây nào của ngân sách ngày — chỉ đổi ĐIỂM XUẤT PHÁT.
                // Nếu server bác đội hình và trả về loại xe khác, `applyDayState`
                // đồng bộ lại loại xe rồi `routeValidForAgent` trong khối warm
                // start loại thẳng nghiệm không còn hợp lệ, nên đường lui vẫn là
                // hành vi cũ chứ không phải kế hoạch sai.
                const hexplanner::DayIncumbent* khoiDauNgay =
                    dungMocNgay0 ? &mocNgay0 : nullptr;
                auto [quickPayload, quickPlan] =
                    bot.planDay(*state, std::max(20, quickBudget), khoiDauNgay, &mocNgay);
                // Để trận thật TỰ NÓI warm start có được nhận không, thay vì phải
                // suy từ số phần. Nếu nghiệm lập trước bị `routeValidForAgent`
                // loại (server bác đội hình, trạng thái lệch dự đoán) thì
                // `pieces` ở đây rơi về mức cũ ~50 thay vì ~120 — nhìn một dòng
                // log là biết, không phải dựng lại cả trận để đoán.
                if (khoiDauNgay)
                    logger.log("warm_day0",
                               json::Value(json::Object{
                                   {"pieces", json::Value(quickPlan.plannedPieces)},
                                   {"daily_brands", json::Value(quickPlan.plannedDailyBrands)},
                                   {"valid", json::Value(quickPlan.valid)}}));
                bool quickOk = submitOnce(quickPayload);
                if (!quickOk) {
                    auto fallback = hexwire::allWaitPlan(
                        state->agents.size(), bot.setup.daySteps[state->day]);
                    auto fr = http.post("/actions", fallback);
                    logger.log("fallback_result",
                               json::Value(json::Object{{"status", json::Value(fr.status)},
                                                        {"body", fr.body}}));
                }

                auto quickElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock::now() - quickStart)
                                          .count();
                int realBudget = static_cast<int>(
                    std::max<long long>(0, budget - quickElapsedMs));
                hexplanner::DayPlan plan = quickPlan;
                // KHÔNG nộp bản cải thiện ở ngày 0 khi đã dùng kế hoạch lập trước.
                // Bản lập trước đã tiêu 3000ms; chạy thêm ~400ms nữa lên trên nó
                // đo được +0 phần / +0 loại (17 bản đồ × 3 hạt giống). Lượt nộp
                // thêm thì KHÔNG miễn phí — nó chiếm trọn một khe >= pollMs=250,
                // đẩy muộn lượt thăm dò trạng thái ngày 1. Chính kiểu dịch nhịp
                // này đã làm hỏng hai bản sửa ngày 0 trước đây (xem chú thích ở
                // quickBudget). Lợi bằng 0 thì không có lý do nhận rủi ro.
                if (realBudget > 50 && !dungMocNgay0) {
                    auto [payload, finalPlan] = bot.planDay(*state, realBudget, &mocNgay);
                    // CHỐT CHẶN THỨ HAI: kiểm lại đồng hồ NGAY TRƯỚC KHI GỬI.
                    // Nộp muộn còn TỆ HƠN không nộp: bản nộp trượt sang cửa sổ
                    // ngày kế tiếp sẽ bị kiểm với vị trí xe của ngày mới rồi bị
                    // từ chối (m-1486), trong khi bản nộp sớm đã nằm sẵn ở
                    // server vẫn còn hiệu lực. Nếu không kịp thì giữ nguyên bản
                    // sớm, đừng mạo hiểm.
                    // Sau bản nộp nhanh ta ĐÃ có mẫu hiệu chỉnh (nếu là ngày
                    // ngắn), nên hạn chót ở đây đáng tin hơn hẳn lúc đầu ngày —
                    // đúng chỗ m-2839/m-2846 nộp muộn rồi trượt sang ngày sau.
                    long long remainMs = (calibrateClock && calibDayStartMs >= 0)
                                             ? deadlineLocalMs() - nowMs()
                                             : (state->endsAt > 0 ? state->endsAt * 1000 - nowMs()
                                                                  : 100000);
                    // Ngưỡng cũ 400ms giữ nguyên cho ngày dài. Ngày ngắn dùng
                    // đúng độ trễ ĐO ĐƯỢC thay vì hằng số — 400ms trên ngày
                    // 1000ms là quá thô, nó vừa bỏ lỡ cơ hội nộp còn kịp, vừa
                    // không chặn nổi ca nộp muộn thật.
                    const long long lateGuard =
                        (calibrateClock && calibDayStartMs >= 0) ? calibMargin : 400;
                    if (remainMs < lateGuard) {
                        logger.log("skip_improved_submit",
                                   json::Value(json::Object{
                                       {"remain_ms", json::Value(remainMs)},
                                       {"note", json::Value("khong du gio, giu ban nop som")}}));
                        submitted[state->day] = true;
                        bot.commitDay(plan);
                        setNextDayStart();
                        if (state->day >= lastDay) break;
                        continue;
                    }
                    // CHỈ NỘP BẢN CẢI THIỆN KHI NÓ THẬT SỰ TỐT HƠN.
                    //
                    // BUG THẬT, mất trắng gần một ngày thi đấu (m-2881 ngày 5).
                    // Bản nhanh đi 96,102,113,102,109,33,11,104 bước; bản "cải
                    // thiện" ngay sau đó đi 0,0,0,0,0,26,0,0 — tức gần như ĐỨNG
                    // YÊN CẢ ĐỘI. Server lấy bản nộp CUỐI (thể lệ mục 10) nên
                    // bản dở ghi đè lên bản tốt: 3 phần thay vì ~100. Cùng hiện
                    // tượng nhẹ hơn ở ngày 3 và 4 cùng trận (105->47, 108->81
                    // bước), và đây chính là thứ giải thích vì sao cùng cấu hình
                    // mà trận được 320 điểm tiêu chí #2, trận chỉ 290-295.
                    //
                    // Gốc lỗi: client mặc định "tính lâu hơn thì tốt hơn" và nộp
                    // vô điều kiện. Nhưng khi hạn chót cắt ngang, planner trả về
                    // kế hoạch DỞ DANG — hợp lệ nhưng tệ hơn hẳn bản trước.
                    //
                    // So đúng thứ tự tiêu chí thể lệ mục 9 (#1 loại mới cả trận
                    // -> #2 loại trong ngày -> #3 tổng phần). Hai bản được tính
                    // trên CÙNG một trạng thái ngày nên so trực tiếp là hợp lệ.
                    // Không đụng planner: các trường này planner vốn đã trả về.
                    auto rank = [](const hexplanner::DayPlan& p) {
                        return std::make_tuple(p.valid ? 1 : 0, p.plannedNewMatchBrands,
                                               p.plannedDailyBrands, p.plannedPieces);
                    };
                    // Chặn CẢ HAI: bản tệ hơn, VÀ bản y hệt bản đã nộp.
                    //
                    // Bug thật, thua m-4064 (2026-08-24): 5/10 ngày bản cải thiện
                    // trùng TỪNG BYTE với bản nhanh mà vẫn được gửi. Gửi lại một
                    // bản không đổi gì thì tiêu chí #1/#2/#3 y nguyên, chỉ có tiêu
                    // chí #4 (tổng thời gian phản hồi, tính theo bản nộp CUỐI mỗi
                    // ngày) là xấu đi: `response_ms` ngày đó nhảy từ ~0,4s lên
                    // ~12,5s. Trận đó hoà tuyệt đối cả loại lẫn phần, thua đúng
                    // 4590ms — mà bỏ 5 bản trùng kia tiết kiệm 62549ms.
                    //
                    // Bằng chứng tiêu chí #4 có thật: 4/4 trận trong toàn bộ log
                    // hoà cả loại lẫn phần đều do bên có `response_ms_total` thấp
                    // hơn thắng (m-2035, m-2171, m-3393, m-4064).
                    const bool trungBanCu = payload.dump() == quickPayload.dump();
                    if (quickOk && (rank(finalPlan) < rank(quickPlan) || trungBanCu)) {
                        logger.log(
                            "skip_worse_improved",
                            json::Value(json::Object{
                                {"quick_pieces", json::Value(quickPlan.plannedPieces)},
                                {"final_pieces", json::Value(finalPlan.plannedPieces)},
                                {"quick_daily_brands", json::Value(quickPlan.plannedDailyBrands)},
                                {"final_daily_brands", json::Value(finalPlan.plannedDailyBrands)},
                                {"note", json::Value(trungBanCu
                                                         ? "ban cai thien TRUNG HET voi ban nhanh"
                                                         : "ban cai thien TE HON, giu ban nop som")}}));
                        submitted[state->day] = true;
                        bot.commitDay(plan);
                        setNextDayStart();
                        if (state->day >= lastDay) break;
                        continue;
                    }
                    // ---- CHỐT CHẶN CUỐI: KIỂM LẠI NGAY TRƯỚC KHI GỬI ----
                    //
                    // BUG THẬT, mất 52 điểm tiêu chí #2 và ~120 phần (m-3643,
                    // 2026-08-20): bản cải thiện của ngày 3 có 5/7 xe tuần tra
                    // CẠN XĂNG giữa đường (ngày 9: 3/7), server loại cả bản với
                    // E_NO_FUEL. Bản nhanh 200ms trên bản đồ đó lại rỗng, nên
                    // ngày coi như mất. Cùng cơ chế đã làm mất 6 ngày ở m-3640,
                    // chỉ khác lý do bị loại (nộp muộn thay vì hết xăng).
                    //
                    // GỐC RỄ CHƯA TÌM RA. Đã loại trừ: validator nới tay ở giao
                    // 0 bước (mô phỏng lại từng dòng: 0 lần cho nạp), warm start
                    // (dựng lại hai bản nộp ngoại tuyến: 20/20 ngày hợp lệ),
                    // `encodeDayActions` (nó ước lượng xăng THẤP nên chỉ dè dặt
                    // hơn), đường thoát sớm bỏ qua kiểm (không có), loại xe bị
                    // lệch (server báo nhất quán cả 10 ngày).
                    //
                    // Nên chặn ở CỬA CUỐI thay vì chờ tìm ra gốc: thứ gì không
                    // vừa được kiểm thì không được gửi. Chốt này không phụ thuộc
                    // vào việc hiểu đúng nguyên nhân, và nó bắt luôn mọi nguyên
                    // nhân tương lai.
                    //
                    // Sửa TỪNG XE, không bỏ cả bản: `validatePlan` xét các agent
                    // độc lập nhau, nên xe nào hỏng thì thay bằng tuyến của BẢN
                    // NHANH (đã được server nhận nên chắc chắn hợp lệ), giữ
                    // nguyên các xe còn tốt.
                    // KIỂM `payload`, KHÔNG kiểm `finalPlan.actions`.
                    //
                    // Bản đầu của chốt chặn này kiểm `finalPlan.actions` bằng
                    // `validatePlan` — và nó ĐÃ BỎ LỌT bug thật hai lần (m-3643,
                    // m-3674): báo hợp lệ, rồi máy chủ loại với E_NO_FUEL ở đúng
                    // bước mà mô phỏng lại gói tin đã gửi cũng cạn xăng. Lý do:
                    // hai bên kiểm HAI VẬT KHÁC NHAU — `plan.actions` là dãy ô
                    // đích nội bộ, còn máy chủ đọc `payload` là dãy hướng đã qua
                    // `encodeDayActions` (tự chèn nước đi) và `encodeAgentPlan`
                    // (tự đệm Wait). Chỗ lệch nằm đâu đó giữa hai vật đó và tôi
                    // chưa dò ra; nên thôi dò, và kiểm luôn vật cuối cùng.
                    {
                        const int stepsToday = bot.setup.daySteps[state->day];
                        std::vector<int> xeHong;
                        std::string lyDo;
                        if (!hexwire::validateEncodedPlan(bot.mirror.grid, state->agents, payload,
                                                          stepsToday, bot.mirror.fuelCapacity,
                                                          &xeHong, &lyDo)) {
                            auto vaLai = finalPlan.actions;
                            int soXeThay = 0;
                            for (int ai : xeHong) {
                                if (ai < 0 || static_cast<size_t>(ai) >= vaLai.size()) continue;
                                vaLai[ai] = static_cast<size_t>(ai) < quickPlan.actions.size()
                                                ? quickPlan.actions[ai]
                                                : std::vector<hexsim::Action>{};
                                ++soXeThay;
                            }
                            auto vaPayload = hexwire::encodeDayActions(
                                bot.mirror.grid, state->agents, vaLai, stepsToday);
                            bool sachSau = false;
                            if (vaPayload)
                                sachSau = hexwire::validateEncodedPlan(
                                    bot.mirror.grid, state->agents, *vaPayload, stepsToday,
                                    bot.mirror.fuelCapacity);
                            logger.log("va_ban_cai_thien",
                                       json::Value(json::Object{
                                           {"ly_do", json::Value(lyDo)},
                                           {"so_xe_thay", json::Value(soXeThay)},
                                           {"sach_sau_khi_va", json::Value(sachSau)}}));
                            if (sachSau) {
                                payload = *vaPayload;
                                finalPlan.actions = std::move(vaLai);
                            } else {
                                // Vá xong vẫn hỏng: đừng mạo hiểm, giữ nguyên
                                // bản nhanh đã nằm ở server.
                                submitted[state->day] = true;
                                bot.commitDay(plan);
                                setNextDayStart();
                                if (state->day >= lastDay) break;
                                continue;
                            }
                        }
                    }
                    plan = finalPlan;
                    bool ok = submitOnce(payload);
                    if (!ok) {
                        // Bản cải thiện bị từ chối nhưng bản AN TOÀN đã nộp
                        // trước đó (quickOk) vẫn còn hiệu lực nếu nó hợp lệ —
                        // chỉ cần đứng yên tuyệt đối khi CẢ HAI đều hỏng.
                        if (!quickOk) {
                            auto fallback = hexwire::allWaitPlan(
                                state->agents.size(), bot.setup.daySteps[state->day]);
                            auto fr = http.post("/actions", fallback);
                            logger.log("fallback_result",
                                       json::Value(json::Object{{"status", json::Value(fr.status)},
                                                                {"body", fr.body}}));
                        } else {
                            plan = quickPlan;  // giữ lại bản đã nộp thành công để commitDay đúng
                        }
                    }
                }
                submitted[state->day] = true;
                bot.commitDay(plan);
                setNextDayStart();
                if (state->day >= lastDay) break;
            }
        }
        // KHÔNG gọi /result mỗi vòng lặp. Bug thật, mất trắng một ngày thi đấu
        // (BTC, 2026-07-29, trận m-1191): mỗi vòng lặp gọi HAI lượt HTTP
        // (/state rồi /result), mỗi lượt bị chặn tối thiểu pollMs=250ms và
        // curl --max-time cho phép treo lâu. Một lượt gọi chậm bất thường đã
        // khiến bot kẹt 6,7 GIÂY giữa lúc chốt ngày 2 và lúc nhận state ngày
        // 3 — dài hơn cả một ngày thi đấu (5s) — nên cửa sổ ngày 3 mở ra rồi
        // đóng lại lúc bot còn đang chờ. Kết quả: ngày đó không nộp được lệnh
        // nào, cả đội đứng yên, chỉ được 1 phần thay vì 26, và mất 7 điểm
        // tiêu chí #2 -> tụt từ hạng 1 xuống hạng 4 dù TỔNG SỐ PHẦN ngang
        // đội mạnh nhất (241 so với 242).
        //
        // /result chỉ có ý nghĩa khi trận đã xong, nên chỉ hỏi khi đã nộp
        // xong ngày cuối, cộng một nhịp thưa (mỗi 20 vòng) để vẫn phát hiện
        // được trường hợp BTC kết thúc trận sớm. Giảm một nửa số lượt gọi
        // mạng trong lúc đang thi đấu = giảm một nửa nguy cơ lỡ ngày.
        ++idleLoops;
        if (submitted[lastDay] || idleLoops % 20 == 0) {
            auto rr = http.get("/result");
            if (rr.status == 200 && rr.body.isObject() && rr.body.size() > 0) {
                logger.log("match_result", rr.body);
                return 0;
            }
        }
    }
    // Trận xong: cố lấy kết quả thêm vài lần.
    for (int i = 0; i < 30; ++i) {
        auto rr = http.get("/result");
        if (rr.status == 200 && rr.body.isObject() && rr.body.size() > 0) {
            logger.log("match_result", rr.body);
            break;
        }
    }
    return 0;
}

int runDryRun(Config config, Logger& logger) {
    std::ifstream in(config.dryRunFile);
    if (!in) {
        std::cerr << "Khong mo duoc file: " << config.dryRunFile << "\n";
        return 1;
    }
    Bot bot(config, logger);
    std::string line;
    bool haveSetup = false;
    while (std::getline(in, line)) {
        std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        bool ok = false;
        json::Value v = json::tryParse(trimmed, &ok);
        if (!ok) {
            logger.log("dry_run_bad_json", json::Value(json::Object{
                                               {"line", json::Value(trimmed.substr(0, 120))}}));
            continue;
        }
        if (!haveSetup) {
            if (!bot.init(v)) return 1;
            haveSetup = true;
            std::cout << hexwire::encodeAssignment(bot.kinds).dump() << "\n";
            continue;
        }
        auto state = hexwire::parseDayState(unwrap(v, "agents"));
        if (!state) {
            logger.log("dry_run_bad_state", json::Value());
            continue;
        }
        auto [payload, plan] = bot.planDay(*state, config.budgetMs);
        std::cout << payload.dump() << "\n";
        bot.commitDay(plan);
    }
    if (!haveSetup) {
        std::cerr << "File khong co dong setup nao\n";
        return 1;
    }
    logger.log("dry_run_done",
               json::Value(json::Object{
                   {"types_ever", json::Value(bot.mirror.teams[0].distinctTypesEver.size())},
                   {"pieces", json::Value(bot.mirror.teams[0].totalPortionsCollected)}}));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    Config config;
    std::vector<std::string> args(argv + 1, argv + argc);
    for (size_t i = 0; i < args.size(); ++i) {
        auto next = [&]() -> std::string {
            return ++i < args.size() ? args[i] : std::string();
        };
        if (args[i] == "--dry-run") config.dryRunFile = next();
        else if (args[i] == "--base-url") config.baseUrl = next();
        else if (args[i] == "--token") config.token = next();
        else if (args[i] == "--api-prefix") config.apiPrefix = next();
        else if (args[i] == "--budget-ms") config.budgetMs = std::stoi(next());
        else if (args[i] == "--assign-budget-ms") config.assignBudgetMs = std::stoi(next());
        else if (args[i] == "--refuel-count") config.refuelCount = std::stoi(next());
        else if (args[i] == "--poll-ms") config.pollMs = std::max(200, std::stoi(next()));
        else if (args[i] == "--log") config.logFile = next();
        else if (args[i] == "--transport") config.transport = next();
        else if (args[i].rfind("--", 0) == 0) {
            std::cerr << "Tuy chon la: " << args[i] << "\n";
            return 1;
        } else {
            config.matchId = args[i];
        }
    }
    loadDotenv(config);

    Logger logger;
    logger.open(config.logFile);

    if (!config.dryRunFile.empty()) return runDryRun(std::move(config), logger);
    if (config.matchId.empty()) {
        std::cerr << "usage: client.exe MATCH_ID [options] | client.exe --dry-run FILE\n";
        return 1;
    }
    if (config.logFile.empty()) {
        config.logFile = "logs/match-" + config.matchId + ".jsonl";
        logger.open(config.logFile);
    }
    // Ưu tiên WebSocket. ĐƯỜNG LUI CHỈ CÓ TRƯỚC KHI VÀO TRẬN — xem chú thích đầu
    // `runLiveWs` để biết vì sao lui giữa trận đắt hơn là dừng.
    if (config.transport != "http") {
        bool daVaoTran = false;
        int rc = runLiveWs(config, logger, &daVaoTran);
        // Chơi trọn -> xong. Đã đánh thật rồi mới hỏng -> dừng tại đây, KHÔNG
        // tiếp quản bằng HTTP. Chỉ khi chưa đánh ngày nào mới chạy lại từ đầu.
        if (rc == 0 || daVaoTran) return rc;
        logger.log("ws_lui_ve_http",
                   json::Value(json::Object{
                       {"note", json::Value("chua vao tran -> chay lai tu dau bang HTTP")}}));
    }
    return runLive(std::move(config), logger);
}
