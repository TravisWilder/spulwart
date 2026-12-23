// The printer's error messages (HMS, "Health Management System").
//
// The push_status report carries a list "hms" of pairs {attr, code} (32 bits each)
// and a number "print_error". An HMS entry is displayed as
// AAAA_BBBB_CCCC_DDDD: upper and lower half-word of attr, then of code.
// The severity is in the upper half-word of code: 1 fatal, 2 serious, 3 common,
// 4 info. The printer (H2C) shows 2 with a yellow-orange border, so the UI calls the
// levels Error (red), Warning (orange), Notice, Info.
//
// Layout of attr (wiki, page "HMS Introduction"): module (bits 24-31, 07 AMS,
// 18 AMS HT, ...), module number (16-23, for AMS the unit: 0 = A), part (8-15, for
// AMS 20..23 = slot 1..4), reserved (0-7). The printer shows another number of its own
// after the code (e.g. "[0700-2300-0002-0025 011922]"); where it comes from is unknown.
//
// Sources (public): Bambu Lab wiki (HMS pages, "HMS Introduction"); severity and
// encoding as in community integrations (ha-bambulab); the manufacturer's link service
// as described in community projects (spoolbook issue #257, PrintGlance PR #55) and
// checked by us. No error texts are shipped: the description is available
// through the link.
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::hms {

inline constexpr int kMax = 8;   // the printer practically never shows more at once

struct Entry {
    uint32_t attr = 0;
    uint32_t code = 0;
};

enum class Level : uint8_t { Unknown = 0, Fatal = 1, Serious = 2, Common = 3, Info = 4 };

Level level(uint32_t code);
const char *level_name(Level l);   // "fatal", "serious", "common", "info", "unknown"

// Highest severity in the list (Unknown if empty or all unknown).
Level worst(const Entry *list, int n);
// Only real errors (level fatal) turn the display on; warnings stay silent.
inline bool wakes(Level l) { return l == Level::Fatal; }

// "0500_0500_0001_0007"; needs 20 characters.
void format(const Entry &e, char *out, size_t cap);
// print_error -> "0300_400C"; needs 10 characters.
void format_error(uint32_t err, char *out, size_t cap);
// Link to the description: the manufacturer's redirect service (e.bambulab.com), which leads
// to the matching wiki page. The wiki is not consistent: some codes have a page under h2,
// others only under x1, and per error type there is usually only the page for
// unit A, slot 1. The service knows this (checked: 0700_2300_0002_0025 -> h2 page
// 0700_2000_0002_0025, 0700_2300_0003_0001 -> x1 page 0700_2000_0003_0001).
// Without the printer's serial number. lang: "de" or "en". Needs 96 characters.
void wiki_url(const Entry &e, const char *lang, char *out, size_t cap);

// AMS slot named by a code. unit: ID of the unit as in the printer's report
// (AMS 0.., AMS HT 128..); tray: 0..3 or -1 (whole unit). false = not an AMS code.
bool ams_place(const Entry &e, int *unit, int *tray);

// Same list (in any order)?
bool same(const Entry *a, int an, const Entry *b, int bn);
// Does next contain an entry that is missing in prev? With worst_new, the highest severity of the new ones.
bool has_new(const Entry *prev, int pn, const Entry *next, int nn, Level *worst_new = nullptr);

}  // namespace core::hms
