// The real ota.cpp on the PC with a made-up flash: it can only be written where it was erased, and
// erasing and writing take as long as measured on the device (0.39.0: 230 ms per 64 KB, 11 ms per 4 KB).
#include "../../firmware/main/ota.cpp"

#include <string>
#include <vector>

namespace fake {
constexpr size_t kSector = 4096;
constexpr uint8_t kOld = 0x5A;           // what was in the partition before
esp_partition_t part = {0x4a0000, 1024 * 1024, kSector, "ota_1"};
esp_partition_t own = {0x20000, 1024 * 1024, kSector, "ota_0"};
esp_ota_img_states_t state = ESP_OTA_IMG_VALID;
size_t whole = 0;                        // length of the last complete image
int verified = 0;
std::vector<uint8_t> flash;
std::vector<bool> erased;                // per byte: erased and not written since
size_t wrote = 0;                        // position of esp_ota_write
int64_t now_us = 0, last_rest = 0, longest_work = 0;
int begins = 0, ends = 0, aborts = 0, boots = 0, shown = 0;
size_t fail_erase_at = SIZE_MAX, fail_write_at = SIZE_MAX;
esp_app_desc_t running = {.magic_word = ESP_APP_DESC_MAGIC_WORD, .version = "1.0.0", .project_name = "spulwart"};
std::vector<events::Kind> events;
diag::Ota stats;

void reset(size_t size = 1024 * 1024)
{
    part.size = size;
    flash.assign(size, kOld);
    erased.assign(size, false);
    wrote = 0;
    last_rest = now_us;
    longest_work = 0;
    begins = ends = aborts = boots = shown = 0;
    fail_erase_at = fail_write_at = SIZE_MAX;
    events.clear();
}
void work(int64_t us)
{
    now_us += us;
    longest_work = std::max(longest_work, now_us - last_rest);
}
}  // namespace fake

