// Sources: ESP-IDF documentation (FreeRTOS queues, VFS), esp_littlefs
// (joltwallet/esp_littlefs, README).
#include "inventory.hpp"
#include "core/bambu.hpp"
#include "core/empty_weight.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>
#include <mutex>

#include "core/changes.hpp"
#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "history.hpp"
#include "psram.hpp"
#include "settings.hpp"

namespace inv {
namespace {

const char *TAG = "inventory";
constexpr const char *kBase = "/data";
constexpr const char *kSnapshot = "/data/spools.jsonl";
constexpr const char *kSnapshotTmp = "/data/spools.tmp";
constexpr const char *kLog = "/data/spools.log";
constexpr size_t kCompactAfter = 200;     // log lines
constexpr size_t kMaxLine = 8192;   // longest one: the order of 100 locations, 3.8 KB, more with quotes in the names
constexpr int kFillMax = 20;              // changes at a time, well below the length of the queue

struct Item {
    char *line;            // nullptr = compact only
    bool wake = false;     // … not even that: a history has something to write
};

std::mutex g_mu;    // protects g_inv and g_next
core::Inventory *g_inv = nullptr;
std::atomic<bool> g_reuse{false};
std::function<void(std::vector<uint32_t> &)> g_collect;
constexpr int64_t kRestUs = 10LL * 60 * 1000 * 1000;
struct Removed {
    uint32_t id = 0;
    int64_t at = 0;
};
Removed g_removed[32];   // the latest ones, under g_mu
size_t g_removed_next = 0;
core::Changes *g_changes = nullptr;   // under g_mu, like g_inv
core::Spool *g_before = nullptr;      // under g_mu: the spool before a change, for its history
QueueHandle_t g_queue = nullptr;
std::atomic<uint32_t> g_generation{0};
std::atomic<size_t> g_log_lines{0};
bool g_mounted = false;
// Counting them takes the longer the more files there are (a quarter of a second with 1000 histories): not for
// every request, only now and then in "store".
constexpr int64_t kCountUs = 10LL * 60 * 1000 * 1000;
std::atomic<size_t> g_fs_total{0}, g_fs_used{0};
std::atomic<bool> g_woken{false};
int g_bad_lines = 0;

int64_t now_s()
{
    const time_t t = time(nullptr);
    return t > 1700000000 ? static_cast<int64_t>(t) : 0;
}

char *psram_strdup(const std::string &s)
{
    char *p = static_cast<char *>(heap_caps_malloc(s.size() + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (p == nullptr) p = static_cast<char *>(malloc(s.size() + 1));
    if (p != nullptr) memcpy(p, s.c_str(), s.size() + 1);
    return p;
}

// g_mu is held. spool: the one this line changes, 0 = none, kAllSpools = possibly every one.
constexpr uint32_t kAllSpools = UINT32_MAX;

void enqueue(const std::string &line, uint32_t spool)
{
    const uint32_t generation = ++g_generation;
    if (spool == kAllSpools) g_changes->note_all(generation);
    else g_changes->note(generation, spool);
    Item it{psram_strdup(line)};
    if (it.line == nullptr || xQueueSend(g_queue, &it, pdMS_TO_TICKS(1000)) != pdTRUE) {
        // Should never happen. If it does, at least save it with the next compaction.
        free(it.line);
        Item c{nullptr};
        xQueueSend(g_queue, &c, 0);
        ESP_LOGE(TAG, "Change not added to the journal");
    }
}

void log_spool(const core::Spool &s) { enqueue(core::put_line(s), s.id); }

// g_mu is held. Before a change and after it: what is worth an entry in the history of the spool.
void remember(uint32_t id)
{
    const core::Spool *s = g_inv->find(id);
    if (s != nullptr) *g_before = *s;
    else g_before->id = 0;
}
void tell(const core::Spool &now, bool weighing_undone = false)
{
    if (g_before->id != now.id) return;
    core::history::compare(*g_before, now, weighing_undone, [&](const history::Entry &e) { history::add(now.id, e); });
}

void wake()
{
    if (g_woken.exchange(true)) return;
    const Item it{nullptr, true};
    if (xQueueSend(g_queue, &it, 0) != pdTRUE) g_woken = false;   // full: "store" looks anyway once it is empty
}

void count_space()
{
    size_t total = 0, used = 0;
    if (!g_mounted || esp_littlefs_info("storage", &total, &used) != ESP_OK) return;
    g_fs_total = total;
    g_fs_used = used;
}

// Numbers that must not be given out again yet. Before taking g_mu.
std::vector<uint32_t> blocked_numbers()
{
    std::vector<uint32_t> out;
    if (g_collect) g_collect(out);
    std::lock_guard<std::mutex> lock(g_mu);
    const int64_t now = esp_timer_get_time();
    for (const Removed &r : g_removed) {
        if (r.id != 0 && now - r.at < kRestUs) out.push_back(r.id);
    }
    return out;
}

// Reads a file line by line; returns the number of lines read.
template <typename F>
size_t for_each_line(const char *path, F fn)
{
    FILE *f = fopen(path, "r");
    if (f == nullptr) return 0;
    char *buf = static_cast<char *>(heap_caps_malloc(kMaxLine, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    size_t n = 0;
    while (buf != nullptr && fgets(buf, kMaxLine, f) != nullptr) {
        size_t len = strlen(buf);
        if (len > 0 && buf[len - 1] == '\n') {
            buf[--len] = '\0';
        } else if (!feof(f)) {
            // line too long: skip the rest
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            g_bad_lines++;
            continue;
        }
        n++;
        if (!fn(std::string_view(buf, len))) g_bad_lines++;
    }
    free(buf);
    fclose(f);
    return n;
}

// Spools changed while this runs have their line in the queue: it is appended to the log afterwards.
bool write_snapshot_file(FILE *f, bool yield)
{
    uint32_t next_id = 0;
    read([&](const core::Inventory &i) { next_id = i.next_id(); });
    const core::Inventory::LocList locs = locations();
    if (fprintf(f, "%s\n", core::snapshot_header(next_id).c_str()) < 0) return false;
    for (const core::Location &l : locs) {
        if (fprintf(f, "%s\n", core::location_line(l).c_str()) < 0) return false;
    }
    size_t i = 0;
    return each_spool([&](const core::Spool &s) {
        if (fprintf(f, "%s\n", core::spool_line(s).c_str()) < 0) return false;
        // Yield now and then: long flash write phases would slow down display and network.
        if (yield && ++i % 16 == 0) vTaskDelay(pdMS_TO_TICKS(2));
        return true;
    });
}

bool compact()
{
    FILE *f = fopen(kSnapshotTmp, "w");
    if (f == nullptr) return false;
    bool ok = write_snapshot_file(f, true);
    ok = fflush(f) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(kSnapshotTmp, kSnapshot) != 0) {
        unlink(kSnapshotTmp);
        ESP_LOGE(TAG, "Snapshot not written");
        return false;
    }
    // Lines still waiting in the queue are appended afterwards; they are
    // already contained in the snapshot and can be replayed.
    FILE *l = fopen(kLog, "w");
    if (l != nullptr) fclose(l);
    g_log_lines = 0;
    read([](const core::Inventory &i) {
        ESP_LOGI(TAG, "Snapshot written (%u spools, %u locations)", static_cast<unsigned>(i.size()), static_cast<unsigned>(i.locations().size()));
    });
    return true;
}

void store_task(void *)
{
    int64_t counted = esp_timer_get_time();
    bool changed = false;
    for (;;) {
        Item it;
        if (xQueueReceive(g_queue, &it, portMAX_DELAY) != pdTRUE) continue;
        bool want_compact = it.line == nullptr && !it.wake;
        changed = changed || !it.wake;
        if (it.line != nullptr) {
            FILE *f = fopen(kLog, "a");
            bool ok = f != nullptr && fprintf(f, "%s\n", it.line) >= 0;
            if (f != nullptr) ok = fclose(f) == 0 && ok;
            free(it.line);
            if (ok) {
                g_log_lines++;
            } else {
                ESP_LOGE(TAG, "Journal line not written");
                want_compact = true;
            }
        }
        if (want_compact || g_log_lines >= kCompactAfter) {
            // Process further waiting lines first, then compact once.
            if (uxQueueMessagesWaiting(g_queue) == 0) compact();
            else if (want_compact) {
                Item c{nullptr};
                xQueueSend(g_queue, &c, 0);
            }
        }
        // The inventory comes first, its history once nothing else is waiting.
        if (uxQueueMessagesWaiting(g_queue) != 0) continue;
        g_woken = false;
        changed = (g_mounted && history::flush()) || changed;
        if (changed && esp_timer_get_time() - counted >= kCountUs) {
            count_space();
            counted = esp_timer_get_time();
            changed = false;
        }
    }
}

// Create missing locations from the location names of the spools and write them to the log.
// Call with the lock held.
void adopt_locked()
{
    const size_t n = g_inv->adopt_locations();
    const auto &locs = g_inv->locations();
    for (size_t i = locs.size() - n; i < locs.size(); i++) {
        ESP_LOGI(TAG, "Storage location created from spool data");
        enqueue(core::loc_put_line(locs[i], "", now_s()), 0);
    }
}

}  // namespace

esp_err_t start()
{
    // Not from 0: an open browser page would take the counter of the last start for the present one.
    g_generation = esp_random() >> 1;
    g_reuse = settings::get_str(settings::kReuseNumbers) == "1";
    g_changes = &keep<core::Changes>();
    g_before = &keep<core::Spool>();
    g_changes->note_all(g_generation);

    void *mem = heap_caps_malloc(sizeof(core::Inventory), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    g_inv = new (mem) core::Inventory();

    esp_vfs_littlefs_conf_t conf = {};
    conf.base_path = kBase;
    conf.partition_label = "storage";
    conf.format_if_mount_failed = true;   // own partition; empty on first boot
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Storage not mounted (%s), inventory only in RAM", esp_err_to_name(err));
    }
    g_mounted = err == ESP_OK;

    if (g_mounted) {
        const int64_t t0 = esp_log_timestamp();
        for_each_line(kSnapshot, [](std::string_view l) { return core::apply_snapshot_line(*g_inv, l); });
        g_log_lines = for_each_line(kLog, [](std::string_view l) { return core::apply_log_line(*g_inv, l); });
        ESP_LOGI(TAG, "%u spools and %u locations loaded, %u journal lines, %d unreadable, %lld ms",
                 static_cast<unsigned>(g_inv->size()), static_cast<unsigned>(g_inv->locations().size()),
                 static_cast<unsigned>(g_log_lines.load()), g_bad_lines,
                 static_cast<long long>(esp_log_timestamp() - t0));
    }
    // Older data only has location names on the spools: create the locations for them.
    const size_t adopted = g_inv->adopt_locations();
    g_inv->mend_tree();

    count_space();
    g_queue = xQueueCreate(32, sizeof(Item));
    history::start(wake);
    xTaskCreatePinnedToCore(store_task, "store", 4096, nullptr, 2, nullptr, 1);
    if (g_mounted && (g_log_lines > 50 || g_bad_lines > 0 || adopted > 0)) {
        Item c{nullptr};
        xQueueSend(g_queue, &c, 0);
    }
    return ESP_OK;
}

void read(const std::function<void(const core::Inventory &)> &fn)
{
    std::lock_guard<std::mutex> lock(g_mu);
    fn(*g_inv);
}

Page page(size_t offset, size_t limit, uint32_t after)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Inventory::List &all = g_inv->all();
    Page p{g_generation, g_inv->next_id(), all.size(), {}};
    if (after != 0 && offset > 0 && (offset > all.size() || all[offset - 1].id != after)) {
        const auto it = std::find_if(all.begin(), all.end(), [&](const core::Spool &s) { return s.id == after; });
        offset = it != all.end() ? static_cast<size_t>(it - all.begin()) + 1 : offset - 1;   // it was the last one itself
    }
    if (offset < all.size()) {
        const auto first = all.begin() + static_cast<ptrdiff_t>(offset);
        p.spools.assign(first, first + static_cast<ptrdiff_t>(std::min(limit, all.size() - offset)));
    }
    return p;
}

bool each_spool(const std::function<bool(const core::Spool &)> &fn)
{
    constexpr size_t kBlock = 20;
    uint32_t last = 0;
    for (size_t done = 0;;) {
        const Page p = page(done, kBlock, last);
        if (p.spools.empty()) return true;
        for (const core::Spool &s : p.spools) {
            if (!fn(s)) return false;
        }
        done += p.spools.size();
        last = p.spools.back().id;
    }
}

bool changes(uint32_t since, Page &p, std::vector<uint32_t> &removed)
{
    std::lock_guard<std::mutex> lock(g_mu);
    std::vector<uint32_t> ids;
    if (!g_changes->since(since, ids)) return false;
    p = {g_generation, g_inv->next_id(), g_inv->size(), {}};
    removed.clear();
    for (uint32_t id : ids) {
        if (const core::Spool *s = g_inv->find(id)) p.spools.push_back(*s);
        else removed.push_back(id);
    }
    return true;
}

core::Inventory::LocList locations()
{
    std::lock_guard<std::mutex> lock(g_mu);
    return g_inv->locations();
}

void block_numbers(std::function<void(std::vector<uint32_t> &)> collect) { g_collect = std::move(collect); }
bool reuse_numbers() { return g_reuse.load(); }

bool set_reuse_numbers(bool on)
{
    if (on == g_reuse.load()) return true;
    if (settings::set_str(settings::kReuseNumbers, on ? "1" : "0") != ESP_OK) return false;
    g_reuse = on;
    return true;
}

core::Result add(core::Spool &s, int64_t created)
{
    const bool reuse = g_reuse.load();
    const std::vector<uint32_t> blocked = reuse ? blocked_numbers() : std::vector<uint32_t>{};
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Result r = g_inv->add(s, created != 0 ? created : now_s(), reuse ? &blocked : nullptr);
    if (r == core::Result::Ok) {
        log_spool(s);
        if (created == 0) history::add(s.id, core::history::created(s));   // not for an import: hundreds at once
        adopt_locked();
    }
    return r;
}

core::Result update(core::Spool &s, bool weighing_undone)
{
    std::lock_guard<std::mutex> lock(g_mu);
    remember(s.id);
    const core::Result r = g_inv->update(s, now_s(), weighing_undone);
    if (r == core::Result::Ok) {
        log_spool(s);
        tell(s, weighing_undone);
        adopt_locked();
    }
    return r;
}

core::Result remove(uint32_t id)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Result r = g_inv->remove(id);
    if (r == core::Result::Ok) {
        enqueue(core::del_line(id), id);
        history::remove(id);
        g_removed[g_removed_next++ % std::size(g_removed)] = {id, esp_timer_get_time()};
    }
    return r;
}

int mark_dried(const uint32_t *spools, int count)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const int64_t now = now_s();
    int n = 0;
    for (int i = 0; i < count && now > 0; i++) {
        const core::Spool *cur = g_inv->find(spools[i]);
        if (cur == nullptr) continue;
        core::Spool s = *cur;
        core::care::dried(s, now);
        if (g_inv->set_care(s) != core::Result::Ok) continue;
        log_spool(s);
        n++;
    }
    return n;
}

bool settle_air(const std::function<core::care::Air(const core::Inventory &, const core::Spool &)> &air, int max)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const int64_t now = now_s();
    if (now == 0) return false;
    for (const core::Spool &cur : g_inv->all()) {
        if (cur.dried <= 0 || cur.archived) continue;
        core::Spool s = cur;
        if (!core::care::settle(s, air(*g_inv, cur), now)) continue;
        g_inv->set_care(s);
        log_spool(s);
        if (--max <= 0) return true;
    }
    return false;
}

