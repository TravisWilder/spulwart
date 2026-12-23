#include "usage.hpp"

#include "diag.hpp"

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <mutex>
#include <new>
#include <string>
#include <strings.h>

#include "ams.hpp"
#include "events.hpp"
#include "core/ftp_list.hpp"
#include "core/gcode_layers.hpp"
#include "core/zipdir.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "ftps.hpp"
#include "inventory.hpp"
#include "nvs.h"
#include "printer.hpp"
#include "printjob.hpp"
#include "settings.hpp"
#include "state.hpp"

namespace usage {
namespace {

const char *TAG = "usage";
const char *kNs = "usage";
constexpr uint8_t kVersion = 1;
constexpr int kFetchAttempts = 3;
constexpr TickType_t kRetryDelay = pdMS_TO_TICKS(30000);
constexpr size_t kMaxListing = 32 * 1024;
constexpr int kMaxScan = 20;                        // look through at most this many files
constexpr int64_t kScanAfterUs = 45LL * 1000000;    // before that, the reported layer count may still be from the last print
constexpr int64_t kSettleUs = 20LL * 1000000;   // delay after connecting to the printer
constexpr int64_t kLayersWaitUs = 10LL * 60 * 1000000;   // how long a cancel waits for the G-code
// Sum from the G-code versus length from the slicer: further apart = don't use the table.
constexpr float kMinRatio = 0.6f, kMaxRatio = 1.5f;

// Saved running job (NVS blob "job").
struct Persist {
    uint8_t version = kVersion;
    core::job::Job job;
    Source source = Source::Pending;
    uint8_t count = 0;
    Line lines[kMaxLines];
    char file[64] = {};
};

struct Ctx {
    int printer = 0;
    TaskHandle_t worker = nullptr;
    std::mutex mu;
    core::job::Tracker tracker;
    Persist cur;                 // valid if tracker.active() or ending
    bool ending = false;         // end reported, accounting waits for the file
    core::job::Event end_event = core::job::Event::None;
    bool dirty = false;          // cur changed, not in NVS yet
    bool fetch_wanted = false;
    core::job::SearchRetry retry;   // print file was missing: search again later
    Record hist[kHistory];
    int hist_count = 0;
    // Consumption per layer (not in NVS, read again after a restart)
    LayerState layers_state = LayerState::None;
    core::gcode::Layers *layers = nullptr;
    uint8_t layers_ok = 0;       // bit per column: sum matches the length from the slicer
    bool layers_wanted = false;  // only read the table again (after a restart)
    int layer = 0;               // highest reported layer of the job
    int64_t ending_since_us = 0;
    char hint[128] = {};         // print file named in the start command
    int64_t hint_us = 0;
    bool scan_titled = false;
    int scan_checked = 0, scan_matches = 0;   // last scan of the files, for diagnostics
    int64_t started_us = 0;      // start of the job, 0 = was already running when the device started
#if CONFIG_SPULWART_DEV_API
    ReadTest test;               // protected by mu
#endif
};

// One per printer (PSRAM), created at startup or with the first report.
std::atomic<Ctx *> g_ctx[state::kMaxPrinters] = {};
std::mutex g_create_mu;

// One file session at a time: two TLS connections at once cost too much memory.
// Deliberately a semaphore, not a mutex: if a more important task briefly waits for the AES unit during
// the read, this task inherits its priority, and FreeRTOS only takes it back once the task holds no mutex
// at all. With a mutex held over the whole file it ran at high priority to the end, display and idle task
// got no time on core 1 any more, and the task watchdog restarted the device (up to 0.30.2).
class FilesLock {
public:
    FilesLock() { xSemaphoreTake(handle(), portMAX_DELAY); }
    ~FilesLock() { xSemaphoreGive(handle()); }
    FilesLock(const FilesLock &) = delete;
    FilesLock &operator=(const FilesLock &) = delete;

private:
    static SemaphoreHandle_t handle()
    {
        static StaticSemaphore_t mem;
        static const SemaphoreHandle_t h = [] {
            const SemaphoreHandle_t s = xSemaphoreCreateBinaryStatic(&mem);
            xSemaphoreGive(s);
            return s;
        }();
        return h;
    }
};

Ctx *ctx(int printer) { return state::valid_printer(printer) ? g_ctx[printer].load() : nullptr; }

// Name in NVS: "job", from the second printer on "job2".
struct Key {
    char text[8];
    Key(const Ctx *g, const char *name);
    operator const char *() const { return text; }
};

Key::Key(const Ctx *g, const char *name)
{
    if (g->printer == 0) {
        strlcpy(text, name, sizeof(text));
    } else {
        snprintf(text, sizeof(text), "%.5s%u", name, static_cast<unsigned>(g->printer + 1) % 10);
    }
}

// --- NVS ---------------------------------------------------------------------

void save_job_locked(Ctx *g)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, Key(g, "job"), &g->cur, sizeof(g->cur));
    nvs_commit(h);
    nvs_close(h);
    g->dirty = false;
}

void erase_job_locked(Ctx *g)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_erase_key(h, Key(g, "job"));
    nvs_commit(h);
    nvs_close(h);
    g->dirty = false;
}

uint32_t key_hash(const char *key) { return core::zip::crc32(reinterpret_cast<const uint8_t *>(key), strlen(key)); }

void set_done(Ctx *g, uint32_t hash)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    if (hash != 0) {
        nvs_set_u32(h, Key(g, "done"), hash);
    } else {
        nvs_erase_key(h, Key(g, "done"));
    }
    nvs_commit(h);
    nvs_close(h);
}

void save_history_locked(Ctx *g)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, Key(g, "hist"), g->hist, g->hist_count * sizeof(Record));
    nvs_commit(h);
    nvs_close(h);
}

