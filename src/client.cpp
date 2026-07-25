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
//   --budget-ms N         ngân sách lập kế hoạch mỗi ngày (mặc định 1500)
//   --assign-budget-ms N  ngân sách mô phỏng chọn loại agent (mỗi ngày, mặc định 150)
//   --refuel-count N      ép số xe tiếp liệu; -1 = tự chọn bằng mô phỏng (mặc định)
//   --poll-ms N           chu kỳ poll, tối thiểu 200 theo thể lệ (mặc định 250)
//   --log FILE            ghi log JSONL
//
// Luồng theo thể lệ mục 7 (Tiến trình một trận): lấy setup -> nộp loại agent
// -> mỗi ngày: nhận state, lập kế hoạch, nộp trong thời gian phản hồi; câu trả
// lời hợp lệ cuối cùng được áp dụng; bị từ chối thì nộp phương án đứng-yên (an
// toàn tuyệt đối) để không mất quyền hợp lệ cả ngày.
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
    // Trần TRÊN cho ngân sách lập kế hoạch mỗi ngày — chỉ có tác dụng khi
    // daySeconds đủ rộng; ngày ngắn vẫn tự co theo `leftMs` (xem vòng lặp
    // ngày trong runLive: budget = min(config.budgetMs, leftMs)). Bug thật
    // tìm thấy ở trận m-0319/m-0320 (BTC, 2026-07-24, daySeconds=5000ms):
    // response_ms đo được tối đa chỉ 1434/5000ms — bot tự bỏ phí ~70% thời
    // gian được phép mỗi ngày vì trần cũ (1500) thấp hơn nhiều so với thời
    // gian thực có (~4600ms sau khi trừ đệm 350ms). Nâng lên 4000 để tận
    // dụng gần hết cửa sổ 5000ms thực tế mà vẫn còn dư khoảng cách an toàn.
    int budgetMs = 4000;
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
        cmd << "curl -sS --max-time 8 -X " << method << " -H \"Accept: application/json\""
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
            kinds = hexplanner::chooseAssignment(setup.grid, setup.destinations, setup.starts,
                                                 setup.daySteps, setup.fuelLimit,
                                                 config.assignBudgetMs);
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

        // Cải thiện thời gian phản hồi để thắng tiêu chí phụ
        int budgetMsLimit = 4000; // Tăng budget để ăn nhiều Udon nhất có thể (hy sinh response_ms)
        hexplanner::PlannerOptions opts;
        opts.timeBudgetMs = std::min(budgetMs, budgetMsLimit);
        opts.beamWidth = 128; // Tăng beamWidth để rà quét không gian rộng hơn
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
                       {"planned_pieces", json::Value(plan.plannedPieces)}}));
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
    while (true) {
        auto rs = http.get("/state");
        if (rs.status == 200 && rs.body.isObject()) {
            auto state = hexwire::parseDayState(unwrap(rs.body, "agents"));
            if (state && state->day >= 0 && state->day < static_cast<int>(submitted.size()) &&
                !submitted[state->day]) {
                logger.log("input_day_state", rs.body);
                // Ngân sách: chừa lề trước hạn endsAt cho 1 lượt gọi POST /actions
                // + mã hoá. Đo thật (curl.exe gọi thẳng server, 5 lần lặp lại):
                // ~113-137ms/lượt gọi. Đệm 350ms = ~2.5x mức đo được, đủ dư cho
                // biến động mạng mà không lãng phí ~350-400ms suy nghĩ mỗi ngày
                // như đệm 700ms cũ (được đặt tay theo phỏng đoán, không phải đo
                // thật — xem lịch sử ở conversation 2026-07-24).
                long long leftMs = state->endsAt > 0 ? state->endsAt * 1000 - nowMs() - 350
                                                     : config.budgetMs;
                int budget = static_cast<int>(
                    std::min<long long>(config.budgetMs, std::max<long long>(100, leftMs)));
                auto [payload, plan] = bot.planDay(*state, budget);
                logger.log("output_day_actions", payload);
                auto pr = http.post("/actions", payload);
                bool ok = pr.status >= 200 && pr.status < 300 && !looksRejected(pr.body);
                logger.log(ok ? "action_accepted" : "action_rejected",
                           json::Value(json::Object{{"status", json::Value(pr.status)},
                                                    {"body", pr.body}}));
                if (!ok) {
                    // Thể lệ: được gửi lại trong thời hạn; câu hợp lệ cuối cùng
                    // được áp dụng -> nộp phương án đứng yên chắc chắn hợp lệ.
                    auto fallback = hexwire::allWaitPlan(
                        state->agents.size(), bot.setup.daySteps[state->day]);
                    auto fr = http.post("/actions", fallback);
                    logger.log("fallback_result",
                               json::Value(json::Object{{"status", json::Value(fr.status)},
                                                        {"body", fr.body}}));
                }
                submitted[state->day] = true;
                bot.commitDay(plan);
                if (state->day >= lastDay) break;
            }
        }
        auto rr = http.get("/result");
        if (rr.status == 200 && rr.body.isObject() && rr.body.size() > 0) {
            logger.log("match_result", rr.body);
            return 0;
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