void unlink_tag(const char *uid)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const int64_t now = now_s();
    if (const core::Spool *cur = g_inv->find_by_tag(uid)) {
        core::Spool s = *cur;
        s.remove_tag(uid);
        if (g_inv->update(s, now) == core::Result::Ok) log_spool(s);
    } else if (const core::Location *loc = g_inv->find_location_by_tag(uid)) {
        core::Location l = *loc;
        l.tag[0] = '\0';
        if (g_inv->put_location(l, l.name, now) == core::Result::Ok) enqueue(core::loc_put_line(l, l.name, now), 0);
    }
}

core::Result mark_empty(uint32_t spool, int32_t empty_g)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Spool *cur = g_inv->find(spool);
    if (cur == nullptr) return core::Result::NotFound;
    core::Spool s = *cur;
    s.archived = true;
    s.weigh_needed = false;
    s.out = false;
    if (empty_g > 0) {
        s.empty_g = empty_g;
        s.empty_est = false;
        s.gross_g = empty_g;
        s.used_dg = 0;
    }
    remember(spool);
    const core::Result r = g_inv->update(s, now_s());
    if (r != core::Result::Ok) return r;
    log_spool(s);
    tell(s);
    return r;
}

core::Result reuse(uint32_t spool)
{
    std::lock_guard<std::mutex> lock(g_mu);
    remember(spool);
    const core::Result r = g_inv->reuse(spool, now_s());
    if (r != core::Result::Ok) return r;
    log_spool(*g_inv->find(spool));
    tell(*g_inv->find(spool));
    return r;
}