void load(Ctx *g)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = sizeof(g->hist);
    if (nvs_get_blob(h, Key(g, "hist"), g->hist, &len) == ESP_OK && len % sizeof(Record) == 0) {
        g->hist_count = static_cast<int>(len / sizeof(Record));
        for (int i = 0; i < g->hist_count; i++) g->hist[i].time = std::max<int64_t>(g->hist[i].time, 0);   // from an earlier run
    }
    uint32_t done = 0;
    nvs_get_u32(h, Key(g, "done"), &done);
    Persist &p = g->cur;   // read directly into it (not onto the stack)
    len = sizeof(p);
    if (nvs_get_blob(h, Key(g, "job"), &p, &len) == ESP_OK && len == sizeof(p) && p.version == kVersion) {
        p.job.key[sizeof(p.job.key) - 1] = '\0';
        p.job.name[sizeof(p.job.name) - 1] = '\0';
        p.job.gcode_file[sizeof(p.job.gcode_file) - 1] = '\0';
        p.file[sizeof(p.file) - 1] = '\0';
        if (p.count > kMaxLines) p.count = kMaxLines;
        if (p.job.mapping_count > core::job::kMaxFilaments) p.job.mapping_count = core::job::kMaxFilaments;
        if (done != 0 && key_hash(p.job.key) == done) {
            ESP_LOGI(TAG, "Stored job was already settled");
            p = Persist{};
        } else {
            g->tracker.resume(p.job);
            // File not read yet, or access failed back then: try again.
            if (p.source == Source::NoAccess || p.source == Source::Error) p.source = Source::Pending;
            g->fetch_wanted = p.source == Source::Pending;
            if (p.source == Source::File) {
                // The grams are saved, the layer table is not: evaluate it again.
                g->layers_wanted = true;
                g->layers_state = LayerState::Pending;
            }
            ESP_LOGI(TAG, "Running job continued (%d slots)", p.count);
        }
    } else {
        p = Persist{};
    }
    nvs_close(h);
}

// --- Slots and spools --------------------------------------------------------

// Value from "mapping" -> slot key (ams::key). Encoded like "snow" of the
// extruders (community descriptions of the new protocol of the H2 series):
// AMS identifier * 256 + slot; external spool holders 0xFF00 (main, right nozzle)
// and 0xFE00 (left nozzle), i.e. the vir_slot identifier 255/254 in the high byte;
// low byte 0xFF = nothing. Only AMS slots observed on the H2C so far.
uint16_t slot_from_mapping(uint16_t v, int printer, const state::Printer &p)
{
    if (v == core::job::kNoSlot || (v & 0xFF) == 0xFF) return core::job::kNoSlot;
    const int unit = v >> 8;
    for (int i = 0; i < p.external_count; i++) {
        const int id = p.external[i].id;
        if (id >= 0 && (v == id || unit == id)) return ams::key(printer, ams::kExternalUnit, i);
    }
    return core::slot::from_printer(v, printer);
}

// Rebuild the lines from the slot mapping; known grams are kept.
void build_lines_locked(Ctx *g)
{
    Persist &c = g->cur;
    Line old[kMaxLines];
    const int old_count = c.count;
    memcpy(old, c.lines, sizeof(old));
    c.count = 0;
    state::read_printer(g->printer, [&](const state::Printer &p) {
        for (int i = 0; i < c.job.mapping_count && c.count < kMaxLines; i++) {
            const uint16_t slot = slot_from_mapping(c.job.mapping[i], g->printer, p);
            if (slot == core::job::kNoSlot) continue;
            Line &l = c.lines[c.count++];
            l = Line{};
            l.slot = slot;
            l.filament = static_cast<uint8_t>(i + 1);
            for (int k = 0; k < old_count; k++) {
                if (old[k].filament == l.filament) l.grams = old[k].grams;
            }
        }
        return 0;
    });
    for (int i = 0; i < c.count; i++) c.lines[i].spool = ams::spool_in(c.lines[i].slot);
}

// --- Accounting --------------------------------------------------------------

bool apply_to_spool(uint32_t id, float grams, bool weigh)
{
    core::Spool s;
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *p = inv.find(id)) {
            s = *p;
            found = true;
        }
    });
    if (!found) return false;
    if (weigh) {
        s.weigh_needed = true;
    } else {
        s.add_usage(grams);
    }
    if (inv::update(s) != core::Result::Ok) return false;
    if (weigh) {
        events::add(events::Kind::WeighNeeded, {.spool = id});
    } else {
        events::add(events::Kind::Used, {.spool = id, .value = static_cast<int32_t>(grams * 10 + 0.5f)});
    }
    return true;
}

void drop_layers_locked(Ctx *g)
{
    delete g->layers;
    g->layers = nullptr;
    g->layers_state = LayerState::None;
    g->layers_ok = 0;
    g->layers_wanted = false;
}

// Share of filament `filament` up to the reported layer; -1 = table not usable.
float layer_fraction_locked(Ctx *g, int filament)
{
    if (g->layers_state != LayerState::Ready || g->layers == nullptr || g->layer <= 0) return -1;
    const int col = g->layers->column_of(filament);
    if (col < 0 || !(g->layers_ok & (1u << col))) return -1;
    return g->layers->fraction(col, g->layer);
}

void push_history_locked(Ctx *g, const Record &r)
{
    const int n = g->hist_count < kHistory ? g->hist_count + 1 : kHistory;
    memmove(&g->hist[1], &g->hist[0], (n - 1) * sizeof(Record));
    g->hist[0] = r;
    g->hist_count = n;
    save_history_locked(g);
}

