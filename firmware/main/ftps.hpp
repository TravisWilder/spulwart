// Small FTPS client (implicit TLS) for files on the printer.
//
// Sources: RFC 959 (FTP), RFC 4217 (FTP over TLS: PBSZ, PROT P), RFC 3659
// (SIZE, REST in binary mode); Bambu printers: port 990, implicit TLS, user
// bblp, password = LAN access code (OpenBambuAPI, ftp.md). The data connection
// resumes the TLS session of the control connection (many servers require this).
//
// Sequence per transfer: PASV, TCP connection to the given port (at the
// address of the control connection), send the command, wait for 150, then TLS on
// the data connection with the saved session.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "esp_err.h"

namespace ftps {

class Session {
public:
    using Attach = esp_err_t (*)(void *mbedtls_conf);
    Session();
    ~Session();
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    // Connect and log in. attach sets up the certificate verification.
    bool open(const char *host, const char *user, const char *pass, Attach attach);
    // Directory listing (LIST), at most max bytes.
    bool list(const char *path, std::string &out, size_t max);
    bool size(const char *path, uint32_t &n);
    // Reads len bytes from offset (REST + RETR). got: bytes actually read.
    bool retr(const char *path, uint32_t offset, uint8_t *buf, size_t len, size_t &got);
    // Reads from offset and passes the data on to sink in chunks (buffer of at most
    // 4 KB). sink returns false to stop early; that is not an error.
    bool retr_stream(const char *path, uint32_t offset, const std::function<bool(const uint8_t *, size_t)> &sink);
    void close();

    // Error of the last step, e.g. "connect", "tls", "login", "pasv", "data", "reply 550".
    const char *error() const { return err_; }

    struct Tls;   // defined only in ftps.cpp

private:
    bool command(const char *line, int &code, std::string *text = nullptr);
    bool reply(int &code, std::string *text);
    bool read_line(std::string &line);
    bool transfer(const char *cmd, const std::function<bool(const uint8_t *, size_t)> &sink);
    void fail(const char *what);

    Tls *ctl_ = nullptr;
    void *session_ = nullptr;   // mbedtls_ssl_session
    bool have_session_ = false;
    Attach attach_ = nullptr;
    std::string host_;
    std::string rbuf_;
    const char *err_ = "";
    char err_buf_[24] = {};
};

}  // namespace ftps
