#include "printjob.hpp"

#include <cstring>
#include <memory>

#include "core/zipdir.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "miniz.h"   // tinfl from the ROM

namespace printjob {
namespace {

const char *TAG = "printjob";
constexpr char kSliceInfo[] = "Metadata/slice_info.config";
constexpr size_t kMaxCentral = 256 * 1024;
constexpr size_t kMaxSliceInfo = 128 * 1024;
constexpr size_t kTailGuess = 1024;   // end of file with EOCD; more only for a long comment
constexpr size_t kDict = 32768;       // Deflate window (TINFL_LZ_DICT_SIZE)

struct PsramFree {
    void operator()(void *p) const { heap_caps_free(p); }
};
using Buf = std::unique_ptr<uint8_t, PsramFree>;

Buf psram(size_t n)
{
    return Buf(static_cast<uint8_t *>(heap_caps_malloc(n > 0 ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

bool read_range(ftps::Session &s, const char *path, uint32_t off, uint8_t *buf, size_t len, std::string &err)
{
    size_t got = 0;
    if (!s.retr(path, off, buf, len, got)) {
        err = s.error();
        return false;
    }
    if (got != len) {
        err = "short read";
        return false;
    }
    return true;
}

// Decompress raw deflate data; the decompressor state (about 11 KB) is in PSRAM.
bool inflate(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len)
{
    auto *d = static_cast<tinfl_decompressor *>(heap_caps_malloc(sizeof(tinfl_decompressor),
                                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (d == nullptr) return false;
    tinfl_init(d);
    size_t in_bytes = in_len;
    size_t out_bytes = out_len;
    const tinfl_status st = tinfl_decompress(d, in, &in_bytes, out, out, &out_bytes,
                                             TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    heap_caps_free(d);
    return st == TINFL_STATUS_DONE && out_bytes == out_len;
}

// Finds the entry `name` in the 3MF: end of file, central directory.
bool locate(ftps::Session &s, const char *path, const char *name, core::zip::Entry &e, uint32_t &size,
            std::string &err)
{
    namespace zip = core::zip;
    if (!s.size(path, size)) {
        err = s.error();
        return false;
    }
    if (size < zip::kEocdSize) {
        err = "not a zip";
        return false;
    }
    // 1. End of file with the end-of-central-directory record
    zip::Eocd eocd;
    size_t tail = size < kTailGuess ? size : kTailGuess;
    Buf buf = psram(zip::kMaxTail);
    if (!buf || !read_range(s, path, size - tail, buf.get(), tail, err)) return false;
    if (!zip::find_eocd(buf.get(), tail, eocd)) {
        tail = size < zip::kMaxTail ? size : zip::kMaxTail;
        if (!read_range(s, path, size - tail, buf.get(), tail, err)) return false;
        if (!zip::find_eocd(buf.get(), tail, eocd)) {
            err = "no zip directory";
            return false;
        }
    }
    buf.reset();
    // 2. Central directory
    if (eocd.cd_size > kMaxCentral || static_cast<uint64_t>(eocd.cd_offset) + eocd.cd_size > size) {
        err = "zip directory too large";
        return false;
    }
    Buf cd = psram(eocd.cd_size);
    if (!cd || !read_range(s, path, eocd.cd_offset, cd.get(), eocd.cd_size, err)) return false;
    if (!zip::find_entry(cd.get(), eocd.cd_size, name, e)) {
        err = "no entry";
        return false;
    }
    if (static_cast<uint64_t>(e.local_offset) + zip::kLocalHeaderSize + e.compressed > size) {
        err = "bad entry";
        return false;
    }
    return true;
}

}  // namespace

bool safe_path(const std::string &p)
{
    return !p.empty() && p.size() < 200 && p.find_first_of("\r\n") == std::string::npos;
}

bool read_plate(ftps::Session &s, const char *path, int plate, core::slice::Plate &out, std::string &err)
{
    namespace zip = core::zip;
    uint32_t size = 0;
    zip::Entry e;
    if (!locate(s, path, kSliceInfo, e, size, err)) {
        if (err == "no entry") err = "no slice_info";
        return false;
    }
    if (e.size > kMaxSliceInfo || e.compressed > kMaxSliceInfo || !zip::sizes_fit(e)) {
        err = "slice_info unsupported";
        return false;
    }
    // Local header and data in one piece (the header is at most 30 + 64 KB + 64 KB,
    //    in practice less than 100 bytes; add a generous 1 KB and load more if needed).
    size_t want = zip::kLocalHeaderSize + 1024 + e.compressed;
    if (static_cast<uint64_t>(e.local_offset) + want > size) want = size - e.local_offset;
    Buf raw = psram(want);
    if (!raw || !read_range(s, path, e.local_offset, raw.get(), want, err)) return false;
    const size_t lh = zip::local_header_size(raw.get(), want);
    if (lh == 0 || lh + e.compressed > want) {
        err = "bad local header";
        return false;
    }
    Buf xml = psram(e.size + 1);
    if (!xml) {
        err = "memory";
        return false;
    }
    if (e.method == 0) {
        memcpy(xml.get(), raw.get() + lh, e.size);
    } else if (!inflate(raw.get() + lh, e.compressed, xml.get(), e.size)) {
        err = "inflate";
        return false;
    }
    raw.reset();
    if (zip::crc32(xml.get(), e.size) != e.crc) {
        err = "crc";
        return false;
    }
    if (!core::slice::parse(reinterpret_cast<const char *>(xml.get()), e.size, plate, out)) {
        err = "plate not found";
        return false;
    }
    ESP_LOGI(TAG, "Plate %d: %d filaments, %.1f g", out.index, out.count, static_cast<double>(out.total_g()));
    return true;
}

namespace {
// Start of an entry, decompressed (at most kHeadOut bytes), without reading all of it. 0 = not readable.
constexpr size_t kHeadIn = 8 * 1024, kHeadOut = 16 * 1024;
size_t read_head(ftps::Session &s, const char *path, const char *name, Buf &out)
{
    namespace zip = core::zip;
    uint32_t size = 0;
    zip::Entry e;
    std::string err;
    if (!locate(s, path, name, e, size, err) || (e.method != 0 && e.method != 8)) return 0;
    const size_t want = size - e.local_offset < kHeadIn ? size - e.local_offset : kHeadIn;
    Buf raw = psram(want);
    if (!raw || !read_range(s, path, e.local_offset, raw.get(), want, err)) return 0;
    const size_t lh = zip::local_header_size(raw.get(), want);
    if (lh == 0 || lh >= want) return 0;
    const size_t avail = want - lh < e.compressed ? want - lh : e.compressed;
    out = psram(kHeadOut);
    if (!out) return 0;
    if (e.method == 0) {
        memcpy(out.get(), raw.get() + lh, avail);
        return avail;
    }
    auto *dec = static_cast<tinfl_decompressor *>(
        heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (dec == nullptr) return 0;
    tinfl_init(dec);
    size_t in_bytes = avail, out_bytes = kHeadOut;
    const tinfl_status st = tinfl_decompress(dec, raw.get() + lh, &in_bytes, out.get(), out.get(), &out_bytes,
                                             TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF | TINFL_FLAG_HAS_MORE_INPUT);
    heap_caps_free(dec);
    return st >= 0 ? out_bytes : 0;
}
}  // namespace

int header_layers(ftps::Session &s, const char *path, int plate_index)
{
    char name[40];
    snprintf(name, sizeof(name), "Metadata/plate_%d.gcode", plate_index > 0 ? plate_index : 1);
    Buf head;
    const size_t n = read_head(s, path, name, head);
    return n > 0 ? core::gcode::header_layers(reinterpret_cast<const char *>(head.get()), n) : 0;
}

std::string project_title(ftps::Session &s, const char *path)
{
    Buf head;
    std::string title;
    const size_t n = read_head(s, path, "3D/3dmodel.model", head);
    if (n > 0) core::slice::model_title(reinterpret_cast<const char *>(head.get()), n, title);
    return title;
}

bool read_layers(ftps::Session &s, const char *path, const core::slice::Plate &plate, core::gcode::Layers &out,
                 std::string &err)
{
    namespace zip = core::zip;
    char name[40];
    snprintf(name, sizeof(name), "Metadata/plate_%d.gcode", plate.index > 0 ? plate.index : 1);
    uint32_t size = 0;
    zip::Entry e;
    if (!locate(s, path, name, e, size, err)) {
        if (err == "no entry") err = "no gcode";
        return false;
    }
    if (e.method != 0 && e.method != 8) {
        err = "gcode unsupported";
        return false;
    }
    // Local header: the length of the name and the extra field is only given there.
    uint8_t lh_buf[zip::kLocalHeaderSize + 512];
    size_t lh_want = sizeof(lh_buf);
    if (static_cast<uint64_t>(e.local_offset) + lh_want > size) lh_want = size - e.local_offset;
    if (!read_range(s, path, e.local_offset, lh_buf, lh_want, err)) return false;
    const size_t lh = zip::local_header_size(lh_buf, lh_want);
    if (lh == 0 || static_cast<uint64_t>(e.local_offset) + lh + e.compressed > size) {
        err = "bad local header";
        return false;
    }

    int ids[core::gcode::kMaxColumns];
    int n = 0;
    for (int i = 0; i < plate.count && n < core::gcode::kMaxColumns; i++) {
        if (plate.filaments[i].used_g > 0) ids[n++] = plate.filaments[i].id;
    }
    out.reset(ids, n);

    // Decompress with a ring buffer (32 KB window); state and buffer in PSRAM.
    tinfl_decompressor *dec = nullptr;
    Buf dict;
    if (e.method == 8) {
        dec = static_cast<tinfl_decompressor *>(
            heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        dict = psram(kDict);
        if (dec == nullptr || !dict) {
            heap_caps_free(dec);
            err = "memory";
            return false;
        }
        tinfl_init(dec);
    }
    uint32_t remaining = e.compressed;
    uint32_t crc = 0;
    uint32_t produced = 0;
    size_t dict_ofs = 0;
    bool done = false;
    bool bad = false;
    auto emit = [&](const uint8_t *d, size_t len) {
        out.feed(reinterpret_cast<const char *>(d), len);
        crc = zip::crc32(d, len, crc);
        produced += len;
    };
    const int64_t t0 = esp_timer_get_time();
    const bool ok = s.retr_stream(path, e.local_offset + lh, [&](const uint8_t *d, size_t len) {
        const size_t take = len < remaining ? len : remaining;
        remaining -= take;
        if (dec == nullptr) {
            emit(d, take);
            done = remaining == 0;
            return !done;
        }
        const bool more = remaining > 0;
        const uint8_t *in = d;
        size_t avail = take;
        for (;;) {
            size_t in_bytes = avail;
            size_t out_bytes = kDict - dict_ofs;
            const tinfl_status st = tinfl_decompress(dec, in, &in_bytes, dict.get(), dict.get() + dict_ofs,
                                                     &out_bytes, more ? TINFL_FLAG_HAS_MORE_INPUT : 0);
            in += in_bytes;
            avail -= in_bytes;
            if (out_bytes > 0) {
                emit(dict.get() + dict_ofs, out_bytes);
                dict_ofs = (dict_ofs + out_bytes) & (kDict - 1);
            }
            if (st == TINFL_STATUS_DONE) {
                done = true;
                break;
            }
            if (st < 0) {
                bad = true;
                break;
            }
            if (st == TINFL_STATUS_HAS_MORE_OUTPUT) continue;
            if (avail > 0 && (in_bytes > 0 || out_bytes > 0)) continue;   // rest of this chunk
            break;   // needs the next chunk
        }
        return !done && !bad && remaining > 0;
    });
    heap_caps_free(dec);
    out.finish();
    if (!ok) {
        err = s.error();
        return false;
    }
    if (bad) {
        err = "inflate";
        return false;
    }
    if (!done || produced != e.size) {
        err = "short read";
        return false;
    }
    if (crc != e.crc) {
        err = "crc";
        return false;
    }
    const int ms = static_cast<int>((esp_timer_get_time() - t0) / 1000);
    ESP_LOGI(TAG, "G-code plate %d: %lu KB in %d ms, %d layers (%s), %lu tool changes", plate.index,
             static_cast<unsigned long>(produced / 1024), ms, out.layer_count(), out.uses_m73() ? "M73 L" : "comments",
             static_cast<unsigned long>(out.stats().tool_changes));
    for (int c = 0; c < out.columns(); c++) {
        float used_m = 0;
        for (int i = 0; i < plate.count; i++) {
            if (plate.filaments[i].id == out.id_of(c)) used_m = plate.filaments[i].used_m;
        }
        ESP_LOGI(TAG, "  Filament %d: %.2f m per G-code, %.2f m per slicer", out.id_of(c),
                 static_cast<double>(out.total_mm(c) / 1000), static_cast<double>(used_m));
    }
    return true;
}

}  // namespace printjob
