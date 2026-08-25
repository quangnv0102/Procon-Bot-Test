#pragma once

// Lớp TLS tối giản dùng Schannel (SSPI) của Windows — KHÔNG cần thư viện ngoài.
//
// VÌ SAO CẦN: tài liệu API ghi endpoint WebSocket là `ws://`, nhưng đo thật thì
// máy chủ trả `301 Moved Permanently` ở cổng 80 (ép HTTPS). Qua HTTPS thì
// endpoint có thật — nó trả lỗi ỨNG DỤNG (`E_HANDOVER: trận đang đổi replica`)
// chứ không phải 404 — và header CSP của trang cũng ghi `connect-src 'self'
// ws: wss:`. Nên transport đúng là `wss://` cổng 443, tức bắt buộc có TLS.
//
// Máy này không có OpenSSL và không có libcurl để liên kết, nhưng CÓ Schannel
// (chính curl 8.16 trên máy cũng đang dùng Schannel). Nên đây là đường duy nhất
// không kéo thêm phụ thuộc.
//
// Phạm vi: chỉ đủ cho một luồng client — bắt tay, gửi, nhận, đóng. Không hỗ trợ
// thương lượng lại giữa chừng (server thi đấu không dùng), không hỗ trợ chứng
// thư client.

#ifdef _WIN32

#include <winsock2.h>
#include <ws2tcpip.h>
#define SECURITY_WIN32
#include <schannel.h>
#include <security.h>

#include <string>
#include <vector>

namespace hextls {

class TlsStream {
public:
    ~TlsStream() { close(); }

    bool isOpen() const { return sock_ != INVALID_SOCKET; }
    // Chỉ để chẩn đoán.
    unsigned long dbgHeader() const { return header_; }
    unsigned long dbgTrailer() const { return trailer_; }
    unsigned long dbgMaxMsg() const { return maxMsg_; }
    long dbgLastEncrypt() const { return lastEnc_; }
    long long dbgSent() const { return daGui_; }
    SOCKET raw() const { return sock_; }

    bool connect(const std::string& host, const std::string& port, std::string* err) {
        static bool wsaReady = false;
        if (!wsaReady) {
            WSADATA wsa;
            if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { set(err, "WSAStartup that bai"); return false; }
            wsaReady = true;
        }
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) {
            set(err, "khong phan giai duoc " + host);
            return false;
        }
        for (addrinfo* p = res; p; p = p->ai_next) {
            sock_ = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (sock_ == INVALID_SOCKET) continue;
            if (::connect(sock_, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
            closesocket(sock_);
            sock_ = INVALID_SOCKET;
        }
        freeaddrinfo(res);
        if (sock_ == INVALID_SOCKET) { set(err, "khong ket noi TCP toi " + host); return false; }
        int one = 1;
        ::setsockopt(sock_, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));

        SCHANNEL_CRED cred{};
        cred.dwVersion = SCHANNEL_CRED_VERSION;
        cred.dwFlags = SCH_CRED_AUTO_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
        TimeStamp ts;
        if (AcquireCredentialsHandleA(nullptr, const_cast<char*>(UNISP_NAME_A), SECPKG_CRED_OUTBOUND,
                                      nullptr, &cred, nullptr, nullptr, &hCred_, &ts) != SEC_E_OK) {
            set(err, "AcquireCredentialsHandle that bai");
            close();
            return false;
        }
        coCred_ = true;
        if (!batTay(host, err)) { close(); return false; }

        SecPkgContext_StreamSizes ss;
        if (QueryContextAttributes(&hCtx_, SECPKG_ATTR_STREAM_SIZES, &ss) != SEC_E_OK) {
            set(err, "khong lay duoc StreamSizes");
            close();
            return false;
        }
        header_ = ss.cbHeader;
        trailer_ = ss.cbTrailer;
        maxMsg_ = ss.cbMaximumMessage;
        return true;
    }

