// For the tests of the core logic on the PC: CHECK, TEST and what several files need. Run with: tests/run.sh [test_name...]
#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "core/care.hpp"
#include "core/changes.hpp"
#include "core/crashloop.hpp"
#include "core/access.hpp"
#include "core/update.hpp"
#include "core/filament.hpp"
#include "core/bambu.hpp"
#include "core/extruder.hpp"
#include "core/gcode_layers.hpp"
#include "core/ha.hpp"
#include "core/hms.hpp"
#include "core/empty_weight.hpp"
#include "core/inventory.hpp"
#include "core/job.hpp"
#include "core/jobctl.hpp"
#include "core/autodry.hpp"
#include "core/dry.hpp"
#include "core/plug.hpp"
#include "core/json_text.hpp"
#include "core/label.hpp"
#include "core/light.hpp"
#include "core/location.hpp"
#include "core/logring.hpp"
#include "core/refill.hpp"
#include "core/ndef.hpp"
#include "core/night.hpp"
#include "core/bambu_rfid.hpp"
#include "core/events.hpp"
#include "core/openprinttag.hpp"
#include "core/pick.hpp"
#include "core/pn532.hpp"
#include "core/scale.hpp"
#include "core/ftp_list.hpp"
#include "core/slice_info.hpp"
#include "core/slot.hpp"
#include "core/staging.hpp"
#include "core/zipdir.hpp"
#include "core/roam.hpp"
#include "core/signing.hpp"
#include "core/spool.hpp"
#include "core/weigh.hpp"
#include "core/health.hpp"
#include "core/history.hpp"
#include "core/improv.hpp"
#include "core/pbkdf2.hpp"
#include "core/enough.hpp"

using namespace core;

inline int g_checks = 0, g_failed = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            g_failed++;                                                          \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

// Runs f(0) to f(n - 1) at the same time, for long series. CHECK belongs into the caller, afterwards.
template <typename F>
void parallel(int n, F f)
{
    std::vector<std::thread> threads;
    for (int i = 0; i < n; i++) threads.emplace_back(f, i);
    for (std::thread &t : threads) t.join();
}

// TEST(test_name) { ... } registers itself; the order must not matter.
struct Test {
    const char *name;
    void (*run)();
    static std::vector<Test> &all()
    {
        static std::vector<Test> list;
        return list;
    }
    Test(const char *n, void (*r)()) : name(n), run(r) { all().push_back(*this); }
};
#define TEST(name)                          \
    static void name();                     \
    static const Test reg_##name(#name, name); \
    static void name()

inline ParseError parse(const char *json, Spool &s, bool meta = false)
{
    JsonDocument doc;
    if (deserializeJson(doc, json)) return {"<json>", "invalid"};
    return from_json(doc.as<JsonObjectConst>(), s, meta);
}

inline std::vector<uint8_t> bytes(std::initializer_list<int> l)
{
    std::vector<uint8_t> v;
    for (int b : l) v.push_back(static_cast<uint8_t>(b));
    return v;
}

// Small SHA-256 and HMAC for the test only (FIPS 180-4, RFC 2104); on the device PSA does the math.
inline void sha256(const std::vector<uint8_t> &in, uint8_t out[32])
{
    static uint32_t k[64], h0[8];
    if (k[0] == 0) {   // constants: fractional parts of the roots of the first primes
        int n = 0;
        for (int p = 2; n < 64; p++) {
            bool prime = true;
            for (int q = 2; q * q <= p; q++) prime = prime && p % q != 0;
            if (!prime) continue;
            const long double c = cbrtl(p), s = sqrtl(p);
            k[n] = static_cast<uint32_t>((c - floorl(c)) * 4294967296.0L);
            if (n < 8) h0[n] = static_cast<uint32_t>((s - floorl(s)) * 4294967296.0L);
            n++;
        }
    }
    std::vector<uint8_t> m = in;
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    for (int i = 7; i >= 0; i--) m.push_back(static_cast<uint8_t>(static_cast<uint64_t>(in.size()) * 8 >> (8 * i)));
    uint32_t h[8];
    memcpy(h, h0, sizeof(h));
    const auto rr = [](uint32_t x, int n) { return x >> n | x << (32 - n); };
    for (size_t b = 0; b < m.size(); b += 64) {
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; i++) w[i] = static_cast<uint32_t>(m[b + 4 * i]) << 24 | m[b + 4 * i + 1] << 16 | m[b + 4 * i + 2] << 8 | m[b + 4 * i + 3];
        for (int i = 16; i < 64; i++) {
            w[i] = w[i - 16] + (rr(w[i - 15], 7) ^ rr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (rr(w[i - 2], 17) ^ rr(w[i - 2], 19) ^ w[i - 2] >> 10);
        }
        memcpy(v, h, sizeof(v));
        for (int i = 0; i < 64; i++) {
            const uint32_t t1 = v[7] + (rr(v[4], 6) ^ rr(v[4], 11) ^ rr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t t2 = (rr(v[0], 2) ^ rr(v[0], 13) ^ rr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 7 * sizeof(v[0]));
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    for (int i = 0; i < 32; i++) out[i] = static_cast<uint8_t>(h[i / 4] >> (24 - 8 * (i % 4)));
}