int fill_empty(uint32_t spool)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Spool *cur = g_inv->find(spool);
    if (cur == nullptr) return 0;
    const int32_t empty_g = cur->empty_g;
    const bool estimated = cur->empty_est;
    int n = 0;
    for (uint32_t id : core::empty::lacking(*g_inv, *cur)) {
        if (n == kFillMax) break;
        core::Spool s = *g_inv->find(id);
        s.empty_g = empty_g;
        s.empty_est = estimated;
        remember(id);
        if (g_inv->update(s, now_s()) != core::Result::Ok) continue;
        log_spool(s);
        tell(s);
        n++;
    }
    if (n > 0) ESP_LOGI(TAG, "Empty weight of spool %u entered for %d more", static_cast<unsigned>(spool), n);
    return n;
}

bool copy_of(uint32_t id, core::Spool &out)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Spool *s = g_inv->find(id);
    if (s == nullptr) return false;
    out = core::duplicate_of(*s);
    if (g_inv->is_group(out.location)) out.location[0] = '\0';
    return true;
}

core::Result split(uint32_t id, const char *tag, core::Spool &out)
{
    const bool reuse = g_reuse.load();
    const std::vector<uint32_t> blocked = reuse ? blocked_numbers() : std::vector<uint32_t>{};
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Result r = g_inv->split(id, tag, now_s(), out, reuse ? &blocked : nullptr);
    if (r == core::Result::Ok) {
        const core::Spool &stock = *g_inv->find(id);
        log_spool(out);
        log_spool(stock);
        history::Entry e;
        e.kind = history::Kind::Split;
        e.ref = static_cast<int32_t>(out.id);
        e.count = stock.count;
        history::add(id, e);
        history::add(out.id, core::history::created(out, id));
    }
    return r;
}