    bool send(const char* data, size_t len) {
        while (len > 0) {
            const size_t phan = len < maxMsg_ ? len : maxMsg_;
            std::vector<char> buf(header_ + phan + trailer_);
            memcpy(buf.data() + header_, data, phan);
            SecBuffer sb[4];
            sb[0] = {header_, SECBUFFER_STREAM_HEADER, buf.data()};
            sb[1] = {static_cast<unsigned long>(phan), SECBUFFER_DATA, buf.data() + header_};
            sb[2] = {trailer_, SECBUFFER_STREAM_TRAILER, buf.data() + header_ + phan};
            sb[3] = {0, SECBUFFER_EMPTY, nullptr};
            SecBufferDesc d{SECBUFFER_VERSION, 4, sb};
            lastEnc_ = static_cast<long>(EncryptMessage(&hCtx_, 0, &d, 0));
            if (lastEnc_ != SEC_E_OK) return false;
            const size_t tong = sb[0].cbBuffer + sb[1].cbBuffer + sb[2].cbBuffer;
            size_t sent = 0;
            while (sent < tong) {
                int n = ::send(sock_, buf.data() + sent, static_cast<int>(tong - sent), 0);
                if (n <= 0) return false;
                sent += static_cast<size_t>(n);
            }
            daGui_ += static_cast<long long>(tong);
            data += phan;
            len -= phan;
        }
        return true;
    }

    // Trả về số byte đã giải mã thêm vào `ra`. 0 = chưa có gì (hết giờ);
    // -1 = kết nối đóng/lỗi.
    int recv(std::string* ra, int timeoutMs) {
        // Còn dữ liệu đã giải mã từ lần trước?
        if (!plain_.empty()) { *ra += plain_; int n = static_cast<int>(plain_.size()); plain_.clear(); return n; }
        while (true) {
            if (!cipher_.empty()) {
                SecBuffer sb[4];
                sb[0] = {static_cast<unsigned long>(cipher_.size()), SECBUFFER_DATA, cipher_.data()};
                sb[1] = {0, SECBUFFER_EMPTY, nullptr};
                sb[2] = {0, SECBUFFER_EMPTY, nullptr};
                sb[3] = {0, SECBUFFER_EMPTY, nullptr};
                SecBufferDesc d{SECBUFFER_VERSION, 4, sb};
                SECURITY_STATUS s = DecryptMessage(&hCtx_, &d, 0, nullptr);
                if (s == SEC_E_OK || s == SEC_I_RENEGOTIATE) {
                    std::string got;
                    std::string thua;
                    for (int i = 0; i < 4; ++i) {
                        if (sb[i].BufferType == SECBUFFER_DATA && sb[i].pvBuffer)
                            got.append(static_cast<char*>(sb[i].pvBuffer), sb[i].cbBuffer);
                        else if (sb[i].BufferType == SECBUFFER_EXTRA && sb[i].pvBuffer)
                            thua.append(static_cast<char*>(sb[i].pvBuffer), sb[i].cbBuffer);
                    }
                    cipher_.assign(thua.begin(), thua.end());
                    if (!got.empty()) { *ra += got; return static_cast<int>(got.size()); }
                    continue;  // chỉ là bản ghi điều khiển, đọc tiếp
                }
                if (s == SEC_I_CONTEXT_EXPIRED) { close(); return -1; }
                if (s != SEC_E_INCOMPLETE_MESSAGE) { close(); return -1; }
                // thiếu byte -> đọc thêm bên dưới
            }
            if (!doiVaDoc(timeoutMs)) return isOpen() ? 0 : -1;
        }
    }

    void close() {
        if (coCtx_) { DeleteSecurityContext(&hCtx_); coCtx_ = false; }
        if (coCred_) { FreeCredentialsHandle(&hCred_); coCred_ = false; }
        if (sock_ != INVALID_SOCKET) { closesocket(sock_); sock_ = INVALID_SOCKET; }
    }

private:
    static void set(std::string* e, const std::string& s) { if (e) *e = s; }

    bool doiVaDoc(int timeoutMs) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(sock_, &rf);
        timeval tv{};
        timeval* ptv = nullptr;
        if (timeoutMs >= 0) { tv.tv_sec = timeoutMs / 1000; tv.tv_usec = (timeoutMs % 1000) * 1000; ptv = &tv; }
        int r = ::select(0, &rf, nullptr, nullptr, ptv);
        if (r <= 0) return false;
        char b[16384];
        int n = ::recv(sock_, b, sizeof(b), 0);
        if (n <= 0) { close(); return false; }
        cipher_.insert(cipher_.end(), b, b + n);
        return true;
    }

