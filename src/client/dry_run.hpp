#pragma once
// Chạy khô từ file JSONL (dòng đầu setup, các dòng sau state từng ngày), in đội hình và kế hoạch ra stdout.

#include <fstream>
#include <iostream>
#include <string>

#include "client/bot.hpp"

namespace hexclient {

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

}  // namespace hexclient
