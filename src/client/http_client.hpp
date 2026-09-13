#pragma once
// Đường HTTP: gọi máy chủ qua curl.exe (poll >= 200ms), bóc envelope, nhận diện phản hồi từ chối.

#include <cstdio>
#include <sstream>
#include <string>
#include <thread>

#include "client/config.hpp"
#include "proto/json.hpp"

#ifdef _WIN32
#define POPEN _popen
#define PCLOSE _pclose
#else
#define POPEN popen
#define PCLOSE pclose
#endif

namespace hexclient {

struct HttpResponse {
    int status = 0;  // 0 = lỗi mạng/curl
    json::Value body;
    std::string raw;
    long long sentAtMs = 0;
    long long recvAtMs = 0;
};

class HttpClient {
public:
    HttpClient(const Config& config, Logger& logger, RateGate& gate)
        : config_(config), logger_(logger), gate_(gate),
          bodyPath_("hexudon_body_" + config.matchId + ".json") {}

    HttpResponse get(const std::string& path) { return request("GET", path, nullptr); }
    HttpResponse post(const std::string& path, const json::Value& body) {
        return request("POST", path, &body);
    }

    // Lỗi đường truyền (curl không nhận được phản hồi, 429, 5xx): gửi LẠI cùng gói tin là đúng;
    // khác với máy chủ trả lời hẳn hoi 4xx hoặc valid=false.
    static bool loiDuongTruyen(int status) { return status == 0 || status == 429 || status >= 500; }

private:
    HttpResponse request(const std::string& method, const std::string& path,
                         const json::Value* body) {
        gate_.wait();   // nhịp chung >= pollMs cho mọi yêu cầu

        std::string url = config_.baseUrl + config_.apiPrefix + "/" + config_.matchId + path;
        std::ostringstream cmd;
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
        if (response.status == 429) gate_.lui(2000);
        if (response.status == 0)
            logger_.log("http_khong_phan_hoi", json::Value(json::Object{
                                                   {"method", json::Value(method)},
                                                   {"path", json::Value(path)},
                                                   {"curl", json::Value(response.raw.substr(0, 200))}}));
        return response;
    }

    const Config& config_;
    Logger& logger_;
    RateGate& gate_;
    std::string bodyPath_;
};

}  // namespace hexclient
