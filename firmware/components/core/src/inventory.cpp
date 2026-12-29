#include "core/inventory.hpp"

#include <algorithm>
#include <cstring>
#include <strings.h>

#include "core/json_text.hpp"

namespace core {
namespace {

void copy_name(char (&dst)[32], const char *src)
{
    size_t n = strlen(src);
    if (n >= sizeof(dst)) n = sizeof(dst) - 1;
    memmove(dst, src, n);   // src may be dst itself
    dst[n] = '\0';
}

int index_in(const Inventory::LocList &locs, const char *name)
{
    if (name == nullptr || name[0] == '\0') return -1;
    for (size_t i = 0; i < locs.size(); i++) {
        if (same_name(locs[i].name, name)) return static_cast<int>(i);
    }
    return -1;
}

// Is every location above this one there, and are they not too many (which also finds a circle)?
bool sound_above(const Inventory::LocList &locs, size_t i)
{
    for (int level = 1; locs[i].parent[0] != '\0'; level++) {
        const int up = index_in(locs, locs[i].parent);
        if (up < 0 || level >= kMaxLevels) return false;
        i = static_cast<size_t>(up);
    }
    return true;
}

}  // namespace

const char *result_name(Result r)
{
    switch (r) {
    case Result::Ok: return "ok";
    case Result::NotFound: return "not_found";
    case Result::Invalid: return "invalid";
    case Result::TagInUse: return "tag_in_use";
    case Result::Full: return "full";
    case Result::NameInUse: return "name_in_use";
    case Result::NoPlace: return "no_place";
    case Result::Group: return "location_group";
    case Result::HasSpools: return "location_has_spools";
    }
    return "unknown";
}

Spool *Inventory::find_mut(uint32_t id)
{
    for (Spool &s : list_) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

const Spool *Inventory::find(uint32_t id) const
{
    for (const Spool &s : list_) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

const Spool *Inventory::find_by_tag(const char *tag) const
{
    if (tag == nullptr || tag[0] == '\0') return nullptr;
    for (const Spool &s : list_) {
        if (s.has_tag(tag)) return &s;
    }
    return nullptr;
}

const Spool *Inventory::find_by_bambu(const char *uuid) const
{
    if (uuid == nullptr || uuid[0] == '\0') return nullptr;
    for (const Spool &s : list_) {
        if (strcmp(s.bambu, uuid) == 0) return &s;
    }
    return nullptr;
}

bool Inventory::tags_free(const Spool &s, uint32_t except_id) const
{
    for (int i = 0; i <= kMoreTags; i++) {
        const char *tag = i == 0 ? s.tag : s.tags[i - 1];
        if (tag[0] == '\0') continue;
        const Spool *o = find_by_tag(tag);
        if ((o != nullptr && o->id != except_id) || find_location_by_tag(tag) != nullptr) return false;
    }
    return true;
}

// Convert the location to its stored spelling and check the place, but only if location or
// place change or a stock grows (weighing and consumption write the spool back unchanged and must
// never fail because the number of places was reduced later).
Result Inventory::check_place(Spool &s, const Spool *cur) const
{
    const Location *l = find_location(s.location);
    if (l != nullptr) copy_name(s.location, l->name);
    if (cur != nullptr && s.place == cur->place && s.count <= cur->count && same_name(s.location, cur->location)) return Result::Ok;
    if (l != nullptr && !s.archived && (cur == nullptr || !same_name(s.location, cur->location)) && is_group(l->name)) return Result::Group;
    if (s.location[0] == '\0' || l == nullptr || l->places == 0) {
        s.place = 0;
        return Result::Ok;
    }
    if (s.place > l->places) return Result::Invalid;
    if (s.place != 0 && !s.archived && (s.last_place() > l->places || place_taken(l->name, s.place, s.last_place(), s.id))) return Result::NoPlace;
    return Result::Ok;
}

uint32_t Inventory::free_number(const std::vector<uint32_t> &blocked) const
{
    // Among that many numbers at least one is free.
    std::vector<bool> used(list_.size() + blocked.size() + 2);
    for (const Spool &s : list_) if (s.id < used.size()) used[s.id] = true;
    for (uint32_t id : blocked) if (id < used.size()) used[id] = true;
    for (uint32_t id = 1; id < used.size() && id < next_id_; id++) if (!used[id]) return id;
    return 0;
}

Result Inventory::add(Spool &s, int64_t now, const std::vector<uint32_t> *blocked)
{
    if (list_.size() >= kMaxSpools) return Result::Full;
    if (s.material[0] == '\0' || (s.stock() && !s.unused())) return Result::Invalid;
    if (!tags_free(s, 0) || find_by_bambu(s.bambu) != nullptr) return Result::TagInUse;
    s.id = 0;
    if (const Result r = check_place(s, nullptr); r != Result::Ok) return r;
    if (blocked != nullptr) s.id = free_number(*blocked);
    if (s.id == 0) s.id = next_id_++;
    s.created = now;
    s.updated = now;
    if (now > 0 && s.dried > now) s.dried = now;
    list_.push_back(s);
    return Result::Ok;
}

Result Inventory::update(Spool &s, int64_t now, bool weighing_undone)
{
    Spool *cur = find_mut(s.id);
    if (cur == nullptr) return Result::NotFound;
    if (s.material[0] == '\0' || (s.stock() && !s.unused())) return Result::Invalid;
    if (!tags_free(s, s.id)) return Result::TagInUse;
    if (const Spool *o = find_by_bambu(s.bambu); o != nullptr && o->id != s.id) return Result::TagInUse;
    if (const Result r = check_place(s, cur); r != Result::Ok) return r;
    s.created = cur->created;
    s.updated = now;
    if (now > 0 && s.dried > now) s.dried = now;   // "today" in a browser whose clock is ahead
    if (s.gross_g != cur->gross_g && !weighing_undone) {
        // New weighing: consumption since then starts at zero again.
        s.used_dg = 0;
        s.weigh_needed = false;
    }
    *cur = s;
    return Result::Ok;
}

Result Inventory::set_care(const Spool &s)
{
    Spool *cur = find_mut(s.id);
    if (cur == nullptr) return Result::NotFound;
    cur->dried = s.dried;
    cur->dry_from = s.dry_from;
    cur->kept_min = s.kept_min;
    return Result::Ok;
}

Result Inventory::remove(uint32_t id)
{
    for (auto it = list_.begin(); it != list_.end(); ++it) {
        if (it->id == id) {
            list_.erase(it);
            return Result::Ok;
        }
    }
    return Result::NotFound;
}

Result Inventory::split(uint32_t id, const char *tag, int64_t now, Spool &out, const std::vector<uint32_t> *blocked)
{
    Spool *cur = find_mut(id);
    if (cur == nullptr) return Result::NotFound;
    if (!cur->stock()) return Result::Invalid;
    Spool s = duplicate_of(*cur);
    if (tag != nullptr && tag[0] != '\0' && !s.add_tag(tag)) return Result::Invalid;
    const Location *l = find_location(cur->location);
    const uint32_t last = cur->last_place();
    if (l != nullptr && last != 0 && last <= l->places && !place_taken(l->name, last, last, id)) s.place = static_cast<uint16_t>(last);
    cur->count--;   // first, so that its last place is free
    const Result r = add(s, now, blocked);
    cur = find_mut(id);   // add() may have moved the list
    if (r != Result::Ok) {
        cur->count++;
        return r;
    }
    cur->updated = now;
    out = s;
    return Result::Ok;
}

Result Inventory::put_raw(const Spool &s)
{
    if (s.id == 0) return Result::Invalid;
    if (Spool *cur = find_mut(s.id)) {
        *cur = s;
    } else {
        if (list_.size() >= kMaxStored) return Result::Full;
        list_.push_back(s);
    }
    set_next_id(s.id + 1);
    return Result::Ok;
}

void Inventory::clear()
{
    list_.clear();
    locs_.clear();
    next_id_ = 1;
}

// ---------------------------------------------------------------- storage locations

int Inventory::location_index(const char *name) const { return index_in(locs_, name); }

bool Inventory::is_group(const char *name) const
{
    if (name == nullptr || name[0] == '\0') return false;   // the topmost ones name no parent
    return std::any_of(locs_.begin(), locs_.end(), [&](const Location &l) { return same_name(l.parent, name); });
}

bool Inventory::has_tree() const
{
    return std::any_of(locs_.begin(), locs_.end(), [](const Location &l) { return l.parent[0] != '\0'; });
}

bool Inventory::sound(const LocList &locs)
{
    for (size_t i = 0; i < locs.size(); i++) {
        if (!sound_above(locs, i)) return false;
    }
    return true;
}

void Inventory::sort_tree(LocList &locs)
{
    LocList out;
    out.reserve(locs.size());
    // As deep as the tree, so at most kMaxLevels calls within each other.
    auto add = [&](auto &self, const char *parent) -> void {
        for (const Location &l : locs) {
            if (parent == nullptr ? l.parent[0] != '\0' : !same_name(l.parent, parent)) continue;
            out.push_back(l);
            self(self, l.name);
        }
    };
    add(add, nullptr);
    locs = std::move(out);
}

void Inventory::mend_tree()
{
    for (size_t i = 0; i < locs_.size(); i++) {
        if (!sound_above(locs_, i)) locs_[i].parent[0] = '\0';
    }
    sort_tree(locs_);
}

const Location *Inventory::find_location(const char *name) const
{
    const int i = location_index(name);
    return i < 0 ? nullptr : &locs_[i];
}

const Location *Inventory::find_location_by_tag(const char *tag) const
{
    if (tag == nullptr || tag[0] == '\0') return nullptr;
    for (const Location &l : locs_) {
        if (strcmp(l.tag, tag) == 0) return &l;
    }
    return nullptr;
}

Result Inventory::put_location(const Location &l, const char *old_name, int64_t now)
{
    if (l.name[0] == '\0' || l.places > kMaxPlaces) return Result::Invalid;
    if (l.tag[0] != '\0' && !valid_tag(l.tag)) return Result::Invalid;
    const bool is_new = old_name == nullptr || old_name[0] == '\0';
    const int self = is_new ? -1 : location_index(old_name);
    if (!is_new && self < 0) return Result::NotFound;
    const int other = location_index(l.name);
    if (other >= 0 && other != self) return Result::NameInUse;
    if (is_new && locs_.size() >= kMaxLocations) return Result::Full;
    if (l.tag[0] != '\0') {
        if (find_by_tag(l.tag) != nullptr) return Result::TagInUse;
        const Location *t = find_location_by_tag(l.tag);
        if (t != nullptr && (self < 0 || t != &locs_[self])) return Result::TagInUse;
    }
    Location put = l;
    if (l.parent[0] != '\0') {
        const int up = location_index(l.parent);
        if (up < 0) return Result::NotFound;
        copy_name(put.parent, locs_[up].name);   // its spelling
        LocList next = locs_;
        if (is_new) next.push_back(put);
        else copy_name(next[self].parent, put.parent);
        if (!sound(next)) return Result::Invalid;   // below itself, or too deep
        if (!is_group(put.parent) && count_at(put.parent) > 0) return Result::HasSpools;
    }
    put_location_raw(put, is_new ? "" : old_name, now);
    sort_tree(locs_);
    return Result::Ok;
}

void Inventory::put_location_raw(const Location &l, const char *old_name, int64_t now)
{
    const bool rename = old_name != nullptr && old_name[0] != '\0' && strcmp(old_name, l.name) != 0;
    int i = rename ? location_index(old_name) : -1;
    if (i < 0) i = location_index(l.name);   // new, or already renamed during replay
    if (i < 0) {
        locs_.push_back(l);
    } else {
        locs_[i] = l;
        // A second entry with the new name (only with corrupt data) is merged.
        for (size_t j = 0; j < locs_.size(); j++) {
            if (static_cast<int>(j) != i && same_name(locs_[j].name, l.name)) {
                locs_.erase(locs_.begin() + static_cast<long>(j));
                break;
            }
        }
    }
    if (!rename) return;
    for (Location &below : locs_) {
        if (same_name(below.parent, old_name)) copy_name(below.parent, l.name);
    }
    for (Spool &s : list_) {
        if (same_name(s.location, old_name)) {
            copy_name(s.location, l.name);
            s.updated = now;
        }
    }
}

Result Inventory::remove_location(const char *name, int64_t now)
{
    const int i = location_index(name);
    if (i < 0) return Result::NotFound;
    char gone[32], above[32];
    copy_name(gone, locs_[i].name);
    copy_name(above, locs_[i].parent);
    locs_.erase(locs_.begin() + i);
    for (Location &l : locs_) {
        if (same_name(l.parent, gone)) copy_name(l.parent, above);
    }
    for (Spool &s : list_) {
        if (same_name(s.location, gone)) {
            s.location[0] = '\0';
            s.place = 0;
            s.updated = now;
        }
    }
    return Result::Ok;
}

Inventory::LocList Inventory::arranged(const LocList &locs, JsonArrayConst names, JsonArrayConst parents)
{
    LocList out = locs;
    size_t at = 0, k = 0;   // the locations before `at` have their final place
    for (JsonVariantConst v : names) {
        const int up = parents[k++] | -1;
        const int found = index_in(out, v | "");
        if (found < 0 || static_cast<size_t>(found) < at) continue;   // unknown, or named twice
        const auto to = out.begin() + static_cast<long>(at), from = out.begin() + found;
        std::rotate(to, from, from + 1);
        if (!parents.isNull()) {
            const int above = up < 0 ? -1 : index_in(out, names[static_cast<size_t>(up)] | "");
            copy_name(out[at].parent, above < 0 ? "" : out[static_cast<size_t>(above)].name);
        }
        at++;
    }
    return out;
}

Result Inventory::arrange_locations(JsonArrayConst names, JsonArrayConst parents, bool &changed)
{
    changed = false;
    LocList next = arranged(locs_, names, parents);
    if (!sound(next)) return Result::Invalid;
    for (const Location &l : next) {
        if (l.parent[0] != '\0' && !is_group(l.parent) && count_at(l.parent) > 0) return Result::HasSpools;
    }
    sort_tree(next);
    for (size_t i = 0; i < next.size() && !changed; i++) {
        changed = strcmp(next[i].name, locs_[i].name) != 0 || strcmp(next[i].parent, locs_[i].parent) != 0;
    }
    locs_ = std::move(next);
    return Result::Ok;
}

void Inventory::arrange_raw(JsonArrayConst names, JsonArrayConst parents)
{
    locs_ = arranged(locs_, names, parents);
    if (!parents.isNull()) return;
    for (Location &l : locs_) l.parent[0] = '\0';
}

size_t Inventory::adopt_locations()
{
    size_t added = 0;
    for (const Spool &s : list_) {
        if (s.archived || s.location[0] == '\0' || location_index(s.location) >= 0) continue;
        if (locs_.size() >= kMaxLocations) break;
        Location l;
        copy_name(l.name, s.location);
        locs_.push_back(l);
        added++;
    }
    return added;
}

int Inventory::count_at(const char *name) const
{
    int n = 0;
    for (const Spool &s : list_) {
        if (!s.archived && same_name(s.location, name)) n += s.count;
    }
    return n;
}

void Inventory::used_places(const char *name, uint32_t except_spool, uint8_t *bits) const
{
    memset(bits, 0, kMaxPlaces / 8 + 1);
    for (const Spool &s : list_) {
        if (s.archived || s.id == except_spool || s.place == 0 || s.place > kMaxPlaces) continue;
        if (!same_name(s.location, name)) continue;
        for (uint32_t p = s.place; p <= std::min<uint32_t>(s.last_place(), kMaxPlaces); p++) bits[p / 8] |= static_cast<uint8_t>(1u << (p % 8));
    }
}

bool Inventory::place_taken(const char *name, uint32_t place, uint32_t last, uint32_t except_spool) const
{
    for (const Spool &s : list_) {
        if (!s.archived && s.id != except_spool && s.place != 0 && s.place <= last && s.last_place() >= place && same_name(s.location, name)) return true;
    }
    return false;
}

int Inventory::free_places(const char *name) const
{
    const Location *l = find_location(name);
    if (l == nullptr) return 0;
    if (l->places == 0) return -1;
    uint8_t bits[kMaxPlaces / 8 + 1];
    used_places(name, 0, bits);
    int n = 0;
    for (uint16_t p = 1; p <= l->places; p++) {
        if (!(bits[p / 8] & (1u << (p % 8)))) n++;
    }
    return n;
}

uint16_t Inventory::free_place(const char *name, uint32_t spool) const
{
    const Location *l = find_location(name);
    if (l == nullptr || l->places == 0) return 0;
    uint8_t bits[kMaxPlaces / 8 + 1];
    used_places(name, spool, bits);
    const Spool *s = find(spool);
    const uint32_t need = s != nullptr ? s->count : 1;
    auto is_free = [&](uint32_t first) {
        if (first == 0 || first + need - 1 > l->places) return false;
        for (uint32_t p = first; p < first + need; p++) {
            if (bits[p / 8] & (1u << (p % 8))) return false;
        }
        return true;
    };
    if (s != nullptr && same_name(s->location, name) && is_free(s->place)) return s->place;
    for (uint32_t p = 1; p + need - 1 <= l->places; p++) {
        if (is_free(p)) return static_cast<uint16_t>(p);
    }
    return 0;
}

Inventory::Suggestion Inventory::suggest(uint32_t spool) const
{
    Suggestion out;
    const Spool *s = find(spool);
    if (s == nullptr) return out;
    auto room = [&](const Location &l) { return l.places == 0 || free_place(l.name, spool) != 0; };
    if (const Location *home = find_location(s->location); home != nullptr && !is_group(home->name) && room(*home)) {
        out.loc = home;
        out.place = free_place(home->name, spool);
        return out;
    }
    int best = -1;
    for (const Location &l : locs_) {
        if (is_group(l.name) || !room(l)) continue;
        int score = 0;
        for (const Spool &o : list_) {
            if (o.archived || o.id == spool || !same_name(o.location, l.name)) continue;
            if (strcasecmp(o.material, s->material) == 0) {
                score += 2;
                if (s->brand[0] != '\0' && strcasecmp(o.brand, s->brand) == 0) score += 1;
            }
        }
        if (score > best) {   // on a tie the earlier location wins
            best = score;
            out.loc = &l;
        }
    }
    if (out.loc != nullptr) out.place = free_place(out.loc->name, spool);
    return out;
}

Result Inventory::reuse(uint32_t spool, int64_t now)
{
    Spool *s = find_mut(spool);
    if (s == nullptr) return Result::NotFound;
    if (!s->archived) return Result::Ok;
    if (s->remaining_g() == 0) {
        s->gross_g = kUnknown;
        s->used_dg = 0;
    }
    if (is_group(s->location)) {   // others lie below it by now
        s->location[0] = '\0';
        s->place = 0;
    }
    if (s->place != 0 && place_taken(s->location, s->place, s->last_place(), s->id)) s->place = 0;
    s->out = s->location[0] != '\0';
    s->archived = false;
    s->updated = now;
    return Result::Ok;
}

Result Inventory::store(uint32_t spool, const char *location, uint16_t place, int64_t now)
{
    Spool *s = find_mut(spool);
    if (s == nullptr) return Result::NotFound;
    const Location *l = find_location(location);
    if (l == nullptr) return Result::NotFound;
    if (is_group(l->name)) return Result::Group;
    uint16_t p = 0;
    if (l->places > 0) {
        if (place != 0) {
            if (place > l->places) return Result::Invalid;
            const uint32_t last = uint32_t{place} + s->count - 1;
            if (last > l->places || place_taken(l->name, place, last, spool)) return Result::NoPlace;
            p = place;
        } else {
            p = free_place(l->name, spool);
            if (p == 0) return Result::NoPlace;
        }
    }
    copy_name(s->location, l->name);
    s->place = p;
    s->out = false;
    s->updated = now;
    return Result::Ok;
}

// ---------------------------------------------------------------- text format

std::string snapshot_header(uint32_t next_id)
{
    JsonDocument doc;
    doc["format"] = "spulwart-inventory";
    doc["v"] = 1;
    doc["next_id"] = next_id;
    std::string out;
    serializeJson(doc, out);
    return out;
}

std::string spool_line(const Spool &s)
{
    JsonDocument doc;
    to_json(s, doc.to<JsonObject>());
    doc.remove("remaining_g");   // derived, do not store
    std::string out;
    serializeJson(doc, out);
    return out;
}

std::string put_line(const Spool &s)
{
    JsonDocument doc;
    doc["op"] = "put";
    to_json(s, doc["spool"].to<JsonObject>());
    doc["spool"].remove("remaining_g");
    std::string out;
    serializeJson(doc, out);
    return out;
}

std::string del_line(uint32_t id)
{
    JsonDocument doc;
    doc["op"] = "del";
    doc["id"] = id;
    std::string out;
    serializeJson(doc, out);
    return out;
}

std::string location_line(const Location &l)
{
    JsonDocument doc;
    to_json(l, doc["loc"].to<JsonObject>());
    std::string out;
    serializeJson(doc, out);
    return out;
}

std::string loc_put_line(const Location &l, const char *old_name, int64_t now)
{
    JsonDocument doc;
    doc["op"] = "loc";
    doc["old"] = old_name != nullptr ? old_name : "";
    doc["t"] = now;
    to_json(l, doc["loc"].to<JsonObject>());
    std::string out;
    serializeJson(doc, out);
    return out;
}

std::string loc_del_line(const char *name, int64_t now)
{
    JsonDocument doc;
    doc["op"] = "loc_del";
    doc["name"] = name;
    doc["t"] = now;
    std::string out;
    serializeJson(doc, out);
    return out;
}

std::string loc_order_line(const Inventory::LocList &locs)
{
    JsonDocument doc;
    doc["op"] = "loc_order";
    JsonArray names = doc["names"].to<JsonArray>();
    for (const Location &l : locs) names.add(text(l.name));
    if (std::any_of(locs.begin(), locs.end(), [](const Location &l) { return l.parent[0] != '\0'; })) {
        JsonArray parents = doc["parents"].to<JsonArray>();
        for (const Location &l : locs) parents.add(index_in(locs, l.parent));
    }
    std::string out;
    serializeJson(doc, out);
    return out;
}

namespace {

bool blank(std::string_view line)
{
    for (char c : line) {
        if (c != ' ' && c != '\r' && c != '\t') return false;
    }
    return true;
}

bool put_from(Inventory &inv, JsonObjectConst o)
{
    Spool s;
    if (from_json(o, s, true)) return false;
    return inv.put_raw(s) == Result::Ok;
}

bool loc_from(Inventory &inv, JsonObjectConst o, const char *old_name, int64_t now)
{
    Location l;
    if (from_json(o, l)) return false;
    inv.put_location_raw(l, old_name, now);
    return true;
}

}  // namespace

bool apply_snapshot_line(Inventory &inv, std::string_view line)
{
    if (blank(line)) return true;
    JsonDocument doc;
    if (deserializeJson(doc, line.data(), line.size())) return false;
    if (doc["format"].is<const char *>()) {
        if (doc["format"] != "spulwart-inventory" || doc["v"] != 1) return false;
        inv.set_next_id(doc["next_id"] | 1u);
        return true;
    }
    if (doc["loc"].is<JsonObjectConst>()) return loc_from(inv, doc["loc"].as<JsonObjectConst>(), "", 0);
    return put_from(inv, doc.as<JsonObjectConst>());
}

bool apply_log_line(Inventory &inv, std::string_view line)
{
    if (blank(line)) return true;
    JsonDocument doc;
    if (deserializeJson(doc, line.data(), line.size())) return false;
    const char *op = doc["op"] | "";
    if (strcmp(op, "put") == 0) {
        return put_from(inv, doc["spool"].as<JsonObjectConst>());
    }
    if (strcmp(op, "del") == 0) {
        const uint32_t id = doc["id"] | 0u;
        if (id == 0) return false;
        inv.remove(id);   // it is not an error if the spool is already gone
        return true;
    }
    const int64_t t = doc["t"] | static_cast<int64_t>(0);
    if (strcmp(op, "loc") == 0) {
        if (!doc["loc"].is<JsonObjectConst>()) return false;
        return loc_from(inv, doc["loc"].as<JsonObjectConst>(), doc["old"] | "", t);
    }
    if (strcmp(op, "loc_del") == 0) {
        const char *name = doc["name"] | "";
        if (name[0] == '\0') return false;
        inv.remove_location(name, t);   // it is not an error if the location is already gone
        return true;
    }
    if (strcmp(op, "loc_order") == 0) {
        if (!doc["names"].is<JsonArrayConst>()) return false;
        inv.arrange_raw(doc["names"].as<JsonArrayConst>(), doc["parents"].as<JsonArrayConst>());
        return true;
    }
    return false;
}

}  // namespace core