core::Result put_location(const core::Location &l, const char *old_name)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const int64_t now = now_s();
    const core::Result r = g_inv->put_location(l, old_name, now);
    if (r == core::Result::Ok) enqueue(core::loc_put_line(l, old_name, now), old_name == nullptr || old_name[0] == '\0' ? 0 : kAllSpools);   // renamed: its spools move along
    if (r == core::Result::Ok && (g_inv->has_tree() || (old_name != nullptr && old_name[0] != '\0' && !core::same_name(old_name, l.name)))) {
        enqueue(core::loc_order_line(g_inv->locations()), 0);
    }
    return r;
}

core::Result arrange_locations(JsonArrayConst names, JsonArrayConst parents)
{
    std::lock_guard<std::mutex> lock(g_mu);
    bool changed = false;
    const core::Result r = g_inv->arrange_locations(names, parents, changed);
    if (changed) enqueue(core::loc_order_line(g_inv->locations()), 0);
    return r;
}

core::Result remove_location(const char *name)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const int64_t now = now_s();
    const core::Location *l = g_inv->find_location(name);
    if (l == nullptr) return core::Result::NotFound;
    const std::string line = core::loc_del_line(l->name, now);
    const bool tree = g_inv->has_tree();
    const core::Result r = g_inv->remove_location(name, now);
    if (r == core::Result::Ok) enqueue(line, kAllSpools);
    if (r == core::Result::Ok && tree) enqueue(core::loc_order_line(g_inv->locations()), 0);
    return r;
}

