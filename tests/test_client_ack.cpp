// Test sổ bản nộp và cách đọc action_result: dùng đúng các khung máy chủ đã gửi trong log thi thật.
#include <iostream>
#include <string>

#include "client/ack.hpp"

using namespace hexclient;

static int failures = 0;
static void expect(bool cond, const std::string& msg) {
    if (!cond) {
        std::cout << "FAIL: " << msg << "\n";
        ++failures;
    }
}

static hexplanner::DayPlan banCo(int soPhan) {
    hexplanner::DayPlan p;
    p.actions.assign(2, {});
    p.plannedPieces = soPhan;
    return p;
}

// Phân loại submission_id theo đúng mẫu máy chủ.
static void testDocAck() {
    auto a = docAck(json::parse(R"({"day":3,"reason":"","response_ms":117,"submission_id":"team-A-d3-1005","valid":true})"));
    expect(a.loai == AckInfo::KeHoach && a.ngay == 2 && a.hopLe && a.responseMs == 117, "d3 -> kế hoạch ngày 2");

    a = docAck(json::parse(R"({"day":10,"submission_id":"team-B-d10-14","valid":true})"));
    expect(a.loai == AckInfo::KeHoach && a.ngay == 9, "d10 -> ngày 9 (hai chữ số)");

    a = docAck(json::parse(R"({"day":0,"submission_id":"team-B-assign-1","valid":true,"type":"action_result"})"));
    expect(a.loai == AckInfo::DoiHinh && a.hopLe, "assign -> đội hình");

    // m-0031: đội hình gửi khi ngày 0 đã mở. day = 0 trùng ngày đang mở nhưng KHÔNG phải kế hoạch ngày 0.
    a = docAck(json::parse(R"({"day":0,"match_id":"","reason":"E_BAD_FORMAT: json: cannot unmarshal number into Go value of type []int","response_ms":0,"submission_id":"","valid":false})"));
    expect(a.loai == AckInfo::La && !a.hopLe, "bác với submission_id rỗng -> không phải kế hoạch");

    a = docAck(json::parse(R"({"submission_id":"team-C-dx-1","valid":true})"));
    expect(a.loai == AckInfo::La, "submission_id hỏng -> không đoán");
}

// Kịch bản m-0031/m-0044: bản nhanh được nhận, bản cải thiện trùng nên không gửi, khung đội hình bị bác.
// Khung bị bác không được đi vào sổ, nên không có cứu ngày và mirror nhận bản nhanh.
static void testKhongCuuNgayVoiKhungDoiHinh() {
    SoNgay s;
    s.soXe = 2;
    s.han = 1000;
    s.gui(banCo(7));
    const auto bac = docAck(json::parse(R"({"day":0,"submission_id":"","valid":false,"reason":"E_BAD_FORMAT"})"));
    bool cuu = false;
    if (bac.loai == AckInfo::KeHoach) cuu = s.nhanAck(bac.hopLe, 0);
    expect(!cuu, "khung đội hình bị bác không kích hoạt cứu ngày");
    cuu = s.nhanAck(true, 10);
    expect(!cuu && s.banChot().plannedPieces == 7, "bản nhanh được nhận -> mirror nhận bản nhanh");
}

static void testChotBanDuocNhan() {
    // Nhanh nhận, cải thiện bị bác -> mirror phải nhận bản nhanh (trước đây nhận bản cải thiện).
    SoNgay s;
    s.soXe = 2;
    s.han = 1000;
    s.gui(banCo(5));
    s.gui(banCo(9));
    expect(!s.nhanAck(true, 0), "ack 1 hợp lệ");
    expect(!s.nhanAck(false, 0), "ack 2 bị bác nhưng đã có bản được nhận -> không cứu");
    expect(s.banChot().plannedPieces == 5, "chốt bản nhanh khi bản cải thiện bị bác");

    // Cả hai bị bác, còn giờ -> cứu đúng một lần; bản cứu được nhận -> chốt đứng yên.
    SoNgay t;
    t.soXe = 3;
    t.han = 1000;
    t.gui(banCo(5));
    t.gui(banCo(9));
    expect(!t.nhanAck(false, 0), "bác 1/2 -> còn chờ ack");
    expect(t.nhanAck(false, 0), "bác 2/2 -> cứu ngày");
    t.daCuu = true;
    hexplanner::DayPlan cuu;
    cuu.actions.assign(t.soXe, {});
    t.gui(cuu);
    expect(!t.nhanAck(true, 0), "bản cứu được nhận");
    expect(t.banChot().plannedPieces == 0 && t.banChot().actions.size() == 3, "chốt bản cứu");

    // Hết giờ thì không cứu nữa; mirror nhận đứng yên (máy chủ cho đội đứng yên cả ngày).
    SoNgay u;
    u.soXe = 2;
    u.han = 100;
    u.gui(banCo(4));
    expect(!u.nhanAck(false, 200), "quá hạn -> không cứu");
    expect(u.banChot().plannedPieces == 0 && u.banChot().actions.size() == 2, "mọi bản bị bác -> đứng yên");

    // Chưa có ack nào (kênh đứt) -> tin bản gửi sau cùng.
    SoNgay w;
    w.soXe = 2;
    w.gui(banCo(3));
    w.gui(banCo(8));
    expect(w.banChot().plannedPieces == 8, "không có ack -> bản gửi sau cùng");
}

int main() {
    testDocAck();
    testKhongCuuNgayVoiKhungDoiHinh();
    testChotBanDuocNhan();
    std::cout << (failures == 0 ? "ALL TESTS PASSED" : "TEST(S) FAILED") << " (" << failures << " loi)\n";
    return failures == 0 ? 0 : 1;
}
