#pragma once
// Sổ theo dõi bản nộp của MỘT ngày và cách đọc action_result của máy chủ. Không đụng mạng, test được.
//
// Máy chủ đánh số submission_id: "team-B-d3-7" là kế hoạch cho ngày 2 (d = ngày + 1), "team-B-assign-1" là
// đội hình. Khung không phải kế hoạch (vd đội hình gửi khi ngày đã mở) bị bác với submission_id RỖNG và
// day = ngày đang mở; đó là cái bẫy đã làm mất ngày 0 ở m-0031/m-0044: nó bị tính là "kế hoạch bị từ chối".

#include <string>
#include <vector>

#include "plan/common/options.hpp"
#include "proto/json.hpp"

namespace hexclient {

struct AckInfo {
    enum Loai { La, DoiHinh, KeHoach } loai = La;
    int ngay = -1;          // chỉ với KeHoach: ngày của kế hoạch (0-based)
    bool hopLe = true;
    std::string lyDo;
    std::string sid;
    long long responseMs = -1;
};

// Đọc submission_id "team-X-dN-k" -> N-1; "team-X-assign-k" -> DoiHinh; còn lại -> La.
inline AckInfo docAck(const json::Value& body) {
    AckInfo a;
    a.sid = body["submission_id"].asString();
    a.hopLe = !body["valid"].isBool() || body["valid"].asBool(true);
    a.lyDo = body["reason"].asString();
    if (body["response_ms"].isNumber()) a.responseMs = body["response_ms"].asInt(-1);
    if (a.sid.empty()) return a;
    if (a.sid.find("-assign-") != std::string::npos) { a.loai = AckInfo::DoiHinh; return a; }
    const size_t p = a.sid.find("-d");
    if (p == std::string::npos) return a;
    size_t q = p + 2;
    int n = 0;
    bool coSo = false;
    while (q < a.sid.size() && a.sid[q] >= '0' && a.sid[q] <= '9') { n = n * 10 + (a.sid[q] - '0'); ++q; coSo = true; }
    if (!coSo || q >= a.sid.size() || a.sid[q] != '-') return a;
    a.loai = AckInfo::KeHoach;
    a.ngay = n - 1;
    return a;
}

// Sổ một ngày: các bản đã gửi theo thứ tự, ack về theo cùng thứ tự (máy chủ xử lý tuần tự trên một kết nối).
struct SoNgay {
    int ngay = -1;
    size_t soXe = 0;
    long long han = 0;                              // hạn nộp theo đồng hồ máy (ms)
    std::vector<hexplanner::DayPlan> banDaGui;
    std::vector<std::string> goiTin;                // đúng chuỗi đã gửi, để gửi lại khi E_RATE_LIMIT
    int soAck = 0;
    int banDuocNhan = -1;                           // chỉ số bản cuối cùng được máy chủ nhận
    bool daCuu = false;
    bool daCommit = false;

    void gui(const hexplanner::DayPlan& p, std::string goi = {}) {
        banDaGui.push_back(p);
        goiTin.push_back(std::move(goi));
    }

    // Ghi một ack cho ngày này. Trả về true khi mọi bản đã gửi đều bị bác và còn giờ -> nên nộp bản đứng yên.
    bool nhanAck(bool hopLe, long long nowMs) {
        if (soAck < static_cast<int>(banDaGui.size())) {
            if (hopLe) banDuocNhan = soAck;
            ++soAck;
        }
        return !hopLe && soAck == static_cast<int>(banDaGui.size()) && banDuocNhan < 0 && !daCuu &&
               nowMs < han;
    }

    // Bản để đưa vào mirror: bản được nhận; chưa có ack nào thì tin bản gửi cuối; mọi bản bị bác thì đứng yên.
    hexplanner::DayPlan banChot() const {
        if (banDuocNhan >= 0) return banDaGui[static_cast<size_t>(banDuocNhan)];
        if (soAck == 0 && !banDaGui.empty()) return banDaGui.back();
        hexplanner::DayPlan dungYen;
        dungYen.actions.assign(soXe, {});
        dungYen.valid = true;
        dungYen.note = "moi ban deu bi bac -> dung yen ca ngay";
        return dungYen;
    }
};

}  // namespace hexclient
