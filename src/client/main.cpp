// Điểm vào client thi đấu HEXUDON: đọc tham số, chạy đúng một transport (ws mặc định hoặc http), dry-run.
//   Thi thật:   client.exe MATCH_ID [--transport ws|http] [--budget-ms N] [--refuel-count N] [--poll-ms N] [--log FILE]
//   Chạy khô:   client.exe --dry-run FILE

#include <iostream>
#include <string>
#include <vector>

#include "client/config.hpp"
#include "client/dry_run.hpp"
#include "client/session_http.hpp"
#include "client/session_ws.hpp"

using namespace hexclient;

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
    // Mỗi transport chạy trọn trận trên chính nó; không lui về đường kia.
    if (config.transport == "http") return runLive(std::move(config), logger);
    if (config.transport == "ws") return runLiveWs(std::move(config), logger);
    std::cerr << "--transport phai la ws hoac http\n";
    return 1;
}