core::Result set_out(uint32_t spool, bool out)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Spool *cur = g_inv->find(spool);
    if (cur == nullptr) return core::Result::NotFound;
    if (cur->out == out) return core::Result::Ok;
    core::Spool s = *cur;
    s.out = out;
    const core::Result r = g_inv->update(s, now_s());
    if (r == core::Result::Ok) log_spool(s);
    return r;
}

core::Result set_bambu(uint32_t spool, const char *uuid)
{
    if (uuid[0] != '\0' && !core::valid_bambu(uuid)) return core::Result::Invalid;
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Spool *cur = g_inv->find(spool);
    if (cur == nullptr) return core::Result::NotFound;
    if (strcmp(cur->bambu, uuid) == 0) return core::Result::Ok;
    const int64_t now = now_s();
    if (uuid[0] != '\0') {
        const core::Spool *other = g_inv->find_by_bambu(uuid);
        if (other != nullptr && other->id != spool) {
            core::Spool o = *other;
            o.bambu[0] = '\0';
            if (g_inv->update(o, now) != core::Result::Ok) return core::Result::Invalid;
            log_spool(o);
        }
    }
    core::Spool s = *g_inv->find(spool);
    memcpy(s.bambu, uuid, strlen(uuid) + 1);
    const core::Result r = g_inv->update(s, now);
    if (r == core::Result::Ok) log_spool(s);
    return r;
}