    bool batTay(const std::string& host, std::string* err) {
        std::vector<char> hoso(host.begin(), host.end());
        hoso.push_back('\0');

        DWORD req = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
                    ISC_RET_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM;
        DWORD ra = 0;
        TimeStamp ts;
        SECURITY_STATUS s;

        // Lượt đầu: không có dữ liệu vào.
        {
            SecBuffer out{0, SECBUFFER_TOKEN, nullptr};
            SecBufferDesc od{SECBUFFER_VERSION, 1, &out};
            s = InitializeSecurityContextA(&hCred_, nullptr, hoso.data(), req, 0, 0, nullptr, 0,
                                           &hCtx_, &od, &ra, &ts);
            coCtx_ = true;
            if (s != SEC_I_CONTINUE_NEEDED) { set(err, "InitializeSecurityContext luot dau that bai"); return false; }
            if (out.pvBuffer) {
                bool okSend = guiTho(static_cast<char*>(out.pvBuffer), out.cbBuffer);
                FreeContextBuffer(out.pvBuffer);
                if (!okSend) { set(err, "gui token bat tay that bai"); return false; }
            }
        }

        while (true) {
            if (cipher_.empty() && !doiVaDoc(10000)) { set(err, "het gio cho token TLS"); return false; }
            SecBuffer in[2];
            in[0] = {static_cast<unsigned long>(cipher_.size()), SECBUFFER_TOKEN, cipher_.data()};
            in[1] = {0, SECBUFFER_EMPTY, nullptr};
            SecBufferDesc id{SECBUFFER_VERSION, 2, in};
            SecBuffer out[2];
            out[0] = {0, SECBUFFER_TOKEN, nullptr};
            out[1] = {0, SECBUFFER_EMPTY, nullptr};
            SecBufferDesc od{SECBUFFER_VERSION, 2, out};

            s = InitializeSecurityContextA(&hCred_, &hCtx_, hoso.data(), req, 0, 0, &id, 0, nullptr,
                                           &od, &ra, &ts);
            if (out[0].pvBuffer) {
                bool okSend = guiTho(static_cast<char*>(out[0].pvBuffer), out[0].cbBuffer);
                FreeContextBuffer(out[0].pvBuffer);
                if (!okSend) { set(err, "gui token bat tay that bai"); return false; }
            }
            if (s == SEC_E_INCOMPLETE_MESSAGE) { if (!doiVaDoc(10000)) { set(err, "het gio TLS"); return false; } continue; }
            // Byte thừa là phần thuộc bản ghi kế tiếp.
            if (in[1].BufferType == SECBUFFER_EXTRA && in[1].cbBuffer > 0) {
                std::vector<char> thua(cipher_.end() - in[1].cbBuffer, cipher_.end());
                cipher_.swap(thua);
            } else {
                cipher_.clear();
            }
            if (s == SEC_E_OK) return true;
            if (s == SEC_I_CONTINUE_NEEDED) continue;
            set(err, "bat tay TLS that bai, ma " + std::to_string(static_cast<long>(s)));
            return false;
        }
    }

    bool guiTho(const char* d, size_t n) {
        size_t sent = 0;
        while (sent < n) {
            int k = ::send(sock_, d + sent, static_cast<int>(n - sent), 0);
            if (k <= 0) return false;
            sent += static_cast<size_t>(k);
        }
        return true;
    }

    SOCKET sock_ = INVALID_SOCKET;
    CredHandle hCred_{};
    CtxtHandle hCtx_{};
    bool coCred_ = false, coCtx_ = false;
    unsigned long header_ = 0, trailer_ = 0, maxMsg_ = 16384;
    std::vector<char> cipher_;
    std::string plain_;
    long lastEnc_ = 0;
    long long daGui_ = 0;
};

}  // namespace hextls

#endif  // _WIN32
