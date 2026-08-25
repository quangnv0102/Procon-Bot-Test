#pragma once

// Client WebSocket tối giản, KHÔNG phụ thuộc thư viện ngoài (RFC 6455).
//
// VÌ SAO CÓ FILE NÀY: tài liệu API BTC cho hai transport —
//   HTTP (polling):  bot tự đoán ngày mới rồi thăm dò /state
//   WebSocket:       "Server đẩy state; bot gửi actions qua cùng kết nối"
//
// Bản HTTP có ba khoản chi phí mà WS xoá sạch, đo được trên trận thật:
//   - Độ trễ phát hiện ngày mới: 25-135ms lúc tốt, 500-1049ms lúc hỏng (bot
//     đoán sai ranh giới ngày -> thăm dò trượt -> chờ thêm một nhịp pollMs).
//   - Khoản chờ pollMs=250ms trước MỖI lượt gọi, kể cả lượt nộp bài.
//   - 32ms sinh một tiến trình `curl` mỗi lượt (đo thật; dưới tải nặng còn cao
//     hơn nhiều — có trận lên tới ~215ms một chiều).
// Tổng lại: trên ngày 1 giây, HTTP chỉ còn ~180ms + ~440ms để tính; WS cho
// gần trọn ~940ms.
//
// Quan trọng hơn tốc độ: WS xoá bỏ theo CẤU TRÚC cả lớp lỗi lệch pha. Với HTTP,
// pha do bot TỰ ĐOÁN (hiệu chỉnh đồng hồ, ngủ tới ranh giới ngày, sàn ngân
// sách...) và đoán sai một lần là hỏng cả trận — m-3677 mất 5 ngày, m-3682 mất
// 6 ngày. Với WS, pha do MÁY CHỦ ấn định: nó đẩy `day_state` thì ngày mới bắt
// đầu, không có gì để đoán sai.
//
// Tài liệu ghi endpoint là `ws://` (không phải `wss://`) nên KHÔNG cần TLS —
// đó là lý do file này gọn được tới mức không cần thư viện nào.

#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "tls.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
#define HEXWS_INVALID INVALID_SOCKET
#define HEXWS_CLOSE closesocket
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
#define HEXWS_INVALID (-1)
#define HEXWS_CLOSE ::close
#endif

namespace hexws {

// ---- SHA-1 (chỉ dùng cho phần bắt tay: xác minh Sec-WebSocket-Accept) ----
namespace detail {

inline std::vector<uint8_t> sha1(const std::string& data) {
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::vector<uint8_t> msg(data.begin(), data.end());
    const uint64_t bitLen = static_cast<uint64_t>(msg.size()) * 8;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) msg.push_back(0);
    for (int i = 7; i >= 0; --i) msg.push_back(static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFF));

    auto rol = [](uint32_t v, int b) { return (v << b) | (v >> (32 - b)); };
    for (size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = (msg[chunk + i * 4] << 24) | (msg[chunk + i * 4 + 1] << 16) |
                   (msg[chunk + i * 4 + 2] << 8) | msg[chunk + i * 4 + 3];
        for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | (~b & d);            k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d;                     k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d);   k = 0x8F1BBCDCu; }
            else             { f = b ^ c ^ d;                     k = 0xCA62C1D6u; }
            uint32_t tmp = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = tmp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::vector<uint8_t> out(20);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<uint8_t>((h[i] >> (24 - j * 8)) & 0xFF);
    return out;
}

inline std::string base64(const std::vector<uint8_t>& in) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < in.size(); i += 3) {
        uint32_t v = static_cast<uint32_t>(in[i]) << 16;
        if (i + 1 < in.size()) v |= static_cast<uint32_t>(in[i + 1]) << 8;
        if (i + 2 < in.size()) v |= in[i + 2];
        out.push_back(T[(v >> 18) & 63]);
        out.push_back(T[(v >> 12) & 63]);
        out.push_back(i + 1 < in.size() ? T[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < in.size() ? T[v & 63] : '=');
    }
    return out;
}

}  // namespace detail

class WebSocket {
public:
    ~WebSocket() { close(); }

    bool isOpen() const { return dungTls_ ? tls_.isOpen() : sock_ != HEXWS_INVALID; }