int64_t esp_timer_get_time() { return fake::now_us; }
void vTaskDelay(TickType_t ms)
{
    fake::now_us += static_cast<int64_t>(ms) * 1000;
    fake::last_rest = fake::now_us;
}
unsigned uxTaskGetStackHighWaterMark(void *) { return 3000; }
size_t strlcpy(char *to, const char *from, size_t cap) { return snprintf(to, cap, "%s", from); }
const esp_app_desc_t *esp_app_get_description() { return &fake::running; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *) { return &fake::part; }
const esp_partition_t *esp_ota_get_running_partition() { return &fake::own; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *, esp_ota_img_states_t *out) { return *out = fake::state, ESP_OK; }
esp_err_t esp_ota_get_partition_description(const esp_partition_t *, esp_app_desc_t *out)
{
    memcpy(out, fake::flash.data() + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof(*out));
    return out->magic_word == ESP_APP_DESC_MAGIC_WORD ? ESP_OK : ESP_FAIL;
}
esp_err_t esp_image_verify(esp_image_load_mode_t, const esp_partition_pos_t *at, esp_image_metadata_t *)
{
    fake::verified++;
    return at->offset == fake::part.address && fake::whole > 0 && fake::wrote == fake::whole ? ESP_OK : ESP_FAIL;
}
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t n)
{
    if (at % fake::kSector != 0 || n % fake::kSector != 0 || at + n > p->size) return ESP_FAIL;
    if (fake::fail_erase_at < at + n) return ESP_FAIL;
    std::fill_n(fake::flash.begin() + at, n, 0xFF);
    std::fill_n(fake::erased.begin() + at, n, true);
    fake::work(static_cast<int64_t>(n / fake::kSector) * 14400);
    return ESP_OK;
}
esp_err_t esp_ota_begin(const esp_partition_t *p, size_t size, esp_ota_handle_t *out)
{
    fake::begins++;
    *out = 7;
    return esp_partition_erase_range(p, 0, size);
}
esp_err_t esp_ota_write(esp_ota_handle_t, const void *data, size_t n)
{
    if (fake::wrote + n > fake::fail_write_at) return ESP_FAIL;
    for (size_t i = 0; i < n; i++) {
        if (!fake::erased.at(fake::wrote + i)) return ESP_FAIL;
        fake::erased[fake::wrote + i] = false;
        fake::flash[fake::wrote + i] = static_cast<const uint8_t *>(data)[i];
    }
    fake::wrote += n;
    fake::work(11000);
    return ESP_OK;
}
esp_err_t esp_ota_end(esp_ota_handle_t) { return fake::ends++, ESP_OK; }
esp_err_t esp_ota_abort(esp_ota_handle_t) { return fake::aborts++, ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) { return p == &fake::part ? (fake::boots++, ESP_OK) : ESP_FAIL; }
namespace web { bool own_layout() { return true; } }
namespace ui {
void update_begin() { fake::shown++; }
void update_end() { fake::shown--; }
}
namespace events { void add(Kind k, const With &) { fake::events.push_back(k); } }
namespace diag { void set_ota(const Ota &o) { fake::stats = o; } }

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(x) (g_checks++, (x) ? 0 : (g_failed++, printf("FAILED line %d: %s\n", __LINE__, #x)))

std::vector<uint8_t> image(size_t size, const char *project = "spulwart")
{
    std::vector<uint8_t> v(size);
    for (size_t i = 0; i < size; i++) v[i] = static_cast<uint8_t>(i * 31 + i / 4096);
    esp_app_desc_t d = {.magic_word = ESP_APP_DESC_MAGIC_WORD};
    snprintf(d.version, sizeof(d.version), "2.0.0");
    snprintf(d.project_name, sizeof(d.project_name), "%s", project);
    memcpy(v.data() + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), &d, sizeof(d));
    return v;
}

struct Course {
    int64_t first_us = -1;     // until the progress first moved
    int64_t longest_us = 0;    // longest time without any movement
};

const char *send(const std::vector<uint8_t> &v, size_t chunk, Course &c, ota::Writer &w)
{
    if (const char *e = w.open(v.size())) return e;
    const int64_t start = fake::now_us;
    int64_t moved = start;
    int percent = 0;
    for (size_t at = 0; at < v.size(); at += chunk) {
        const char *e = w.write(v.data() + at, std::min(chunk, v.size() - at));
        if (e != nullptr) return e;
        const int now = ota::progress().percent;
        if (now < percent) return "backwards";
        if (now == percent) continue;
        if (c.first_us < 0) c.first_us = fake::now_us - start;
        c.longest_us = std::max(c.longest_us, fake::now_us - moved);
        moved = fake::now_us;
        percent = now;
    }
    return percent == 100 ? w.finish() : "percent";
}

void good(size_t size, size_t chunk, size_t partition = 1024 * 1024)
{
    fake::reset(partition);
    const std::vector<uint8_t> v = image(size);
    Course c;
    ota::Writer w;
    const char *e = send(v, chunk, c, w);
    CHECK(e == nullptr);
    if (e != nullptr) printf("  size %zu, chunk %zu: %s\n", size, chunk, e);
    CHECK(std::equal(v.begin(), v.end(), fake::flash.begin()));
    // Behind the image nothing was touched, except the rest of its last sector.
    const size_t used = (size + fake::kSector - 1) / fake::kSector * fake::kSector;
    CHECK(std::all_of(fake::flash.begin() + size, fake::flash.begin() + used, [](uint8_t b) { return b == 0xFF; }));
    CHECK(std::all_of(fake::flash.begin() + used, fake::flash.end(), [](uint8_t b) { return b == fake::kOld; }));
    CHECK(fake::longest_work < 1000000);   // the idle task gets its turn (watchdog: 5 s)
    CHECK(fake::ends == 1 && fake::boots == 1 && fake::aborts == 0 && std::string(w.version()) == "2.0.0");
    CHECK(ota::progress().phase == ota::Phase::Verifying);
    w.close("test");                       // frees the way for the next case; the device would restart here
}
}  // namespace

int main()
{
    for (size_t size : {size_t{4096}, size_t{5000}, size_t{65536}, size_t{65537}, size_t{200000}, size_t{16 * 65536 - 4096}, size_t{1024 * 1024}}) {
        good(size, 4096);
        good(size, 1000);
    }
    good(100000, 100000);                  // one piece larger than an erase block
    good(300000, 4096, 300 * 1024);        // the partition is not a multiple of the block

    // As large as the real one: the progress starts at once and never stands still.
    {
        fake::reset(0x480000);
        const std::vector<uint8_t> v = image(2675680);
        Course c;
        ota::Writer w;
        const int64_t t0 = fake::now_us;
        CHECK(send(v, 4096, c, w) == nullptr);
        printf("first progress after %lld ms, longest pause %lld ms, total %lld ms\n", static_cast<long long>(c.first_us / 1000),
               static_cast<long long>(c.longest_us / 1000), static_cast<long long>((fake::now_us - t0) / 1000));
        CHECK(c.first_us >= 0 && c.first_us < 1000000 && c.longest_us < 1000000);
        CHECK(ota::busy());
        ota::Writer second;
        const char *e = second.open(1000);
        CHECK(e != nullptr && std::string(e) == "busy");
        w.close(nullptr);
        CHECK(fake::stats.erase_ms > 9000 && fake::stats.erase_ms < 11000 && fake::stats.write_ms > 7000 && std::string(fake::stats.result) == "ok");
        CHECK(ota::progress().phase == ota::Phase::Restarting && ota::busy());   // no other update until the restart
        ota::g_busy = false;
    }

    // Foreign or damaged images: nothing is erased.
    for (const bool foreign : {true, false}) {
        fake::reset();
        std::vector<uint8_t> v = image(200000, foreign ? "other" : "spulwart");
        if (!foreign) v[sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t)] ^= 1;
        Course c;
        ota::Writer w;
        const char *e = send(v, 4096, c, w);
        CHECK(e != nullptr && std::string(e) == "not_spulwart");
        w.close(e);
        CHECK(fake::begins == 0 && fake::shown == 0 && !ota::busy());
        CHECK(std::all_of(fake::flash.begin(), fake::flash.end(), [](uint8_t b) { return b == fake::kOld; }));
    }

    // Errors halfway: nothing is selected for the start, the display comes back, a new attempt works.
    for (const bool erase : {true, false}) {
        fake::reset();
        (erase ? fake::fail_erase_at : fake::fail_write_at) = 100000;
        Course c;
        ota::Writer w;
        const char *e = send(image(300000), 4096, c, w);
        CHECK(e != nullptr && std::string(e) == (erase ? "begin" : "write"));
        w.close(e);
        CHECK(fake::boots == 0 && fake::ends == 0 && fake::aborts == 1 && fake::shown == 0 && !ota::busy());
        CHECK(ota::progress().phase == ota::Phase::Failed && fake::events.size() == 1 && fake::events[0] == events::Kind::UpdateFailed);
        good(300000, 4096);
    }
    // Both places: what runs and what the device could go back to.
    {
        ota::Slot s[2];
        const auto is = [&](int i, const char *label, const char *version, ota::SlotState state) {
            return std::string(s[i].label) == label && std::string(s[i].version) == version && s[i].state == state;
        };
        fake::reset();
        ota::g_whole = ota::Whole::Unknown;
        CHECK(ota::slots(s) == 2 && is(0, "ota_0", "1.0.0", ota::SlotState::Active) && is(1, "ota_1", "", ota::SlotState::Empty));
        CHECK(!ota::start_other() && fake::boots == 0);          // safe mode has nowhere to go
        good(300000, 4096);
        fake::whole = 300000;
        fake::verified = 0;
        CHECK(ota::slots(s) == 2 && is(1, "ota_1", "2.0.0", ota::SlotState::Ready));
        CHECK(ota::slots(s) == 2 && fake::verified == 1);        // the whole image is read only once
        const int before = fake::boots;
        CHECK(ota::start_other() && fake::boots == before + 1);  // the version in the other place
        fake::state = ESP_OTA_IMG_ABORTED;
        CHECK(ota::slots(s) == 2 && is(1, "ota_1", "2.0.0", ota::SlotState::Failed));
        CHECK(!ota::start_other() && fake::boots == before + 1);   // it has failed before
        fake::state = ESP_OTA_IMG_VALID;
        std::swap(fake::own.address, fake::part.address);        // the order stays that of the partitions
        CHECK(ota::slots(s) == 2 && is(1, "ota_0", "1.0.0", ota::SlotState::Active) && is(0, "ota_1", "2.0.0", ota::SlotState::Ready));
        std::swap(fake::own.address, fake::part.address);
        // An update that breaks off leaves a readable version number, but no complete image.
        fake::reset();
        fake::fail_write_at = 100000;
        Course c;
        ota::Writer w;
        const char *e = send(image(300000), 4096, c, w);
        CHECK(ota::slots(s) == 2 && s[1].state == ota::SlotState::Broken);
        w.close(e);
        CHECK(ota::slots(s) == 2 && is(1, "ota_1", "2.0.0", ota::SlotState::Broken) && fake::verified == 2);
        for (int i = 0; i < 5; i++) CHECK(ota::slot_state_name(static_cast<ota::SlotState>(i))[0] != '\0');
    }
    {
        ota::Writer w;
        const char *e = w.open(fake::part.size + 1);
        CHECK(e != nullptr && std::string(e) == "size" && !ota::busy());
    }

    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