// Prints recorded before the clock was set get their time as soon as it is.
void date_records_locked(Ctx *g)
{
    if (std::none_of(g->hist, g->hist + g->hist_count, [](const Record &r) { return r.time < 0; })) return;
    if (!state::read([](const state::Common &s) { return s.net.time_synced; })) return;
    const int64_t started = static_cast<int64_t>(time(nullptr)) - esp_timer_get_time() / 1000000;
    for (int i = 0; i < g->hist_count; i++) {
        if (g->hist[i].time < 0) g->hist[i].time = started - 1 - g->hist[i].time;
    }
    save_history_locked(g);
}

void account_locked(Ctx *g, Outcome outcome)
{
    Persist &c = g->cur;
    const int percent = outcome == Outcome::Finished ? 100 : c.job.percent;
    Record rec;
    bool synced = false;
    state::read([&](const state::Common &s) { return synced = s.net.time_synced; });
    // Clock not set yet (e.g. the print ended during a restart): time since the start as a negative
    // number, date_records_locked() turns it into the time of day.
    rec.time = synced ? static_cast<int64_t>(time(nullptr)) : -1 - esp_timer_get_time() / 1000000;
    strlcpy(rec.name, c.job.name, sizeof(rec.name));
    rec.outcome = outcome;
    rec.source = c.source;
    rec.percent = static_cast<uint8_t>(percent < 0 ? 0 : percent > 100 ? 100 : percent);

    // First save the job as accounted for, then deduct: a restart in between loses
    // at most this one accounting, but never counts twice.
    set_done(g, key_hash(c.job.key));
    events::add(events::Kind::JobEnd, {.value = rec.percent, .printer = g->printer, .text = outcome_name(outcome)});
    for (int i = 0; i < c.count; i++) {
        Line &l = c.lines[i];
        if (l.spool == 0) l.spool = ams::spool_in(l.slot);   // assigned only during the print
        if (l.spool == 0) continue;
        const bool known = outcome != Outcome::Unknown && c.source == Source::File && l.grams >= 0;
        Item it{l.spool, 0};
        if (known) {
            float share = percent / 100.0f;
            if (outcome == Outcome::Failed) {
                const float f = layer_fraction_locked(g, l.filament);
                if (f >= 0) {
                    share = f;
                    rec.source = Source::Layers;
                }
            }
            const float g_used = l.grams * share;
            if (g_used <= 0) continue;
            if (!apply_to_spool(l.spool, g_used, false)) continue;
            it.dg = static_cast<int32_t>(g_used * 10 + 0.5f);
        } else {
            if (outcome == Outcome::Failed && percent <= 0) continue;   // nothing printed
            if (!apply_to_spool(l.spool, 0, true)) continue;
            it.dg = -1;
        }
        if (rec.count < 4) rec.items[rec.count++] = it;
    }
    ESP_LOGI(TAG, "Job settled: %s, %d %%, layer %d, source %s, %d spools", outcome_name(outcome), percent,
             g->layer, source_name(rec.source), rec.count);
    push_history_locked(g, rec);
    erase_job_locked(g);
    // Forget the start command of this job; keep a newer one (already for the next job).
    if (g->hint_us <= g->started_us + 60LL * 1000000) g->hint[0] = '\0';
    g->ending = false;
    drop_layers_locked(g);
}

Outcome outcome_of(core::job::Event e)
{
    switch (e) {
    case core::job::Event::Finished: return Outcome::Finished;
    case core::job::Event::Failed: return Outcome::Failed;
    default: return Outcome::Unknown;
    }
}

// Is the accounting still waiting for the print file or (after a cancel) for the G-code?
bool waiting_locked(Ctx *g, core::job::Event e)
{
    if (e == core::job::Event::Unknown) return false;
    if (g->cur.source == Source::Pending) return true;
    if (e == core::job::Event::Failed && g->cur.source == Source::File && g->layers_state == LayerState::Pending) {
        if (esp_timer_get_time() - g->ending_since_us < kLayersWaitUs) return true;
        ESP_LOGW(TAG, "G-code analysis takes too long: cancelled print counted by progress");
    }
    return false;
}

void finish_or_defer_locked(Ctx *g, core::job::Event e)
{
    g->ending_since_us = esp_timer_get_time();
    if (waiting_locked(g, e)) {
        // File is still being read: accounting follows after that (poll).
        g->ending = true;
        g->end_event = e;
        save_job_locked(g);
        return;
    }
    account_locked(g, outcome_of(e));
}

// The start command belongs to the running job if it came at most 10 min before the job started.
bool hint_valid_locked(Ctx *g)
{
    return g->hint[0] != '\0' && g->started_us != 0 && g->hint_us > g->started_us - 600LL * 1000000;
}

void wake_worker(Ctx *g)
{
    if (g->worker != nullptr) xTaskNotifyGive(g->worker);
}

// Search for the print file (again).
void search_locked(Ctx *g)
{
    g->cur.source = Source::Pending;
    g->cur.file[0] = '\0';
    for (int i = 0; i < g->cur.count; i++) g->cur.lines[i].grams = -1;
    drop_layers_locked(g);
    g->fetch_wanted = true;
    g->dirty = true;
    wake_worker(g);
}

void retry_search_locked(Ctx *g)
{
    const bool missing = g->tracker.active() && !g->ending &&
                         (g->cur.source == Source::NoFile || g->cur.source == Source::Error);
    if (!g->retry.due(esp_timer_get_time(), missing)) return;
    ESP_LOGI(TAG, "Print file was missing, searching again");
    search_locked(g);
}

// --- Read the print file (own task, stack in PSRAM: no NVS here) -------------

bool ends_with(const std::string &s, const char *suffix)
{
    const size_t n = strlen(suffix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; i++) {
        if (tolower(static_cast<unsigned char>(s[s.size() - n + i])) != suffix[i]) return false;
    }
    return true;
}

