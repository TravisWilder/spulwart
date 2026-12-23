// Read-only access to the SD card, e.g. to download old data.
//   GET /api/sd/list?dir=/path     entries of a folder
//   GET /api/sd/file?path=/path    download a file
// Paths are relative to the card, without "..".
#include <dirent.h>
#include <sys/stat.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "json_alloc.hpp"
#include "backup.hpp"
#include "esp_heap_caps.h"
#include "web_internal.hpp"

namespace web::internal {
namespace {

constexpr const char *kMount = "/sd";

// URL decoding of the query parameter (httpd returns it raw).
std::string url_decode(const char *s)
{
    std::string out;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '%' && s[i + 1] && s[i + 2]) {
            char hex[3] = {s[i + 1], s[i + 2], 0};
            out += static_cast<char>(strtol(hex, nullptr, 16));
            i += 2;
        } else {
            out += s[i] == '+' ? ' ' : s[i];
        }
    }
    return out;
}

// Returns the full path, or "" for invalid input.
std::string sd_path(httpd_req_t *req, const char *key)
{
    char query[320] = {};
    char raw[256] = {};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, key, raw, sizeof(raw)) != ESP_OK) {
        return std::string(kMount);
    }
    const std::string p = url_decode(raw);
    if (p.empty() || p[0] != '/' || p.find("..") != std::string::npos || p.find('\\') != std::string::npos) {
        return {};
    }
    std::string full = std::string(kMount) + p;
    while (full.size() > strlen(kMount) && full.back() == '/') full.pop_back();
    return full;
}

esp_err_t get_list(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    if (!backup::sd_info().mounted) return send_error(req, "404 Not Found", "no_card");
    const std::string dir = sd_path(req, "dir");
    if (dir.empty()) return send_error(req, "400 Bad Request", "path");
    DIR *d = opendir(dir.c_str());
    if (d == nullptr) return send_error(req, "404 Not Found", "not_found");
    JsonDocument doc(json_alloc());
    doc["dir"] = dir.size() > strlen(kMount) ? dir.substr(strlen(kMount)) : "/";
    JsonArray arr = doc["entries"].to<JsonArray>();
    int n = 0;
    while (struct dirent *e = readdir(d)) {
        if (++n > 500) break;
        JsonObject o = arr.add<JsonObject>();
        o["name"] = e->d_name;
        struct stat st;
        const std::string full = dir + "/" + e->d_name;
        const bool is_dir = e->d_type == DT_DIR;
        o["dir"] = is_dir;
        if (!is_dir && stat(full.c_str(), &st) == 0) o["size"] = st.st_size;
    }
    closedir(d);
    return send_json(req, doc);
}

esp_err_t get_file(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    if (!backup::sd_info().mounted) return send_error(req, "404 Not Found", "no_card");
    const std::string path = sd_path(req, "path");
    if (path.empty() || path == kMount) return send_error(req, "400 Bad Request", "path");
    FILE *f = fopen(path.c_str(), "rb");
    if (f == nullptr) return send_error(req, "404 Not Found", "not_found");

    const char *name = strrchr(path.c_str(), '/') + 1;
    std::string disp = "attachment; filename=\"";
    for (const char *c = name; *c; c++) disp += (*c == '"' || static_cast<unsigned char>(*c) < 0x20) ? '_' : *c;
    disp += "\"";
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", disp.c_str());
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    constexpr size_t kChunk = 4096;
    char *buf = static_cast<char *>(heap_caps_malloc(kChunk, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    esp_err_t err = buf != nullptr ? ESP_OK : ESP_ERR_NO_MEM;
    size_t n;
    while (err == ESP_OK && (n = fread(buf, 1, kChunk, f)) > 0) {
        err = httpd_resp_send_chunk(req, buf, n);
    }
    free(buf);
    fclose(f);
    if (err != ESP_OK) return ESP_FAIL;
    return httpd_resp_send_chunk(req, nullptr, 0);
}

}  // namespace

void register_sd(httpd_handle_t server)
{
    httpd_uri_t list = {};
    list.uri = "/api/sd/list";
    list.method = HTTP_GET;
    list.handler = get_list;
    httpd_register_uri_handler(server, &list);
    httpd_uri_t file = {};
    file.uri = "/api/sd/file";
    file.method = HTTP_GET;
    file.handler = get_file;
    httpd_register_uri_handler(server, &file);
}

}  // namespace web::internal
