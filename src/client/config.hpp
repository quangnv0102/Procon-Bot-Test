#pragma once
// Cấu hình dòng lệnh/.env của client, đồng hồ mili-giây, logger JSONL, tiện ích chuỗi.

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include "proto/json.hpp"

namespace hexclient {

struct Config {
    std::string matchId;
    std::string dryRunFile;
    std::string baseUrl;
    std::string token;
    std::string apiPrefix = "/api/v1/matches";
    std::string logFile;
    // "ws" (mặc định) hay "http": vòng ngày chạy đúng MỘT đường, không lui về đường kia.
    // Pha trước trận (chờ mở, gửi đội hình) gõ cả hai cửa vì máy chủ thi chỉ mở WS đúng lúc ngày 0 chạy.
    std::string transport = "ws";
    int budgetMs = 30000;
    int assignBudgetMs = 500;
    int refuelCount = -1;
    int pollMs = 250;
};

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// Một nhịp chung cho MỌI yêu cầu tới máy chủ (HTTP lẫn bắt tay WS): thể lệ đòi cách nhau >= 200 ms,
// gõ dày hơn nhận 429 và có thể bị cấm nhiều phút (m-0057 mất ngày 0 và 1 vì thế).
struct RateGate {
    long long lastMs = 0;
    long long khoangMs = 250;
    long long chanDenMs = 0;   // sau 429: không gõ trước mốc này
    void wait() {
        long long moc = std::max(lastMs + khoangMs, chanDenMs);
        long long now = nowMs();
        if (now < moc) std::this_thread::sleep_for(std::chrono::milliseconds(moc - now));
        lastMs = nowMs();
    }
    void lui(long long ms) { chanDenMs = std::max(chanDenMs, nowMs() + ms); }
};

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

}  // namespace hexclient
