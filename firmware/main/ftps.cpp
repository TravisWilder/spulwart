// FTPS client. For sources see ftps.hpp.
#include "ftps.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"

namespace ftps {
namespace {

const char *TAG = "ftps";
constexpr int kConnectTimeoutMs = 8000;
constexpr int kIoTimeoutMs = 10000;
constexpr size_t kMaxLine = 512;
// Fast Wi-Fi delivers data faster than it can be decrypted: recv() then never waits, and the core
// would be busy for the whole file. Hence a fixed pause after kBusyUs of work.
constexpr int64_t kBusyUs = 40 * 1000;
constexpr TickType_t kPause = pdMS_TO_TICKS(4);

int tcp_connect(const char *host, uint16_t port)
{
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *res = nullptr;
    char port_s[8];
    snprintf(port_s, sizeof(port_s), "%u", port);
    if (getaddrinfo(host, port_s, &hints, &res) != 0 || res == nullptr) return -1;
    const int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    // Connect with a timeout: non-blocking, then wait until the socket is writable.
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int r = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (r != 0 && errno != EINPROGRESS) {
        ::close(fd);
        return -1;
    }
    if (r != 0) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(fd, &w);
        timeval tv = {kConnectTimeoutMs / 1000, (kConnectTimeoutMs % 1000) * 1000};
        int soerr = 0;
        socklen_t len = sizeof(soerr);
        if (select(fd + 1, nullptr, &w, nullptr, &tv) != 1 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len) != 0 || soerr != 0) {
            ::close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    timeval io = {kIoTimeoutMs / 1000, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io, sizeof(io));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io, sizeof(io));
    return fd;
}

int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    const int n = send(*static_cast<int *>(ctx), buf, len, 0);
    if (n >= 0) return n;
    return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_SEND_FAILED;
}

int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    const int n = recv(*static_cast<int *>(ctx), buf, len, 0);
    if (n >= 0) return n;   // 0 = the peer has closed the connection
    return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_RECV_FAILED;
}

}  // namespace

// A TLS connection over its own socket. Lives in PSRAM (mbedTLS contexts are large).
struct Session::Tls {
    int fd = -1;
    bool ready = false;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;

    Tls()
    {
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
    }
    ~Tls()
    {
        if (ready) mbedtls_ssl_close_notify(&ssl);
        if (fd >= 0) ::close(fd);
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&conf);
    }

    // Start TLS on the already connected socket fd.
    int start(Attach attach, const mbedtls_ssl_session *resume)
    {
        int r = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                            MBEDTLS_SSL_PRESET_DEFAULT);
        if (r != 0) return r;
        if (attach(&conf) != ESP_OK) return -1;
        if ((r = mbedtls_ssl_setup(&ssl, &conf)) != 0) return r;
        mbedtls_ssl_set_hostname(&ssl, nullptr);   // printer certificate is issued to the serial number; it is verified by fingerprint
        if (resume != nullptr && (r = mbedtls_ssl_set_session(&ssl, resume)) != 0) return r;
        mbedtls_ssl_set_bio(&ssl, &fd, bio_send, bio_recv, nullptr);
        while ((r = mbedtls_ssl_handshake(&ssl)) != 0) {
            if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) return r;
        }
        ready = true;
        return 0;
    }

    bool write_all(const char *data, size_t n)
    {
        while (n > 0) {
            const int w = mbedtls_ssl_write(&ssl, reinterpret_cast<const unsigned char *>(data), n);
            if (w == MBEDTLS_ERR_SSL_WANT_WRITE || w == MBEDTLS_ERR_SSL_WANT_READ) continue;
            if (w <= 0) return false;
            data += w;
            n -= static_cast<size_t>(w);
        }
        return true;
    }
};