void learn_bambu(const char *uid, const char *uuid)
{
    std::lock_guard<std::mutex> lock(g_mu);
    core::Spool s;
    if (!core::bambu::learn(*g_inv, uid, uuid, s)) return;
    if (g_inv->update(s, now_s()) == core::Result::Ok) log_spool(s);
}

uint32_t spool_for_tag(const char *uid)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Spool *s = g_inv->find_by_tag(uid);
    return s != nullptr ? s->id : 0;
}

bool weigh_after_removal(uint32_t spool)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const core::Spool *cur = g_inv->find(spool);
    if (cur == nullptr || cur->archived || cur->weigh_needed || cur->used_dg <= 0) return false;
    core::Spool s = *cur;
    s.weigh_needed = true;
    if (g_inv->update(s, now_s()) != core::Result::Ok) return false;
    log_spool(s);
    return true;
}

std::vector<uint32_t> weigh_list()
{
    std::vector<uint32_t> out;
    std::lock_guard<std::mutex> lock(g_mu);
    for (const core::Spool &s : g_inv->all()) {
        if (s.weigh_needed && !s.archived) out.push_back(s.id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

size_t weigh_count()
{
    static std::mutex mu;
    static uint32_t cached_gen = UINT32_MAX;
    static size_t cached = 0;
    std::lock_guard<std::mutex> cache_lock(mu);
    const uint32_t gen = g_generation.load();
    if (gen != cached_gen) {
        size_t n = 0;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            for (const core::Spool &s : g_inv->all()) n += s.weigh_needed && !s.archived;
        }
        cached = n;
        cached_gen = gen;
    }
    return cached;
}

core::Result store(uint32_t spool, const char *location, uint16_t place, core::Spool *out)
{
    std::lock_guard<std::mutex> lock(g_mu);
    remember(spool);
    const core::Result r = g_inv->store(spool, location, place, now_s());
    if (r == core::Result::Ok) {
        const core::Spool *s = g_inv->find(spool);
        log_spool(*s);
        tell(*s);
        if (out != nullptr) *out = *s;
    }
    return r;
}

void replace_all(core::Inventory &&next)
{
    next.adopt_locations();
    next.mend_tree();
    {
        std::lock_guard<std::mutex> lock(g_mu);
        *g_inv = std::move(next);
        g_changes->note_all(++g_generation);
    }
    Item c{nullptr};
    xQueueSend(g_queue, &c, pdMS_TO_TICKS(1000));
    history::sweep();
}

bool write_export(FILE *f)
{
    return write_snapshot_file(f, false);
}

Info info()
{
    Info i;
    i.mounted = g_mounted;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        i.spools = g_inv->size();
    }
    i.log_lines = g_log_lines;
    i.bad_lines = g_bad_lines;
    i.fs_total = g_fs_total;
    i.fs_used = g_fs_used;
    return i;
}

uint32_t generation() { return g_generation.load(); }

}  // namespace inv