void add_candidate(std::vector<std::string> &out, std::string p)
{
    if (p.empty()) return;
    if (p[0] != '/') p.insert(0, "/");
    if (!printjob::safe_path(p)) return;
    for (const std::string &q : out) {
        if (q == p) return;
    }
    out.push_back(std::move(p));
}

// Where the file may be. Printed from SD/USB or uploaded by FTPS: gcode_file
// names the 3MF. Otherwise: under the job name in the root directory or in /cache.
// known: file already found for this job (may have a different name).
std::vector<std::string> candidates(const char *gcode_file, const char *name, const char *known, const char *hint)
{
    std::vector<std::string> out;
    if (*known != '\0') {
        for (const char *dir : {"/", "/cache/"}) add_candidate(out, std::string(dir) + known);
    }
    for (const char *given : {hint, gcode_file}) {
        std::string f = given;
        for (const char *prefix : {"file://", "ftp://", "/sdcard", "/mnt/sdcard", "/udisk", "/mnt/udisk"}) {
            if (f.rfind(prefix, 0) == 0) f.erase(0, strlen(prefix));
        }
        if (!ends_with(f, ".3mf")) continue;
        add_candidate(out, f);
        const size_t slash = f.rfind('/');   // different mount point
        if (slash != std::string::npos) add_candidate(out, f.substr(slash));
    }
    if (*name != '\0') {
        const std::string n = name;
        for (const char *dir : {"/", "/cache/"}) {
            if (ends_with(n, ".3mf")) {
                add_candidate(out, dir + n);
            } else {
                add_candidate(out, dir + n + ".gcode.3mf");
                add_candidate(out, dir + n + ".3mf");
            }
        }
    }
    return out;
}

bool same_material(const char *a, const char *b)
{
    // "PLA" matches "PLA Matte" or "PLA-S", but not "PETG": compare up to the shorter length.
    size_t i = 0;
    for (; a[i] != '\0' && b[i] != '\0'; i++) {
        if (toupper(static_cast<unsigned char>(a[i])) != toupper(static_cast<unsigned char>(b[i]))) return false;
    }
    return i > 0;
}

// Error of the connection (again later) rather than of the file (try the next place).
bool connection_error(const std::string &err)
{
    for (const char *p : {"connect", "tls", "greeting", "user", "login", "prot", "type", "pasv", "data",
                          "transfer", "rest", "memory", "short read"}) {
        if (err.rfind(p, 0) == 0) return true;
    }
    return false;
}

struct FetchJob {
    char key[sizeof(core::job::Job::key)];
    char gcode_file[96];
    char name[64];
    int plate;
    char file[64];   // after a restart: name of the file already found
    char hint[128];  // from the start command, otherwise empty
    int mapping_count;
    uint16_t mapping[core::job::kMaxFilaments];
    bool scan;       // look through the files if none has the name of the job
};

// Does the result still belong to the running (or just ending) job?
bool same_job_locked(Ctx *g, const char *key)
{
    return (g->tracker.active() || g->ending) && strcmp(g->cur.job.key, key) == 0;
}

// Since when the printer has been connected (esp_timer time), 0 = not connected.
int64_t printer_online_since(Ctx *g)
{
    return state::read_printer(g->printer, [](const state::Printer &p) {
        return p.link == state::PrinterLink::Online ? p.online_since_us : int64_t{0};
    });
}

