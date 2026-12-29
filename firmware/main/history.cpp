// Sources: ESP-IDF documentation (VFS), esp_littlefs (joltwallet/esp_littlefs, README).
#include "history.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "autodry.hpp"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "inventory.hpp"
#include "psram.hpp"

namespace history {
namespace {

namespace ch = core::history;

const char *TAG = "history";
constexpr const char *kDir = "/data/hist";
constexpr const char *kTmp = "/data/hist/tmp";
constexpr unsigned kFolders = 16;     // LittleFS searches a folder from its beginning: many short ones
constexpr size_t kWaiting = 64;
constexpr int kPauseMs = 20;          // between two files, for whoever waits for the flash

enum class What : uint8_t { Add, Remove, Sweep, Check };
struct Item {
    uint32_t spool = 0;
    What what = What::Add;
    Entry entry;
};
struct Ring {
    Item item[kWaiting];
    size_t head = 0, count = 0;
};

std::mutex g_mu;                      // only for the ring, held for a copy
Ring *g_ring = nullptr;
void (*g_wake)() = nullptr;
std::mutex g_file;                    // the files: LittleFS does not replace a file that is being read. Only the
                                      // web server ever waits for it, for one file at most

int64_t now_s()
{
    const time_t t = time(nullptr);
    return t > 1700000000 ? static_cast<int64_t>(t) : 0;
}

// Straight into the ring: some callers have little room on their stack.
void push(uint32_t spool, What what, const Entry *e = nullptr, uint16_t slot = core::slot::kNone)
{
    if (g_ring == nullptr) return;
    bool full;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        full = g_ring->count == kWaiting;
        if (!full) {
            Item &item = g_ring->item[(g_ring->head + g_ring->count++) % kWaiting];
            item.spool = spool;
            item.what = what;
            if (e != nullptr) item.entry = *e;
            if (e != nullptr && e->time == 0) item.entry.time = now_s();
            if (e == nullptr) item.entry.slot = slot;
        }
    }
    if (full) ESP_LOGW(TAG, "Too much at once, an entry of spool %u is missing", static_cast<unsigned>(spool));
    g_wake();
}

// The next one, as long as it belongs to this spool (0 = any).
bool pop(uint32_t spool, Item &out)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_ring->count == 0) return false;
    const Item &next = g_ring->item[g_ring->head];
    if (spool != 0 && next.spool != spool) return false;
    out = next;
    g_ring->head = (g_ring->head + 1) % kWaiting;
    g_ring->count--;
    return true;
}

struct Path {
    char text[40];
};
Path folder(unsigned n)
{
    Path p;
    snprintf(p.text, sizeof(p.text), "%s/%x", kDir, n % kFolders);
    return p;
}
Path path(uint32_t spool)
{
    Path p;
    snprintf(p.text, sizeof(p.text), "%s/%x/%u.bin", kDir, static_cast<unsigned>(spool % kFolders), static_cast<unsigned>(spool));
    return p;
}

bool created_of(uint32_t spool, int64_t &created)
{
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *s = inv.find(spool);
        found = s != nullptr;
        if (found) created = s->created;
    });
    return found;
}

// Humidity of the last seven days, one AMS at a time. One object per caller, they run in different tasks.
struct Humidity {
    uint16_t slot = core::slot::kNone;
    bool ok = false;
    core::autodry::History course;
    const core::autodry::History *of(uint16_t s)
    {
        if (slot == core::slot::kNone || core::slot::unit_of(s) != core::slot::unit_of(slot) || core::slot::printer_of(s) != core::slot::printer_of(slot)) {
            slot = s;
            ok = autodry::history(core::slot::printer_of(s), core::slot::unit_of(s), course);
        }
        return ok ? &course : nullptr;
    }
};

// g_file is held.
bool load(uint32_t spool, int64_t created, ch::Book &book)
{
    size_t n = 0;
    if (FILE *f = fopen(path(spool).text, "rb")) {
        n = fread(book.buffer(), 1, ch::Book::kMax, f);
        fclose(f);
    }
    return book.load(n, created);
}

