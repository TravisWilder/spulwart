#include "https.hpp"

#include <cstring>
#include <ctime>
#include <vector>

#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"
#include "settings.hpp"

namespace https {
namespace {

const char *TAG = "https";
constexpr int64_t kDay = 24 * 3600;
constexpr int64_t kValidDays = 800;   // Safari rejects more than 825 days
constexpr int64_t kFallbackTime = 1798761600;   // 2027-01-01, if the clock is not set yet
constexpr const char *kCert = "tls_cert";
constexpr const char *kKey = "tls_key";
constexpr const char *kHost = "tls_host";

bool clock_set() { return time(nullptr) > 1700000000; }

void wipe(std::string &s)
{
    volatile char *p = s.data();
    for (size_t i = 0; i < s.size(); i++) p[i] = 0;
    s.clear();
}

std::string stamp(int64_t t)
{
    const time_t tt = static_cast<time_t>(t);
    struct tm tm_utc;
    gmtime_r(&tt, &tm_utc);
    char buf[16];
    strftime(buf, sizeof(buf), "%Y%m%d%H%M%S", &tm_utc);
    return buf;
}

bool generate(const std::string &host, Identity &out)
{
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_SIGN_MESSAGE | PSA_KEY_USAGE_EXPORT);
    psa_set_key_algorithm(&attr, PSA_ALG_ECDSA(PSA_ALG_ANY_HASH));
    psa_key_id_t id = 0;
    if (psa_generate_key(&attr, &id) != PSA_SUCCESS) return false;

    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    mbedtls_x509write_cert crt;
    mbedtls_x509write_crt_init(&crt);

    const std::string dns = host + ".local";
    const std::string subject = "CN=" + dns + ",O=Spulwart";
    mbedtls_x509_san_list san_dns = {};
    san_dns.node.type = MBEDTLS_X509_SAN_DNS_NAME;
    san_dns.node.san.unstructured_name.p = reinterpret_cast<unsigned char *>(const_cast<char *>(dns.data()));
    san_dns.node.san.unstructured_name.len = dns.size();
    uint8_t serial[16];
    esp_fill_random(serial, sizeof(serial));
    serial[0] = (serial[0] & 0x7F) | 0x40;   // positive and without a leading zero
    const int64_t base = clock_set() ? time(nullptr) : kFallbackTime;
    // One day back, so that clocks running slightly behind accept the certificate.
    const std::string from = stamp(base - (clock_set() ? kDay : 60 * kDay)), until = stamp(base - kDay + kValidDays * kDay);

    std::vector<unsigned char> buf(2048);
    bool ok = mbedtls_pk_copy_from_psa(id, &pk) == 0 && mbedtls_pk_write_key_pem(&pk, buf.data(), buf.size()) == 0;
    if (ok) out.key = reinterpret_cast<const char *>(buf.data());
    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&crt, &pk);
    mbedtls_x509write_crt_set_issuer_key(&crt, &pk);
    ok = ok && mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial)) == 0 &&
         mbedtls_x509write_crt_set_validity(&crt, from.c_str(), until.c_str()) == 0 &&
         mbedtls_x509write_crt_set_subject_name(&crt, subject.c_str()) == 0 &&
         mbedtls_x509write_crt_set_issuer_name(&crt, subject.c_str()) == 0 &&
         mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1) == 0 &&
         mbedtls_x509write_crt_set_key_usage(&crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE) == 0 &&
         mbedtls_x509write_crt_set_subject_alternative_name(&crt, &san_dns) == 0;
    if (ok) {
        std::fill(buf.begin(), buf.end(), 0);
        ok = mbedtls_x509write_crt_pem(&crt, buf.data(), buf.size()) == 0;
        if (ok) out.cert = reinterpret_cast<const char *>(buf.data());
    }
    volatile unsigned char *p = buf.data();
    for (size_t i = 0; i < buf.size(); i++) p[i] = 0;
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&pk);
    psa_destroy_key(id);
    if (!ok) {
        wipe(out.key);
        out.cert.clear();
    }
    return ok;
}

// Expiry and fingerprint; false = not readable.
bool inspect(const std::string &pem, Info &out)
{
    mbedtls_x509_crt crt;
    mbedtls_x509_crt_init(&crt);
    bool ok = !pem.empty() && mbedtls_x509_crt_parse(&crt, reinterpret_cast<const unsigned char *>(pem.c_str()), pem.size() + 1) == 0;
    uint8_t hash[32];
    size_t n = 0;
    ok = ok && psa_hash_compute(PSA_ALG_SHA_256, crt.raw.p, crt.raw.len, hash, sizeof(hash), &n) == PSA_SUCCESS;
    if (ok) {
        out.fingerprint.clear();
        for (size_t i = 0; i < sizeof(hash); i++) {
            char hex[4];
            snprintf(hex, sizeof(hex), "%02X%s", hash[i], i + 1 < sizeof(hash) ? ":" : "");
            out.fingerprint += hex;
        }
        // Days since 1970 from the date (Gregorian); newlib has no timegm.
        const mbedtls_x509_time &t = crt.valid_to;
        const int y = t.year - (t.mon <= 2 ? 1 : 0), era = y / 400, yoe = y - era * 400;
        const int doy = (153 * (t.mon + (t.mon > 2 ? -3 : 9)) + 2) / 5 + t.day - 1;
        const int64_t days = era * 146097LL + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
        out.until = days * kDay + t.hour * 3600 + t.min * 60 + t.sec;
    }
    mbedtls_x509_crt_free(&crt);
    return ok;
}

}  // namespace

bool enabled() { return settings::get_str(settings::kHttps) == "1"; }
esp_err_t set_enabled(bool on) { return settings::set_str(settings::kHttps, on ? "1" : ""); }

bool identity(Identity &out)
{
    const std::string host = settings::get_str(settings::kHostname, settings::kDefaultHostname);
    out.cert = settings::private_str(kCert);
    out.key = settings::private_str(kKey);
    Info i;
    const bool usable = !out.key.empty() && settings::private_str(kHost) == host && inspect(out.cert, i) &&
                        (!clock_set() || i.until > time(nullptr) + 30 * kDay);
    if (usable) return true;
    if (!generate(host, out)) {
        ESP_LOGE(TAG, "Certificate not created");
        return false;
    }
    if (settings::set_private_str(kKey, out.key) != ESP_OK || settings::set_private_str(kCert, out.cert) != ESP_OK ||
        settings::set_private_str(kHost, host) != ESP_OK) {
        ESP_LOGW(TAG, "Certificate not saved, only valid until the restart");
    }
    ESP_LOGI(TAG, "New certificate for %s.local", host.c_str());
    return true;
}

void forget()
{
    settings::set_private_str(kCert, "");
    settings::set_private_str(kKey, "");
}

Info info()
{
    Info i;
    inspect(settings::private_str(kCert), i);
    return i;
}

}  // namespace https
