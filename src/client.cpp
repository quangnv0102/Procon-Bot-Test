// Client thi đấu HEXUDON — nói chuyện với máy chủ BTC qua HTTP (dùng curl.exe
// có sẵn trên máy, không cần thư viện ngoài), hoặc chạy khô từ file để kiểm tra
// trước khi có tài khoản.
//
//   Thi thật:   client.exe MATCH_ID [tuỳ chọn]
//   Chạy khô:   client.exe --dry-run FILE [tuỳ chọn]
//               (FILE: JSON mỗi dòng — dòng đầu setup, các dòng sau state từng ngày)
//
// Tuỳ chọn (mặc định đọc .env: HEXUDON_TOKEN, HEXUDON_BASE_URL):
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
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../include/wire.hpp"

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
        FILE* pipe = POPEN(cmd.str().c_str(), "r");
        if (!pipe) return response;
        char buffer[4096];
        std::string output;
        while (size_t n = std::fread(buffer, 1, sizeof(buffer), pipe)) output.append(buffer, n);
        PCLOSE(pipe);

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
            // Ép số lượng: chọn agent trung tâm nhất làm tiếp liệu (như planner).
            std::vector<std::pair<long long, int>> central;
            for (size_t i = 0; i < setup.starts.size(); ++i) {
                long long sum = 0;
                for (const auto& d : setup.destinations)
                    sum += hex::hexDistance(setup.starts[i], d.pos);
                central.push_back({sum, static_cast<int>(i)});
            }
            std::sort(central.begin(), central.end());
            for (int r = 0; r < config.refuelCount &&
                            r < static_cast<int>(setup.starts.size()) - 1; ++r)
                kinds[central[r].second] = hexsim::VehicleType::Refuel;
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
                                                        int budgetMs) {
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
        auto plan = hexplanner::planTeamDay(mirror, 0, opts);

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
    auto assignment = hexwire::encodeAssignment(bot.kinds);
    logger.log("output_assignment", assignment);
    while (true) {
        auto ar = http.post("/assignment", assignment);
        logger.log("assignment_result", json::Value(json::Object{
                                            {"status", json::Value(ar.status)}, {"body", ar.body}}));
        if (ar.status != 425) break;
    }

    // 2b. Chờ bắt đầu — endpoint riêng của tài liệu API ("Chờ bắt đầu", GET
    // /start, trả 425 nếu chưa tới giờ). Không bắt buộc cho tính đúng (vòng lặp
    // /state bên dưới cũng tự chờ được), nhưng gọi đúng theo tài liệu để khớp
    // hành vi BTC mong đợi và có log riêng cho mốc "trận đã mở".
    while (true) {
        auto rstart = http.get("/start");
        logger.log("start_poll", json::Value(json::Object{{"status", json::Value(rstart.status)}}));
        if (rstart.status != 425) break;
    }

    // 3. Vòng lặp ngày.
    std::vector<bool> submitted(bot.setup.daySteps.size(), false);
    int lastDay = static_cast<int>(bot.setup.daySteps.size()) - 1;
    long long idleLoops = 0;
    while (true) {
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
                long long leftMs = state->endsAt > 0 ? state->endsAt * 1000 - nowMs() - margin
                                                     : config.budgetMs;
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
                    return ok;
                };

                // Bản nộp AN TOÀN: 200ms là đủ, KHÔNG chia thêm cho 6. Chia 6
                // là lỗi thứ hai của chuỗi trên: khi ngân sách đã tụt xuống
                // 100ms thì 100/6 = 16 -> lập kế hoạch bằng 20 MILI GIÂY. Đo
                // trên fixture dựng từ chính các trận đó, chỉ nâng 20ms lên
                // 150-200ms đã cho gấp 2,7-12,8 lần số phần (m-1648 63->282,
                // m-1646 12->154, m-1643 36->97) và bão hoà ngay ở 200ms.
                // Với ngân sách lớn (>=1200ms) `min(200, budget/6)` vốn đã
                // bằng 200, nên đổi thành `min(budget, 200)` KHÔNG làm đổi
                // hành vi ở daySeconds >= 3 — chỉ cứu ngày ngắn.
                int quickBudget = std::min(200, budget);
                auto quickStart = std::chrono::steady_clock::now();
                auto [quickPayload, quickPlan] = bot.planDay(*state, std::max(20, quickBudget));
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
                if (realBudget > 50) {
                    auto [payload, finalPlan] = bot.planDay(*state, realBudget);
                    // CHỐT CHẶN THỨ HAI: kiểm lại đồng hồ NGAY TRƯỚC KHI GỬI.
                    // Nộp muộn còn TỆ HƠN không nộp: bản nộp trượt sang cửa sổ
                    // ngày kế tiếp sẽ bị kiểm với vị trí xe của ngày mới rồi bị
                    // từ chối (m-1486), trong khi bản nộp sớm đã nằm sẵn ở
                    // server vẫn còn hiệu lực. Nếu không kịp thì giữ nguyên bản
                    // sớm, đừng mạo hiểm.
                    long long remainMs =
                        state->endsAt > 0 ? state->endsAt * 1000 - nowMs() : 100000;
                    if (remainMs < 400) {
                        logger.log("skip_improved_submit",
                                   json::Value(json::Object{
                                       {"remain_ms", json::Value(remainMs)},
                                       {"note", json::Value("khong du gio, giu ban nop som")}}));
                        submitted[state->day] = true;
                        bot.commitDay(plan);
                        if (state->day >= lastDay) break;
                        continue;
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
        Config withLog = config;
        withLog.logFile = "logs/match-" + config.matchId + ".jsonl";
        logger.open(withLog.logFile);
        return runLive(std::move(withLog), logger);
    }
    return runLive(std::move(config), logger);
}