bool write(const char *name, const char *mode, const uint8_t *data, size_t n)
{
    FILE *f = fopen(name, mode);
    if (f == nullptr) return false;
    const bool ok = fwrite(data, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

// g_file is held.
bool save(uint32_t spool, const ch::Book &book)
{
    using Change = ch::Book::Change;
    const Path to = path(spool);
    if (book.change() == Change::None) return true;
    if (book.change() == Change::Append) return write(to.text, "ab", book.data() + book.from(), book.size() - book.from());
    if (!write(kTmp, "wb", book.data(), book.size())) {
        mkdir(kDir, 0775);
        if (!write(kTmp, "wb", book.data(), book.size())) return false;
    }
    if (rename(kTmp, to.text) == 0) return true;
    mkdir(folder(spool).text, 0775);
    if (rename(kTmp, to.text) == 0) return true;
    unlink(kTmp);
    return false;
}

// Humidity that was not known yet when a drying ended
void complete(ch::Book &book, Humidity &h)
{
    const ch::Course course = [&](uint16_t slot) { return h.of(slot); };
    const int64_t recent = now_s() - ch::kWeek;
    book.each([&](Entry &e) { return e.kind == Kind::Dried && e.time > recent && ch::add_air(e, book, course); });
}

void sweep_now()
{
    int gone = 0;
    for (unsigned n = 0; n < kFolders; n++) {
        const Path name = folder(n);
        std::vector<uint32_t> ids;
        {
            std::lock_guard<std::mutex> lock(g_file);
            DIR *d = opendir(name.text);
            if (d == nullptr) continue;
            while (const dirent *f = readdir(d)) {
                if (const unsigned long id = strtoul(f->d_name, nullptr, 10); id != 0) ids.push_back(static_cast<uint32_t>(id));
            }
            closedir(d);
        }
        for (const uint32_t id : ids) {
            int64_t created;
            if (created_of(id, created)) continue;
            {
                std::lock_guard<std::mutex> lock(g_file);
                unlink(path(id).text);
            }
            gone++;
            vTaskDelay(pdMS_TO_TICKS(kPauseMs));
        }
    }
    if (gone > 0) ESP_LOGI(TAG, "%d histories of deleted spools removed", gone);
}

}  // namespace

void start(void (*wake)())
{
    g_wake = wake;
    g_ring = &keep<Ring>();
}

void add(uint32_t spool, const Entry &e)
{
    if (spool != 0) push(spool, What::Add, &e);
}
void remove(uint32_t spool) { push(spool, What::Remove); }
void sweep() { push(0, What::Sweep); }
void check(uint32_t spool, uint16_t slot)
{
    if (spool != 0) push(spool, What::Check, nullptr, slot);
}

bool read(uint32_t spool, ch::Book &book)
{
    static Humidity &h = keep<Humidity>();   // one request at a time
    int64_t created;
    if (!created_of(spool, created)) return false;
    {
        std::lock_guard<std::mutex> lock(g_file);
        load(spool, created, book);
    }
    h.slot = core::slot::kNone;
    complete(book, h);
    return true;
}

bool flush()
{
    static ch::Book &book = keep<ch::Book>();
    static Humidity &h = keep<Humidity>();
    static Item &item = keep<Item>();
    bool changed = false;
    while (g_ring != nullptr && pop(0, item)) {
        const uint32_t spool = item.spool;
        if (item.what == What::Sweep) {
            sweep_now();
            changed = true;
            continue;
        }
        int64_t created;
        if (item.what == What::Remove || !created_of(spool, created)) {
            std::lock_guard<std::mutex> lock(g_file);
            unlink(path(spool).text);
            changed = true;
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(g_file);
            load(spool, created, book);
            h.slot = core::slot::kNone;
            complete(book, h);
            const ch::Course course = [](uint16_t slot) { return h.of(slot); };
            bool gone = false;
            do {   // everything about the same spool in one go
                Entry &e = item.entry;
                if ((gone = item.what == What::Remove)) break;
                if (item.what == What::Check && (now_s() == 0 || !ch::stay_due(book, static_cast<uint16_t>(e.slot), now_s(), e))) continue;
                ch::add_air(e, book, course);
                book.add(e);
            } while (pop(spool, item));
            changed = changed || gone || book.change() != ch::Book::Change::None;
            if (gone) unlink(path(spool).text);
            else if (!save(spool, book)) ESP_LOGW(TAG, "History of spool %u not written (%d)", static_cast<unsigned>(spool), errno);
        }
        vTaskDelay(pdMS_TO_TICKS(kPauseMs));
    }
    return changed;
}

}  // namespace history