namespace {

Session::Tls *new_tls()
{
    void *mem = heap_caps_malloc(sizeof(Session::Tls), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return mem != nullptr ? new (mem) Session::Tls() : nullptr;
}

void delete_tls(Session::Tls *t)
{
    if (t == nullptr) return;
    t->~Tls();
    heap_caps_free(t);
}

}  // namespace

Session::Session()
{
    auto *s = static_cast<mbedtls_ssl_session *>(heap_caps_malloc(sizeof(mbedtls_ssl_session),
                                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s != nullptr) mbedtls_ssl_session_init(s);
    session_ = s;
}

Session::~Session()
{
    close();
    if (session_ != nullptr) {
        mbedtls_ssl_session_free(static_cast<mbedtls_ssl_session *>(session_));
        heap_caps_free(session_);
    }
}

void Session::fail(const char *what)
{
    err_ = what;
    ESP_LOGW(TAG, "%s", what);
}

void Session::close()
{
    if (ctl_ != nullptr) {
        int code = 0;
        if (ctl_->ready) command("QUIT", code);
        delete_tls(ctl_);
        ctl_ = nullptr;
    }
    rbuf_.clear();
}

bool Session::read_line(std::string &line)
{
    for (;;) {
        const size_t eol = rbuf_.find("\r\n");
        if (eol != std::string::npos) {
            line.assign(rbuf_, 0, eol);
            rbuf_.erase(0, eol + 2);
            return true;
        }
        if (rbuf_.size() > kMaxLine) return false;
        unsigned char buf[128];
        const int n = mbedtls_ssl_read(&ctl_->ssl, buf, sizeof(buf));
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (n <= 0) return false;
        rbuf_.append(reinterpret_cast<const char *>(buf), static_cast<size_t>(n));
    }
}

// Read the reply; may be multi-line ("123-…" to "123 …").
bool Session::reply(int &code, std::string *text)
{
    std::string line;
    if (!read_line(line) || line.size() < 3) return false;
    code = atoi(line.substr(0, 3).c_str());
    if (text != nullptr) *text = line;
    if (line.size() > 3 && line[3] == '-') {
        const std::string end = line.substr(0, 3) + " ";
        do {
            if (!read_line(line)) return false;
        } while (line.compare(0, 4, end) != 0);
    }
    return code >= 100;
}

bool Session::command(const char *line, int &code, std::string *text)
{
    if (ctl_ == nullptr) return false;
    std::string out = line;
    out += "\r\n";
    if (!ctl_->write_all(out.data(), out.size())) return false;
    return reply(code, text);
}

bool Session::open(const char *host, const char *user, const char *pass, Attach attach)
{
    close();
    host_ = host;
    attach_ = attach;
    ctl_ = new_tls();
    if (ctl_ == nullptr || session_ == nullptr) {
        fail("memory");
        return false;
    }
    ctl_->fd = tcp_connect(host, 990);
    if (ctl_->fd < 0) {
        fail("connect");
        return false;
    }
    const int r = ctl_->start(attach, nullptr);
    if (r != 0) {
        snprintf(err_buf_, sizeof(err_buf_), "tls -0x%04x", -r);
        fail(err_buf_);
        return false;
    }
    int code = 0;
    if (!reply(code, nullptr) || code != 220) {
        fail("greeting");
        return false;
    }
    std::string cmd = std::string("USER ") + user;
    if (!command(cmd.c_str(), code) || (code != 331 && code != 230)) {
        fail("user");
        return false;
    }
    if (code == 331) {
        cmd = std::string("PASS ") + pass;
        const bool ok = command(cmd.c_str(), code);
        cmd.assign(cmd.size(), '\0');   // keep the access code in memory no longer than necessary
        if (!ok || code != 230) {
            fail("login");
            return false;
        }
    }
    if (!command("PBSZ 0", code) || code != 200 || !command("PROT P", code) || code != 200) {
        fail("prot");
        return false;
    }
    if (!command("TYPE I", code) || code != 200) {
        fail("type");
        return false;
    }
    have_session_ = mbedtls_ssl_get_session(&ctl_->ssl, static_cast<mbedtls_ssl_session *>(session_)) == 0;
    err_ = "";
    return true;
}

bool Session::transfer(const char *cmd, const std::function<bool(const uint8_t *, size_t)> &sink)
{
    int code = 0;
    std::string text;
    if (!command("PASV", code, &text) || code != 227) {
        fail("pasv");
        return false;
    }
    // 227 Entering Passive Mode (h1,h2,h3,h4,p1,p2): use the address of the control connection.
    const size_t lp = text.find('(');
    int v[6] = {};
    if (lp == std::string::npos ||
        sscanf(text.c_str() + lp + 1, "%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) {
        fail("pasv");
        return false;
    }
    const uint16_t port = static_cast<uint16_t>(v[4] * 256 + v[5]);
    Tls *data = new_tls();
    if (data == nullptr) {
        fail("memory");
        return false;
    }
    data->fd = tcp_connect(host_.c_str(), port);
    if (data->fd < 0) {
        delete_tls(data);
        fail("data connect");
        return false;
    }
    if (!command(cmd, code) || (code != 150 && code != 125)) {
        delete_tls(data);
        snprintf(err_buf_, sizeof(err_buf_), "reply %d", code);
        fail(err_buf_);
        return false;
    }
    const int r = data->start(attach_, have_session_ ? static_cast<mbedtls_ssl_session *>(session_) : nullptr);
    if (r != 0) {
        delete_tls(data);
        snprintf(err_buf_, sizeof(err_buf_), "data tls -0x%04x", -r);
        fail(err_buf_);
        reply(code, nullptr);
        return false;
    }
    bool complete = false;
    bool stopped = false;
    unsigned char *buf = static_cast<unsigned char *>(heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    int64_t busy_since = esp_timer_get_time();
    while (buf != nullptr) {
        if (esp_timer_get_time() - busy_since >= kBusyUs) {
            vTaskDelay(kPause);
            busy_since = esp_timer_get_time();
        }
        const int n = mbedtls_ssl_read(&data->ssl, buf, 4096);
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || n == MBEDTLS_ERR_SSL_CONN_EOF) {
            complete = true;
            break;
        }
        if (n < 0) break;
        if (!sink(buf, static_cast<size_t>(n))) {
            stopped = true;
            break;
        }
    }
    heap_caps_free(buf);
    delete_tls(data);   // closes the data connection
    // Final reply: 226 after a complete transfer, 426/451 after an abort.
    const bool got = reply(code, nullptr);
    if (complete && got && (code == 226 || code == 250)) return true;
    if (stopped) return true;
    snprintf(err_buf_, sizeof(err_buf_), "transfer %d", got ? code : -1);
    fail(err_buf_);
    return false;
}

bool Session::list(const char *path, std::string &out, size_t max)
{
    out.clear();
    std::string cmd = std::string("LIST ") + path;
    return transfer(cmd.c_str(), [&](const uint8_t *d, size_t n) {
        const size_t take = out.size() + n > max ? max - out.size() : n;
        out.append(reinterpret_cast<const char *>(d), take);
        return out.size() < max;
    });
}

bool Session::size(const char *path, uint32_t &n)
{
    int code = 0;
    std::string text;
    const std::string cmd = std::string("SIZE ") + path;
    if (!command(cmd.c_str(), code, &text) || code != 213 || text.size() < 5) {
        snprintf(err_buf_, sizeof(err_buf_), "size %d", code);
        fail(err_buf_);
        return false;
    }
    n = static_cast<uint32_t>(strtoul(text.c_str() + 4, nullptr, 10));
    return true;
}

bool Session::retr_stream(const char *path, uint32_t offset, const std::function<bool(const uint8_t *, size_t)> &sink)
{
    int code = 0;
    if (offset > 0) {
        char rest[24];
        snprintf(rest, sizeof(rest), "REST %lu", static_cast<unsigned long>(offset));
        if (!command(rest, code) || code != 350) {
            snprintf(err_buf_, sizeof(err_buf_), "rest %d", code);
            fail(err_buf_);
            return false;
        }
    }
    const std::string cmd = std::string("RETR ") + path;
    return transfer(cmd.c_str(), sink);
}

bool Session::retr(const char *path, uint32_t offset, uint8_t *buf, size_t len, size_t &got)
{
    got = 0;
    return retr_stream(path, offset, [&](const uint8_t *d, size_t n) {
        const size_t take = got + n > len ? len - got : n;
        memcpy(buf + got, d, take);
        got += take;
        return got < len;
    });
}

}  // namespace ftps