// Waits until the printer is connected by MQTT (then credentials and
// certificate are loaded). false = not within max.
bool wait_online(Ctx *g, TickType_t max)
{
    const TickType_t until = xTaskGetTickCount() + max;
    for (;;) {
        if (printer_online_since(g) != 0) return true;
        if (static_cast<int32_t>(until - xTaskGetTickCount()) <= 0) return false;
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

// Does the material of each filament match what the printer reports in the mapped slot?
bool materials_fit(Ctx *g, const core::slice::Plate &plate, const FetchJob &job)
{
    return state::read_printer(g->printer, [&](const state::Printer &p) {
        for (int k = 0; k < plate.count; k++) {
            const core::slice::Filament &f = plate.filaments[k];
            if (f.used_g <= 0 || f.type[0] == '\0' || f.id < 1 || f.id > job.mapping_count) continue;
            const state::Tray *t = state::find_tray(p, job.mapping[f.id - 1]);   // raw: without the printer in the key
            if (t != nullptr && t->loaded && t->material[0] != '\0' && !same_material(t->material, f.type)) return false;
        }
        return true;
    });
}

// Jobs started from the printer's storage are named after the project, not after the file.
// In that case look through all print files: only a file whose plate, used filaments, material
// and layer count agree with the running print matches. If several match, the newest one counts,
// provided all need the same amount. If one of them contains the project title that the printer
// reports as the job name, only such files count (the title alone is not enough: all plates of a
// project share it). 1 = found, 0 = none or ambiguous,
// -1 = connection error.
int scan_files(Ctx *g, ftps::Session &s, const FetchJob &job, core::slice::Plate &best, std::string &best_path)
{
    const int layers = state::read_printer(g->printer, [](const state::Printer &p) { return p.total_layers; });
    if (job.plate <= 0 || layers <= 0 || job.mapping_count <= 0) return 0;
    time_t now = time(nullptr);
    struct tm tm = {};
    localtime_r(&now, &tm);
    const bool clock = tm.tm_year > 120;
    auto *plate = static_cast<core::slice::Plate *>(
        heap_caps_malloc(sizeof(core::slice::Plate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (plate == nullptr) return 0;
    int matches = 0, checked = 0;
    bool same = true, broken = false, best_titled = false;
    for (const char *dir : {"/", "/cache/"}) {
        std::string text;
        if (!s.list(dir, text, kMaxListing)) {
            if (connection_error(s.error()) && dir[1] == '\0') broken = true;
            continue;   // /cache does not exist on every storage
        }
        const auto files = core::ftp::parse_3mf(text.data(), text.size(), clock ? tm.tm_year + 1900 : 0,
                                                clock ? tm.tm_mon + 1 : 0);
        for (const core::ftp::File &f : files) {
            if (broken || checked >= kMaxScan) break;
            const std::string path = dir + f.name;
            if (!printjob::safe_path(path)) continue;
            checked++;
            new (plate) core::slice::Plate();
            std::string err;
            if (!printjob::read_plate(s, path.c_str(), job.plate, *plate, err)) {
                broken = connection_error(err) && err != "short read" && err != "memory";   // otherwise only this file
                continue;
            }
            if (!core::slice::same_filaments(*plate, job.mapping, job.mapping_count, core::job::kNoSlot) ||
                !materials_fit(g, *plate, job) || printjob::header_layers(s, path.c_str(), plate->index) != layers) {
                continue;
            }
            // The job name is truncated to 63 characters.
            const std::string title = printjob::project_title(s, path.c_str());
            const bool titled = !title.empty() && strncmp(title.c_str(), job.name, sizeof(job.name) - 1) == 0;
            if (best_titled && !titled) continue;
            if (titled && !best_titled) {   // the previous ones without the title no longer count
                best_titled = true;
                matches = 0;
                same = true;
            }
            if (matches++ == 0) {
                best = *plate;
                best_path = path;
            } else if (std::fabs(plate->total_g() - best.total_g()) > 0.02f * best.total_g()) {
                same = false;
            }
        }
    }
    heap_caps_free(plate);
    {
        std::lock_guard<std::mutex> lock(g->mu);
        g->scan_checked = checked;
        g->scan_matches = matches;
        g->scan_titled = best_titled;
    }
    ESP_LOGI(TAG, "%d files checked, %d match%s", checked, matches, same ? "" : ", but differ");
    if (broken && matches == 0) return -1;
    return matches > 0 && same && !broken ? 1 : 0;
}

// true = done (result stored), false = try again later.
bool fetch_once(Ctx *g, const FetchJob &job, Source &source, core::slice::Plate &plate, std::string &file, std::string &path)
{
    std::string host, code;
    if (!printer::files_access(g->printer, host, code)) {
        source = Source::NoAccess;
        return true;
    }
    const std::vector<std::string> paths = candidates(job.gcode_file, job.name, job.file, job.hint);
    ftps::Session s;
    if (!s.open(host.c_str(), "bblp", code.c_str(), printer::files_tls_attach(g->printer))) {
        ESP_LOGW(TAG, "FTPS: %s", s.error());
        source = Source::Error;
        return false;
    }
    for (const std::string &p : paths) {
        std::string err;
        if (printjob::read_plate(s, p.c_str(), job.plate, plate, err)) {
            const size_t slash = p.rfind('/');
            file = p.substr(slash == std::string::npos ? 0 : slash + 1);
            path = p;
            source = Source::File;
            s.close();
            return true;
        }
        if (connection_error(err)) {
            ESP_LOGW(TAG, "Print file: %s", err.c_str());
            source = Source::Error;
            s.close();
            return false;
        }
        // File missing ("size 550") or not a matching 3MF: next place.
    }
    source = Source::NoFile;
    bool ok = true;
    if (job.scan) {
        const int found = scan_files(g, s, job, plate, path);
        if (found > 0) {
            file = path.substr(path.rfind('/') + 1);
            source = Source::File;
        } else if (found < 0) {
            source = Source::Error;
            ok = false;
        }
    }
    s.close();
    return ok;
}

// Layer table from the G-code of the file found (separate FTPS session).
// Checks the sum per filament against the length from the slicer.
void read_layers(Ctx *g, const FetchJob &job, const std::string &path, const core::slice::Plate &plate)
{
    auto *tab = new (std::nothrow) core::gcode::Layers();
    bool ok = false;
    uint8_t mask = 0;
    for (int attempt = 0; tab != nullptr && attempt < 2 && !ok; attempt++) {
        if (attempt > 0) vTaskDelay(kRetryDelay);
        {
            std::lock_guard<std::mutex> lock(g->mu);
            if (!same_job_locked(g, job.key)) break;
        }
        std::string host, code;
        if (!printer::files_access(g->printer, host, code)) break;
        const FilesLock files;
        ftps::Session s;
        if (!s.open(host.c_str(), "bblp", code.c_str(), printer::files_tls_attach(g->printer))) {
            ESP_LOGW(TAG, "G-code: FTPS %s", s.error());
            continue;
        }
        diag::mark("gcode_start");
        std::string err;
        ok = printjob::read_layers(s, path.c_str(), plate, *tab, err);
        diag::mark("gcode_end");
        s.close();
        if (!ok) {
            ESP_LOGW(TAG, "G-code: %s", err.c_str());
            if (!connection_error(err)) break;   // the file itself is unusable: don't retry
        }
    }
    if (ok && !tab->usable()) {
        ESP_LOGW(TAG, "G-code: no usable layers (%d, M73 L %s)", tab->layer_count(),
                 tab->uses_m73() ? "yes" : "no");
        ok = false;
    }
    if (ok) {
        for (int c = 0; c < tab->columns(); c++) {
            for (int i = 0; i < plate.count; i++) {
                const core::slice::Filament &f = plate.filaments[i];
                if (f.id != tab->id_of(c)) continue;
                const float ratio = f.used_m > 0 ? tab->total_mm(c) / 1000 / f.used_m : 0;
                if (ratio >= kMinRatio && ratio <= kMaxRatio) {
                    mask |= 1u << c;
                } else {
                    ESP_LOGW(TAG, "G-code: filament %d does not match the length per slicer (factor %.2f)", f.id,
                             static_cast<double>(ratio));
                }
            }
        }
        ok = mask != 0;
    }
    std::lock_guard<std::mutex> lock(g->mu);
    if (same_job_locked(g, job.key)) {
        delete g->layers;
        g->layers = ok ? tab : nullptr;
        g->layers_ok = ok ? mask : 0;
        g->layers_state = ok ? LayerState::Ready : LayerState::Failed;
        if (ok) tab = nullptr;
    }
    delete tab;
}

#if CONFIG_SPULWART_DEV_API
// true = there was a test run to do.
bool run_read_test(Ctx *g)
{
    ReadTest t;
    {
        std::lock_guard<std::mutex> lock(g->mu);
        t = g->test;
    }
    if (t.done >= t.runs) return false;
    const UBaseType_t before = uxTaskPriorityGet(nullptr);
    if (t.prio > 0) vTaskPrioritySet(nullptr, t.prio);
    uint32_t longest[2];
    diag::gaps_reset();
    while (t.done < t.runs) {
        const int64_t t0 = esp_timer_get_time();
        std::string host, code, err = "no access";
        auto *plate = new (std::nothrow) core::slice::Plate();
        auto *tab = new (std::nothrow) core::gcode::Layers();
        bool ok = false;
        if (plate != nullptr && tab != nullptr && printer::files_access(g->printer, host, code)) {
            const FilesLock files;
            ftps::Session s;
            if (!s.open(host.c_str(), "bblp", code.c_str(), printer::files_tls_attach(g->printer))) {
                err = s.error();
            } else {
                ok = printjob::read_plate(s, t.path, t.plate, *plate, err) &&
                     printjob::read_layers(s, t.path, *plate, *tab, err);
                t.max_prio = std::max<uint32_t>(t.max_prio, uxTaskPriorityGet(nullptr));   // still holding FilesLock
            }
        }
        t.done++;
        t.ok += ok;
        t.layers = ok ? tab->layer_count() : 0;
        t.ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
        diag::gaps(nullptr, 0, longest);
        t.longest_ms = longest[1];
        strlcpy(t.error, ok ? "" : err.c_str(), sizeof(t.error));
        delete tab;
        delete plate;
        std::lock_guard<std::mutex> lock(g->mu);
        g->test = t;
    }
    vTaskPrioritySet(nullptr, before);
    return true;
}
#endif

void worker(void *arg)
{
    auto *g = static_cast<Ctx *>(arg);
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
#if CONFIG_SPULWART_DEV_API
        run_read_test(g);
#endif
        FetchJob job{};
        bool full = false;
        {
            std::lock_guard<std::mutex> lock(g->mu);
            if (!g->fetch_wanted && !g->layers_wanted) continue;
            full = g->fetch_wanted;
            g->fetch_wanted = false;
            g->layers_wanted = false;
            strlcpy(job.key, g->cur.job.key, sizeof(job.key));
            strlcpy(job.gcode_file, g->cur.job.gcode_file, sizeof(job.gcode_file));
            strlcpy(job.name, g->cur.job.name, sizeof(job.name));
            strlcpy(job.file, g->cur.file, sizeof(job.file));
            job.plate = g->cur.job.plate;
            if (hint_valid_locked(g)) strlcpy(job.hint, g->hint, sizeof(job.hint));
            job.mapping_count = g->cur.job.mapping_count;
            memcpy(job.mapping, g->cur.job.mapping, sizeof(job.mapping));
            job.scan = full && (g->started_us == 0 || esp_timer_get_time() - g->started_us >= kScanAfterUs);
        }
        Source source = Source::Pending;
        auto *plate = static_cast<core::slice::Plate *>(
            heap_caps_malloc(sizeof(core::slice::Plate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (plate == nullptr) {
            std::lock_guard<std::mutex> lock(g->mu);
            if (same_job_locked(g, job.key)) {
                if (full && g->cur.source == Source::Pending) {
                    g->cur.source = Source::Error;
                    g->dirty = true;
                }
                if (g->layers_state == LayerState::Pending) g->layers_state = LayerState::Failed;
            }
            printer::notify_usage(g->printer);
            continue;
        }
        new (plate) core::slice::Plate();
        std::string file, path;
        bool done = false;
        for (int attempt = 0; attempt < kFetchAttempts && !done; attempt++) {
            if (attempt > 0) {
                vTaskDelay(kRetryDelay);
                std::lock_guard<std::mutex> lock(g->mu);
                if (!same_job_locked(g, job.key)) break;   // different job
            }
            if (!wait_online(g, pdMS_TO_TICKS(5 * 60 * 1000))) {
                source = Source::Error;
                continue;
            }
            // Not at the same time as the TLS setup of the printer connection and the first
            // large report: both together pushed the free internal memory down to 9 KB
            // at startup (0.7.0).
            const int64_t online_for = esp_timer_get_time() - printer_online_since(g);
            if (online_for < kSettleUs) vTaskDelay(pdMS_TO_TICKS((kSettleUs - online_for) / 1000));
            diag::mark("ftps_start");
            {
                const FilesLock files;
                done = fetch_once(g, job, source, *plate, file, path);
            }
            diag::mark("ftps_end");
            // After a restart (table only): the same search must find the same file.
            if (!full && source == Source::File && strncmp(file.c_str(), job.file, sizeof(job.file) - 1) != 0) source = Source::NoFile;
        }
        bool want_layers = false;
        {
            std::lock_guard<std::mutex> lock(g->mu);
            Persist &c = g->cur;
            if (full && same_job_locked(g, job.key) && c.source == Source::Pending) {
                if (source == Source::File) {
                    // Grams per filament; compare the material with the slot.
                    bool mismatch = false;
                    state::read_printer(g->printer, [&](const state::Printer &p) {
                        for (int i = 0; i < c.count; i++) {
                            Line &l = c.lines[i];
                            l.grams = 0;
                            for (int k = 0; k < plate->count; k++) {
                                const core::slice::Filament &f = plate->filaments[k];
                                if (f.id != l.filament) continue;
                                l.grams = f.used_g;
                                const state::Tray *t = state::find_tray(p, l.slot);
                                if (f.used_g > 0 && t != nullptr && t->loaded && t->material[0] != '\0' &&
                                    f.type[0] != '\0' && !same_material(t->material, f.type)) {
                                    mismatch = true;
                                }
                            }
                        }
                        return 0;
                    });
                    if (mismatch) {
                        for (int i = 0; i < c.count; i++) c.lines[i].grams = -1;
                        source = Source::Mismatch;
                    }
                    strlcpy(c.file, file.c_str(), sizeof(c.file));
                }
                c.source = source;
                g->dirty = true;
                ESP_LOGI(TAG, "Print file: %s, %.1f g", source_name(source),
                         source == Source::File ? static_cast<double>(plate->total_g()) : 0.0);
            }
            if (same_job_locked(g, job.key)) {
                want_layers = c.source == Source::File && source == Source::File;
                g->layers_state = want_layers ? LayerState::Pending : LayerState::None;
            }
        }
        printer::notify_usage(g->printer);
        if (want_layers) {
            read_layers(g, job, path, *plate);
            printer::notify_usage(g->printer);
        }
        plate->~Plate();
        heap_caps_free(plate);
    }
}

}  // namespace

const char *source_name(Source s)
{
    switch (s) {
    case Source::Pending: return "pending";
    case Source::File: return "file";
    case Source::NoFile: return "no_file";
    case Source::Mismatch: return "mismatch";
    case Source::NoAccess: return "no_access";
    case Source::Error: return "error";
    case Source::Layers: return "layers";
    }
    return "?";
}

const char *layer_state_name(LayerState s)
{
    switch (s) {
    case LayerState::None: return "none";
    case LayerState::Pending: return "pending";
    case LayerState::Ready: return "ready";
    case LayerState::Failed: return "failed";
    }
    return "?";
}

const char *outcome_name(Outcome o)
{
    switch (o) {
    case Outcome::Finished: return "finished";
    case Outcome::Failed: return "failed";
    case Outcome::Unknown: return "unknown";
    }
    return "?";
}

namespace {
// Reads NVS: only from tasks with an internal stack.
Ctx *ensure(int printer)
{
    if (!state::valid_printer(printer)) return nullptr;
    std::lock_guard<std::mutex> lock(g_create_mu);
    if (Ctx *g = ctx(printer)) return g;
    void *mem = heap_caps_malloc(sizeof(Ctx), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (mem == nullptr) {
        ESP_LOGE(TAG, "out of memory");
        return nullptr;
    }
    Ctx *g = new (mem) Ctx();
    g->printer = printer;
    load(g);
    // Lowest priority above idle: the file can wait, display, saving, NFC and scale go first.
    // This way its pauses (ftps.cpp) belong to the idle task, which the watchdog monitors.
    xTaskCreatePinnedToCoreWithCaps(worker, "usage", 8192, g, 1, &g->worker, 1, MALLOC_CAP_SPIRAM);
    if (g->fetch_wanted) wake_worker(g);
    g_ctx[printer] = g;
    return g;
}
}  // namespace

void start()
{
    for (int i = 0; i < state::kMaxPrinters; i++) {
        if (i == 0 || !settings::get_str(settings::printer_key(settings::kPrinterHost, i).c_str()).empty()) ensure(i);
    }
}

void forget_printer(int printer)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return;
    std::lock_guard<std::mutex> lock(g->mu);
    g->tracker = {};
    g->cur = Persist{};
    g->ending = g->dirty = g->fetch_wanted = false;
    g->hist_count = 0;
    drop_layers_locked(g);
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    for (const char *k : {"job", "done", "hist"}) nvs_erase_key(h, Key(g, k));
    nvs_commit(h);
    nvs_close(h);
}

void on_report(int printer, const core::job::Report &r)
{
    Ctx *g = ensure(printer);
    if (g == nullptr) return;
    std::lock_guard<std::mutex> lock(g->mu);
    const bool was_active = g->tracker.active();
    // Remember the highest layer while the job is running (after the end the
    // printer may report 0).
    if (was_active && r.layer > g->layer) g->layer = r.layer;
    const core::job::Job before = g->tracker.job();
    const core::job::Event e = g->tracker.apply(r);
    using core::job::Event;
    switch (e) {
    case Event::Started:
        if (was_active) {
            // Previous job ended unobserved (e.g. device was off).
            g->cur.job = before;
            account_locked(g, Outcome::Unknown);
        } else if (g->ending) {
            account_locked(g, outcome_of(g->end_event));
        }
        g->cur = Persist{};
        g->cur.job = g->tracker.job();
        drop_layers_locked(g);
        g->layer = r.layer > 0 ? r.layer : 0;
        build_lines_locked(g);
        set_done(g, 0);
        save_job_locked(g);
        g->retry.reset();
        g->scan_checked = g->scan_matches = 0;
        g->started_us = esp_timer_get_time();
        g->fetch_wanted = true;
        events::add(events::Kind::JobStart, {.printer = g->printer});
        ESP_LOGI(TAG, "Job started: plate %d, %d filaments assigned", g->cur.job.plate, g->cur.count);
        for (int i = 0; i < g->cur.job.mapping_count; i++) {
            ESP_LOGI(TAG, "  Filament %d -> %04x", i + 1, g->cur.job.mapping[i]);
        }
        wake_worker(g);
        break;
    case Event::MappingChanged:
        g->cur.job.mapping_count = g->tracker.job().mapping_count;
        memcpy(g->cur.job.mapping, g->tracker.job().mapping, sizeof(g->cur.job.mapping));
        build_lines_locked(g);
        if (g->cur.source == Source::File || g->cur.source == Source::Mismatch) {
            // The mapping arrived after the read: read the file again to fill the lines.
            drop_layers_locked(g);
            g->cur.source = Source::Pending;
            g->fetch_wanted = true;
            wake_worker(g);
        }
        save_job_locked(g);
        break;
    case Event::Finished:
    case Event::Failed:
    case Event::Unknown:
        g->cur.job.percent = g->tracker.job().percent;
        finish_or_defer_locked(g, e);
        break;
    case Event::None:
        if (g->tracker.active()) {
            const int p = g->tracker.job().percent;
            if (p != g->cur.job.percent) {
                g->cur.job.percent = p;
                // Save the progress only now and then (to spare NVS): every 10 %.
                if (p % 10 == 0) g->dirty = true;
            }
        }
        break;
    }
    retry_search_locked(g);
    if (g->dirty && (g->tracker.active() || g->ending)) save_job_locked(g);
    if (g->ending && !waiting_locked(g, g->end_event)) account_locked(g, outcome_of(g->end_event));
}

void on_print_command(int printer, const char *url, const char *file)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return;
    const char *path = ends_with(url, ".3mf") ? url : file;
    const bool usable = ends_with(path, ".3mf") && strncasecmp(path, "http", 4) != 0 && strlen(path) < sizeof(g->hint);
    std::lock_guard<std::mutex> lock(g->mu);
    strlcpy(g->hint, usable ? path : "", sizeof(g->hint));
    g->hint_us = esp_timer_get_time();
    ESP_LOGI(TAG, "Print command seen, file %s", usable ? "named" : "not named");
}

void poll(int printer)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return;
    std::lock_guard<std::mutex> lock(g->mu);
    retry_search_locked(g);
    if (g->dirty && (g->tracker.active() || g->ending)) save_job_locked(g);
    if (g->ending && !waiting_locked(g, g->end_event)) account_locked(g, outcome_of(g->end_event));
    date_records_locked(g);
}

#if CONFIG_SPULWART_DEV_API
bool start_read_test(int printer, const std::string &path, int plate, int runs, int prio)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return false;
    std::lock_guard<std::mutex> lock(g->mu);
    if (g->test.done < g->test.runs) return false;
    g->test = {};
    strlcpy(g->test.path, path.c_str(), sizeof(g->test.path));
    g->test.plate = plate;
    g->test.runs = runs;
    g->test.prio = prio;
    wake_worker(g);
    return true;
}

bool read_test(int printer, ReadTest &out)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return false;
    std::lock_guard<std::mutex> lock(g->mu);
    out = g->test;
    return out.runs > 0;
}
#endif

bool refetch(int printer)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return false;
    std::lock_guard<std::mutex> lock(g->mu);
    if (!g->tracker.active() && !g->ending) return false;
    search_locked(g);
    return true;
}

Current current(int printer)
{
    Ctx *g = ctx(printer);
    Current out;
    if (g == nullptr) return out;
    std::lock_guard<std::mutex> lock(g->mu);
    out.active = g->tracker.active() || g->ending;
    if (!out.active) return out;
    const Persist &c = g->cur;
    strlcpy(out.name, c.job.name, sizeof(out.name));
    out.plate = c.job.plate;
    out.percent = c.job.percent;
    out.source = c.source;
    strlcpy(out.file, c.file, sizeof(out.file));
    strlcpy(out.gcode_file, c.job.gcode_file, sizeof(out.gcode_file));
    out.from_command = hint_valid_locked(g);
    out.scan_checked = g->scan_checked;
    out.scan_matches = g->scan_matches;
    out.scan_titled = g->scan_titled;
    out.count = c.count;
    memcpy(out.lines, c.lines, sizeof(out.lines));
    out.mapping_count = c.job.mapping_count;
    memcpy(out.mapping, c.job.mapping, sizeof(out.mapping));
    out.layers = g->layers_state;
    out.layer = g->layer;
    out.layer_count = g->layers != nullptr ? g->layers->layer_count() : 0;
    for (int i = 0; i < c.count; i++) {
        const Line &l = c.lines[i];
        if (l.grams < 0) continue;
        const float f = layer_fraction_locked(g, l.filament);
        out.live_exact[i] = f >= 0;
        out.live[i] = l.grams * (f >= 0 ? f : c.job.percent / 100.0f);
    }
    return out;
}

int used_units(int printer, int (&units)[core::job::kMaxFilaments])
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return -1;
    std::lock_guard<std::mutex> lock(g->mu);
    if (!g->tracker.active() || g->tracker.job().mapping_count <= 0) return -1;
    const auto &job = g->tracker.job();
    int n = 0, known = 0;
    for (int i = 0; i < job.mapping_count && i < core::job::kMaxFilaments; i++) {
        const uint16_t v = job.mapping[i];
        if (v == core::job::kNoSlot || (v & 0xFF) == 0xFF) continue;
        known++;
        if ((v >> 8) < 0xFE) units[n++] = v >> 8;   // 0xFE and 0xFF: external spool holders
    }
    return known > 0 ? n : -1;
}

std::vector<Record> history(int printer)
{
    Ctx *g = ctx(printer);
    std::vector<Record> out;
    if (g == nullptr) return out;
    std::lock_guard<std::mutex> lock(g->mu);
    out.assign(g->hist, g->hist + g->hist_count);
    return out;
}

}  // namespace usage