    // host/port/path tách sẵn; path phải gồm cả query (?token=...).
    // `dungTls` = true -> đi qua Schannel (wss://). Máy chủ thi đấu ép HTTPS
    // (cổng 80 trả 301) nên thực tế luôn cần bật.
    bool connect(const std::string& host, const std::string& port, const std::string& path,
                 std::string* err, bool dungTls = true,
                 const std::string& headerThem = "", std::string* headerRa = nullptr) {
        dungTls_ = dungTls;
        if (dungTls_) {
            if (!tls_.connect(host, port, err)) return false;
        } else {
#ifdef _WIN32
        static bool wsaReady = false;
        if (!wsaReady) {
            WSADATA wsa;
            if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { set(err, "WSAStartup that bai"); return false; }
            wsaReady = true;
        }
#endif
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) {
            set(err, "khong phan giai duoc ten mien " + host);
            return false;
        }
        for (addrinfo* p = res; p; p = p->ai_next) {
            sock_ = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (sock_ == HEXWS_INVALID) continue;
            if (::connect(sock_, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
            HEXWS_CLOSE(sock_);
            sock_ = HEXWS_INVALID;
        }
        freeaddrinfo(res);
        if (sock_ == HEXWS_INVALID) { set(err, "khong ket noi duoc toi " + host + ":" + port); return false; }
        // Nagle làm gói tin nhỏ bị giữ lại chờ gộp — với ta mỗi mili-giây đều
        // quý, và mọi message đều nhỏ và độc lập.
        int one = 1;
        ::setsockopt(sock_, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
        }

        // Khoá bắt tay: 16 byte ngẫu nhiên, mã base64.
        std::random_device rd;
        std::vector<uint8_t> nonce(16);
        for (auto& b : nonce) b = static_cast<uint8_t>(rd() & 0xFF);
        const std::string key = detail::base64(nonce);

        std::string req = "GET " + path + " HTTP/1.1\r\n";
        req += "Host: " + host + "\r\n";
        req += "Upgrade: websocket\r\n";
        req += "Connection: Upgrade\r\n";
        req += "Sec-WebSocket-Key: " + key + "\r\n";
        req += "Sec-WebSocket-Version: 13\r\n";
        req += headerThem;  // vd. "Authorization: Bearer ...\r\n"
        req += "\r\n";
        if (!sendAll(req)) { set(err, "gui bat tay that bai"); close(); return false; }

        // Đọc tới hết header — PHẢI đi qua `ioDoc` chứ không ::recv thẳng vào
        // `sock_`: khi dùng TLS thì `sock_` không hợp lệ (socket nằm bên trong
        // TlsStream), nên đọc thẳng sẽ hỏng ngay và báo nhầm là "đứt kết nối".
        std::string head;
        head.swap(buf_);
        while (head.find("\r\n\r\n") == std::string::npos) {
            std::string them;
            if (!ioDoc(&them, 10000)) { set(err, "dut ket noi luc bat tay"); close(); return false; }
            head += them;
            if (head.size() > 65536) { set(err, "header bat tay qua dai"); close(); return false; }
        }
        const size_t endHead = head.find("\r\n\r\n") + 4;
        buf_.assign(head.begin() + endHead, head.end());  // byte thừa là khung WS đầu tiên

        if (head.find(" 101") == std::string::npos) {
            set(err, "server tu choi nang cap: " + head.substr(0, head.find("\r\n")));
            close();
            return false;
        }
        // GHI LẠI TOÀN BỘ HEADER PHẢN HỒI. Không có nó thì không cách nào biết
        // máy chủ có bật `permessage-deflate` hay không — mà nếu nó bật (dù ta
        // không xin) thì khung ta gửi KHÔNG NÉN sẽ bị vứt câm lặng, đúng triệu
        // chứng đã đuổi theo suốt m-3702/3704/3715.
        if (headerRa) *headerRa = head.substr(0, endHead);

        // Xác minh Sec-WebSocket-Accept (bắt sai token/proxy chen ngang).
        const std::string mong =
            detail::base64(detail::sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
        if (head.find(mong) == std::string::npos) {
            set(err, "Sec-WebSocket-Accept khong khop");
            close();
            return false;
        }
        return true;
    }

    // Gửi một message text. Khung chiều client BẮT BUỘC che (RFC 6455 §5.3).
    bool sendText(const std::string& payload) {
        // PHẢI dùng `isOpen()`, KHÔNG kiểm `sock_` trực tiếp.
        //
        // BUG THẬT, tốn 5 trận thử và 10 giả thuyết sai (m-3702, 3704, 3715,
        // 3716 + m-3703 bị hỏng vì thí nghiệm): khi chạy TLS, socket nằm bên
        // trong `TlsStream` nên `sock_` LUÔN là HEXWS_INVALID — `sendText` thoát
        // ngay và KHÔNG GỬI MỘT BYTE NÀO. Nơi gọi lại không kiểm giá trị trả về,
        // nên triệu chứng hiện ra là "máy chủ im lặng", và tôi đi truy phía máy
        // chủ (TLS 1.3, permessage-deflate, header thiếu, khung nhị phân, cuộc
        // đua thời điểm...) trong khi gói tin chưa bao giờ rời máy.
        //
        // Đây CÙNG MỘT LỖI với chỗ đọc bắt tay từng dùng `::recv(sock_)` thẳng;
        // tôi sửa chiều đọc mà bỏ sót chiều gửi có y hệt cái chốt sai đó.
        if (!isOpen()) return false;
        std::string f;
        f.push_back(static_cast<char>(0x81));  // FIN + opcode text
        const size_t n = payload.size();
        if (n < 126) {
            f.push_back(static_cast<char>(0x80 | n));
        } else if (n <= 0xFFFF) {
            f.push_back(static_cast<char>(0x80 | 126));
            f.push_back(static_cast<char>((n >> 8) & 0xFF));
            f.push_back(static_cast<char>(n & 0xFF));
        } else {
            f.push_back(static_cast<char>(0x80 | 127));
            for (int i = 7; i >= 0; --i) f.push_back(static_cast<char>((n >> (i * 8)) & 0xFF));
        }
        std::random_device rd;
        uint8_t mask[4];
        for (auto& m : mask) m = static_cast<uint8_t>(rd() & 0xFF);
        f.append(reinterpret_cast<const char*>(mask), 4);
        for (size_t i = 0; i < n; ++i)
            f.push_back(static_cast<char>(static_cast<uint8_t>(payload[i]) ^ mask[i % 4]));
        return sendAll(f);
    }

    // Nhận một message text. timeoutMs < 0 = chờ vô hạn.
    // Trả false khi hết giờ (hetGio=true) hoặc kết nối hỏng (hetGio=false).
    // `opRa` (tuỳ chọn): mã khung đã nhận — để nơi gọi GHI LẠI được, thay vì
    // im lặng vứt đi. Bug thật: bản đầu bỏ qua khung NHỊ PHÂN (0x2) không kèn
    // trống, nên nếu máy chủ đáp bằng khung nhị phân thì bot thấy y như "máy
    // chủ im lặng" — đúng triệu chứng đã đuổi theo suốt m-3702/m-3704. Nay
    // khung nhị phân cũng được trả về như một message, và mọi mã khung lạ đều
    // báo ra ngoài.
    bool recvText(std::string* out, int timeoutMs, bool* hetGio = nullptr, int* opRa = nullptr) {
        if (hetGio) *hetGio = false;
        while (true) {
            std::string msg;
            int op = 0;
            if (layKhung(&msg, &op)) {
                if (opRa) *opRa = op;
                if (op == 0x0) continue;                               // khung noi, chua du
                if (op == 0x1 || op == 0x2) { *out = msg; return true; }  // text HOẶC nhị phân
                if (op == 0x8) { close(); return false; }              // server đóng
                if (op == 0x9) { guiPong(msg); continue; }             // ping -> pong
                continue;                                              // pong: bỏ qua
            }
            if (!isOpen()) return false;
            if (!doiDuLieu(timeoutMs)) {
                if (hetGio) *hetGio = true;
                return false;
            }
        }
    }

    void close() {
        tls_.close();
        if (sock_ != HEXWS_INVALID) { HEXWS_CLOSE(sock_); sock_ = HEXWS_INVALID; }
    }

private:
    static void set(std::string* err, const std::string& s) { if (err) *err = s; }

    bool sendAll(const std::string& data) {
        if (dungTls_) return tls_.send(data.data(), data.size());
        size_t sent = 0;
        while (sent < data.size()) {
            int n = ::send(sock_, data.data() + sent, static_cast<int>(data.size() - sent), 0);
            if (n <= 0) return false;
            sent += static_cast<size_t>(n);
        }
        return true;
    }

    // Đọc thêm dữ liệu ĐÃ GIẢI MÃ (nếu TLS) hoặc thô. false = hết giờ/đứt.
    bool ioDoc(std::string* ra, int timeoutMs) {
        if (dungTls_) {
            int n = tls_.recv(ra, timeoutMs);
            return n > 0;
        }
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(sock_, &rf);
        timeval tv{};
        timeval* ptv = nullptr;
        if (timeoutMs >= 0) { tv.tv_sec = timeoutMs / 1000; tv.tv_usec = (timeoutMs % 1000) * 1000; ptv = &tv; }
        if (::select(static_cast<int>(sock_) + 1, &rf, nullptr, nullptr, ptv) <= 0) return false;
        char b[8192];
        int n = ::recv(sock_, b, sizeof(b), 0);
        if (n <= 0) { close(); return false; }
        ra->append(b, n);
        return true;
    }

    // Chờ có dữ liệu rồi đọc thêm vào buf_. false = hết giờ hoặc đứt.
    bool doiDuLieu(int timeoutMs) { return ioDoc(&buf_, timeoutMs); }

    // Bóc MỘT khung khỏi buf_. false = chưa đủ byte.
    bool layKhung(std::string* payload, int* opcode) {
        if (buf_.size() < 2) return false;
        const uint8_t b0 = static_cast<uint8_t>(buf_[0]);
        const uint8_t b1 = static_cast<uint8_t>(buf_[1]);
        const bool masked = (b1 & 0x80) != 0;
        uint64_t len = b1 & 0x7F;
        size_t p = 2;
        if (len == 126) {
            if (buf_.size() < p + 2) return false;
            len = (static_cast<uint8_t>(buf_[p]) << 8) | static_cast<uint8_t>(buf_[p + 1]);
            p += 2;
        } else if (len == 127) {
            if (buf_.size() < p + 8) return false;
            len = 0;
            for (int i = 0; i < 8; ++i) len = (len << 8) | static_cast<uint8_t>(buf_[p + i]);
            p += 8;
        }
        uint8_t mask[4] = {0, 0, 0, 0};
        if (masked) {
            if (buf_.size() < p + 4) return false;
            for (int i = 0; i < 4; ++i) mask[i] = static_cast<uint8_t>(buf_[p + i]);
            p += 4;
        }
        if (buf_.size() < p + len) return false;
        std::string data = buf_.substr(p, static_cast<size_t>(len));
        if (masked)
            for (size_t i = 0; i < data.size(); ++i)
                data[i] = static_cast<char>(static_cast<uint8_t>(data[i]) ^ mask[i % 4]);
        buf_.erase(0, p + static_cast<size_t>(len));

        const int op = b0 & 0x0F;
        const bool fin = (b0 & 0x80) != 0;

        // Khung điều khiển (close/ping/pong) không bao giờ bị chia nhỏ, và có
        // thể chen giữa một message đang dở — trả thẳng, không đụng `doDang_`.
        if (op == 0x8 || op == 0x9 || op == 0xA) {
            *opcode = op;
            *payload = data;
            return true;
        }
        if (op == 0x0) {          // khung NỐI của message đang dở
            doDang_ += data;
            if (!fin) { *opcode = 0; *payload = ""; return true; }
            *opcode = doDangOp_;
            *payload = doDang_;
            doDang_.clear();
            doDangOp_ = 0;
            return true;
        }
        // Khung MỞ ĐẦU (text/binary)
        if (!fin) {
            doDang_ = data;
            doDangOp_ = op;
            *opcode = 0;          // chưa thành message
            *payload = "";
            return true;
        }
        *opcode = op;
        *payload = data;
        return true;
    }

    void guiPong(const std::string& payload) {
        std::string f;
        f.push_back(static_cast<char>(0x8A));
        f.push_back(static_cast<char>(0x80 | (payload.size() & 0x7F)));
        std::random_device rd;
        uint8_t mask[4];
        for (auto& m : mask) m = static_cast<uint8_t>(rd() & 0xFF);
        f.append(reinterpret_cast<const char*>(mask), 4);
        for (size_t i = 0; i < payload.size(); ++i)
            f.push_back(static_cast<char>(static_cast<uint8_t>(payload[i]) ^ mask[i % 4]));
        sendAll(f);
    }

    hextls::TlsStream tls_;
    bool dungTls_ = false;
    SocketHandle sock_ = HEXWS_INVALID;
    std::string buf_;
    std::string doDang_;
    int doDangOp_ = 0;
};

}  // namespace hexws
