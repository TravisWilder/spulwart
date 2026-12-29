#include "ui.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <strings.h>

#include "ams.hpp"
#include "backup.hpp"
#include "bambu.hpp"
#include "cali.hpp"
#include "board.h"
#include "core/dry.hpp"
#include "core/empty_weight.hpp"
#include "core/health.hpp"
#include "core/jobctl.hpp"
#include "core/ndef.hpp"
#include "core/pick.hpp"
#include "core/scale.hpp"
#include "core/vacant.hpp"
#include "core/weigh.hpp"
#include "autodry.hpp"
#include "drying.hpp"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "events.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i18n.hpp"
#include "inventory.hpp"
#include "labels.hpp"
#include "light.hpp"
#include "net.hpp"
#include "nfc.hpp"
#include "ota.hpp"
#include "plug.hpp"
#include "printer.hpp"
#include "settings.hpp"
#include "scale.hpp"
#include "spooltypes.hpp"
#include "slotset.hpp"
#include "staging.hpp"
#include "state.hpp"
#include "updater.hpp"
#include "usage.hpp"
#include "psram.hpp"

LV_FONT_DECLARE(sw_font_14)
LV_FONT_DECLARE(sw_digits_48)   // only digits, space, "-" and "g"
LV_FONT_DECLARE(sw_font_20)
LV_FONT_DECLARE(sw_font_28)

namespace ui {
namespace {

using i18n::tr;

const char *TAG = "ui";

constexpr uint32_t kBg = 0x101418;
constexpr uint32_t kCard = 0x1a2027;
constexpr uint32_t kLine = 0x2a323b;
constexpr uint32_t kFg = 0xe8eef2;
constexpr uint32_t kDim = 0x9aa7b2;
constexpr uint32_t kAccent = 0x3fa7d6;
constexpr uint32_t kBad = 0xe5534b;
constexpr uint32_t kOk = 0x46b97a;
constexpr uint32_t kWarn = 0xd6a33f;
constexpr int kTopH = 36;
constexpr int kBottomH = 40;

lv_obj_t *g_main = nullptr;
lv_obj_t *g_settings = nullptr;
lv_obj_t *g_title = nullptr;
lv_obj_t *g_status = nullptr;
lv_obj_t *g_content = nullptr;
lv_obj_t *g_scale = nullptr;
lv_obj_t *g_gear = nullptr;
lv_obj_t *g_weigh = nullptr;         // button "Weigh: n" in the footer
lv_obj_t *g_weigh_label = nullptr;
size_t g_weigh_shown = SIZE_MAX;
uint32_t g_shown_sig = UINT32_MAX;   // signature of the content drawn last (content_sig)
std::atomic<uint32_t> g_screen_off_s{kScreenOffDefault};
std::atomic<int> g_brightness{BOARD_BACKLIGHT_PERCENT};
std::atomic<bool> g_rotated{false};
std::atomic<bool> g_ask_second{true};   // after linking a tag: ask for the one on the other side
std::atomic<bool> g_ask_place{true};    // after weighing: ask where the spool goes
void wake_up();   // section "Display off"
bool touch_busy();

// ------------------------------------------------------------ Building blocks

lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    return o;
}

// Children may stick out a little: LVGL draws them only as far as the object announces.
constexpr int kOverhang = 4;
constexpr int kUnitWidth = 78;   // name of an AMS in front of its slot buttons: "AMS HT-A" and wider letters
constexpr int kCardRadius = 12;
// A card nearly fills the display: nobody needs the view behind it. The rest is what its edge and padding leave.
constexpr int kCardW = 476, kCardMaxH = 316, kCardPad = 14;
constexpr int kCardInner = kCardW - 2 * (kCardPad + 2);
void overhang(lv_obj_t *o)
{
    lv_obj_set_overflow_visible(o, true);
    lv_obj_add_event_cb(o, [](lv_event_t *e) { lv_event_set_ext_draw_size(e, kOverhang + 1); }, LV_EVENT_REFR_EXT_DRAW_SIZE, nullptr);
    lv_obj_refresh_ext_draw_size(o);
}

lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font = &sw_font_14, uint32_t color = kFg)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

// Single line with "..." at the end. LONG_DOT alone only truncates with a fixed height;
// with content height, LVGL wraps the text.
void one_line(lv_obj_t *l)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
}

// The theme gives every button a shadow. It is blurred in software for each picture, which made long
// cards stutter while scrolling, and on the dark background it is hardly visible.
lv_obj_t *bare_button(lv_obj_t *parent)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_style_shadow_width(b, 0, 0);
    return b;
}

lv_obj_t *button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, uint32_t color = kAccent, void *data = nullptr)
{
    lv_obj_t *b = bare_button(parent);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_pad_hor(b, 16, 0);
    lv_obj_set_style_pad_ver(b, 10, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = label(b, text, &sw_font_20);
    lv_obj_center(l);
    return b;
}

lv_obj_t *qr(lv_obj_t *parent, const char *data, int size)
{
    lv_obj_t *q = lv_qrcode_create(parent);
    lv_qrcode_set_size(q, size);
    lv_qrcode_set_dark_color(q, lv_color_black());
    lv_qrcode_set_light_color(q, lv_color_white());
    lv_qrcode_update(q, data, strlen(data));
    lv_obj_set_style_border_color(q, lv_color_white(), 0);
    lv_obj_set_style_border_width(q, 6, 0);
    return q;
}

const char *link_text(state::PrinterLink l)
{
    switch (l) {
    case state::PrinterLink::NotConfigured: return tr(i18n::kLinkNotConfigured);
    case state::PrinterLink::WaitingForNetwork: return tr(i18n::kLinkWaitingForNetwork);
    case state::PrinterLink::Connecting: return tr(i18n::kLinkConnecting);
    case state::PrinterLink::Online: return tr(i18n::kLinkOnline);
    case state::PrinterLink::Offline: return tr(i18n::kLinkOffline);
    case state::PrinterLink::AuthFailed: return tr(i18n::kLinkAuthFailed);
    case state::PrinterLink::TrustMismatch: return tr(i18n::kLinkTrustMismatch);
    }
    return "";
}

uint32_t link_color(state::PrinterLink l)
{
    switch (l) {
    case state::PrinterLink::Online: return kOk;
    case state::PrinterLink::AuthFailed:
    case state::PrinterLink::TrustMismatch: return kBad;
    default: return kDim;
    }
}

// After a cancelled or failed print the printer reports "FAILED" until the next one starts, but it is ready
// all the same: how the print ended stands in the history, and an error has its own message.
bool job_idle(const char *s) { return strcmp(s, "IDLE") == 0 || strcmp(s, "FAILED") == 0; }

const char *job_text(const char *s)
{
    if (job_idle(s)) return tr(i18n::kJobIdle);
    if (strcmp(s, "PREPARE") == 0 || strcmp(s, "SLICING") == 0) return tr(i18n::kJobPrepare);
    if (strcmp(s, "RUNNING") == 0) return tr(i18n::kJobRunning);
    if (strcmp(s, "PAUSE") == 0) return tr(i18n::kJobPause);
    if (strcmp(s, "FINISH") == 0) return tr(i18n::kJobFinish);
    return tr(i18n::kJobUnknown);
}

void open_slot_card(uint16_t slot, const state::Tray &t);
void reopen_slot_card(uint16_t slot);
void slot_takes_scan();   // a spool scanned afterwards goes into the slot of the open card
void open_hms_card(lv_event_t *);
void open_weigh_card(lv_event_t *);
void open_number_card(lv_event_t *);
void open_staged_card(lv_event_t *);
void open_job_card(lv_event_t *);
void open_dry_card(lv_event_t *);
void open_auto_card(lv_event_t *);
void open_short_card(lv_event_t *);
void open_device_page(lv_event_t *);
void open_weight_card(lv_event_t *);
bool auto_line(const autodry::Info &a, char *out, size_t cap);
bool find_spool(uint32_t id, core::Spool &out);

const char *hms_level_text(core::hms::Level l)
{
    switch (l) {
    case core::hms::Level::Fatal: return tr(i18n::kHmsFatal);
    case core::hms::Level::Serious: return tr(i18n::kHmsSerious);
    case core::hms::Level::Common: return tr(i18n::kHmsCommon);
    case core::hms::Level::Info: return tr(i18n::kHmsInfo);
    case core::hms::Level::Unknown: break;
    }
    return tr(i18n::kHmsUnknown);
}

// Colors as on the printer: red only for errors, orange for warnings.
uint32_t hms_level_color(core::hms::Level l)
{
    if (l == core::hms::Level::Fatal) return kBad;
    return l == core::hms::Level::Serious ? kWarn : kDim;
}

// "A4" or "AMS-B" if the code names an AMS; otherwise empty.
void hms_where(const core::hms::Entry &e, char *out, size_t cap)
{
    out[0] = '\0';
    int unit, tray;
    if (!core::hms::ams_place(e, &unit, &tray)) return;
    if (tray >= 0) {
        ams::short_name(ams::key(0, unit, tray), out, cap);
    } else {
        ams::unit_name(unit, out, cap);
    }
}

// "0700_2300_0002_0025  ·  A4  ·  Warning"
void hms_line(const core::hms::Entry &e, bool with_code, char *out, size_t cap)
{
    char code[20], where[16];
    core::hms::format(e, code, sizeof(code));
    hms_where(e, where, sizeof(where));
    const char *lvl = hms_level_text(core::hms::level(e.code));
    if (with_code) {
        snprintf(out, cap, "%s%s%s  ·  %s", code, where[0] ? "  ·  " : "", where, lvl);
    } else {
        snprintf(out, cap, "%s%s%s", where, where[0] ? "  ·  " : "", lvl);
    }
}

// Show messages only while the printer is connected (otherwise they are outdated).
bool hms_visible(const state::Printer &p)
{
    return p.link == state::PrinterLink::Online && (p.hms_count > 0 || p.print_error != 0);
}
bool material_matches(const char *printer, const char *spool);

// Slot key and printer data of the tapped slot (for the card).
struct TrayRef {
    uint16_t slot;
    state::Tray tray;
};
EXT_RAM_BSS_ATTR TrayRef g_tray_refs[state::kMaxUnits * state::kTraysPerUnit + state::kMaxExternal];
size_t g_tray_ref_count = 0;

void on_tray(lv_event_t *e)
{
    const size_t i = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
    if (i >= g_tray_ref_count) return;
    reopen_slot_card(g_tray_refs[i].slot);
    slot_takes_scan();
}

uint16_t g_active_slot = 0xFFFF;   // active slot of the drawn report
uint16_t g_nozzle_slot[state::kMaxExtruders] = {0xFFFF, 0xFFFF};   // … and what each of the two nozzles has loaded

// Printer shown (with several printers, switched with the dots in the header).
int g_shown_printer = 0;

void show_printer(int printer);

void on_next_printer(lv_event_t *)
{
    for (int i = 1; i < state::kMaxPrinters; i++) {
        const int next = (g_shown_printer + i) % state::kMaxPrinters;
        if (state::configured(next)) return show_printer(next);
    }
}

// Color of the dot: red = not connected or severe message, orange = message or pause.
uint32_t printer_color(const state::Printer &p)
{
    if (p.link != state::PrinterLink::Online) return kBad;
    if (p.hms_count > 0 && core::hms::worst(p.hms, p.hms_count) == core::hms::Level::Fatal) return kBad;
    return p.hms_count > 0 || p.print_error != 0 || strcmp(p.job_state, "PAUSE") == 0 ? kWarn : kOk;
}

// Material in a slot of the given width. A long name ("PAHT-CF") breaks at its hyphen; where a second line has to
// stay free, only the part before the hyphen is shown.
void slot_material(char *out, size_t cap, const char *material, int32_t width, bool one_line)
{
    lv_point_t size;
    lv_text_get_size(&size, material, &sw_font_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const char *hyphen = strchr(material, '-');
    if (size.x <= width || hyphen == nullptr) {
        strlcpy(out, material, cap);
        return;
    }
    const int head = static_cast<int>(hyphen - material);
    if (one_line) snprintf(out, cap, "%.*s", head, material);
    else snprintf(out, cap, "%.*s-\n%s", head, material, hyphen + 1);
}

void tray_box(lv_obj_t *parent, const state::Tray &t, uint16_t slot)
{
    // The active slot (filament in the extruder) gets a light frame inside its area,
    // with a dark gap to the filament color: easy to see even with light colors.
    const bool active = slot == g_active_slot;
    lv_obj_t *box = plain(parent);    // touch area
    lv_obj_set_size(box, 52, 44);
    lv_obj_t *face = box;             // area in the filament color
    if (active) {
        lv_obj_set_style_radius(box, 8, 0);
        lv_obj_set_style_bg_color(box, lv_color_hex(kFg), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(box, 3, 0);
        face = plain(box);
        lv_obj_set_size(face, lv_pct(100), lv_pct(100));
        lv_obj_set_clickable(face, false);
    }
    lv_obj_set_style_radius(face, active ? 5 : 6, 0);
    lv_obj_set_style_border_width(face, active ? 2 : 1, 0);
    lv_obj_set_style_border_color(face, lv_color_hex(active ? kBg : kLine), 0);
    if (g_tray_ref_count < sizeof(g_tray_refs) / sizeof(g_tray_refs[0])) {
        g_tray_refs[g_tray_ref_count] = {slot, t};
        lv_obj_set_clickable(box, true);
        lv_obj_add_event_cb(box, on_tray, LV_EVENT_CLICKED, reinterpret_cast<void *>(g_tray_ref_count));
        g_tray_ref_count++;
    }

    static core::Spool &sp = keep<core::Spool>();
    static bambu::Info &bi = keep<bambu::Info>();
    const uint32_t id = ams::spool_in(slot);
    const bool assigned = id != 0 && find_spool(id, sp);
    // Unknown Bambu spool in the slot: orange outline (tapping it offers to add the spool).
    const bool offer = t.loaded && bambu::get(slot, &bi) && bi.spool == 0;
    if (assigned || offer) {
        const bool mismatch = assigned && t.loaded && !material_matches(t.material, sp.material);
        lv_obj_set_style_border_width(face, 2, 0);
        lv_obj_set_style_border_color(face, lv_color_hex(mismatch ? kBad : (offer ? kWarn : kAccent)), 0);
    }
    if (t.loaded || assigned) {
        const uint32_t c = t.loaded ? (t.rgb & 0xFFFFFF) : (sp.color_count ? sp.colors[0] : kLine);
        const float lum = ((c >> 16) & 0xFF) * 0.299f + ((c >> 8) & 0xFF) * 0.587f + (c & 0xFF) * 0.114f;
        lv_obj_set_style_bg_color(face, lv_color_hex(c), 0);
        lv_obj_set_style_bg_opa(face, LV_OPA_COVER, 0);
        // Material on top, below it what is left: the weight, without one the printer's percentage.
        char text[32], left[16] = "";
        const int32_t rest = assigned ? sp.remaining_g() : -1;
        const int32_t width = active ? 42 : 48;   // inside the frame
        if (rest >= 0) snprintf(left, sizeof(left), "\n%ld g", static_cast<long>(rest));
        else if (t.loaded && t.remain_pct >= 0) snprintf(left, sizeof(left), "\n%d%%", t.remain_pct);
        slot_material(text, sizeof(text), assigned ? sp.material : t.material, width, rest >= 0);
        // A name in two lines is worth more than the percentage (the card has both).
        if (strchr(text, '\n') == nullptr) strlcat(text, left, sizeof(text));
        lv_obj_t *l = label(face, text, &sw_font_14, lum > 140 ? 0x000000 : 0xFFFFFF);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    } else {
        lv_obj_set_style_bg_color(face, lv_color_hex(kBg), 0);
        lv_obj_set_style_bg_opa(face, active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        // "?" = spool is present, but the printer does not know it yet
        lv_obj_t *l = label(face, t.filled() ? "?" : tr(i18n::kEmptySlot), &sw_font_14, t.filled() ? kFg : kDim);
        lv_obj_center(l);
    }
    // Two nozzles: which one has this slot loaded. In the corner and a little over the edge, so that material
    // and weight stay readable.
    for (int e = 0; e < state::kMaxExtruders; e++) {
        if (g_nozzle_slot[e] != slot) continue;
        lv_obj_t *mark = plain(box);
        lv_obj_set_ignore_layout(mark, true);
        lv_obj_set_clickable(mark, false);
        lv_obj_set_size(mark, 15, 15);
        lv_obj_set_style_radius(mark, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(mark, lv_color_hex(kFg), 0);
        lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
        lv_obj_center(label(mark, e == core::extruder::kRight ? "R" : "L", &sw_font_14, kBg));
        const int out = kOverhang + (active ? 3 : 0);   // the active one is padded
        const bool second = e > 0 && g_nozzle_slot[0] == slot;   // both on the same slot: one in each corner
        lv_obj_align(mark, second ? LV_ALIGN_TOP_LEFT : LV_ALIGN_TOP_RIGHT, second ? -out : out, -out);
        overhang(box);
    }
}

// Header of an AMS: name, temperature, humidity. If it can dry, there is a drop on the right,
// while drying the remaining time; tapping the line opens the card for it.
void unit_head(lv_obj_t *col, const char *title, const state::Unit *u)
{
    if (u == nullptr || !drying::shown(*u)) {
        label(col, title, &sw_font_14, kDim);
        return;
    }
    lv_obj_t *row = plain(col);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_min_width(row, u->tray_count * 56 - 4, 0);   // as wide as the slots; wider for the AMS HT
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_clickable(row, true);
    lv_obj_set_ext_click_area(row, 8);
    lv_obj_add_event_cb(row, open_dry_card, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(u->id)));
    const bool on = u->dry_min > 0;
    label(row, title, &sw_font_14, kDim);
    char text[24];
    if (on) snprintf(text, sizeof(text), LV_SYMBOL_TINT " %d:%02d", u->dry_min / 60, u->dry_min % 60);
    else strlcpy(text, LV_SYMBOL_TINT, sizeof(text));
    label(row, text, &sw_font_14, on ? kWarn : kAccent);
}

// unit: the printer's unit identifier, or ams::kExternalUnit (slot = index). head: the AMS for it.
void unit_block(lv_obj_t *parent, const char *title, const state::Tray *trays, int count, int unit, const state::Unit *head = nullptr)
{
    lv_obj_t *col = plain(parent);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 4, 0);
    overhang(col);   // the marks of the nozzles
    unit_head(col, title, head);
    lv_obj_t *row = plain(col);
    overhang(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 4, 0);
    for (int i = 0; i < count; i++) {
        const int tray = unit == ams::kExternalUnit ? i : trays[i].id;
        tray_box(row, trays[i], ams::key(g_shown_printer, unit, tray));
    }
}

// ------------------------------------------------------------ Content

void build_setup(const state::Snapshot &s)
{
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(g_content, 16, 0);
    char wifi[96];
    snprintf(wifi, sizeof(wifi), "WIFI:T:WPA;S:%s;P:%s;;", s.net.ap_ssid, s.net.ap_pass);
    qr(g_content, wifi, 150);

    lv_obj_t *col = plain(g_content);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 6, 0);
    label(col, tr(i18n::kSetupTitle), &sw_font_28);
    if (s.net.sta_configured) {
        lv_obj_t *l = label(col, tr(i18n::kSetupWifiFailed), &sw_font_14, kBad);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    }
    lv_obj_t *l1 = label(col, tr(i18n::kSetupStep1));
    lv_obj_set_width(l1, lv_pct(100));
    lv_label_set_long_mode(l1, LV_LABEL_LONG_MODE_WRAP);
    char line[64];
    snprintf(line, sizeof(line), "%s: %s", tr(i18n::kNetworkName), s.net.ap_ssid);
    label(col, line, &sw_font_20);
    snprintf(line, sizeof(line), "%s: %s", tr(i18n::kPassword), s.net.ap_pass);
    label(col, line, &sw_font_20);
    label(col, tr(i18n::kSetupStep2));
    label(col, "http://192.168.4.1", &sw_font_20, kAccent);
}

// Wi-Fi came over USB (improv.cpp) and there is no web password yet: only who sees the display gets in.
void build_finish_setup(const state::Snapshot &s)
{
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(g_content, 16, 0);
    char url[64];
    snprintf(url, sizeof(url), "http://%s/#setup=%s", s.net.ip, s.net.setup_code);
    qr(g_content, url, 150);

    lv_obj_t *col = plain(g_content);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 8, 0);
    label(col, tr(i18n::kFinishTitle), &sw_font_20);   // the larger font does not fit beside the QR code
    lv_obj_t *hint = label(col, tr(i18n::kFinishHint));
    lv_obj_set_width(hint, lv_pct(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    snprintf(url, sizeof(url), "http://%s", s.net.ip);
    label(col, url, &sw_font_20, kAccent);
    snprintf(url, sizeof(url), tr(i18n::kFinishCode), s.net.setup_code);
    label(col, url, &sw_font_20);
}

void build_no_printer(const state::Snapshot &s)
{
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_content, 8, 0);
    label(g_content, tr(i18n::kNoPrinter), &sw_font_28);
    label(g_content, tr(i18n::kPrinterSetupHint));
    char url[64];
    snprintf(url, sizeof(url), "http://%s.local", s.net.hostname);
    label(g_content, url, &sw_font_20, kAccent);
    if (s.net.ip[0] != '\0') {
        snprintf(url, sizeof(url), "http://%s", s.net.ip);
        label(g_content, url, &sw_font_20, kAccent);
    }
}

// Consumption of the current print: per slot so far (by layer, otherwise grams x progress) / according to the file.
void usage_line()
{
    static usage::Current &u = keep<usage::Current>();   // not on the stack of the LVGL task
    u = usage::current(g_shown_printer);
    if (!u.active) return;
    char line[256];
    int n = snprintf(line, sizeof(line), "%s:", tr(i18n::kUsage));
    if (u.source == usage::Source::Pending) {
        snprintf(line + n, sizeof(line) - n, " %s", tr(i18n::kUsageSearching));
    } else if (u.source != usage::Source::File) {
        snprintf(line + n, sizeof(line) - n, " %s", tr(i18n::kUsageNoFile));
    } else {
        for (int i = 0; i < u.count && n < static_cast<int>(sizeof(line)) - 1; i++) {
            const usage::Line &l = u.lines[i];
            if (l.grams <= 0) continue;
            char slot[16];
            ams::short_name(l.slot, slot, sizeof(slot));
            bool replaced = false;   // another spool took over this filament later
            for (int k = i + 1; k < u.count; k++) replaced |= u.lines[k].filament == l.filament;
            if (replaced || (l.flags & usage::kRefill)) {
                // Part of a filament: what this spool gave, without the planned total of all of them.
                n += snprintf(line + n, sizeof(line) - n, "  %s %.0f g", slot, static_cast<double>(u.live[i]));
                if ((l.flags & usage::kRefill) && n < static_cast<int>(sizeof(line)) - 1) {
                    n += snprintf(line + n, sizeof(line) - n, " (");
                    if (n < static_cast<int>(sizeof(line)) - 1) n += snprintf(line + n, sizeof(line) - n, tr(i18n::kUsageRefill), l.from_layer);
                    if (n < static_cast<int>(sizeof(line)) - 1) n += snprintf(line + n, sizeof(line) - n, ")");
                }
                continue;
            }
            n += snprintf(line + n, sizeof(line) - n, "  %s%s%.0f/%.0f g", slot, " ", static_cast<double>(u.live[i]),
                          static_cast<double>(l.grams));
        }
    }
    lv_obj_t *l = label(g_content, line, &sw_font_14, kDim);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
}

// Bordered line across the printer view that opens a card.
void banner(const char *text, uint32_t color, lv_event_cb_t cb)
{
    lv_obj_t *bn = plain(g_content);
    lv_obj_set_size(bn, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_border_width(bn, 1, 0);
    lv_obj_set_style_border_color(bn, lv_color_hex(color), 0);
    lv_obj_set_style_radius(bn, 6, 0);
    lv_obj_set_style_pad_hor(bn, 8, 0);
    lv_obj_set_style_pad_ver(bn, 6, 0);
    lv_obj_set_clickable(bn, true);
    lv_obj_add_event_cb(bn, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *l = label(bn, text, &sw_font_14, color);
    one_line(l);
    lv_obj_set_width(l, lv_pct(100));
}

// The running print needs more than is left on a spool.
void short_text(const core::enough::Short &s, char *out, size_t cap)
{
    if (s.refill_helps()) snprintf(out, cap, tr(i18n::kShortRefill), static_cast<unsigned>(s.spool));
    else snprintf(out, cap, tr(i18n::kShortLine), static_cast<unsigned>(s.spool), static_cast<long>(s.missing_g));
}

void short_banner(const state::Printer &p)
{
    if (p.short_count == 0) return;
    char text[72], line[96];
    short_text(p.shorts[0], text, sizeof(text));
    const int n = snprintf(line, sizeof(line), LV_SYMBOL_WARNING "  %s", text);
    if (p.short_count > 1 && n < static_cast<int>(sizeof(line))) snprintf(line + n, sizeof(line) - n, "  (+%d)", p.short_count - 1);
    banner(line, p.shorts[0].refill_helps() ? kAccent : kWarn, open_short_card);
}

// A newer version was found at the update source: say so while no print is running. A tap leads to the
// settings; it is installed from there or from the web app, never by itself.
void update_line()
{
    char found[24];
    updater::available(found, sizeof(found));
    if (found[0] == '\0') return;
    char line[64];
    snprintf(line, sizeof(line), tr(i18n::kUpdateFound), found);
    lv_obj_t *l = label(g_content, line, &sw_font_14, kAccent);
    lv_obj_set_clickable(l, true);
    lv_obj_set_ext_click_area(l, 8);
    lv_obj_add_event_cb(l, open_device_page, LV_EVENT_CLICKED, nullptr);
}

// Expected end: "15:42", with the date if it is on another day. Empty = unknown.
void finish_text(int64_t finish_at, char *out, size_t cap)
{
    out[0] = '\0';
    if (finish_at <= 0) return;
    const time_t now = time(nullptr), end = static_cast<time_t>(finish_at);
    struct tm a, b;
    localtime_r(&now, &a);
    localtime_r(&end, &b);
    const bool today = a.tm_yday == b.tm_yday && a.tm_year == b.tm_year;
    strftime(out, cap, today ? "%H:%M" : (i18n::lang() == i18n::Lang::En ? "%m/%d %H:%M" : "%d.%m. %H:%M"), &b);
}

// "Off after the print" waits for the drying, too: an AMS heats, or the automatic drying is not done yet.
bool dry_first(const state::Printer &p, int printer)
{
    return plug::view_of(p).drying || autodry::info(printer).more;
}
const char *after_text(const plug::Info &socket, const state::Printer &p, int printer)
{
    const bool dry = dry_first(p, printer);
    if (socket.after == plug::After::WaitEnd) return tr(dry ? i18n::kPlugAfterDrySet : i18n::kPlugAfterSet);
    return tr(dry ? i18n::kPlugDrySet : i18n::kPlugCoolSet);
}

void build_printer(const state::Snapshot &s)
{
    const state::Printer &p = s.printer;
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_content, 4, 0);
    lv_obj_set_style_pad_ver(g_content, 8, 0);   // so that two rows of AMS fit without scrolling
    lv_obj_set_scrollable(g_content, true);

    // Header: dot (green = connected, red = not), name, and the job to the right of it.
    const bool online = p.link == state::PrinterLink::Online;
    const bool active = online && (strcmp(p.job_state, "RUNNING") == 0 || strcmp(p.job_state, "PAUSE") == 0 ||
                                   strcmp(p.job_state, "PREPARE") == 0);
    g_active_slot = online ? p.active_slot : 0xFFFF;
    for (int e = 0; e < state::kMaxExtruders; e++) g_nozzle_slot[e] = online ? p.nozzle_slot[e] : 0xFFFF;
    lv_obj_t *head = plain(g_content);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 8, 0);
    const auto add_dot = [](lv_obj_t *parent, uint32_t color, bool shown) {
        lv_obj_t *dot = plain(parent);
        lv_obj_set_size(dot, 12, 12);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        if (shown) {   // ring around the one shown out of several
            lv_obj_set_style_outline_width(dot, 2, 0);
            lv_obj_set_style_outline_pad(dot, 2, 0);
            lv_obj_set_style_outline_color(dot, lv_color_hex(kFg), 0);
        }
    };
    lv_obj_t *name = nullptr;
    if (!state::several()) {
        add_dot(head, online ? kOk : kBad, false);
        name = label(head, p.name, &sw_font_20);
        one_line(name);
        lv_obj_set_style_max_width(name, lv_pct(40), 0);
    } else {
        // Several printers: one dot per printer; tapping shows the next one.
        lv_obj_t *sw = plain(head);
        lv_obj_set_size(sw, lv_pct(44), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(sw, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sw, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(sw, 9, 0);
        lv_obj_set_style_pad_all(sw, 5, 0);
        lv_obj_set_style_radius(sw, 6, 0);
        lv_obj_set_style_border_width(sw, 1, 0);
        lv_obj_set_style_border_color(sw, lv_color_hex(kLine), 0);
        lv_obj_set_clickable(sw, true);
        lv_obj_set_ext_click_area(sw, 10);
        lv_obj_add_event_cb(sw, on_next_printer, LV_EVENT_CLICKED, nullptr);
        for (int i = 0; i < state::kMaxPrinters; i++) {
            if (!state::configured(i)) continue;
            add_dot(sw, state::read_printer(i, printer_color), i == s.index);
        }
        name = label(sw, p.name, &sw_font_20);
        one_line(name);
        lv_obj_set_flex_grow(name, 1);
    }
    char job[96] = "";
    uint32_t job_color = kFg;
    const plug::Info socket = plug::info(s.index);
    const bool power_off = socket.known && !socket.on;
    if (power_off) {
        strlcpy(job, tr(i18n::kPlugIsOff), sizeof(job));
        job_color = kDim;
    } else if (!online) {
        strlcpy(job, link_text(p.link), sizeof(job));
        job_color = link_color(p.link) == kBad ? kBad : kDim;
    } else if (p.job_state[0] != '\0') {
        int n = 0;
        // The bar already says "Printing"; other states are shown first.
        if (strcmp(p.job_state, "RUNNING") != 0) n = snprintf(job, sizeof(job), "%s", job_text(p.job_state));
        if (strcmp(p.job_state, "PAUSE") == 0) job_color = kWarn;
        else if (strcmp(p.job_state, "FINISH") == 0) job_color = kOk;
        else if (!active) job_color = kDim;
        auto sep = [&]() { return n > 0 ? "  ·  " : ""; };
        if (active && p.percent >= 0) n += snprintf(job + n, sizeof(job) - n, "%s%d %%", sep(), p.percent);
        if (active && p.layer >= 0 && p.total_layers > 0) {
            // Next to the printer selection there is less room: leave out the word "Layer" then.
            const bool brief = state::several();
            n += snprintf(job + n, sizeof(job) - n, "%s%s%s%d/%d", sep(), brief ? "" : tr(i18n::kLayer), brief ? "" : " ",
                          p.layer, p.total_layers);
        }
        // Remaining time only while it is running: next to "Paused" there is no room for it, the card shows it.
        if (active && p.remaining_min >= 0 && strcmp(p.job_state, "PAUSE") != 0) {
            snprintf(job + n, sizeof(job) - n, "%s%s %d:%02d", sep(), tr(i18n::kRemaining), p.remaining_min / 60,
                     p.remaining_min % 60);
        }
    }
    lv_obj_t *jl = label(head, job, &sw_font_14, job_color);
    one_line(jl);
    lv_obj_set_flex_grow(jl, 1);
    lv_obj_set_style_text_align(jl, LV_TEXT_ALIGN_RIGHT, 0);
    if (active || socket.configured) {
        // Tapping the header: job card with pause, resume and stop, plus the smart plug.
        label(head, !active ? LV_SYMBOL_POWER : strcmp(p.job_state, "PAUSE") == 0 ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE, &sw_font_20,
              kAccent);
        lv_obj_set_clickable(head, true);
        lv_obj_set_ext_click_area(head, 10);
        lv_obj_add_event_cb(head, open_job_card, LV_EVENT_CLICKED, nullptr);
    }
    if (active && p.percent >= 0) {
        lv_obj_t *bar = lv_bar_create(g_content);
        lv_obj_set_size(bar, lv_pct(100), 6);
        lv_bar_set_value(bar, p.percent, LV_ANIM_OFF);
    }
    if (power_off) {
        // Switching on needs no confirmation: one tap is enough.
        char text[48];
        snprintf(text, sizeof(text), LV_SYMBOL_POWER "  %s", tr(socket.busy ? i18n::kPlugBusy : i18n::kPlugTurnOn));
        lv_obj_t *b = button(g_content, text, [](lv_event_t *) { plug::turn(g_shown_printer, true); }, kAccent);
        lv_obj_set_size(b, lv_pct(100), 48);
    } else if (socket.after != plug::After::Off) {
        lv_obj_t *l = label(g_content, after_text(socket, p, s.index), &sw_font_14, kAccent);
        one_line(l);
        lv_obj_set_width(l, lv_pct(100));
    }
    if (hms_visible(p)) {
        // Tappable notice: the most severe message, number of further ones; the card shows all.
        const core::hms::Level worst = core::hms::worst(p.hms, p.hms_count);
        char line[96];
        if (p.hms_count > 0) {
            int first = 0;
            for (int i = 0; i < p.hms_count; i++) {
                if (core::hms::level(p.hms[i].code) == worst) {
                    first = i;
                    break;
                }
            }
            char text[80];
            hms_line(p.hms[first], true, text, sizeof(text));
            int n = snprintf(line, sizeof(line), LV_SYMBOL_WARNING "  %s", text);
            if (p.hms_count > 1) snprintf(line + n, sizeof(line) - n, "  (+%d)", p.hms_count - 1);
        } else {
            char err[12], text[32];
            core::hms::format_error(p.print_error, err, sizeof(err));
            snprintf(text, sizeof(text), tr(i18n::kPrintError), err);
            snprintf(line, sizeof(line), LV_SYMBOL_WARNING "  %s", text);
        }
        banner(line, p.hms_count > 0 ? hms_level_color(worst) : kWarn, open_hms_card);
    }
    if (active) short_banner(p);

    // Automatic drying: which AMS are too damp or drying; tapping opens the card to approve or stop.
    if (const autodry::Info a = autodry::info(s.index); online && a.on) {
        char line[96];
        if (auto_line(a, line, sizeof(line))) banner(line, a.active() ? kAccent : kWarn, open_auto_card);
    }

    // Spool in hand (scanned or removed): tappable while it is waiting for a slot.
    if (const core::staging::Info st = staging::info(); st.spool != 0) {
        char line[64];
        if (st.slot != core::staging::kNoSlot) {
            char slot[16];
            ams::slot_name(st.slot, slot, sizeof(slot));
            snprintf(line, sizeof(line), tr(i18n::kStageBound), slot);
        } else {
            snprintf(line, sizeof(line), tr(i18n::kStageBanner), static_cast<unsigned>(st.spool));
        }
        banner(line, kAccent, open_staged_card);
    }

    // Name of the job (after a finished print it stays until the printer is ready again).
    // To the right of it the expected end; it is never truncated, only the name is.
    char at[20] = "";
    if (active) finish_text(p.finish_at, at, sizeof(at));
    if (online && !job_idle(p.job_state) && (p.job_name[0] != '\0' || at[0] != '\0')) {
        lv_obj_t *row = plain(g_content);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, 12, 0);
        lv_obj_t *jn = label(row, p.job_name, &sw_font_14, kDim);
        one_line(jn);
        lv_obj_set_flex_grow(jn, 1);
        if (at[0] != '\0') {
            char end[40];
            snprintf(end, sizeof(end), tr(i18n::kFinishAt), at);
            label(row, end, &sw_font_14, kOk);
        }
    }
    if (active) usage_line();
    else update_line();

    lv_obj_t *units = plain(g_content);
    lv_obj_set_size(units, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(units, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(units, 16, 0);
    lv_obj_set_style_pad_row(units, 6, 0);
    for (int i = 0; i < p.unit_count; i++) {
        const state::Unit &u = p.units[i];
        char title[48];
        ams::unit_name(u.id, title, sizeof(title));
        int n = static_cast<int>(strlen(title));
        if (!std::isnan(u.temp_c)) n += snprintf(title + n, sizeof(title) - n, "  %.0f °C", u.temp_c);
        if (u.humidity_pct >= 0) snprintf(title + n, sizeof(title) - n, "  %d %%", u.humidity_pct);
        unit_block(units, title, u.trays, u.tray_count, u.id, online ? &u : nullptr);
    }
    if (p.external_shown() > 0) {
        unit_block(units, tr(i18n::kExternal), p.external, p.external_shown(), ams::kExternalUnit);
    }
}

// What is wrong with the reader or the scale (core/health.hpp), and how to say it.
core::health::Finding finding(const state::Nfc &n, const state::Scale &sc)
{
    return core::health::find(n.reader == state::NfcReader::NotFound, sc.connected, sc.calibrated,
                              static_cast<core::health::Finding>(sc.finding));
}

struct DiagTexts {
    i18n::Key title, fix;
};

DiagTexts diag_texts(core::health::Finding f)
{
    using core::health::Finding;
    switch (f) {
        case Finding::ReaderMissing: return {i18n::kDiagReader, i18n::kDiagReaderFix};
        case Finding::ScaleMissing: return {i18n::kDiagScale, i18n::kDiagScaleFix};
        case Finding::ScaleLoose: return {i18n::kDiagLoose, i18n::kDiagLooseFix};
        case Finding::ScaleUncalibrated: return {i18n::kDiagUncal, i18n::kDiagUncalFix};
        case Finding::ScaleOffZero: return {i18n::kDiagZero, i18n::kDiagZeroFix};
        case Finding::ScaleRestless: return {i18n::kDiagRestless, i18n::kDiagRestlessFix};
        case Finding::None: break;
    }
    return {i18n::kScale, i18n::kScale};
}

void refresh_bars(const state::Snapshot &s)
{
    char text[64];
    int n = 0;
    text[0] = '\0';
    if (s.net.time_synced) {
        const time_t now = time(nullptr);
        struct tm tm_local;
        localtime_r(&now, &tm_local);
        n = strftime(text, sizeof(text), "%H:%M   ", &tm_local);
    }
    if (s.net.sta_connected) {
        snprintf(text + n, sizeof(text) - n, LV_SYMBOL_WIFI " %s", s.net.ip);
    } else if (s.net.ap_active) {
        snprintf(text + n, sizeof(text) - n, "%s", tr(i18n::kSetupTitle));
    } else if (s.net.sta_configured) {
        snprintf(text + n, sizeof(text) - n, "%s", tr(i18n::kWifiConnecting));
    } else {
        snprintf(text + n, sizeof(text) - n, "%s", tr(i18n::kNoWifi));
    }
    lv_label_set_text(g_status, text);

    // Line of the scale, or what is wrong with it or the reader; a tap explains it.
    using core::health::Finding;
    const Finding wrong = finding(s.nfc, s.scale);
    if (wrong == Finding::ReaderMissing || wrong == Finding::ScaleLoose || wrong == Finding::ScaleRestless) {
        snprintf(text, sizeof(text), "%s", tr(diag_texts(wrong).title));
    } else if (!s.scale.connected) {
        snprintf(text, sizeof(text), "%s: %s", tr(i18n::kScale), tr(i18n::kScaleNotConnected));
    } else if (!s.scale.calibrated) {
        snprintf(text, sizeof(text), "%s: %s", tr(i18n::kScale), tr(i18n::kScaleNotCalibrated));
    } else {
        char grams[24];
        snprintf(grams, sizeof(grams), tr(i18n::kScaleGrams), lroundf(s.scale.grams));
        snprintf(text, sizeof(text), "%s: %s%s", tr(i18n::kScale), grams, s.scale.stable ? "" : " ~");
    }
    if (strcmp(lv_label_get_text(g_scale), text) != 0) lv_label_set_text(g_scale, text);
    // Without a scale (it is optional) nothing is wrong.
    lv_obj_set_style_text_color(g_scale, lv_color_hex(wrong == Finding::None || wrong == Finding::ScaleMissing ? kDim : kWarn), 0);

    const size_t weigh = inv::weigh_count();
    if (weigh != g_weigh_shown) {
        g_weigh_shown = weigh;
        lv_obj_set_hidden(g_weigh, weigh == 0);
        snprintf(text, sizeof(text), tr(i18n::kWeighChip), static_cast<unsigned>(weigh));
        lv_label_set_text(g_weigh_label, text);
    }
}

void rebuild_content(const state::Snapshot &s)
{
    // Rebuild without losing the scroll position (reports arrive about once per second).
    const int32_t scroll_y = lv_obj_get_scroll_y(g_content);
    lv_obj_clean(g_content);
    lv_obj_set_style_pad_all(g_content, 12, 0);   // the printer view sets its own spacing
    g_tray_ref_count = 0;
    lv_obj_set_scrollable(g_content, false);
    if (s.net.ap_active && !s.net.sta_connected) {
        build_setup(s);
    } else if (s.net.sta_connected && s.net.setup_code[0] != '\0') {
        build_finish_setup(s);
    } else if (s.printer.link == state::PrinterLink::NotConfigured) {
        build_no_printer(s);
    } else {
        build_printer(s);
    }
    if (scroll_y > 0) {
        lv_obj_update_layout(g_content);
        lv_obj_scroll_to_y(g_content, scroll_y, LV_ANIM_OFF);   // limited to the new content
    }
}

// ------------------------------------------------------------ Settings

// A start page with tiles, behind each of them a page of its own.
enum class Page : uint8_t { Home, Display, Scale, Network, Device };
Page g_page = Page::Home;

void open_settings(lv_event_t *);
void show_page(Page page);
void refresh_page() { show_page(g_page); }
void build_main();
void passive(lv_obj_t *o);
void on_scale_line(lv_event_t *);

void on_back(lv_event_t *) { lv_screen_load(g_main); }
void on_page_back(lv_event_t *) { show_page(Page::Home); }

void on_restart(lv_event_t *) { esp_restart(); }
// Restarts the device when done; refused during a print. What happens until the first bytes arrive
// (connecting takes some seconds) stands on the page, after that comes the notice of update_begin().
void on_update(lv_event_t *)
{
    updater::install();
    refresh_page();
}
void on_update_search(lv_event_t *)
{
    updater::check();
    refresh_page();
}

void on_factory_confirmed(lv_event_t *)
{
    backup::forget_sd();   // otherwise the backup would come back on restart
    settings::erase_all();
    esp_restart();
}

void on_factory(lv_event_t *)
{
    lv_obj_t *box = lv_msgbox_create(nullptr);
    lv_msgbox_add_title(box, tr(i18n::kFactoryReset));
    lv_obj_t *text = lv_msgbox_add_text(box, tr(i18n::kFactoryResetConfirm));
    lv_obj_set_style_text_font(text, &sw_font_14, 0);
    lv_obj_t *yes = lv_msgbox_add_footer_button(box, tr(i18n::kYes));
    lv_obj_set_style_bg_color(yes, lv_color_hex(kBad), 0);
    lv_obj_add_event_cb(yes, on_factory_confirmed, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *no = lv_msgbox_add_footer_button(box, tr(i18n::kCancel));
    lv_obj_add_event_cb(no, [](lv_event_t *e) {
        lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(e));
        lv_msgbox_close(lv_obj_get_parent(lv_obj_get_parent(btn)));
    }, LV_EVENT_CLICKED, nullptr);
    lv_obj_set_style_text_font(box, &sw_font_14, 0);
}

void set_language(const char *code)
{
    settings::set_str(settings::kLanguage, code);
    i18n::set_lang(i18n::parse(code));
    state::update([&](state::Common &s) { strlcpy(s.lang, code, sizeof(s.lang)); });
    refresh_page();   // rebuild the settings in the new language
}

void on_screen_off_choice(lv_event_t *e)
{
    auto *b = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
    set_screen_off(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(b))));
    refresh_page();   // redraw the selection
}

// Settings on the device: compact (user request 0.10.2). On the left a fixed
// column with the label, on the right small option buttons; font 14 instead of 20/28,
// at 38 px the buttons are still tall enough for a finger.
constexpr int kSetLabelW = 112;
constexpr int kChipH = 38;

lv_obj_t *chip(lv_obj_t *parent, const char *text, lv_event_cb_t cb, bool selected)
{
    lv_obj_t *b = bare_button(parent);
    lv_obj_set_height(b, kChipH);
    lv_obj_set_style_bg_color(b, lv_color_hex(selected ? kAccent : kCard), 0);
    lv_obj_set_style_border_color(b, lv_color_hex(selected ? kAccent : kLine), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_pad_hor(b, 12, 0);
    lv_obj_set_style_pad_ver(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *l = label(b, text, &sw_font_14, selected ? 0xFFFFFF : kFg);
    lv_obj_center(l);
    return b;
}

// One row: label on the left, content on the right (return value), divider below.
lv_obj_t *settings_row(lv_obj_t *parent, const char *title, bool line = true)
{
    lv_obj_t *row = plain(parent);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(row, 6, 0);
    if (line) {
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(kLine), 0);
    }
    lv_obj_t *l = label(row, title, &sw_font_14, kDim);
    lv_obj_set_width(l, kSetLabelW);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t *box = plain(row);
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(box, 1);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(box, 6, 0);
    lv_obj_set_style_pad_row(box, 6, 0);
    return box;
}

// Row "Screen off": 1, 5, 15 min, never. The browser offers more steps; if a
// different one is selected there, none is highlighted here.
void screen_off_row(lv_obj_t *parent)
{
    lv_obj_t *box = settings_row(parent, tr(i18n::kScreenOff));
    const uint32_t current = g_screen_off_s.load();
    for (uint32_t v : {60u, 300u, 900u, 0u}) {
        char text[16];
        if (v == 0) {
            strlcpy(text, tr(i18n::kNever), sizeof(text));
        } else {
            snprintf(text, sizeof(text), "%u min", static_cast<unsigned>(v / 60));
        }
        lv_obj_t *b = chip(box, text, on_screen_off_choice, v == current);
        lv_obj_set_user_data(b, reinterpret_cast<void *>(static_cast<uintptr_t>(v)));
    }
}

void on_brightness_choice(lv_event_t *e)
{
    auto *b = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
    set_brightness(static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(b))));
    refresh_page();
}

void on_rotate(lv_event_t *)
{
    set_rotated(!rotated());
    refresh_page();
}

// Row "Brightness"; after it "Rotate" (180 degrees, for upside-down mounting).
void brightness_row(lv_obj_t *parent)
{
    lv_obj_t *box = settings_row(parent, tr(i18n::kBrightness));
    for (int v : {20, 50, 80, 100}) {
        char text[8];
        snprintf(text, sizeof(text), v == 100 ? "%d %%" : "%d", v);
        lv_obj_t *b = chip(box, text, on_brightness_choice, v == g_brightness.load());
        lv_obj_set_user_data(b, reinterpret_cast<void *>(static_cast<intptr_t>(v)));
    }
    chip(box, tr(i18n::kRotate), on_rotate, false);
}

// Yes/no for a question the display asks by itself.
void ask_row(lv_obj_t *parent, i18n::Key title, bool on, lv_event_cb_t yes, lv_event_cb_t no)
{
    lv_obj_t *box = settings_row(parent, tr(title));
    chip(box, tr(i18n::kSetAsk), yes, on);
    chip(box, tr(i18n::kSetNoAsk), no, !on);
}

// Lines that change while a page is open; on_tick refreshes them. Each writes its text and returns the colour.
using LiveText = uint32_t (*)(const state::Snapshot &s, char *out, size_t cap);
struct Live {
    lv_obj_t *l;
    LiveText text;
};
constexpr int kMaxLive = 6;
Live g_live[kMaxLive];
int g_live_count = 0;
uint32_t g_page_sig = 0;      // what the buttons of the page depend on

lv_obj_t *live(lv_obj_t *l, LiveText text, const state::Snapshot &s)
{
    char buf[160] = "";
    const uint32_t color = text(s, buf, sizeof(buf));
    lv_label_set_text(l, buf);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    if (g_live_count < kMaxLive) g_live[g_live_count++] = {l, text};
    return l;
}

const char *signal_text(int rssi)
{
    // The same steps as in the web app.
    return tr(rssi >= -58 ? i18n::kSigStrong : rssi >= -67 ? i18n::kSigGood : rssi >= -75 ? i18n::kSigFair : i18n::kSigWeak);
}

uint32_t display_text(const state::Snapshot &, char *out, size_t cap)
{
    const uint32_t off = g_screen_off_s.load();
    const int bright = g_brightness.load();
    if (off == 0) snprintf(out, cap, tr(i18n::kSetAlwaysOn), bright);
    else if (off % 60 == 0) snprintf(out, cap, tr(i18n::kSetOffAfter), bright, static_cast<unsigned>(off / 60));
    else snprintf(out, cap, tr(i18n::kSetOffAfterS), bright, static_cast<unsigned>(off));
    return kDim;
}

// The finding about reader and scale, otherwise that all is well.
uint32_t health_text(const state::Snapshot &s, char *out, size_t cap)
{
    const core::health::Finding f = finding(s.nfc, s.scale);
    strlcpy(out, tr(f == core::health::Finding::None ? i18n::kSetAllFine : diag_texts(f).title), cap);
    return f == core::health::Finding::None || f == core::health::Finding::ScaleMissing ? kDim : kWarn;
}

uint32_t weight_text(const state::Snapshot &s, char *out, size_t cap)
{
    if (!s.scale.connected || !s.scale.calibrated) {
        strlcpy(out, tr(s.scale.connected ? i18n::kScaleNotCalibrated : i18n::kScaleNotConnected), cap);
        return s.scale.connected ? kWarn : kDim;
    }
    snprintf(out, cap, "%ld g%s", lroundf(s.scale.grams), s.scale.stable ? "" : " ~");
    return kFg;
}

uint32_t reader_text(const state::Snapshot &s, char *out, size_t cap)
{
    const bool missing = s.nfc.reader == state::NfcReader::NotFound;
    strlcpy(out, tr(missing ? i18n::kDiagReader : s.nfc.reader == state::NfcReader::Ready ? i18n::kSetReady : i18n::kSetStarting), cap);
    return missing ? kWarn : kFg;
}

uint32_t wifi_text(const state::Snapshot &s, char *out, size_t cap)
{
    if (!s.net.sta_connected) {
        strlcpy(out, tr(s.net.sta_configured ? i18n::kWifiConnecting : i18n::kNoWifi), cap);
        return kWarn;
    }
    snprintf(out, cap, "%s%s%s", s.net.ssid, s.net.ssid[0] != '\0' ? ", " : "", signal_text(s.net.rssi));
    return kDim;
}

uint32_t version_text(const state::Snapshot &, char *out, size_t cap)
{
    char found[24];
    updater::available(found, sizeof(found));
    if (found[0] != '\0') {
        snprintf(out, cap, tr(i18n::kUpdateFound), found);
        return kAccent;
    }
    snprintf(out, cap, tr(i18n::kSetVersion), esp_app_get_description()->version);
    return kDim;
}

uint32_t update_text(const state::Snapshot &, char *out, size_t cap)
{
    const updater::Status u = updater::status();
    using P = updater::Phase;
    switch (u.phase) {
    case P::Checking: strlcpy(out, tr(i18n::kUpdChecking), cap); return kFg;
    case P::Current: strlcpy(out, tr(i18n::kUpdCurrent), cap); return kOk;
    case P::Installing:
    case P::Done: strlcpy(out, tr(i18n::kUpdConnecting), cap); return kAccent;
    case P::Failed: strlcpy(out, tr(i18n::kUpdFailed), cap); return kBad;
    case P::Available: {
        const int n = snprintf(out, cap, tr(i18n::kUpdateFound), u.version.c_str());
        if (updater::job_running() && n > 0 && n < static_cast<int>(cap)) snprintf(out + n, cap - n, ". %s", tr(i18n::kUpdNotNow));
        return kAccent;
    }
    case P::Idle: break;
    }
    strlcpy(out, tr(i18n::kUpdNone), cap);
    return kDim;
}

// What the buttons on the page depend on; if it changes, the page is drawn anew.
uint32_t page_sig(const state::Snapshot &s)
{
    uint32_t h = static_cast<uint32_t>(g_page) + 1;
    const auto mix = [&h](const char *t) { while (*t != '\0') h = (h ^ static_cast<uint8_t>(*t++)) * 16777619u; };
    if (g_page == Page::Network) {
        mix(s.net.ip);
        mix(s.net.hostname);
    }
    if (g_page == Page::Device) {
        h = h * 31 + static_cast<uint32_t>(updater::status().phase);
        h = h * 31 + (updater::job_running() ? 1 : 0) + (s.net.sta_connected ? 2 : 0);
    }
    return h;
}

void on_tile(lv_event_t *e) { show_page(static_cast<Page>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)))); }

void tile(lv_obj_t *grid, const char *icon, const char *title, LiveText sub, const state::Snapshot &s, Page page)
{
    lv_obj_t *t = plain(grid);
    lv_obj_set_size(t, 221, 112);
    lv_obj_set_style_radius(t, 10, 0);
    lv_obj_set_style_bg_color(t, lv_color_hex(kCard), 0);
    lv_obj_set_style_bg_color(t, lv_color_hex(kLine), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(t, 1, 0);
    lv_obj_set_style_border_color(t, lv_color_hex(kLine), 0);
    lv_obj_set_style_pad_all(t, 14, 0);
    lv_obj_set_style_pad_row(t, 8, 0);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_t *head = plain(t);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 10, 0);
    lv_obj_t *i = label(head, icon, &sw_font_20, kAccent);
    lv_obj_set_width(i, 26);
    lv_obj_set_style_text_align(i, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *l = label(head, title, &sw_font_20);
    one_line(l);
    lv_obj_set_flex_grow(l, 1);
    lv_obj_t *below = live(label(t, "", &sw_font_14, kDim), sub, s);
    lv_label_set_long_mode(below, LV_LABEL_LONG_DOT);
    lv_obj_set_size(below, lv_pct(100), 2 * lv_font_get_line_height(&sw_font_14));   // at most two lines
    passive(t);
    lv_obj_set_clickable(t, true);
    lv_obj_add_event_cb(t, on_tile, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(page)));
}

const char *page_title(Page p)
{
    switch (p) {
    case Page::Display: return tr(i18n::kSetDisplay);
    case Page::Scale: return tr(i18n::kSetScale);
    case Page::Network: return tr(i18n::kSetNetwork);
    case Page::Device: return tr(i18n::kDevice);
    case Page::Home: break;
    }
    return tr(i18n::kSettings);
}

void home_page(const state::Snapshot &s)
{
    lv_obj_t *grid = plain(g_settings);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 10, 0);
    lv_obj_set_style_pad_row(grid, 10, 0);
    tile(grid, LV_SYMBOL_EYE_OPEN, page_title(Page::Display), display_text, s, Page::Display);
    tile(grid, "g", tr(i18n::kScale), health_text, s, Page::Scale);
    tile(grid, LV_SYMBOL_WIFI, page_title(Page::Network), wifi_text, s, Page::Network);
    tile(grid, LV_SYMBOL_SETTINGS, page_title(Page::Device), version_text, s, Page::Device);
}

void display_page()
{
    lv_obj_t *lang = settings_row(g_settings, tr(i18n::kLanguage));
    const bool en = i18n::lang() == i18n::Lang::En;
    chip(lang, "Deutsch", [](lv_event_t *) { set_language("de"); }, !en);
    chip(lang, "English", [](lv_event_t *) { set_language("en"); }, en);
    screen_off_row(g_settings);
    brightness_row(g_settings);
}

void scale_page(const state::Snapshot &s)
{
    lv_obj_t *box = settings_row(g_settings, tr(i18n::kScale));
    lv_obj_set_style_min_width(live(label(box, "", &sw_font_20), weight_text, s), 110, 0);
    chip(box, tr(i18n::kShowScale), on_scale_line, false);   // tare, calibrate; or what is wrong and what helps
    live(label(settings_row(g_settings, tr(i18n::kSetReader)), "", &sw_font_14), reader_text, s);
    ask_row(g_settings, i18n::kSetSecond, g_ask_second.load(), [](lv_event_t *) { set_ask_second(true); refresh_page(); },
            [](lv_event_t *) { set_ask_second(false); refresh_page(); });
    ask_row(g_settings, i18n::kSetPlace, g_ask_place.load(), [](lv_event_t *) { set_ask_place(true); refresh_page(); },
            [](lv_event_t *) { set_ask_place(false); refresh_page(); });
}

void network_page(const state::Snapshot &s)
{
    lv_obj_t *wifi = settings_row(g_settings, tr(i18n::kSetWifi));
    lv_obj_t *l = live(label(wifi, "", &sw_font_14), wifi_text, s);
    one_line(l);
    lv_obj_set_width(l, lv_pct(100));
    if (s.net.sta_connected) chip(wifi, tr(i18n::kSetRejoin), [](lv_event_t *) { net::reconnect(); }, false);

    lv_obj_t *web = settings_row(g_settings, tr(i18n::kWebAccess), false);
    lv_obj_set_style_pad_column(web, 14, 0);
    char url[48];
    if (s.net.ip[0] != '\0') {
        snprintf(url, sizeof(url), "http://%s", s.net.ip);
        qr(web, url, 120);
    }
    lv_obj_t *info = plain(web);
    lv_obj_set_size(info, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(info, 6, 0);
    snprintf(url, sizeof(url), "http://%s.local", s.net.hostname);
    label(info, url, &sw_font_14, kAccent);
    if (s.net.ip[0] != '\0') {
        snprintf(url, sizeof(url), "http://%s", s.net.ip);
        label(info, url, &sw_font_14, kAccent);
    }
}

void device_page(const state::Snapshot &s)
{
    // Both places of the firmware: an update goes into the one that is not running.
    lv_obj_t *fw = settings_row(g_settings, tr(i18n::kSetFirmware));
    lv_obj_set_flex_flow(fw, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(fw, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    ota::Slot places[2];
    const int n = ota::slots(places);
    for (int i = 0; i < n; i++) {
        using S = ota::SlotState;
        const S st = places[i].state;
        const i18n::Key k = st == S::Active ? i18n::kSlotActive : st == S::Ready ? i18n::kSlotReady
                            : st == S::Failed ? i18n::kSlotFailed : st == S::Broken ? i18n::kSlotBroken : i18n::kSlotEmpty;
        char line[128];
        snprintf(line, sizeof(line), "%s:  %s%s%s", places[i].label, places[i].version, places[i].version[0] ? ", " : "", tr(k));
        label(fw, line, &sw_font_14, st == S::Active ? kFg : kDim);
    }

    const updater::Phase phase = updater::status().phase;
    const bool busy = phase == updater::Phase::Installing || phase == updater::Phase::Done || phase == updater::Phase::Checking;
    lv_obj_t *up = settings_row(g_settings, tr(i18n::kSetUpdate));
    lv_obj_t *l = live(label(up, "", &sw_font_14), update_text, s);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    if (phase == updater::Phase::Available && !updater::job_running()) chip(up, tr(i18n::kUpdateInstall), on_update, true);
    if (!busy && s.net.sta_connected) chip(up, tr(i18n::kSetSearch), on_update_search, false);

    if (busy) return;   // neither a restart nor erasing in the middle of it
    lv_obj_t *actions = settings_row(g_settings, tr(i18n::kDevice), false);
    chip(actions, tr(i18n::kRestart), on_restart, false);
    lv_obj_t *factory = chip(actions, tr(i18n::kFactoryReset), on_factory, false);
    lv_obj_set_style_border_color(factory, lv_color_hex(kBad), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(factory, 0), lv_color_hex(kBad), 0);
}

void show_page(Page page)
{
    static state::Snapshot &s = keep<state::Snapshot>();   // not on the stack of the LVGL task
    s = state::get();
    lv_obj_t *old = g_settings;
    g_page = page;
    g_live_count = 0;
    g_settings = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(g_settings, lv_color_hex(kBg), 0);
    lv_obj_set_style_text_font(g_settings, &sw_font_14, 0);
    lv_obj_set_style_text_color(g_settings, lv_color_hex(kFg), 0);
    lv_obj_set_style_pad_hor(g_settings, 14, 0);
    lv_obj_set_style_pad_ver(g_settings, 10, 0);
    lv_obj_set_flex_flow(g_settings, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_settings, 0, 0);

    lv_obj_t *head = plain(g_settings);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_bottom(head, page == Page::Home ? 10 : 6, 0);
    label(head, page_title(page), &sw_font_20);
    chip(head, tr(i18n::kBack), page == Page::Home ? on_back : on_page_back, false);
    switch (page) {
    case Page::Home: home_page(s); break;
    case Page::Display: display_page(); break;
    case Page::Scale: scale_page(s); break;
    case Page::Network: network_page(s); break;
    case Page::Device: device_page(s); break;
    }
    g_page_sig = page_sig(s);

    lv_screen_load(g_settings);
    if (old != nullptr) lv_obj_delete_async(old);   // may be called from an event of the old screen
}

void open_settings(lv_event_t *) { show_page(Page::Home); }
void open_device_page(lv_event_t *) { show_page(Page::Device); }

// Once per tick while the settings are open.
void refresh_settings(const state::Snapshot &s)
{
    if (g_settings == nullptr || lv_screen_active() != g_settings || touch_busy()) return;
    if (page_sig(s) != g_page_sig) {
        refresh_page();
        return;
    }
    char buf[160];
    for (int i = 0; i < g_live_count; i++) {
        const uint32_t color = g_live[i].text(s, buf, sizeof(buf));
        if (strcmp(lv_label_get_text(g_live[i].l), buf) == 0) continue;
        lv_label_set_text(g_live[i].l, buf);
        lv_obj_set_style_text_color(g_live[i].l, lv_color_hex(color), 0);
    }
}

// ------------------------------------------------------------ Main view

void hide_behind_card(lv_obj_t *screen);   // section "Cards"

void build_main()
{
    g_main = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(g_main, lv_color_hex(kBg), 0);
    lv_obj_set_style_text_font(g_main, &sw_font_14, 0);
    lv_obj_set_style_text_color(g_main, lv_color_hex(kFg), 0);
    lv_obj_set_scrollable(g_main, false);

    lv_obj_t *top = plain(g_main);
    lv_obj_set_size(top, lv_pct(100), kTopH);
    lv_obj_set_style_bg_color(top, lv_color_hex(kCard), 0);
    lv_obj_set_style_bg_opa(top, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(top, 12, 0);
    g_title = label(top, "Spulwart", &sw_font_20);
    lv_obj_align(g_title, LV_ALIGN_LEFT_MID, 0, 0);
    g_status = label(top, "", &sw_font_14, kDim);
    lv_obj_align(g_status, LV_ALIGN_RIGHT_MID, 0, 0);

    g_content = plain(g_main);
    lv_obj_set_pos(g_content, 0, kTopH);
    lv_obj_set_size(g_content, lv_pct(100), LV_VER_RES - kTopH - kBottomH);
    lv_obj_set_style_pad_all(g_content, 12, 0);

    lv_obj_t *bottom = plain(g_main);
    lv_obj_set_size(bottom, lv_pct(100), kBottomH);
    lv_obj_align(bottom, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(bottom, lv_color_hex(kCard), 0);
    lv_obj_set_style_bg_opa(bottom, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bottom, 12, 0);
    g_scale = label(bottom, "", &sw_font_14, kDim);
    lv_obj_align(g_scale, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_clickable(g_scale, true);
    lv_obj_set_ext_click_area(g_scale, 12);
    lv_obj_add_event_cb(g_scale, on_scale_line, LV_EVENT_CLICKED, nullptr);
    g_gear = bare_button(bottom);
    lv_obj_set_size(g_gear, 56, 34);
    lv_obj_align(g_gear, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_bg_color(g_gear, lv_color_hex(kLine), 0);
    lv_obj_add_event_cb(g_gear, open_settings, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *gl = lv_label_create(g_gear);
    lv_label_set_text(gl, LV_SYMBOL_SETTINGS);
    lv_obj_set_style_text_font(gl, &lv_font_montserrat_20, 0);
    lv_obj_center(gl);

    lv_obj_t *nr = bare_button(bottom);   // open a spool by its number
    lv_obj_set_size(nr, 48, 34);
    lv_obj_align(nr, LV_ALIGN_RIGHT_MID, -64, 0);
    lv_obj_set_style_bg_color(nr, lv_color_hex(kLine), 0);
    lv_obj_set_style_pad_all(nr, 0, 0);
    lv_obj_add_event_cb(nr, open_number_card, LV_EVENT_CLICKED, nullptr);
    lv_obj_center(label(nr, tr(i18n::kNumberShort), &sw_font_14));

    g_weigh = bare_button(bottom);
    lv_obj_set_size(g_weigh, LV_SIZE_CONTENT, 34);
    lv_obj_align(g_weigh, LV_ALIGN_RIGHT_MID, -120, 0);
    lv_obj_set_style_bg_color(g_weigh, lv_color_hex(kLine), 0);
    lv_obj_set_style_border_color(g_weigh, lv_color_hex(kWarn), 0);
    lv_obj_set_style_border_width(g_weigh, 1, 0);
    lv_obj_set_style_pad_hor(g_weigh, 12, 0);
    lv_obj_add_event_cb(g_weigh, open_weigh_card, LV_EVENT_CLICKED, nullptr);
    g_weigh_label = label(g_weigh, "", &sw_font_14, kWarn);
    lv_obj_center(g_weigh_label);
    lv_obj_set_hidden(g_weigh, true);
    hide_behind_card(g_main);   // last one: above the rest
}


// ------------------------------------------------------------ Cards on top of everything
// One card at a time: scanned tag, slot in the AMS or slot selection.

enum class CardKind : uint8_t {
    None, Tag, Slot, Picker, Weighed, Weight, Calibrate, Location, LocPicker, Stored, Hms, WeighList, BambuPick,
    SpoolPick, NewSpool, Staged, Job, Number, Spool, Dry, AutoDry, WeighAsk, EmptyPick, CalCheck, Diag,
    SecondTag, SecondAsk, TagView, EraseAsk, NewFromSlot, Short, FirstWeigh
};
lv_obj_t *g_card = nullptr;
lv_obj_t *g_card_body = nullptr;   // text part of a card with fixed buttons (card_body)
bool g_slot_takes_scan = false;    // opened by the user: a scanned spool goes into this slot
CardKind g_card_kind = CardKind::None;
uint32_t g_card_spool = 0;     // spool of the tag card or the slot selection
lv_obj_t *g_write_label = nullptr;   // status line "Write tag" on the tag card
lv_obj_t *g_label_note = nullptr;    // line below the spool: what became of the label (print_icon)
lv_obj_t *g_weight_label = nullptr;  // line "On the scale" / "Weight saved" on the tag card (weight_row)
lv_obj_t *g_change_btn = nullptr;    // next to it once the weight is saved: undo, bag
lv_obj_t *g_empty_label = nullptr;   // scale line on the card "Spool used up?"
int32_t g_empty_g = 0;               // weight shown in it; stays as is if the tap shakes the scale
uint32_t g_card_capture_seq = 0;     // capture counter of the scale when the card was opened
uint32_t g_seen_capture_seq = 0;     // last reported capture
uint32_t g_weighed_close_ms = 0;
lv_obj_t *g_big_weight = nullptr;    // large weight display (card "Scale")
lv_obj_t *g_big_state = nullptr;
lv_obj_t *g_net_label = nullptr;     // below it: without the empty spool that was picked
lv_obj_t *g_cal_ta = nullptr;       // input of the reference weight (card "Calibrate")
lv_obj_t *g_cal_msg = nullptr;
uint32_t g_tag_scans = 0;      // last displayed counter value
uint32_t g_tag_close_ms = 0;   // 0 = open while the tag stays on the reader
lv_obj_t *g_hms_qr = nullptr;  // card "Printer messages"
lv_obj_t *g_hms_rows[core::hms::kMax] = {};
lv_obj_t *g_cmd_label = nullptr;       // feedback on the slot card ("Set at the printer")
uint32_t g_cmd_base_seq = 0;           // printer.cmd_seq when sending
uint32_t g_cmd_deadline_ms = 0;        // 0 = not waiting for a response
lv_obj_t *g_stage_label = nullptr;     // line "put it in the AMS" (tag card and card of the removed spool)
bool g_asleep = false;                 // display off
uint32_t g_loc_close_ms = 0;           // location question that came by itself: closes by itself, 0 = opened by the user
uint32_t g_auto_close_ms = 0;          // slot card after insertion: closes by itself, 0 = never
uint32_t g_card_open_ms = 0;           // when the card was opened
lv_obj_t *g_choice_title = nullptr;    // title of a card on which the user chooses (choice_title)
uint32_t g_choice_until_ms = 0;        // until then it says that another tag was scanned, 0 = it does not
bool g_cmd_later = false;              // set only after insertion or after the print: follow_waiting()

void close_card()
{
    if (g_card != nullptr) {
        lv_obj_delete_async(g_card);   // may be called from an event of the card itself
        g_card = nullptr;
    }
    g_card_body = nullptr;
    g_slot_takes_scan = false;
    g_card_kind = CardKind::None;
    g_card_spool = 0;
    g_write_label = nullptr;
    g_label_note = nullptr;
    g_weight_label = nullptr;
    g_change_btn = nullptr;
    g_empty_label = nullptr;
    g_empty_g = 0;
    g_big_weight = nullptr;
    g_big_state = nullptr;
    g_net_label = nullptr;
    g_cal_ta = nullptr;
    g_cal_msg = nullptr;
    g_hms_qr = nullptr;
    for (lv_obj_t *&r : g_hms_rows) r = nullptr;
    g_cmd_label = nullptr;
    g_cmd_deadline_ms = 0;
    g_cmd_later = false;
    g_stage_label = nullptr;
    g_auto_close_ms = 0;
    g_loc_close_ms = 0;
    g_choice_title = nullptr;
    g_choice_until_ms = 0;
}

// For cards that close by themselves: is the time over? Whoever touches the display is still busy
// with the card and has this much time left afterwards.
constexpr uint32_t kTouchStayMs = 30000;
bool time_up(uint32_t &until)
{
    const uint32_t now = lv_tick_get(), touched = now - lv_display_get_inactive_time(nullptr);
    if (static_cast<int32_t>(touched - g_card_open_ms) > 0 && static_cast<int32_t>(touched + kTouchStayMs - until) > 0) {
        until = touched + kTouchStayMs;
    }
    return static_cast<int32_t>(now - until) >= 0;
}

// Storing after a location tag: every spool scanned within kStoreArmMs
// goes to this location. Every spool stored extends the time limit.
constexpr uint32_t kStoreArmMs = 60000;
char g_store_loc[32] = {};
uint32_t g_store_until_ms = 0;   // 0 = off
uint32_t g_stored_close_ms = 0;

void disarm_store() { g_store_until_ms = 0; }

// Calibration and an open question close only through a button (a stray tap would lose the step).
bool only_by_button()
{
    return g_card_kind == CardKind::Calibrate || g_card_kind == CardKind::CalCheck || g_card_kind == CardKind::WeighAsk ||
           g_card_kind == CardKind::FirstWeigh;
}

// The user is in the middle of choosing or entering something. Such a card has its own button to leave
// it; neither a tap that misses a row nor a saved weight may take it away.
bool choosing()
{
    switch (g_card_kind) {
    case CardKind::Picker:
    case CardKind::SpoolPick:
    case CardKind::BambuPick:
    case CardKind::LocPicker:
    case CardKind::EmptyPick:
    case CardKind::NewSpool:
    case CardKind::Number:
    case CardKind::Spool:
    case CardKind::TagView:
    case CardKind::EraseAsk:
    case CardKind::NewFromSlot:
    case CardKind::SecondAsk:
    case CardKind::Calibrate:
    case CardKind::CalCheck: return true;
    default: return false;
    }
}

void on_card_background(lv_event_t *e)
{
    const void *hit = lv_event_get_target(e);
    if (hit != g_card && (g_card_body == nullptr || hit != g_card_body)) return;
    // Below the text are the fixed buttons: a tap there just missed one of them.
    lv_point_t at = {};
    if (lv_indev_t *in = lv_indev_active(); in != nullptr) lv_indev_get_point(in, &at);
    lv_area_t body;
    if (g_card_body != nullptr) lv_obj_get_coords(g_card_body, &body);
    if (hit == g_card && g_card_body != nullptr && at.y > body.y2) return;
    if (only_by_button() || choosing() || g_card_kind == CardKind::Location) return;
    if (g_card_kind == CardKind::Stored) disarm_store();
    close_card();
}

void show_printer(int printer)
{
    if (printer == g_shown_printer || !state::configured(printer)) return;
    // Job and messages belong to the previous printer: never show a button for the other one there.
    if (g_card_kind == CardKind::Job || g_card_kind == CardKind::Hms || g_card_kind == CardKind::Dry ||
        g_card_kind == CardKind::AutoDry) {
        close_card();
    }
    g_shown_printer = printer;
    g_shown_sig = UINT32_MAX;
}

lv_obj_t *open_card(CardKind kind, uint32_t border)
{
    close_card();
    if (kind != CardKind::Location && kind != CardKind::Stored) disarm_store();   // the user is doing something else now
    lv_obj_t *c = lv_obj_create(lv_layer_top());
    g_card = c;
    g_card_kind = kind;
    g_card_open_ms = lv_tick_get();
    lv_obj_set_size(c, kCardW, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(c, kCardMaxH, 0);
    lv_obj_center(c);
    lv_obj_set_style_bg_color(c, lv_color_hex(kCard), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(c, 2, 0);
    lv_obj_set_style_radius(c, kCardRadius, 0);
    lv_obj_set_style_pad_all(c, kCardPad, 0);
    lv_obj_set_style_pad_row(c, 6, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_clickable(c, true);
    lv_obj_add_event_cb(c, on_card_background, LV_EVENT_CLICKED, nullptr);
    return c;
}

// Cards lie on LVGL's top layer. Before drawing, LVGL looks for what covers an area only on the screen
// itself, so it drew the whole main view behind the card for every picture while the card scrolled.
// This object lies on the screen above everything, draws nothing and only answers that question.
void hide_behind_card(lv_obj_t *screen)
{
    lv_obj_t *o = plain(screen);
    lv_obj_set_size(o, lv_pct(100), lv_pct(100));
    lv_obj_set_clickable(o, false);
    lv_obj_add_event_cb(o, [](lv_event_t *e) {
        if (g_card == nullptr) return;
        lv_area_t c;
        lv_obj_get_coords(g_card, &c);
        const lv_area_t *a = lv_event_get_cover_area(e);
        // Without the rows with the rounded corners. "Covered" is the preset answer: keep it from being changed.
        const bool in = a->x1 >= c.x1 && a->x2 <= c.x2 && a->y1 >= c.y1 + kCardRadius && a->y2 <= c.y2 - kCardRadius;
        if (in) lv_event_stop_processing(e);
    }, static_cast<lv_event_code_t>(LV_EVENT_COVER_CHECK | LV_EVENT_PREPROCESS), nullptr);
}

// The X at the top right closes a card from everywhere, "Back" only goes one step back. A question that stays
// unanswered saves nothing.
void on_x(lv_event_t *)
{
    if (g_card_kind == CardKind::WeighAsk) scale::answer(scale::Answer::Drop);   // it would come again otherwise
    if (g_card_kind == CardKind::Stored || g_card_kind == CardKind::Location) disarm_store();
    close_card();
}

// Last step of every card (card_buttons does it): the X lies above the rest and does not scroll with it.
constexpr int kXSize = 36, kXOut = 8;   // reaches a little into the padding
constexpr int kIconGap = 12;            // between the X and the printer
void close_x(lv_obj_t *card)
{
    lv_obj_t *x = bare_button(card);
    lv_obj_set_floating(x, true);
    lv_obj_set_size(x, kXSize, kXSize);
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, kXOut, -kXOut);
    lv_obj_set_style_radius(x, 8, 0);
    lv_obj_set_style_pad_all(x, 0, 0);
    lv_obj_set_style_bg_color(x, lv_color_hex(kLine), 0);
    lv_obj_set_ext_click_area(x, 8);
    lv_obj_add_event_cb(x, on_x, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *l = label(x, LV_SYMBOL_CLOSE, &sw_font_20);
    lv_obj_center(l);
    // The first line of the card ends in front of it, after a small one the second, too.
    const lv_obj_t *box = g_card_body != nullptr ? g_card_body : card;
    lv_obj_t *first = lv_obj_get_child(box, 0);
    const bool small = lv_obj_check_type(first, &lv_label_class) && lv_obj_get_style_text_font(first, LV_PART_MAIN) == &sw_font_14;
    for (int i = 0; i <= (small ? 1 : 0); i++) lv_obj_set_style_max_width(lv_obj_get_child(box, i), kCardInner - kXSize + kXOut - 8, 0);
}

// Small printer left of the X: prints the label of the spool of this card through Home Assistant, with the
// size and the fields chosen in the browser. Only while the address of Home Assistant is stored.
uint32_t g_label_spool = 0, g_label_seq = 0;   // label on its way, 0 = none

void set_label_note(const char *text, uint32_t color)
{
    if (g_label_note == nullptr) return;
    lv_label_set_text(g_label_note, text);
    lv_obj_set_style_text_color(g_label_note, lv_color_hex(color), 0);
    lv_obj_set_hidden(g_label_note, false);
    lv_obj_scroll_to_view(g_label_note, LV_ANIM_OFF);   // on a long card it may be out of sight
}

void on_print_label(lv_event_t *)
{
    if (g_card_spool == 0) return;
    const uint32_t seq = labels::status().seq;
    switch (labels::print(&g_card_spool, 1, 1)) {
        case labels::Order::Ok:
            g_label_spool = g_card_spool;
            g_label_seq = seq;
            set_label_note(tr(i18n::kLabelSending), kDim);
            break;
        case labels::Order::Busy: set_label_note(tr(i18n::kLabelBusy), kWarn); break;
        default: set_label_note(tr(i18n::kLabelFailed), kBad); break;
    }
}

// Show what Home Assistant said, if the card of this spool is still open.
void refresh_label()
{
    if (g_label_spool == 0) return;
    const labels::Status st = labels::status();
    if (st.busy || st.seq == g_label_seq) return;
    const bool here = g_label_spool == g_card_spool;
    g_label_spool = 0;
    if (!here) return;
    if (st.error[0] == '\0') set_label_note(tr(i18n::kLabelSent), kOk);
    else set_label_note(tr(strcmp(st.error, "label_answer") == 0 ? i18n::kLabelAnswer : i18n::kLabelConnect), kBad);
}

// Line for the result; before card_buttons, print_icon after them.
void label_note(lv_obj_t *c)
{
    g_label_note = label(c, "", &sw_font_14);
    lv_label_set_long_mode(g_label_note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(g_label_note, lv_pct(100));
    lv_obj_set_hidden(g_label_note, true);
}

void print_icon(lv_obj_t *card)
{
    if (!labels::enabled()) return;
    lv_obj_t *b = bare_button(card);
    lv_obj_set_floating(b, true);
    lv_obj_set_size(b, kXSize, kXSize);
    lv_obj_align(b, LV_ALIGN_TOP_RIGHT, kXOut - kXSize - kIconGap, -kXOut);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(kLine), 0);
    lv_obj_set_ext_click_area(b, kIconGap / 2);
    lv_obj_add_event_cb(b, on_print_label, LV_EVENT_CLICKED, nullptr);
    // The printer: paper at the top, housing, label coming out at the bottom. The fonts have no such symbol.
    const auto box = [&](int x, int y, int w, int h, uint32_t color, int radius) {
        lv_obj_t *o = plain(b);
        lv_obj_set_pos(o, x, y);
        lv_obj_set_size(o, w, h);
        lv_obj_set_style_radius(o, radius, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_clickable(o, false);
    };
    box(12, 8, 12, 5, kFg, 1);
    box(8, 14, 20, 10, kFg, 2);
    box(10, 19, 16, 10, kLine, 0);
    box(12, 20, 12, 8, kFg, 1);
    box(23, 16, 2, 2, kLine, 0);
    lv_obj_move_to_index(b, -2);   // the X stays the last one
    lv_obj_t *first = lv_obj_get_child(g_card_body != nullptr ? g_card_body : card, 0);
    lv_obj_set_style_max_width(first, kCardInner - 2 * kXSize - kIconGap + kXOut - 8, 0);
}

lv_obj_t *button_row(lv_obj_t *parent)
{
    lv_obj_t *row = plain(parent);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_style_pad_row(row, 6, 0);
    lv_obj_set_style_pad_top(row, 6, 0);
    return row;
}

// Card with a text part and fixed buttons below: if the text gets too long, only the text scrolls,
// the buttons always stay visible. First card_body(), then the text, card_buttons() last.
constexpr int kCardGap = 10, kGridGap = 8, kGridH = 42;

lv_obj_t *card_body(lv_obj_t *card)
{
    lv_obj_t *b = plain(card);
    g_card_body = b;
    lv_obj_set_size(b, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(b, 4, 0);
    lv_obj_set_event_bubble(b, true);   // tapping next to the text closes the card
    return b;
}

struct Action {
    const char *text;
    lv_event_cb_t cb;
    uint32_t color = kLine;
    void *data = nullptr;
};

// Two buttons of equal width per row; with an odd number, the first one is as wide as the card.
void card_buttons(lv_obj_t *card, const Action *a, int n)
{
    const int full = kCardInner;
    const int half = (full - kGridGap) / 2;
    const int rows = (n + 1) / 2;
    // If a text does not fit in 20 px, all buttons of the card get the small font.
    const lv_font_t *font = &sw_font_20;
    for (int i = 0; i < n; i++) {
        lv_point_t sz;
        lv_text_get_size(&sz, a[i].text, &sw_font_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x > ((n % 2 != 0 && i == 0) ? full : half) - 16) font = &sw_font_14;
    }
    lv_obj_t *g = plain(card);
    lv_obj_set_size(g, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(g, kGridGap, 0);
    lv_obj_set_style_pad_row(g, kGridGap, 0);
    for (int i = 0; i < n; i++) {
        lv_obj_t *b = button(g, a[i].text, a[i].cb, a[i].color, a[i].data);
        lv_obj_set_size(b, (n % 2 != 0 && i == 0) ? full : half, kGridH);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), font, 0);
    }
    lv_obj_set_style_pad_row(card, kCardGap, 0);
    lv_obj_set_scrollable(card, false);
    if (g_card_body != nullptr) {
        const int buttons_h = rows * kGridH + (rows - 1) * kGridGap;
        lv_obj_set_style_max_height(g_card_body, kCardMaxH - 2 * (kCardPad + 2) - kCardGap - buttons_h, 0);
        lv_obj_set_scrollable(g_card_body, true);
        lv_obj_set_scroll_dir(g_card_body, LV_DIR_VER);
    }
    close_x(card);
}

bool find_spool(uint32_t id, core::Spool &out)
{
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *p = inv.find(id);
        if (p != nullptr) {
            out = *p;
            found = true;
        }
    });
    return found;
}

// The spool's material matches the reported one if one of them starts with the other
// (printer "PLA", spool "PLA+" or "PLA Matt").
bool material_matches(const char *printer, const char *spool)
{
    const size_t a = strlen(printer), b = strlen(spool);
    const size_t n = a < b ? a : b;
    return n == 0 || strncasecmp(printer, spool, n) == 0;
}

// "3", or "9-12" for a stock. The fonts have no longer dash.
constexpr size_t kPlaceLen = 16;
void place_number(char (&buf)[kPlaceLen], uint16_t place, uint16_t count)
{
    if (count < 2) snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(place));
    else snprintf(buf, sizeof(buf), "%u-%u", static_cast<unsigned>(place), static_cast<unsigned>(place) + count - 1);
}

// "Office shelf  ·  place 3" or only the location name.
void place_text(char *buf, size_t cap, const core::Spool &sp)
{
    if (sp.place == 0) {
        strlcpy(buf, sp.location, cap);
        return;
    }
    char n[kPlaceLen], p[32];
    place_number(n, sp.place, sp.count);
    snprintf(p, sizeof(p), tr(i18n::kPlaceN), n);
    snprintf(buf, cap, "%s  ·  %s", sp.location, p);
}

// "today", "yesterday", otherwise the date; with the year if it is another one.
void day_text(int64_t at, char *out, size_t cap)
{
    const time_t now = time(nullptr), then = static_cast<time_t>(at);
    struct tm a, b;
    localtime_r(&now, &a);
    localtime_r(&then, &b);
    if (a.tm_year == b.tm_year && a.tm_yday - b.tm_yday >= 0 && a.tm_yday - b.tm_yday <= 1) {
        strlcpy(out, tr(a.tm_yday == b.tm_yday ? i18n::kToday : i18n::kYesterday), cap);
        return;
    }
    const bool en = i18n::lang() == i18n::Lang::En, same = a.tm_year == b.tm_year;
    strftime(out, cap, en ? (same ? "%b %d" : "%b %d, %Y") : (same ? "%d.%m." : "%d.%m.%Y"), &b);
}

// How full, nozzle temperature, last dried and last used: what is not known is left out.
constexpr int32_t kLowG = 150;   // like the default in the web app
void spool_facts(lv_obj_t *c, const core::Spool &sp)
{
    const int32_t rest = sp.remaining_g();
    if (rest >= 0 && sp.label_g > 0 && !sp.stock()) {
        lv_obj_t *bar = lv_bar_create(c);
        lv_obj_set_size(bar, lv_pct(100), 6);
        lv_obj_set_clickable(bar, false);
        lv_bar_set_value(bar, std::clamp(static_cast<int>(int64_t{rest} * 100 / sp.label_g), rest > 0 ? 1 : 0, 100), LV_ANIM_OFF);
        lv_obj_set_style_bg_color(bar, lv_color_hex(kLine), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(rest < kLowG ? kWarn : kOk), LV_PART_INDICATOR);
    }
    char line[128] = "", part[48], day[24];
    const auto add = [&](const char *text) {
        if (line[0] != '\0') strlcat(line, "  ·  ", sizeof(line));
        strlcat(line, text, sizeof(line));
    };
    if (sp.nozzle_min_c > 0 || sp.nozzle_max_c > 0) {
        const int lo = sp.nozzle_min_c > 0 ? sp.nozzle_min_c : sp.nozzle_max_c, hi = sp.nozzle_max_c > 0 ? sp.nozzle_max_c : lo;
        if (lo != hi) snprintf(part, sizeof(part), tr(i18n::kNozzleTemps), lo, hi);
        else snprintf(part, sizeof(part), tr(i18n::kNozzleTemp), lo);
        add(part);
    }
    if (sp.dried > 0) {
        day_text(sp.dried, day, sizeof(day));
        snprintf(part, sizeof(part), tr(i18n::kDriedOn), day);
        add(part);
    }
    if (sp.used_at > 0) {
        day_text(sp.used_at, day, sizeof(day));
        snprintf(part, sizeof(part), tr(i18n::kUsedOn), day);
        add(part);
    }
    if (line[0] == '\0') return;
    lv_obj_t *l = label(c, line, &sw_font_14, kDim);
    lv_obj_set_width(l, lv_pct(100));
    one_line(l);
}

// Write the head and details of a spool into a card. Returns the line with the material (for weight_row).
lv_obj_t *spool_lines(lv_obj_t *c, const core::Spool &sp)
{
    char buf[128];
    lv_obj_t *head = plain(c);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 6, 0);
    for (int i = 0; i < sp.color_count; i++) {
        lv_obj_t *sw = plain(head);
        lv_obj_set_size(sw, 28, 28);
        lv_obj_set_style_radius(sw, 6, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(sp.colors[i]), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(sw, 1, 0);
        lv_obj_set_style_border_color(sw, lv_color_hex(kLine), 0);
    }
    snprintf(buf, sizeof(buf), tr(i18n::kSpoolNumber), static_cast<unsigned>(sp.id));
    lv_obj_t *title = label(head, buf, &sw_font_28);
    lv_obj_set_style_pad_left(title, sp.color_count > 0 ? 4 : 0, 0);
    lv_obj_set_flex_grow(title, 1);
    const int32_t rest = sp.remaining_g();
    if (rest >= 0) {   // to the right of the number
        snprintf(buf, sizeof(buf), tr(i18n::kRemainingG), static_cast<int>(rest));
        label(head, buf, &sw_font_20, rest < kLowG && sp.label_g > 0 ? kWarn : kOk);
    }

    snprintf(buf, sizeof(buf), "%s%s%s%s%s", sp.material, sp.subtype[0] ? " " : "", sp.subtype,
             sp.brand[0] ? "  ·  " : "", sp.brand);
    lv_obj_t *mat = label(c, buf, &sw_font_20);
    lv_obj_set_width(mat, lv_pct(100));
    one_line(mat);
    // Color name and storage location in one line; "not in storage" stands on its own.
    char where[96] = "";
    if (sp.location[0] != '\0') place_text(where, sizeof(where), sp);
    uint16_t slot;
    const bool away = sp.out && where[0] != '\0' && !ams::slot_of(sp.id, &slot);   // removed from the AMS, not back yet
    snprintf(buf, sizeof(buf), "%s%s%s", sp.color_name, sp.color_name[0] && where[0] && !away ? "  ·  " : "",
             away ? "" : where);
    if (buf[0] != '\0') {
        lv_obj_t *l = label(c, buf, &sw_font_14, kDim);
        lv_obj_set_width(l, lv_pct(100));
        one_line(l);
    }
    if (away) {
        snprintf(buf, sizeof(buf), "%s%s%s", tr(i18n::kNotStored), where[0] ? "  ·  " : "", where);
        label(c, buf, &sw_font_14, kWarn);
    }
    spool_facts(c, sp);
    if (sp.weigh_needed) {
        lv_obj_t *w = label(c, tr(i18n::kWeighNeeded), &sw_font_14, kWarn);
        lv_label_set_long_mode(w, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(w, lv_pct(100));
    }
    return mat;
}

void on_close_button(lv_event_t *) { close_card(); }
void show_spool_card(uint32_t id);
void show_store_error(const char *text);
void open_picker(uint32_t spool, CardKind from = CardKind::None);
void open_loc_picker(uint32_t spool, CardKind from = CardKind::None);
void weight_row(lv_obj_t *c, lv_obj_t *after = nullptr);
uint32_t weight_shown_from(uint32_t spool);
lv_obj_t *wrapped(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color);
void on_empty(lv_event_t *);

// The card on which a question or a choice was opened: "Back" leads there again. None = it came by itself.
CardKind g_origin = CardKind::None;
void on_back_to_origin(lv_event_t *);
void on_put_in_ams(lv_event_t *) { open_picker(g_card_spool, g_card_kind); }
void on_store_button(lv_event_t *) { open_loc_picker(g_card_spool, g_card_kind); }

// Small button at the end of a line of text.
lv_obj_t *small_button(lv_obj_t *row, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *b = button(row, text, cb, kLine);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &sw_font_14, 0);
    lv_obj_set_style_pad_ver(b, 4, 0);
    lv_obj_set_style_pad_hor(b, 12, 0);
    lv_obj_set_ext_click_area(b, 8);
    return b;
}

// Title of a card on which the user chooses. Another tag does not take such a card away, it is only mentioned here.
char g_choice_text[64] = {};
void choice_title(lv_obj_t *c, const char *text)
{
    strlcpy(g_choice_text, text, sizeof(g_choice_text));
    g_choice_title = label(c, text, &sw_font_20);
    lv_obj_set_size(g_choice_title, lv_pct(100), lv_font_get_line_height(&sw_font_20));
}
void mention(const char *text)
{
    if (g_choice_title == nullptr) return;
    lv_label_set_text(g_choice_title, text);
    lv_obj_set_style_text_font(g_choice_title, &sw_font_14, 0);
    lv_obj_set_style_text_color(g_choice_title, lv_color_hex(kWarn), 0);
    lv_obj_scroll_to_view_recursive(g_choice_title, LV_ANIM_OFF);
    g_choice_until_ms = std::max<uint32_t>(lv_tick_get() + 6000, 1);
}
void refresh_title()
{
    if (g_choice_title == nullptr || g_choice_until_ms == 0 || static_cast<int32_t>(lv_tick_get() - g_choice_until_ms) < 0) return;
    g_choice_until_ms = 0;
    lv_label_set_text(g_choice_title, g_choice_text);
    lv_obj_set_style_text_font(g_choice_title, &sw_font_20, 0);
    lv_obj_set_style_text_color(g_choice_title, lv_color_hex(kFg), 0);
}

// --- Write tag (from the tag card of a known spool)

uint32_t g_write_seq = 0;            // last displayed result
char g_card_uid[24] = {};

void set_write_text(const char *text, uint32_t color)
{
    if (g_write_label == nullptr) return;
    lv_label_set_text(g_write_label, text);
    lv_obj_set_style_text_color(g_write_label, lv_color_hex(color), 0);
    lv_obj_set_hidden(g_write_label, false);
}

enum class WriteKind : uint8_t { Spool, Location, Erase };
WriteKind g_write_kind = WriteKind::Spool;   // what the job does (for the message)

void show_write_result(nfc::WriteResult r, bool with_data)
{
    switch (r) {
        case nfc::WriteResult::None: set_write_text(tr(i18n::kWriting), kDim); break;
        case nfc::WriteResult::Ok:
            set_write_text(tr(g_write_kind == WriteKind::Location ? i18n::kWriteLocOk
                              : g_write_kind == WriteKind::Erase  ? i18n::kTagErased
                              : with_data                         ? i18n::kWriteOk
                                                                  : i18n::kWriteOkUrlOnly), kOk);
            break;
        case nfc::WriteResult::NotWritable: set_write_text(tr(i18n::kWriteNotWritable), kBad); break;
        case nfc::WriteResult::TooSmall: set_write_text(tr(i18n::kWriteTooSmall), kBad); break;
        default: set_write_text(tr(i18n::kWriteFailed), kBad); break;
    }
}

void on_write_tag(lv_event_t *)
{
    if (g_card_spool == 0) return;
    g_write_seq = state::read([](const state::Common &s) { return s.nfc.write_seq; });
    g_write_kind = WriteKind::Spool;
    show_write_result(nfc::request_write(g_card_spool, g_card_uid), false);
}

// Show the result of a running write job on the card.
void show_tag_view(const state::Nfc &n);
void show_tag_card(const state::Nfc &n);
void refresh_write(const state::Nfc &n)
{
    if (g_write_label == nullptr || n.write_seq == g_write_seq) return;
    g_write_seq = n.write_seq;
    if (g_card_kind == CardKind::TagView) show_tag_view(n);   // with the new content
    else if (g_card_kind == CardKind::Tag && strcmp(n.uid, g_card_uid) == 0) show_tag_card(n);
    show_write_result(static_cast<nfc::WriteResult>(n.write_result), n.write_with_data);
}

// Short description of the tag content ("OpenSpool: PLA Generic") for unknown tags.
void tag_content_line(lv_obj_t *c, const core::ndef::TagData &d)
{
    char what[80], buf[100];
    switch (d.format) {
        case core::ndef::Format::Spulwart:
        case core::ndef::Format::OpenSpool:
        case core::ndef::Format::OpenPrintTag:
        case core::ndef::Format::Bambu:
            snprintf(what, sizeof(what), "%s%s%s%s%s", d.material, d.subtype[0] ? " " : "", d.subtype,
                     d.brand[0] ? "  ·  " : "", d.brand);
            if (d.spool_id != 0 && d.material[0] == '\0') {
                snprintf(what, sizeof(what), tr(i18n::kSpoolNumber), static_cast<unsigned>(d.spool_id));
            }
            break;
        case core::ndef::Format::Url:
            strlcpy(what, d.url, sizeof(what));
            break;
        case core::ndef::Format::NoKey:
        case core::ndef::Format::Locked: {
            lv_obj_t *l = label(c, tr(d.format == core::ndef::Format::NoKey ? i18n::kTagNoKey : i18n::kTagLocked), &sw_font_14, kWarn);
            lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(l, lv_pct(100));
            return;
        }
        default:
            return;
    }
    snprintf(buf, sizeof(buf), tr(i18n::kTagContent), what);
    lv_obj_t *l = label(c, buf, &sw_font_14);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
}

// Unknown tag: copy for the cards "New spool" and "Existing spool"; afterwards
// the tag card shows the spool with a success line.
state::Nfc g_new_nfc;
uint32_t g_done_spool = 0;
bool g_done_linked = false;   // tag given to an existing spool (otherwise newly added)
bool g_done_failed = false;
bool g_done_second = false;   // … or it was the tag on the other side of a spool
void open_new_spool(lv_event_t *);
void open_tag_spool_picker(lv_event_t *);
void on_tag_view(lv_event_t *);
void on_relink(lv_event_t *);
void on_reuse(lv_event_t *);

// Slot whose card was open during the scan: the spool should go there, without a new slot selection.
constexpr uint16_t kNoSlot = 0xFFFF;
uint16_t g_target_slot = kNoSlot;
void assign_from_card(uint16_t slot, uint32_t spool);
void on_put_in_target(lv_event_t *)
{
    if (g_card_spool != 0 && g_target_slot != kNoSlot) assign_from_card(g_target_slot, g_card_spool);
}

// Line on the card of a spool that is waiting for its slot: first "put it in the AMS", then the
// detected slot. Empty (hidden) if it is not waiting (any more).
void refresh_stage()
{
    if (g_stage_label == nullptr) return;
    const core::staging::Info st = staging::info();
    const bool show = st.spool != 0 && st.spool == g_card_spool;
    if (show) {
        char buf[64];
        const bool bound = st.slot != core::staging::kNoSlot;
        if (bound) {
            char name[16];
            ams::slot_name(st.slot, name, sizeof(name));
            snprintf(buf, sizeof(buf), tr(i18n::kStageBound), name);
        } else {
            strlcpy(buf, tr(i18n::kStageHint), sizeof(buf));
        }
        if (strcmp(lv_label_get_text(g_stage_label), buf) != 0) lv_label_set_text(g_stage_label, buf);
        lv_obj_set_style_text_color(g_stage_label, lv_color_hex(bound ? kOk : kAccent), 0);
    }
    lv_obj_set_hidden(g_stage_label, !show);
}

void stage_line(lv_obj_t *c)
{
    g_stage_label = label(c, "", &sw_font_14, kAccent);
    refresh_stage();
}

// The tag shown on the tag card, to come back to it.
state::Nfc &shown_tag()
{
    static state::Nfc &n = keep<state::Nfc>();
    return n;
}

void on_new_undo(lv_event_t *);
i18n::Key done_text() { return g_done_second ? i18n::kSecondAdded : g_done_linked ? i18n::kTagLinked : i18n::kNewSpoolCreated; }

// "Spool 9 added", with "Undo": a tap on a material or a slot adds it at once.
void done_row(lv_obj_t *c, uint32_t id)
{
    char done[48];
    snprintf(done, sizeof(done), tr(done_text()), static_cast<unsigned>(id));
    if (g_done_second || g_done_linked) {
        label(c, done, &sw_font_14, kOk);
        return;
    }
    lv_obj_t *row = plain(c);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_flex_grow(label(row, done, &sw_font_14, kOk), 1);
    small_button(row, tr(i18n::kWeighUndo), on_new_undo);
}

void show_tag_card(const state::Nfc &n)
{
    if (&n != &shown_tag()) shown_tag() = n;
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    bool known = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *p = inv.find_by_tag(n.uid);
        if (p != nullptr) {
            sp = *p;
            known = true;
        }
    });
    lv_obj_t *card = open_card(CardKind::Tag, known ? kAccent : kDim);
    lv_obj_t *c = card_body(card);
    g_write_label = nullptr;
    strlcpy(g_card_uid, n.uid, sizeof(g_card_uid));
    if (!known) {
        if (&n != &g_new_nfc) g_new_nfc = n;   // for "New spool" and "Existing spool"
        // Written by Spulwart for a spool that is not (or no longer) linked to it: offer the link, never assume it.
        const uint32_t named = n.tag.format == core::ndef::Format::Spulwart ? n.tag.spool_id : 0;
        const bool relink = named != 0 && find_spool(named, sp) && !sp.stock();
        char buf[64];
        label(c, tr(i18n::kTagUnknown), &sw_font_28);
        snprintf(buf, sizeof(buf), "%s  (%s)", n.uid, n.kind);
        label(c, buf, &sw_font_14, kDim);
        tag_content_line(c, n.tag);
        if (g_done_failed) label(c, tr(i18n::kSaveFailed), &sw_font_14, kBad);
        g_done_failed = false;
        lv_obj_t *h = label(c, tr(i18n::kTagLinkHint), &sw_font_14);
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(h, lv_pct(100));
        Action acts[4];
        int k = 0;
        char again[40];
        if (relink) {
            snprintf(again, sizeof(again), tr(i18n::kTagRelink), static_cast<unsigned>(named));
            acts[k++] = {again, on_relink, kAccent, reinterpret_cast<void *>(static_cast<uintptr_t>(named))};
        }
        acts[k++] = {tr(i18n::kNewSpool), open_new_spool, relink ? kLine : kAccent};
        acts[k++] = {tr(i18n::kExistingSpool), open_tag_spool_picker};
        acts[k++] = {tr(i18n::kTagView), on_tag_view};
        card_buttons(card, acts, k);
        return;
    }
    g_card_spool = sp.id;
    if (g_done_spool == sp.id) done_row(c, sp.id);
    g_done_spool = 0;
    g_done_second = false;
    g_done_failed = false;
    lv_obj_t *material = spool_lines(c, sp);
    uint16_t slot;
    if (ams::slot_of(sp.id, &slot)) {
        char name[16], buf[32];
        ams::slot_name(slot, name, sizeof(name));
        snprintf(buf, sizeof(buf), tr(i18n::kInSlot), name);
        label(c, buf, &sw_font_14, kAccent);
    }
    if (sp.archived) label(c, tr(i18n::kIsEmpty), &sw_font_14, kWarn);
    g_write_label = label(c, "", &sw_font_14);
    lv_label_set_long_mode(g_write_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(g_write_label, lv_pct(100));
    lv_obj_set_hidden(g_write_label, true);
    label_note(c);
    g_write_seq = n.write_seq;
    stage_line(c);
    weight_row(c, material);
    g_card_capture_seq = weight_shown_from(sp.id);
    if (sp.archived) {   // neither into the AMS nor onto the shelf before that is put right
        const Action acts[] = {{tr(i18n::kReuse), on_reuse, kAccent}, {tr(i18n::kTagView), on_tag_view}};
        card_buttons(card, acts, 2);
        return;
    }
    // Always two rows, and one button at most is blue: what probably comes next. Putting the spool into the
    // AMS needs no button, so that is never blue. On an empty tag there is nothing to look at: write it.
    const bool target = g_target_slot != kNoSlot;
    const bool blank = n.writable && n.tag.format == core::ndef::Format::Blank;
    const bool put_away = ams::slot_of(sp.id, &slot) || (sp.location[0] != '\0' && !sp.out);
    char put[40], name[16];
    Action acts[4];
    int k = 0;
    if (target) {
        ams::slot_name(g_target_slot, name, sizeof(name));
        snprintf(put, sizeof(put), tr(i18n::kPutInSlot), name);
        acts[k++] = {put, on_put_in_target, kAccent};
    }
    acts[k++] = {tr(i18n::kStore), on_store_button, target || blank || put_away ? kLine : kAccent};
    acts[k++] = {tr(i18n::kPutInAms), on_put_in_ams};
    if (!target) acts[k++] = {tr(i18n::kSpoolEmpty), on_empty};
    if (blank) acts[k++] = {tr(i18n::kWriteTag), on_write_tag, target ? kLine : kAccent};
    else acts[k++] = {tr(i18n::kTagView), on_tag_view};
    card_buttons(card, acts, k);
    print_icon(card);
}

// --- Slot selection for a spool

void on_pick_slot(lv_event_t *e)
{
    const uint16_t slot = static_cast<uint16_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    if (g_card_spool != 0) assign_from_card(slot, g_card_spool);
}

constexpr int kSlotW = 80;
// cb = nullptr: only shown, nothing to tap (an empty slot keeps its place in the row).
void slot_button(lv_obj_t *row, const state::Tray &t, uint16_t slot, const char *text, lv_event_cb_t cb = on_pick_slot)
{
    lv_obj_t *b = bare_button(row);
    lv_obj_set_size(b, kSlotW, 42);
    lv_obj_set_style_pad_all(b, 0, 0);
    const uint32_t c = t.loaded ? (t.rgb & 0xFFFFFF) : kLine;
    const float lum = ((c >> 16) & 0xFF) * 0.299f + ((c >> 8) & 0xFF) * 0.587f + (c & 0xFF) * 0.114f;
    lv_obj_set_style_bg_color(b, lv_color_hex(c), 0);
    if (cb != nullptr) {
        lv_obj_set_style_border_width(b, ams::spool_in(slot) ? 2 : 0, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(kAccent), 0);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(slot)));
    } else {
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(kLine), 0);
        lv_obj_set_clickable(b, false);
    }
    char buf[24];
    snprintf(buf, sizeof(buf), "%s\n%s", text, t.loaded ? t.material : (t.filled() ? "?" : "-"));
    lv_obj_t *l = label(b, buf, &sw_font_14, cb == nullptr ? kDim : lum > 140 ? 0x000000 : 0xFFFFFF);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
}

// Rows of slots with the name of the AMS in front. Four rows fit on a card without scrolling: what has only one
// slot (AMS HT, external spool) shares its row with the next one if there is room.
struct SlotRows {
    lv_obj_t *card, *row = nullptr;
    int count = 0, used = 0;
    lv_obj_t *add(const char *name, int slots)
    {
        const int need = kUnitWidth + slots * (8 + kSlotW);
        if (row == nullptr || used + 8 + need > kCardInner) {
            row = button_row(card);
            lv_obj_set_style_pad_top(row, 4, 0);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            count++;
            used = need;
        } else {
            used += 8 + need;
        }
        lv_obj_set_width(label(row, name, &sw_font_14, kDim), kUnitWidth);
        return row;
    }
};

void pick_rows(lv_obj_t *c, int printer);
void open_picker(uint32_t spool, CardKind from)
{
    if (spool == 0) return;
    lv_obj_t *card = open_card(CardKind::Picker, kAccent);
    lv_obj_t *c = card_body(card);
    g_card_spool = spool;
    g_origin = from;
    char buf[48];
    snprintf(buf, sizeof(buf), tr(i18n::kWhichSlot), static_cast<unsigned>(spool));
    choice_title(c, buf);
    // Slots of the printer shown first, then those of the others (with a heading).
    pick_rows(c, g_shown_printer);
    for (int i = 0; i < state::kMaxPrinters; i++) {
        if (i != g_shown_printer && state::configured(i)) pick_rows(c, i);
    }
    const Action acts[] = {{tr(from == CardKind::None ? i18n::kClose : i18n::kBack), on_back_to_origin}};
    card_buttons(card, acts, 1);
}

void pick_rows(lv_obj_t *c, int printer)
{
    static state::Printer &p = keep<state::Printer>();   // not on the stack of the LVGL task
    state::read_printer(printer, [](const state::Printer &from) { p = from; });
    if (state::several()) label(c, p.name, &sw_font_14, p.link == state::PrinterLink::Online ? kFg : kDim);
    SlotRows rows{c};
    for (int u = 0; u < p.unit_count; u++) {
        const state::Unit &unit = p.units[u];
        char name[16];
        ams::unit_name(unit.id, name, sizeof(name));
        lv_obj_t *row = rows.add(name, unit.tray_count);
        for (int t = 0; t < unit.tray_count; t++) {
            char n[12];
            ams::short_name(ams::key(printer, unit.id, unit.trays[t].id), n, sizeof(n));
            slot_button(row, unit.trays[t], ams::key(printer, unit.id, unit.trays[t].id), n);
        }
    }
    if (p.external_shown() > 0) {
        lv_obj_t *row = rows.add(tr(i18n::kExternal), p.external_shown());
        for (int i = 0; i < p.external_shown(); i++) {
            char n[12];
            snprintf(n, sizeof(n), "%d", i + 1);
            slot_button(row, p.external[i], ams::key(printer, ams::kExternalUnit, i), n);
        }
    }
}

// --- Card of a slot (tapped in the printer view)

constexpr uint32_t kAutoCloseMs = 30000;   // once a spool is in it
uint16_t g_card_slot = 0;
enum class PickFor : uint8_t { Slot, Tag, Template };   // Template: a new spool like the one picked
PickFor g_pick_for = PickFor::Slot;   // what a spool is currently being picked for
uint32_t g_card_slot_spool = 0;    // spool in the slot shown
state::Tray g_card_tray;           // as drawn; if the slot changes, it is redrawn
uint32_t g_card_k_gen = 0;        // version of the K values shown on the slot card
uint32_t g_assigned_spool = 0;     // just assigned (line on the card)
uint32_t g_created_spool = 0;      // just added from a Bambu spool (note on the card)
bool g_create_failed = false;
void spool_head_compact(lv_obj_t *c, const core::Spool &sp);
void open_slot_spool_picker(lv_event_t *);

// A spool put into a slot by a tap has replaced another one there: for two minutes "Undo" takes the place of "Unassign".
struct Swap {
    uint16_t slot = kNoSlot, from = kNoSlot;   // from: slot the new spool was in before
    uint32_t spool = 0, before = 0;
    uint32_t at_ms = 0;
};
Swap g_swap;
constexpr uint32_t kSwapMs = 120000;

bool can_swap_back(uint16_t slot, uint32_t spool)
{
    uint16_t elsewhere;
    return g_swap.before != 0 && g_swap.slot == slot && g_swap.spool == spool && lv_tick_get() - g_swap.at_ms < kSwapMs &&
           !ams::slot_of(g_swap.before, &elsewhere);
}

void on_swap_back(lv_event_t *);
void on_unassign(lv_event_t *)
{
    ams::assign(g_card_slot, 0);
    close_card();
    g_shown_sig = UINT32_MAX;
}

void reopen_slot_card(uint16_t slot)
{
    static state::Tray t;
    show_printer(core::slot::printer_of(slot));   // behind it is the printer the slot belongs to
    if (ams::tray(slot, t)) {
        open_slot_card(slot, t);
    } else {
        close_card();
    }
}

// Set the feedback on the slot card (a field created by open_slot_card).
void cmd_feedback(const char *text, uint32_t color)
{
    if (g_cmd_label == nullptr) return;
    lv_label_set_text(g_cmd_label, text);
    lv_obj_set_style_text_color(g_cmd_label, lv_color_hex(color), 0);
    lv_obj_set_hidden(g_cmd_label, false);
    lv_obj_scroll_to_view(g_cmd_label, LV_ANIM_OFF);
}

void follow_waiting();

// Show the result of sending; for Sent, handle_cmd waits for the printer's response.
void show_set_result(slotset::Result r, uint32_t base_seq)
{
    using R = slotset::Result;
    g_cmd_deadline_ms = 0;
    g_cmd_later = r == R::Waiting || r == R::Printing;
    g_cmd_base_seq = base_seq;
    switch (r) {
    case R::Sent:
        g_cmd_deadline_ms = lv_tick_get() + 15000;
        cmd_feedback(tr(i18n::kSetSending), kDim);
        break;
    case R::Same: cmd_feedback(tr(i18n::kSetSame), kOk); break;
    case R::Waiting:
    case R::Printing: follow_waiting(); break;
    case R::NoProfile: cmd_feedback(tr(i18n::kSetNoProfile), kWarn); break;
    case R::Failed: cmd_feedback(tr(i18n::kSetOffline), kBad); break;
    case R::Bambu:
    case R::NoSpool:
    case R::NoSigning:
        if (g_cmd_label != nullptr) lv_obj_set_hidden(g_cmd_label, true);
        break;
    }
}

// A slot that is set later: say what it waits for now and, once it is through, how it ended. Not every
// end sends a command (the printer may already have the right values), so its answers alone do not tell.
constexpr uint32_t kReadStayMs = 120000;
void follow_waiting()
{
    using Step = slotset::Progress::Step;
    const auto say = [](i18n::Key key) {
        if (g_cmd_label != nullptr && (lv_obj_is_hidden(g_cmd_label) || strcmp(lv_label_get_text(g_cmd_label), tr(key)) != 0)) {
            cmd_feedback(tr(key), kWarn);
        }
    };
    const slotset::Progress w = slotset::progress(g_card_slot);
    switch (w.step) {
    case Step::NoSpool: say(i18n::kSetWaiting); break;
    case Step::Printing: say(i18n::kSetPrinting); break;
    case Step::Reading: {
        say(i18n::kSetReading);
        // A card that closes by itself stays until the result has been on it for a while.
        const uint32_t now = lv_tick_get();
        if (g_auto_close_ms != 0 && now - g_card_open_ms < kReadStayMs && static_cast<int32_t>(now + 10000 - g_auto_close_ms) > 0) {
            g_auto_close_ms = now + 10000;
        }
        break;
    }
    case Step::Done: show_set_result(w.result, w.base_seq); break;
    case Step::None:
        if (ams::spool_in(g_card_slot) != 0) break;   // being caught up right now
        g_cmd_later = false;
        if (g_cmd_label != nullptr) lv_obj_set_hidden(g_cmd_label, true);
        break;
    }
}

uint32_t cmd_seq(int printer) { return state::read_printer(printer, [](const state::Printer &p) { return p.cmd_seq; }); }

// Set the slot at the printer to the values of the assigned spool.
void on_set_at_printer(lv_event_t *)
{
    const uint32_t base = cmd_seq(core::slot::printer_of(g_card_slot));
    show_set_result(slotset::send(g_card_slot), base);
}

// Assign a spool to a slot, set it at the printer right away and show the slot.
void assign_from_card(uint16_t slot, uint32_t spool)
{
    const uint32_t base = cmd_seq(core::slot::printer_of(slot));
    Swap w;
    w.slot = slot;
    w.spool = spool;
    w.before = ams::spool_in(slot);
    w.at_ms = lv_tick_get();
    if (!ams::slot_of(spool, &w.from)) w.from = kNoSlot;
    g_swap = w.before != spool ? w : Swap{};
    ams::assign(slot, spool);   // another spool in the slot is kicked out, the spool leaves its old slot
    const slotset::Result r = slotset::assigned(slot);
    g_shown_sig = UINT32_MAX;
    g_assigned_spool = spool;
    reopen_slot_card(slot);
    g_assigned_spool = 0;
    g_slot_takes_scan = false;   // the next scanned spool no longer belongs here by default
    show_set_result(r, base);
    g_auto_close_ms = lv_tick_get() + kAutoCloseMs;   // done: like after inserting
}

void on_swap_back(lv_event_t *)
{
    const Swap w = g_swap;
    g_swap = {};
    const uint32_t base = cmd_seq(core::slot::printer_of(w.slot));
    ams::assign(w.slot, w.before);
    if (w.from != kNoSlot && ams::spool_in(w.from) == 0) {
        ams::assign(w.from, w.spool);
        slotset::assigned(w.from);
    }
    const slotset::Result r = slotset::assigned(w.slot);
    g_shown_sig = UINT32_MAX;
    g_assigned_spool = w.before;
    reopen_slot_card(w.slot);
    g_assigned_spool = 0;
    show_set_result(r, base);
    g_auto_close_ms = lv_tick_get() + kAutoCloseMs;
}

void on_bambu_create(lv_event_t *)
{
    const uint16_t slot = g_card_slot;
    uint32_t id = 0;
    const core::Result r = bambu::create(slot, &id);
    g_created_spool = r == core::Result::Ok ? id : 0;
    g_create_failed = r != core::Result::Ok;
    g_shown_sig = UINT32_MAX;
    reopen_slot_card(slot);
    g_created_spool = 0;
    g_create_failed = false;
}

void on_bambu_pick(lv_event_t *e)
{
    const uint32_t spool = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    const uint16_t slot = g_card_slot;
    assign_from_card(slot, spool);   // bambu::on_assigned enters the identifier
}

void on_bambu_back(lv_event_t *) { reopen_slot_card(g_card_slot); }

// Make the children not clickable, so that the tap reaches the row itself.
void passive(lv_obj_t *o)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *ch = lv_obj_get_child(o, static_cast<int32_t>(i));
        lv_obj_set_clickable(ch, false);
        passive(ch);
    }
}

void open_bambu_picker(lv_event_t *)
{
    const uint16_t slot = g_card_slot;
    const std::vector<uint32_t> ids = bambu::candidates(slot, 6);
    lv_obj_t *c = open_card(CardKind::BambuPick, kWarn);
    g_card_slot = slot;
    lv_obj_set_scrollable(c, true);
    label(c, tr(i18n::kBambuPickTitle), &sw_font_20);
    static core::Spool &sp = keep<core::Spool>();
    for (uint32_t id : ids) {
        if (!find_spool(id, sp)) continue;
        lv_obj_t *row = plain(c);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_all(row, 6, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(kLine), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_clickable(row, true);
        lv_obj_add_event_cb(row, on_bambu_pick, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(id)));
        spool_head_compact(row, sp);
        passive(row);
    }
    lv_obj_t *row = button_row(c);
    button(row, tr(i18n::kBack), on_bambu_back, kLine);
    close_x(c);
}

// Details of the Bambu spool in the slot (series, brand, weight) with a color swatch.
void bambu_lines(lv_obj_t *c, const bambu::Info &bi)
{
    const core::bambu::TrayTag &t = bi.tag;
    lv_obj_t *head = plain(c);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 6, 0);
    for (int i = 0; i < t.color_count; i++) {
        lv_obj_t *sw = plain(head);
        lv_obj_set_size(sw, 22, 22);
        lv_obj_set_style_radius(sw, 5, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(t.colors[i]), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(sw, 1, 0);
        lv_obj_set_style_border_color(sw, lv_color_hex(kLine), 0);
    }
    char buf[96], weight[24] = "";
    if (t.weight_g > 0) snprintf(weight, sizeof(weight), "  ·  %ld g", static_cast<long>(t.weight_g));
    snprintf(buf, sizeof(buf), "%s  ·  Bambu Lab%s", t.sub_brand[0] ? t.sub_brand : t.material, weight);
    lv_obj_t *l = label(head, buf, &sw_font_20);
    one_line(l);
    lv_obj_set_flex_grow(l, 1);
}

// K value of the slot: what the printer has selected, or why the spool's profile does not apply.
void k_line(lv_obj_t *parent, uint16_t slot, const state::Tray &t)
{
    using S = cali::State;
    const S st = cali::state_of(slot);
    char buf[72] = "";
    if (st == S::None || st == S::Ok) {
        cali::read(core::slot::printer_of(slot), [&](const core::cali::Table &tab) {
            if (const core::cali::Row *r = tab.by_idx(t.cali_idx, t.info_idx, -1)) {
                snprintf(buf, sizeof(buf), tr(i18n::kKValue), static_cast<int>((r->k_e6 + 500) / 1000), r->name);
            }
        });
        if (buf[0] != '\0') {
            lv_obj_t *l = label(parent, buf, &sw_font_14, st == S::Ok ? kOk : kDim);
            one_line(l);
            lv_obj_set_width(l, lv_pct(100));
        }
        return;
    }
    const i18n::Key key = st == S::Pending ? i18n::kKPending : st == S::Missing ? i18n::kKMissing
                          : st == S::NoNozzle ? i18n::kKNoNozzle : i18n::kKFailed;
    label(parent, tr(key), &sw_font_14, st == S::Pending ? kDim : kWarn);
}

void open_slot_card(uint16_t slot, const state::Tray &t)
{
    g_card_k_gen = cali::generation();
    static core::Spool &sp = keep<core::Spool>();
    static bambu::Info &bi = keep<bambu::Info>();
    const uint32_t id = ams::spool_in(slot);
    const bool known = id != 0 && find_spool(id, sp);
    const bool can_write = state::read_printer(core::slot::printer_of(slot), [](const state::Printer &p) { return p.can_write; });
    const bool has_bambu = t.loaded && bambu::get(slot, &bi);
    const bool offer = has_bambu && bi.spool == 0;
    // External spool holders don't report whether a spool is present: always offer selecting and setting.
    const bool usable = t.filled() || core::slot::external(slot);
    const bool choose = usable || core::vacant::may_lie(slot);   // may lie in an AMS HT without being fed
    lv_obj_t *card = open_card(CardKind::Slot, offer ? kWarn : (known ? kAccent : kDim));
    lv_obj_t *c = card_body(card);
    g_card_slot = slot;
    g_card_slot_spool = id;
    g_card_tray = t;
    char name[16], buf[64];
    ams::slot_name(slot, name, sizeof(name));
    if (t.loaded) {
        if (t.remain_pct >= 0) {
            snprintf(buf, sizeof(buf), "%s  ·  %s  ·  %d %%", name, t.material, t.remain_pct);
        } else {
            snprintf(buf, sizeof(buf), "%s  ·  %s", name, t.material);
        }
    } else {
        snprintf(buf, sizeof(buf), "%s  ·  %s", name, tr(t.filled() ? i18n::kSlotUnset : ams::unfed(slot) ? i18n::kSlotUnfed : i18n::kEmptySlot));
    }
    label(c, buf, &sw_font_14, kDim);
    const bool swapped = known && can_swap_back(slot, id);
    if (swapped) {
        snprintf(buf, sizeof(buf), tr(i18n::kReplaced), static_cast<unsigned>(id), static_cast<unsigned>(g_swap.before));
        label(c, buf, &sw_font_14, kOk);
    } else if (g_assigned_spool != 0) {
        snprintf(buf, sizeof(buf), tr(i18n::kAssigned), static_cast<unsigned>(g_assigned_spool));
        label(c, buf, &sw_font_14, kOk);
    } else if (g_created_spool != 0) {
        snprintf(buf, sizeof(buf), tr(i18n::kBambuCreated), static_cast<unsigned>(g_created_spool));
        label(c, buf, &sw_font_14, kOk);
    } else if (g_create_failed) {
        label(c, tr(i18n::kBambuCreateFailed), &sw_font_14, kBad);
    }
    if (offer) {
        label(c, tr(i18n::kBambuFound), &sw_font_20, kWarn);
        bambu_lines(c, bi);
        lv_obj_t *h = label(c, tr(i18n::kBambuUnknown), &sw_font_14, kDim);
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(h, lv_pct(100));
    }
    if (!known) {
        if (!offer) {
            lv_obj_t *h = label(c, tr(usable ? i18n::kSlotFreeLoaded : i18n::kSlotFree), &sw_font_14);
            lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(h, lv_pct(100));
        }
    } else {
        spool_lines(c, sp);
        if (t.loaded && !material_matches(t.material, sp.material)) {
            snprintf(buf, sizeof(buf), tr(i18n::kPrinterReports), t.material);
            label(c, buf, &sw_font_14, kBad);
        }
        if (has_bambu && bi.spool == sp.id) label(c, tr(i18n::kBambuLinked), &sw_font_14, kOk);
        k_line(c, slot, t);
    }
    g_cmd_label = nullptr;
    if (known && can_write) {
        g_cmd_label = label(c, "", &sw_font_14);
        lv_label_set_long_mode(g_cmd_label, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(g_cmd_label, lv_pct(100));
        lv_obj_set_hidden(g_cmd_label, true);
    }
    Action acts[4];
    int n = 0;
    if (offer) {
        acts[n++] = {tr(i18n::kBambuCreate), on_bambu_create, kAccent};
        if (!bambu::candidates(slot, 1).empty()) acts[n++] = {tr(i18n::kBambuAssign), open_bambu_picker};
    }
    if (known && usable && can_write) acts[n++] = {tr(i18n::kSetAtPrinter), on_set_at_printer, kAccent};
    if (!offer && choose) {
        acts[n++] = {tr(known ? i18n::kOtherSpool : i18n::kChooseSpool), open_slot_spool_picker, known ? kLine : kAccent};
    }
    if (swapped) acts[n++] = {tr(i18n::kWeighUndo), on_swap_back};
    else if (known) acts[n++] = {tr(i18n::kUnassign), on_unassign};
    if (n < 4) acts[n++] = {tr(offer ? i18n::kBambuLater : i18n::kClose), on_close_button};
    card_buttons(card, acts, n);
}

void slot_takes_scan() { g_slot_takes_scan = g_card_kind == CardKind::Slot; }

// Spool scanned while a slot is selected. true = done, otherwise the tag card follows (unknown
// tag, or the slot already has another spool: that card has a button for this slot).
bool scan_into_slot(const state::Nfc &n)
{
    const bool wanted = g_slot_takes_scan && (g_card_kind == CardKind::Slot ||
                                              (g_card_kind == CardKind::SpoolPick && g_pick_for == PickFor::Slot));
    g_target_slot = wanted ? g_card_slot : kNoSlot;
    if (!wanted) return false;
    uint32_t id = 0;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *p = inv.find_by_tag(n.uid); p != nullptr && !p->archived) id = p->id;
    });
    const uint32_t current = ams::spool_in(g_card_slot);
    if (id == 0 || (current != 0 && current != id)) return false;
    assign_from_card(g_card_slot, id);
    return true;
}

// Redraw the open slot card; feedback and state are kept.
void redraw_slot_card(const state::Tray &t)
{
    const bool takes = g_slot_takes_scan, later = g_cmd_later;
    const uint32_t deadline = g_cmd_deadline_ms, auto_close = g_auto_close_ms;
    std::string text;
    uint32_t color = kDim;
    if (g_cmd_label != nullptr && !lv_obj_is_hidden(g_cmd_label)) {
        text = lv_label_get_text(g_cmd_label);
        color = lv_color_to_u32(lv_obj_get_style_text_color(g_cmd_label, LV_PART_MAIN)) & 0xFFFFFF;
    }
    open_slot_card(g_card_slot, t);
    g_slot_takes_scan = takes;
    g_cmd_later = later;
    g_cmd_deadline_ms = deadline;
    g_auto_close_ms = auto_close;
    if (!text.empty()) cmd_feedback(text.c_str(), color);
}

// If the printer now reports the slot differently (e.g. after setting it) or the assignment
// was changed elsewhere, redraw. force: the weight of the spool is new.
void refresh_slot_card(bool force = false)
{
    if (g_card_kind != CardKind::Slot) return;
    static state::Tray t;
    if (!ams::tray(g_card_slot, t)) return;
    if (!force && t.loaded == g_card_tray.loaded && t.present == g_card_tray.present && t.rgb == g_card_tray.rgb &&
        strcmp(t.material, g_card_tray.material) == 0 && ams::spool_in(g_card_slot) == g_card_slot_spool &&
        t.cali_idx == g_card_tray.cali_idx && cali::generation() == g_card_k_gen) {
        return;
    }
    redraw_slot_card(t);
}

// --- Pick a spool by hand: for a slot (without scanning) or for an unknown tag

core::pick::List g_pick;           // order according to core::pick (PSRAM)
size_t g_pick_first = 0;           // first row shown
constexpr size_t kPickRows = 5;    // fits on the card without scrolling
constexpr uint32_t kFitsG = 15;    // difference to the weight on the scale that still counts as the same

void show_spool_picker();
void light_if_stored(uint32_t id);
uint32_t add_with_tag(core::Spool &s);
void finish_new(uint32_t id);

void on_pick_page(lv_event_t *e)
{
    const intptr_t dir = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
    if (dir < 0) {
        g_pick_first = g_pick_first >= kPickRows ? g_pick_first - kPickRows : 0;
    } else if (g_pick_first + kPickRows < g_pick.size()) {
        g_pick_first += kPickRows;
    }
    show_spool_picker();
}

// Shelf light: if the spool is in storage, its place lights up.
void light_if_stored(uint32_t id)
{
    bool stored = false;
    inv::read([&](const core::Inventory &i) {
        const core::Spool *s = i.find(id);
        stored = s != nullptr && !s->out;
    });
    if (stored) light::show_spool(id, light::Why::Find);
}

void back_to_tag_card()
{
    g_tag_close_ms = 0;   // the time limit after lifting the tag starts again
    show_tag_card(g_new_nfc);
}

// --- Second tag: many spools carry one on each side

constexpr uint32_t kSecondMs = 60000;
uint32_t g_second_close_ms = 0;

void on_second_done(lv_event_t *) { back_to_tag_card(); }

// After a tag was linked to spool id: ask for the one on the other side, otherwise back to the tag card.
// Bambu spools need no question: both tags carry the same identifier.
void after_link(uint32_t id)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    if (id == 0 || !g_ask_second.load() || g_new_nfc.tag.uuid[0] != '\0' || !find_spool(id, sp) || sp.tags[0][0] != '\0') {
        back_to_tag_card();
        return;
    }
    lv_obj_t *card = open_card(CardKind::SecondTag, kOk);
    lv_obj_t *c = card_body(card);
    g_card_spool = id;
    done_row(c, id);
    spool_head_compact(c, sp);
    wrapped(c, tr(i18n::kSecondTitle), &sw_font_20, kFg);
    wrapped(c, tr(i18n::kSecondHint), &sw_font_14, kDim);
    weight_row(c);
    g_card_capture_seq = state::read([](const state::Common &s) { return s.scale.capture_seq; });
    const Action acts[] = {{tr(i18n::kDone), on_second_done, kAccent}};
    card_buttons(card, acts, 1);
    g_second_close_ms = lv_tick_get() + kSecondMs;
}

// An unknown tag came while the question was open. It may be the other side, or already the next new spool.
state::Nfc &second_nfc()
{
    static state::Nfc &n = keep<state::Nfc>();
    return n;
}
void link_tag(uint32_t id);

void on_second_yes(lv_event_t *)
{
    g_new_nfc = second_nfc();
    g_done_second = true;
    link_tag(g_card_spool);
}

void on_second_no(lv_event_t *)
{
    g_new_nfc = second_nfc();
    back_to_tag_card();
}

void show_second_ask(uint32_t id)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    if (!find_spool(id, sp)) return;
    lv_obj_t *card = open_card(CardKind::SecondAsk, kWarn);
    lv_obj_t *c = card_body(card);
    g_card_spool = id;
    char buf[64];
    snprintf(buf, sizeof(buf), tr(i18n::kSecondAsk), static_cast<unsigned>(id));
    wrapped(c, buf, &sw_font_20, kFg);
    spool_head_compact(c, sp);
    snprintf(buf, sizeof(buf), "%s  (%s)", second_nfc().uid, second_nfc().kind);
    label(c, buf, &sw_font_14, kDim);
    wrapped(c, tr(i18n::kSecondAskHint), &sw_font_14, kDim);
    const Action acts[] = {{tr(i18n::kSecondYes), on_second_yes, kAccent}, {tr(i18n::kSecondNo), on_second_no}};
    card_buttons(card, acts, 2);
}

// New tag while the question is open: is it the other side of the spool? false = handle it as usual.
bool take_second_tag(const state::Nfc &n)
{
    if (g_card_kind != CardKind::SecondTag && g_card_kind != CardKind::SecondAsk) return false;
    if (strcasecmp(n.uid, g_new_nfc.uid) == 0) {   // the same side again
        if (g_card_kind == CardKind::SecondTag) g_second_close_ms = lv_tick_get() + kSecondMs;
        return true;
    }
    bool known = false;
    inv::read([&](const core::Inventory &inv) { known = inv.find_by_tag(n.uid) != nullptr || inv.find_location_by_tag(n.uid) != nullptr; });
    if (known) return false;
    second_nfc() = n;
    show_second_ask(g_card_spool);
    return true;
}

void on_relink(lv_event_t *e) { link_tag(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)))); }

void on_spool_chosen(lv_event_t *e)
{
    const uint32_t id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    if (g_pick_for == PickFor::Slot) {
        light_if_stored(id);
        assign_from_card(g_card_slot, id);
        return;
    }
    if (g_pick_for == PickFor::Template) {
        // Like "Duplicate" in the browser: everything except what belongs to the single spool.
        static core::Spool &copy = keep<core::Spool>();
        finish_new(inv::copy_of(id, copy) ? add_with_tag(copy) : 0);
        return;
    }
    link_tag(id);
}

// The unknown tag belongs to this spool.
void link_tag(uint32_t id)
{
    static core::Spool &sp = keep<core::Spool>();
    core::Result r = core::Result::NotFound;
    uint32_t linked = id;
    const bool found = find_spool(id, sp);
    if (found && sp.stock()) {
        r = inv::split(id, g_new_nfc.uid, sp);   // from stock: split off one spool, it gets the tag
        linked = sp.id;
    } else if (found) {
        // Second tag of the same spool: it is added, the first one stays valid.
        r = sp.add_tag(g_new_nfc.uid) ? inv::update(sp) : core::Result::Full;
    }
    if (r == core::Result::Ok) {
        ESP_LOGI(TAG, "Tag linked to spool %u", static_cast<unsigned>(linked));
        g_done_spool = linked;
        g_done_linked = true;
        scale::set_target_here(linked);   // the reader sits at the scale: if the spool is already on it, weigh it right away
        inv::learn_bambu(g_new_nfc.uid, g_new_nfc.tag.uuid);   // Bambu tag: remember the spool's identifier
        after_link(linked);
        return;
    }
    ESP_LOGW(TAG, "Tag for spool %u: %s", static_cast<unsigned>(id), core::result_name(r));
    g_done_failed = true;
    g_done_second = false;
    back_to_tag_card();
}

void on_pick_back(lv_event_t *)
{
    if (g_pick_for == PickFor::Slot) {
        const bool takes = g_slot_takes_scan;
        reopen_slot_card(g_card_slot);
        if (takes) slot_takes_scan();
    } else if (g_pick_for == PickFor::Template) {
        open_new_spool(nullptr);
    } else {
        back_to_tag_card();
    }
}

// One row: color, number, material, brand; on the right the remaining weight and a note.
void pick_row(lv_obj_t *c, const core::Spool &sp, const core::pick::Entry &e)
{
    lv_obj_t *row = plain(c);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(row, 6, 0);
    lv_obj_set_style_pad_all(row, 4, 0);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(kLine), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_clickable(row, true);
    lv_obj_add_event_cb(row, on_spool_chosen, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(sp.id)));
    lv_obj_t *sw = plain(row);
    lv_obj_set_size(sw, 22, 22);
    lv_obj_set_style_radius(sw, 5, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(sp.color_count > 0 ? sp.colors[0] : kCard), 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sw, 1, 0);
    lv_obj_set_style_border_color(sw, lv_color_hex(kDim), 0);
    char buf[96];
    snprintf(buf, sizeof(buf), "#%u  %s%s%s%s%s", static_cast<unsigned>(sp.id), sp.material, sp.subtype[0] ? " " : "",
             sp.subtype, sp.brand[0] ? "  ·  " : "", sp.brand);
    lv_obj_t *l = label(row, buf, &sw_font_20, e.material_ok ? kFg : kDim);
    one_line(l);
    lv_obj_set_flex_grow(l, 1);
    char info[64] = "";
    const int32_t rest = sp.remaining_g();
    if (g_pick_for == PickFor::Template) strlcpy(info, sp.archived || rest == 0 ? tr(i18n::kPickUsedUp) : "", sizeof(info));
    else if (sp.stock()) snprintf(info, sizeof(info), tr(i18n::kStockN), static_cast<unsigned>(sp.count));
    else if (rest != core::kUnknown) snprintf(info, sizeof(info), "%ld g", static_cast<long>(rest));
    if (e.taken) {
        char what[32];
        uint16_t slot;
        if (g_pick_for == PickFor::Tag) {
            strlcpy(what, tr(i18n::kHasTag), sizeof(what));
        } else if (ams::slot_of(sp.id, &slot)) {
            ams::slot_name(slot, what, sizeof(what));
        } else {
            what[0] = '\0';
        }
        if (what[0] != '\0') {
            const size_t n = strlen(info);
            snprintf(info + n, sizeof(info) - n, "%s%s", n > 0 ? "  ·  " : "", what);
        }
    }
    if (e.previous) {
        const size_t n = strlen(info);
        snprintf(info + n, sizeof(info) - n, "%s%s", n > 0 ? "  ·  " : "", tr(i18n::kLastHere));
    }
    const bool fits = !e.taken && e.weight_dist <= kFitsG;   // what lies on the scale could be this one
    if (fits) strlcpy(info, tr(i18n::kPickFits), sizeof(info));
    if (e.fresh && !e.previous) {
        char more[48];
        strlcpy(more, info, sizeof(more));
        snprintf(info, sizeof(info), "%s%s%s", tr(i18n::kPickNew), more[0] != '\0' ? "  ·  " : "", more);
    }
    if (info[0] != '\0') label(row, info, &sw_font_14, e.taken ? kWarn : (e.previous || fits || e.fresh ? kAccent : kDim));
    passive(row);
}

void show_spool_picker()
{
    const bool takes = g_slot_takes_scan;   // scanning still works here too
    lv_obj_t *c = open_card(CardKind::SpoolPick, kAccent);
    g_slot_takes_scan = takes && g_pick_for == PickFor::Slot;
    lv_obj_set_scrollable(c, true);
    lv_obj_set_style_pad_row(c, 4, 0);   // title, 5 rows and buttons fit without scrolling
    char buf[48];
    if (g_pick_for == PickFor::Slot) {
        char name[16];
        ams::slot_name(g_card_slot, name, sizeof(name));
        snprintf(buf, sizeof(buf), tr(i18n::kPickForSlot), name);
        choice_title(c, buf);
    } else {
        choice_title(c, tr(g_pick_for == PickFor::Template ? i18n::kPickTemplate : i18n::kPickForTag));
    }
    if (g_pick.empty()) label(c, tr(i18n::kNoSpools), &sw_font_14, kDim);
    if (g_pick_first >= g_pick.size()) g_pick_first = 0;
    const size_t end = std::min(g_pick.size(), g_pick_first + kPickRows);
    static core::Spool &sp = keep<core::Spool>();
    for (size_t i = g_pick_first; i < end; i++) {
        if (find_spool(g_pick[i].id, sp)) pick_row(c, sp, g_pick[i]);
    }
    lv_obj_t *row = button_row(c);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(row, 4, 0);
    if (g_pick_first > 0) {
        lv_obj_set_style_pad_ver(button(row, tr(i18n::kPagePrev), on_pick_page, kLine, reinterpret_cast<void *>(intptr_t{-1})), 8, 0);
    }
    if (end < g_pick.size()) {
        lv_obj_set_style_pad_ver(button(row, tr(i18n::kPageNext), on_pick_page, kLine, reinterpret_cast<void *>(intptr_t{1})), 8, 0);
    }
    lv_obj_set_style_pad_ver(button(row, tr(i18n::kBack), on_pick_back, kLine), 8, 0);
    if (g_pick.size() > kPickRows) {
        snprintf(buf, sizeof(buf), tr(i18n::kPickRange), static_cast<int>(g_pick_first + 1), static_cast<int>(end),
                 static_cast<int>(g_pick.size()));
        label(row, buf, &sw_font_14, kDim);
    }
    close_x(c);
}

void open_slot_spool_picker(lv_event_t *)
{
    const uint16_t slot = g_card_slot;
    static state::Tray t;
    if (!ams::tray(slot, t)) t = state::Tray{};
    const uint32_t current = ams::spool_in(slot), previous = ams::previous(slot);
    const int64_t now = time(nullptr);
    // Get the slot assignments first (not under the inventory lock).
    const std::vector<ams::Entry> map = ams::all();
    inv::read([&](const core::Inventory &inv) {
        g_pick = core::pick::for_slot(inv, t.loaded ? t.material : "", t.rgb, t.loaded, current, previous, now, [&](uint32_t id) {
            for (const ams::Entry &e : map) {
                if (e.spool == id && e.slot != slot) return true;
            }
            return false;
        });
    });
    g_pick_for = PickFor::Slot;
    g_pick_first = 0;
    show_spool_picker();
}

void open_tag_spool_picker(lv_event_t *)
{
    const core::ndef::TagData &d = g_new_nfc.tag;
    // A spool that is on the scale already gives itself away by its weight.
    const int32_t gross = state::read([](const state::Common &s) {
        return s.scale.connected && s.scale.calibrated && s.scale.stable && s.scale.grams >= 100 ? static_cast<int32_t>(std::lround(s.scale.grams)) : 0;
    });
    const int64_t now = time(nullptr);
    inv::read([&](const core::Inventory &inv) { g_pick = core::pick::for_tag(inv, d.material, gross, now); });
    g_pick_for = PickFor::Tag;
    g_pick_first = 0;
    show_spool_picker();
}

// New spool like one that is already there, or was: mostly the same filament is bought again.
void open_template_picker(lv_event_t *)
{
    const core::ndef::TagData &d = g_new_nfc.tag;
    inv::read([&](const core::Inventory &inv) { g_pick = core::pick::templates(inv, d.material); });
    g_pick_for = PickFor::Template;
    g_pick_first = 0;
    show_spool_picker();
}

// --- New spool with an unknown tag

constexpr const char *kQuickMaterials[] = {"PLA", "PETG", "ABS", "ASA", "TPU", "PA", "PC"};
constexpr size_t kQuickCount = sizeof(kQuickMaterials) / sizeof(kQuickMaterials[0]);

// Adds s with the tag; without a nominal weight 1 kg (can be changed in the browser). 0 = failed.
uint32_t add_with_tag(core::Spool &s)
{
    strlcpy(s.tag, g_new_nfc.uid, sizeof(s.tag));
    if (s.label_g == core::kUnknown) s.label_g = 1000;
    const core::Result r = inv::add(s);
    if (r != core::Result::Ok) {
        ESP_LOGW(TAG, "New spool: %s", core::result_name(r));
        return 0;
    }
    ESP_LOGI(TAG, "Spool %u created with its tag", static_cast<unsigned>(s.id));
    return s.id;
}

void finish_new(uint32_t id)
{
    g_done_spool = id;
    g_done_linked = false;
    g_done_failed = id == 0;
    if (id != 0) scale::set_target_here(id);
    g_shown_sig = UINT32_MAX;
    after_link(id);
}

void on_new_from_tag(lv_event_t *)
{
    static core::Spool &s = keep<core::Spool>();
    s = core::Spool{};
    s = core::ndef::spool_from(g_new_nfc.tag);
    const uint32_t id = add_with_tag(s);
    if (id != 0 && g_new_nfc.tag.uuid[0] != '\0') inv::set_bambu(id, g_new_nfc.tag.uuid);
    finish_new(id);
}

void on_new_material(lv_event_t *e)
{
    const size_t i = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    if (i >= kQuickCount) return;
    static core::Spool &s = keep<core::Spool>();
    s = core::Spool{};
    strlcpy(s.material, kQuickMaterials[i], sizeof(s.material));
    finish_new(add_with_tag(s));
}

// Data from a slot: a Bambu spool there that is still unknown provides everything (with
// its identifier), otherwise material, color and temperatures from the printer. The new
// spool goes into the slot.
void on_new_from_slot(lv_event_t *e)
{
    const uint16_t slot = static_cast<uint16_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    static core::Spool &s = keep<core::Spool>();
    static bambu::Info &bi = keep<bambu::Info>();
    static state::Tray t;
    s = core::Spool{};
    const bool from_bambu = bambu::get(slot, &bi) && bi.spool == 0;
    if (from_bambu) {
        s = core::bambu::spool_from(bi.tag);
        s.bambu[0] = '\0';   // set_bambu takes the identifier away from a retired spool
    } else if (ams::tray(slot, t) && t.loaded) {
        strlcpy(s.material, t.material, sizeof(s.material));
        s.colors[0] = t.rgb & 0xFFFFFF;
        s.color_count = 1;
        s.nozzle_min_c = static_cast<int16_t>(t.temp_min);
        s.nozzle_max_c = static_cast<int16_t>(t.temp_max);
    } else {
        finish_new(0);
        return;
    }
    const uint32_t id = add_with_tag(s);
    if (id != 0) {
        if (from_bambu) inv::set_bambu(id, bi.tag.uuid);
        ams::assign(slot, id);
    }
    finish_new(id);
}

// Does the slot say enough about its spool to create one from it?
bool tells_spool(const state::Tray &t, uint16_t slot)
{
    static bambu::Info &bi = keep<bambu::Info>();
    return t.loaded || (bambu::get(slot, &bi) && bi.spool == 0);
}

void on_new_cancel(lv_event_t *) { back_to_tag_card(); }

// "Undo" next to "Spool 9 added": it is gone again, the tag is unknown as before.
void on_new_undo(lv_event_t *)
{
    const uint32_t id = g_card_spool;
    uint16_t slot;
    if (ams::slot_of(id, &slot)) ams::assign(slot, 0);
    staging::forget(id);
    scale::forget();
    const core::Result r = inv::remove(id);
    ESP_LOGI(TAG, "Spool %u taken back: %s", static_cast<unsigned>(id), core::result_name(r));
    g_shown_sig = UINT32_MAX;
    open_new_spool(nullptr);
}

void open_new_from_slot(lv_event_t *);
// The usual materials first, all in one row. The slots have a card of their own: with three AMS they pushed
// everything else out of sight.
void open_new_spool(lv_event_t *)
{
    lv_obj_t *card = open_card(CardKind::NewSpool, kAccent);
    lv_obj_t *c = card_body(card);
    choice_title(c, tr(i18n::kNewSpoolTitle));
    const core::ndef::TagData &d = g_new_nfc.tag;
    const bool told = d.material[0] != '\0';
    if (told) {
        char what[80], buf[96];
        snprintf(what, sizeof(what), "%s%s%s%s%s", d.material, d.subtype[0] ? " " : "", d.subtype,
                 d.brand[0] ? "  ·  " : "", d.brand);
        snprintf(buf, sizeof(buf), tr(i18n::kFromTag), what);
        lv_obj_t *row = button_row(c);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *l = label(row, buf, &sw_font_14);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);   // two lines next to the button
        lv_obj_set_style_max_height(l, 2 * lv_font_get_line_height(&sw_font_14) + 2, 0);
        lv_obj_set_flex_grow(l, 1);
        button(row, tr(i18n::kUseTagData), on_new_from_tag);
    } else {
        label(c, g_new_nfc.uid, &sw_font_14, kDim);
    }
    lv_obj_t *h = label(c, tr(i18n::kOrMaterial), &sw_font_14, kDim);
    lv_obj_set_style_pad_top(h, 6, 0);
    lv_obj_t *row = button_row(c);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_set_style_pad_top(row, 2, 0);
    for (size_t i = 0; i < kQuickCount; i++) {
        lv_obj_t *b = button(row, kQuickMaterials[i], on_new_material, kLine, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
        lv_obj_set_size(b, 58, 46);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &sw_font_14, 0);
    }
    bool any_spool = false;
    inv::read([&](const core::Inventory &inv) { any_spool = !inv.all().empty(); });
    const bool any_loaded = state::read_printer(g_shown_printer, [](const state::Printer &p) {
        if (p.link != state::PrinterLink::Online) return false;
        for (int u = 0; u < p.unit_count; u++) {
            for (int i = 0; i < p.units[u].tray_count; i++) {
                if (p.units[u].trays[i].loaded) return true;
            }
        }
        for (int i = 0; i < p.external_shown(); i++) {
            if (p.external[i].loaded) return true;
        }
        return false;
    });
    Action acts[3];
    int k = 0;
    if (any_spool) acts[k++] = {tr(i18n::kNewLike), open_template_picker, told ? kLine : kAccent};
    if (any_loaded) acts[k++] = {tr(i18n::kNewFromSlot), open_new_from_slot};
    acts[k++] = {tr(i18n::kBack), on_new_cancel};
    card_buttons(card, acts, k);
}

void open_new_from_slot(lv_event_t *)
{
    static state::Printer &p = keep<state::Printer>();
    state::read_printer(g_shown_printer, [](const state::Printer &from) { p = from; });
    lv_obj_t *card = open_card(CardKind::NewFromSlot, kAccent);
    lv_obj_t *c = card_body(card);
    choice_title(c, tr(i18n::kNewFromSlot));
    SlotRows rows{c};
    for (int u = 0; u <= p.unit_count; u++) {   // last: the external spools
        const bool ext = u == p.unit_count;
        const int n = ext ? p.external_shown() : p.units[u].tray_count;
        if (n == 0) continue;
        char name[16];
        if (!ext) ams::unit_name(p.units[u].id, name, sizeof(name));
        lv_obj_t *row = rows.add(ext ? tr(i18n::kExternal) : name, n);
        for (int i = 0; i < n; i++) {
            const state::Tray &t = ext ? p.external[i] : p.units[u].trays[i];
            const uint16_t slot = ext ? ams::key(g_shown_printer, ams::kExternalUnit, i) : ams::key(g_shown_printer, p.units[u].id, t.id);
            char no[12];
            if (ext) snprintf(no, sizeof(no), "%d", i + 1);
            else ams::short_name(slot, no, sizeof(no));
            slot_button(row, t, slot, no, tells_spool(t, slot) ? on_new_from_slot : nullptr);
        }
    }
    if (rows.count < 4) wrapped(c, tr(i18n::kNewFromSlotHint), &sw_font_14, kDim);   // the slots go first
    const Action acts[] = {{tr(i18n::kBack), open_new_spool}};
    card_buttons(card, acts, 1);
}

// --- Storage: location tag, location selection, result

void on_store_done(lv_event_t *)
{
    disarm_store();
    close_card();
}

// One row with color, number, material and brand (more compact than spool_lines).
void spool_head_compact(lv_obj_t *c, const core::Spool &sp)
{
    lv_obj_t *head = plain(c);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 6, 0);
    if (sp.color_count > 0) {
        lv_obj_t *sw = plain(head);
        lv_obj_set_size(sw, 22, 22);
        lv_obj_set_style_radius(sw, 5, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(sp.colors[0]), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(sw, 1, 0);
        lv_obj_set_style_border_color(sw, lv_color_hex(kLine), 0);
    }
    char buf[96];
    snprintf(buf, sizeof(buf), "#%u  %s%s%s%s%s", static_cast<unsigned>(sp.id), sp.material, sp.subtype[0] ? " " : "",
             sp.subtype, sp.brand[0] ? "  ·  " : "", sp.brand);
    lv_obj_t *l = label(head, buf, &sw_font_20);
    one_line(l);
    lv_obj_set_flex_grow(l, 1);
}

void show_stored_card(const core::Spool &sp)
{
    const bool armed = g_store_until_ms != 0;
    lv_obj_t *c = open_card(CardKind::Stored, kOk);
    g_card_spool = sp.id;
    label(c, tr(i18n::kStored), &sw_font_20, kOk);
    spool_head_compact(c, sp);
    lv_obj_t *where = plain(c);
    lv_obj_set_size(where, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(where, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(where, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *name = label(where, sp.location, &sw_font_28);
    lv_label_set_long_mode(name, LV_LABEL_LONG_WRAP);
    lv_obj_set_flex_grow(name, 1);
    if (sp.place != 0) {   // the place number in large type: that is what you look for on the shelf
        lv_obj_t *pl = plain(where);
        lv_obj_set_size(pl, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(pl, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(pl, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        label(pl, tr(i18n::kPlace), &sw_font_14, kDim);
        char num[kPlaceLen];
        place_number(num, sp.place, sp.count);
        label(pl, num, &sw_digits_48);
    }
    weight_row(c);
    g_card_capture_seq = state::read([](const state::Common &s) { return s.scale.capture_seq; });
    if (armed) label(c, tr(i18n::kStoreNextHint), &sw_font_14, kDim);
    lv_obj_t *row = button_row(c);
    button(row, tr(i18n::kDone), on_store_done, kLine);
    close_x(c);
    g_stored_close_ms = armed ? g_store_until_ms : lv_tick_get() + 10000;
}

void show_store_error(const char *text)
{
    lv_obj_t *c = open_card(CardKind::Stored, kBad);
    lv_obj_t *l = label(c, text, &sw_font_20, kBad);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_t *row = button_row(c);
    button(row, tr(i18n::kClose), on_store_done, kLine);
    close_x(c);
    g_stored_close_ms = lv_tick_get() + 15000;
}

// Store the spool and show the result.
void do_store(uint32_t spool, const char *where)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    const core::Result r = inv::store(spool, where, 0, &sp);
    if (r == core::Result::Ok) {
        ams::forget_spool(spool);   // is in storage now
        light::show_spool(spool, light::Why::Store);
        g_shown_sig = UINT32_MAX;
        show_stored_card(sp);
        return;
    }
    char buf[80];
    if (r == core::Result::NoPlace || r == core::Result::Group) {
        snprintf(buf, sizeof(buf), tr(r == core::Result::Group ? i18n::kPlacesBelow : i18n::kNoPlaceIn), where);
    } else {
        strlcpy(buf, core::result_name(r), sizeof(buf));
    }
    show_store_error(buf);
}

// Write the location's address to its tag: then the phone can open it too.
void on_write_location(lv_event_t *)
{
    g_write_seq = state::read([](const state::Common &s) { return s.nfc.write_seq; });
    g_write_kind = WriteKind::Location;
    show_write_result(nfc::request_write_location(g_store_loc, g_card_uid), false);
}

// Location tag scanned: show the location and arm storing.
void show_location_card(const char *tag)
{
    struct Item {
        uint16_t place;
        uint16_t count;
        uint32_t id;
        char material[16];
    };
    struct Info {
        char name[32];
        int count;
        int free;
        bool group;       // others lie below it, nothing is stored here
        int n;
        Item items[16];   // to find them again: which spools belong here
    };
    static Info &in = keep<Info>();   // not on the stack of the LVGL task
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Location *l = inv.find_location_by_tag(tag);
        if (l == nullptr) return;
        found = true;
        strlcpy(in.name, l->name, sizeof(in.name));
        in.count = inv.count_at(l->name);
        in.free = inv.free_places(l->name);
        in.group = inv.is_group(l->name);
        in.n = 0;
        for (const core::Spool &s : inv.all()) {
            if (s.archived || !core::same_name(s.location, l->name) || in.n >= 16) continue;
            Item &it = in.items[in.n++];
            it.place = s.place;
            it.count = s.count;
            it.id = s.id;
            strlcpy(it.material, s.material, sizeof(it.material));
        }
    });
    if (!found) return;
    for (int i = 1; i < in.n; i++) {   // sort by place (few entries)
        const Item x = in.items[i];
        int j = i - 1;
        for (; j >= 0 && in.items[j].place > x.place; j--) in.items[j + 1] = in.items[j];
        in.items[j + 1] = x;
    }
    lv_obj_t *c = open_card(CardKind::Location, kAccent);
    label(c, in.name, &sw_font_28);
    char buf[80], f[24];
    if (in.group) snprintf(buf, sizeof(buf), tr(i18n::kPlacesBelow), in.name);
    else snprintf(buf, sizeof(buf), tr(i18n::kSpoolsAt), in.count);
    if (in.free >= 0 && !in.group) {
        if (in.free == 0) strlcpy(f, tr(i18n::kFull), sizeof(f));
        else snprintf(f, sizeof(f), tr(i18n::kFreeN), in.free);
        strlcat(buf, "  ·  ", sizeof(buf));
        strlcat(buf, f, sizeof(buf));
    }
    lv_obj_t *what = label(c, buf, &sw_font_20, kDim);
    lv_label_set_long_mode(what, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(what, lv_pct(100));
    if (in.n > 0) {
        EXT_RAM_BSS_ATTR static char list[16 * 40];
        size_t used = 0;
        list[0] = '\0';
        for (int i = 0; i < in.n; i++) {
            const Item &it = in.items[i];
            int w;
            if (it.place != 0) {
                char num[kPlaceLen];
                place_number(num, it.place, it.count);
                w = snprintf(list + used, sizeof(list) - used, "%s%s: #%u %s", used ? "   " : "", num,
                             static_cast<unsigned>(it.id), it.material);
            } else {
                w = snprintf(list + used, sizeof(list) - used, "%s#%u %s", used ? "   " : "",
                             static_cast<unsigned>(it.id), it.material);
            }
            if (w < 0 || used + w >= sizeof(list)) break;
            used += w;
        }
        lv_obj_t *l = label(c, list, &sw_font_14);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, lv_pct(100));
    }
    if (!in.group) {
        lv_obj_t *h = label(c, tr(i18n::kStoreScanHint), &sw_font_14, kAccent);
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(h, lv_pct(100));
    }
    g_write_label = label(c, "", &sw_font_14);
    lv_label_set_long_mode(g_write_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(g_write_label, lv_pct(100));
    lv_obj_set_hidden(g_write_label, true);
    lv_obj_t *row = button_row(c);
    button(row, tr(i18n::kDone), on_store_done, kLine);
    close_x(c);
    if (state::read([](const state::Common &s) { return s.nfc.writable; })) {
        strlcpy(g_card_uid, tag, sizeof(g_card_uid));
        button(row, tr(i18n::kWriteTag), on_write_location, kLine);
    }
    strlcpy(g_store_loc, in.name, sizeof(g_store_loc));
    g_store_until_ms = lv_tick_get() + kStoreArmMs;
}

// Location selection from the tag card. The suggested location comes first.
constexpr int kPickMax = 24;
EXT_RAM_BSS_ATTR char g_pick_names[kPickMax][32];

void on_pick_location(lv_event_t *e)
{
    const int i = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    if (i < 0 || i >= kPickMax || g_card_spool == 0) return;
    do_store(g_card_spool, g_pick_names[i]);
}

void open_loc_picker(uint32_t spool, CardKind from)
{
    if (spool == 0) return;
    const bool by_itself = from == CardKind::None;
    struct Choice {
        int free;   // -1 = without numbers
        bool suggested;
    };
    static Choice ch[kPickMax];
    int n = 0;
    inv::read([&](const core::Inventory &inv) {
        const core::Inventory::Suggestion sg = inv.suggest(spool);
        auto add = [&](const core::Location &l, bool suggested) {
            if (n >= kPickMax) return;
            strlcpy(g_pick_names[n], l.name, sizeof(g_pick_names[n]));
            ch[n] = {inv.free_places(l.name), suggested};
            // The spool's own place counts as free.
            if (ch[n].free == 0 && inv.free_place(l.name, spool) != 0) ch[n].free = 1;
            n++;
        };
        if (sg.loc != nullptr) add(*sg.loc, true);
        for (const core::Location &l : inv.locations()) {
            if ((sg.loc == nullptr || &l != sg.loc) && !inv.is_group(l.name)) add(l, false);
        }
    });
    lv_obj_t *card = open_card(CardKind::LocPicker, kAccent);
    lv_obj_t *c = card_body(card);
    g_card_spool = spool;
    g_origin = from;
    char buf[48];
    snprintf(buf, sizeof(buf), tr(i18n::kWhereTo), static_cast<unsigned>(spool));
    choice_title(c, buf);
    if (n == 0) {
        lv_obj_t *h = label(c, tr(i18n::kNoLocations), &sw_font_14);
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(h, lv_pct(100));
    }
    lv_obj_t *row = button_row(c);
    for (int i = 0; i < n; i++) {
        const bool full = ch[i].free == 0;
        lv_obj_t *b = bare_button(row);
        lv_obj_set_size(b, (kCardInner - 8) / 2, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(b, 8, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(ch[i].suggested ? kAccent : kLine), 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_add_event_cb(b, on_pick_location, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
        lv_obj_t *nl = label(b, g_pick_names[i], &sw_font_20, full ? kDim : kFg);
        one_line(nl);
        lv_obj_set_width(nl, lv_pct(100));
        if (ch[i].free >= 0) {
            char f[24];
            if (full) strlcpy(f, tr(i18n::kFull), sizeof(f));
            else snprintf(f, sizeof(f), tr(i18n::kFreeN), ch[i].free);
            label(b, f, &sw_font_14, full ? kBad : kFg);
        }
    }
    Action acts[2];
    int k = 0;
    if (by_itself) acts[k++] = {tr(i18n::kPutInAms), on_put_in_ams};
    acts[k++] = {tr(by_itself ? i18n::kClose : i18n::kBack), on_back_to_origin};
    card_buttons(card, acts, k);
}

// Weighed and lifted off again: ask where the spool goes, unless that is clear. The question closes by itself.
constexpr uint32_t kPlaceAskMs = 30000;
bool may_show_for(uint32_t spool);

void ask_place_of(uint32_t spool)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    uint16_t slot;
    if (!g_ask_place.load() || !may_show_for(spool) || !find_spool(spool, sp) || sp.archived || ams::slot_of(spool, &slot)) return;
    if (sp.location[0] != '\0' && !sp.out) return;   // goes back to where it came from
    bool any = false;
    inv::read([&](const core::Inventory &inv) { any = !inv.locations().empty(); });
    if (!any) return;
    open_loc_picker(spool);
    g_loc_close_ms = lv_tick_get() + kPlaceAskMs;
}

// New tag: location tag, or a spool in storing mode? Then it is handled here.
bool handle_storage_scan(const state::Nfc &n)
{
    bool is_loc = false, group = false;
    uint32_t spool = 0;
    inv::read([&](const core::Inventory &inv) {
        is_loc = inv.find_location_by_tag(n.uid) != nullptr;
        group = inv.is_group(g_store_loc);
        if (const core::Spool *s = inv.find_by_tag(n.uid); s != nullptr && !s->archived) spool = s->id;
    });
    if (is_loc) {
        show_location_card(n.uid);
        return true;
    }
    const uint32_t now = lv_tick_get();
    if (spool != 0 && !group && g_store_until_ms != 0 && static_cast<int32_t>(now - g_store_until_ms) < 0) {
        g_store_until_ms = now + kStoreArmMs;
        do_store(spool, g_store_loc);
        return true;
    }
    return false;
}

// --- Printer messages (HMS): list with severity, QR code to the description in the wiki

core::hms::Entry g_hms_list[core::hms::kMax];
int g_hms_n = 0;
uint32_t g_hms_err = 0;
int g_hms_sel = 0;

void hms_select(int i)
{
    if (i < 0 || i >= g_hms_n) return;
    g_hms_sel = i;
    for (int k = 0; k < g_hms_n; k++) {
        if (g_hms_rows[k] == nullptr) continue;
        lv_obj_set_style_bg_opa(g_hms_rows[k], k == i ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (g_hms_qr != nullptr) {
        char url[96];
        core::hms::wiki_url(g_hms_list[i], i18n::code(i18n::lang()), url, sizeof(url));
        lv_qrcode_update(g_hms_qr, url, strlen(url));
    }
}

void on_hms_row(lv_event_t *e) { hms_select(static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)))); }

void show_hms_card(const state::Printer &p)
{
    g_hms_n = p.hms_count;
    memcpy(g_hms_list, p.hms, sizeof(g_hms_list));
    g_hms_err = p.print_error;
    const core::hms::Level worst = core::hms::worst(g_hms_list, g_hms_n);
    lv_obj_t *c = open_card(CardKind::Hms, g_hms_n > 0 ? hms_level_color(worst) : kWarn);
    for (lv_obj_t *&r : g_hms_rows) r = nullptr;
    g_hms_qr = nullptr;
    label(c, tr(i18n::kHmsTitle), &sw_font_20, kDim);

    lv_obj_t *body = plain(c);
    lv_obj_set_size(body, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(body, 10, 0);
    lv_obj_t *list = plain(body);
    lv_obj_set_height(list, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 2, 0);
    for (int i = 0; i < g_hms_n; i++) {
        const core::hms::Level lv = core::hms::level(g_hms_list[i].code);
        lv_obj_t *row = plain(list);
        g_hms_rows[i] = row;
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_hor(row, 6, 0);
        lv_obj_set_style_pad_ver(row, 3, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(kLine), 0);
        lv_obj_set_clickable(row, true);
        lv_obj_add_event_cb(row, on_hms_row, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
        char code[20], text[48];
        core::hms::format(g_hms_list[i], code, sizeof(code));
        hms_line(g_hms_list[i], false, text, sizeof(text));
        label(row, code, &sw_font_20);
        label(row, text, &sw_font_14, hms_level_color(lv));
    }
    if (g_hms_err != 0) {
        char err[12], text[32];
        core::hms::format_error(g_hms_err, err, sizeof(err));
        snprintf(text, sizeof(text), tr(i18n::kPrintError), err);
        label(list, text, &sw_font_14, kWarn);
    }
    if (g_hms_n > 0) {
        g_hms_qr = qr(body, "-", 112);
        lv_obj_t *h = label(c, tr(g_hms_n > 1 ? i18n::kHmsQrHintMany : i18n::kHmsQrHint), &sw_font_14, kDim);
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(h, lv_pct(100));
    }
    // Most severe one selected first
    int sel = 0;
    for (int i = 0; i < g_hms_n; i++) {
        if (core::hms::level(g_hms_list[i].code) == worst) {
            sel = i;
            break;
        }
    }
    hms_select(sel);
    lv_obj_t *row = button_row(c);
    button(row, tr(i18n::kClose), on_close_button, kLine);
    close_x(c);
}

void open_hms_card(lv_event_t *)
{
    static state::Printer &p = keep<state::Printer>();   // not on the stack of the LVGL task
    state::read_printer(g_shown_printer, [](const state::Printer &from) { p = from; });
    if (hms_visible(p)) show_hms_card(p);
}

struct SeenPrinter {
    uint32_t hms_seq = 0;
    char job_state[12] = {};
};
SeenPrinter g_seen_printer[state::kMaxPrinters];

bool job_stopped(const char *s) { return strcmp(s, "PAUSE") == 0 || strcmp(s, "FAILED") == 0; }

// New error (red) or print paused/canceled: light on and, if there are messages
// and no other card is open, show the card. Warnings (orange) don't wake
// the display. An open card follows the list; empty = close.
// Is there anything new on this printer that should turn on the light?
bool printer_calls(const state::Printer &p, SeenPrinter &seen)
{
    bool wake = false;
    if (p.hms_seq != seen.hms_seq) {
        seen.hms_seq = p.hms_seq;
        wake = core::hms::wakes(static_cast<core::hms::Level>(p.hms_new_level)) && hms_visible(p);
    }
    if (strcmp(p.job_state, seen.job_state) != 0) {
        if (job_stopped(p.job_state) && !job_stopped(seen.job_state) && seen.job_state[0] != '\0') wake = true;
        strlcpy(seen.job_state, p.job_state, sizeof(seen.job_state));
    }
    return wake;
}

void handle_hms(const state::Printer &p)
{
    int calls = -1;
    for (int i = 0; i < state::kMaxPrinters; i++) {
        if (state::read_printer(i, [i](const state::Printer &q) { return printer_calls(q, g_seen_printer[i]); })) calls = i;
    }
    if (calls >= 0) {
        wake_up();
        if (g_card_kind == CardKind::None && lv_screen_active() == g_main) {
            show_printer(calls);
            open_hms_card(nullptr);   // only if there are messages
        }
        return;
    }
    if (g_card_kind != CardKind::Hms) return;
    if (!hms_visible(p)) {
        close_card();
    } else if (!core::hms::same(g_hms_list, g_hms_n, p.hms, p.hms_count) || p.print_error != g_hms_err) {
        show_hms_card(p);
    }
}

// --- "Please weigh" list (button in the footer)

constexpr size_t kWeighShown = 8;

void open_weigh_card(lv_event_t *)
{
    const std::vector<uint32_t> ids = inv::weigh_list();
    lv_obj_t *c = open_card(CardKind::WeighList, kWarn);
    label(c, tr(i18n::kWeighListTitle), &sw_font_20, kWarn);
    static core::Spool &sp = keep<core::Spool>();
    size_t shown = 0;
    for (uint32_t id : ids) {
        if (shown == kWeighShown) break;
        if (!find_spool(id, sp)) continue;
        spool_head_compact(c, sp);
        shown++;
    }
    if (ids.size() > shown) {
        char buf[48];
        snprintf(buf, sizeof(buf), tr(i18n::kMoreN), static_cast<unsigned>(ids.size() - shown));
        label(c, buf, &sw_font_14, kDim);
    }
    lv_obj_t *h = label(c, tr(i18n::kWeighListHint), &sw_font_14, kDim);
    lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(h, lv_pct(100));
    lv_obj_t *row = button_row(c);
    button(row, tr(i18n::kClose), on_close_button, kLine);
    close_x(c);
}

// --- Scale on the card

void set_weight_text(const char *text, uint32_t color)
{
    if (g_weight_label == nullptr) return;
    lv_obj_t *row = lv_obj_get_parent(g_weight_label);
    if (text == nullptr) {
        lv_obj_set_hidden(row, true);
        return;
    }
    if (strcmp(lv_label_get_text(g_weight_label), text) != 0) lv_label_set_text(g_weight_label, text);
    lv_obj_set_style_text_color(g_weight_label, lv_color_hex(color), 0);
    lv_obj_set_hidden(row, false);
}

void on_weigh_change(lv_event_t *);

// Line on a spool's card, hidden until there is something to say; "Change" once a weight is saved.
// after: place it below this line. At the end of a long text it would lie below the visible part.
void weight_row(lv_obj_t *c, lv_obj_t *after)
{
    lv_obj_t *row = plain(c);
    if (after != nullptr) lv_obj_move_to_index(row, lv_obj_get_index(after) + 1);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_event_bubble(row, true);
    g_weight_label = label(row, "", &sw_font_20);
    lv_label_set_long_mode(g_weight_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_flex_grow(g_weight_label, 1);
    g_change_btn = small_button(row, tr(i18n::kWeighChange), on_weigh_change);
    lv_obj_set_hidden(g_change_btn, true);
    lv_obj_set_hidden(row, true);
}

// Line of the tag card: what the scale is doing for this spool right now.
void weighed_text(const state::Scale &sc, char *buf, size_t cap)
{
    if (sc.last_empty > 0) {
        snprintf(buf, cap, tr(i18n::kWeighedNew), static_cast<long>(sc.last_g), static_cast<long>(sc.last_empty));
    } else {
        snprintf(buf, cap, tr(i18n::kWeighed), static_cast<long>(sc.last_g));
    }
}

void refresh_weight(const state::Scale &sc)
{
    if (g_weight_label == nullptr || g_card_spool == 0) return;
    char buf[64];
    const bool saved = sc.capture_seq != g_card_capture_seq && sc.last_spool == g_card_spool;
    lv_obj_set_hidden(g_change_btn, !saved || !sc.can_undo);
    if (saved && !sc.undone) {
        weighed_text(sc, buf, sizeof(buf));
        set_weight_text(buf, kOk);
    } else if (!sc.connected || !sc.calibrated || sc.target != g_card_spool) {
        set_weight_text(nullptr, kDim);
    } else if (sc.booked != 0 && sc.booked != g_card_spool) {   // its weight belongs to that one
        snprintf(buf, sizeof(buf), tr(i18n::kScaleOther), static_cast<unsigned>(sc.booked));
        set_weight_text(buf, kWarn);
    } else if (sc.grams >= 50) {
        snprintf(buf, sizeof(buf), tr(i18n::kOnScale), lroundf(sc.grams));
        set_weight_text(buf, kFg);
    } else {
        set_weight_text(tr(i18n::kPlaceOnScale), kDim);
    }
}

// For g_card_capture_seq: a weight saved for this spool in the last two minutes is still shown on a card that is
// opened again, with "Change". The tag is often lost and found again for a moment when a spool is lifted off.
constexpr uint32_t kWeightShownMs = 120000;
uint32_t g_saved_ms = 0;   // when the last weight came, 0 = none yet

uint32_t weight_shown_from(uint32_t spool)
{
    const bool recent = g_saved_ms != 0 && lv_tick_get() - g_saved_ms < kWeightShownMs;
    return state::read([&](const state::Common &s) {
        const bool fresh = recent || s.scale.capture_seq != g_seen_capture_seq;   // saved, but not drawn yet
        const bool show = fresh && s.scale.can_undo && s.scale.last_spool == spool;
        return s.scale.capture_seq - (show ? 1 : 0);
    });
}

// Small caption above a value; several of them next to each other share the width.
void metric(lv_obj_t *row, const char *caption, const char *value, uint32_t color = kFg)
{
    lv_obj_t *m = plain(row);
    lv_obj_set_height(m, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(m, 1);
    lv_obj_set_flex_flow(m, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_event_bubble(m, true);
    label(m, caption, &sw_font_14, kDim);
    label(m, value, &sw_font_20, color);
}

void metric_g(lv_obj_t *row, i18n::Key caption, int32_t grams, uint32_t color = kFg, bool sign = false)
{
    char buf[24];
    snprintf(buf, sizeof(buf), sign ? "%+ld g" : "%ld g", static_cast<long>(grams));
    metric(row, tr(caption), buf, color);
}

lv_obj_t *metric_row(lv_obj_t *c)
{
    lv_obj_t *row = plain(c);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 12, 0);
    lv_obj_set_style_pad_top(row, 4, 0);
    lv_obj_set_event_bubble(row, true);
    return row;
}

// The tag card made room for a question or the result: back to it afterwards while the tag is still there.
bool g_back_to_tag = false;

void leave_weighing()
{
    const uint32_t spool = g_card_spool;
    const bool back = g_back_to_tag;
    g_back_to_tag = false;
    close_card();
    static state::Nfc &n = keep<state::Nfc>();   // not on the stack of the LVGL task
    n = state::read([](const state::Common &s) { return s.nfc; });
    if (!back || !n.present) return;
    bool same = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *p = inv.find_by_tag(n.uid);
        same = p != nullptr && p->id == spool;
    });
    if (!same) return;
    show_tag_card(n);
    g_tag_close_ms = 0;
}

void on_weighed_done(lv_event_t *) { leave_weighing(); }

void show_weighed_card(const state::Scale &sc, bool failed = false);

void on_weigh_undo(lv_event_t *)
{
    const bool ok = scale::undo();
    show_weighed_card(state::read([](const state::Common &s) { return s.scale; }), !ok);
}

void on_weigh_bag(lv_event_t *)
{
    // Success shows up as a new weight (handle_scale).
    if (!scale::in_bag()) show_weighed_card(state::read([](const state::Common &s) { return s.scale; }), true);
}

// The user's other spools of this brand that lack the empty weight this one has now.
int others_lacking(const core::Spool &sp)
{
    size_t n = 0;
    inv::read([&](const core::Inventory &inv) { n = core::empty::lacking(inv, sp).size(); });
    return static_cast<int>(n);
}

// wide: the button has the whole width of the card and nothing above it that explains it.
const char *fill_text(int n, bool wide)
{
    EXT_RAM_BSS_ATTR static char buf[64];
    if (n == 1 && !wide) return tr(i18n::kFillOther);
    snprintf(buf, sizeof(buf), tr(wide ? i18n::kFillWide : i18n::kFillOthers), n);
    return buf;
}

void on_fill_others(lv_event_t *)
{
    const int n = inv::fill_empty(g_card_spool);
    const bool back = g_back_to_tag;
    const uint32_t spool = g_card_spool;
    lv_obj_t *card = open_card(CardKind::Weighed, n > 0 ? kOk : kWarn);
    g_card_spool = spool;
    g_back_to_tag = back;
    char buf[96];
    snprintf(buf, sizeof(buf), tr(i18n::kFillDone), n);
    wrapped(card_body(card), buf, &sw_font_20, n > 0 ? kOk : kWarn);
    const Action acts[] = {{tr(i18n::kDone), on_weighed_done, kAccent}};
    card_buttons(card, acts, 1);
    g_weighed_close_ms = lv_tick_get() + 6000;
}

// Last weight saved: what it was before, undo, bag. Opens by itself if no card of this spool is open.
void show_weighed_card(const state::Scale &sc, bool failed)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    if (!find_spool(sc.last_spool, sp)) return;
    if (g_card_kind != CardKind::WeighAsk && g_card_kind != CardKind::Weighed && g_card_kind != CardKind::FirstWeigh) g_back_to_tag = g_card_kind == CardKind::Tag;
    lv_obj_t *card = open_card(CardKind::Weighed, failed ? kWarn : kOk);
    lv_obj_t *c = card_body(card);
    g_card_spool = sp.id;
    const bool missing = !failed && !sc.undone && sp.empty_g == core::kUnknown && sp.gross_g != core::kUnknown;
    if (missing) spool_head_compact(c, sp);   // makes room for the hint
    else spool_lines(c, sp);
    if (failed || sc.undone) {
        wrapped(c, tr(failed ? i18n::kWeighUndoLate : i18n::kWeighUndone), &sw_font_20, failed ? kWarn : kOk);
    } else {
        lv_obj_t *row = metric_row(c);
        metric_g(row, i18n::kWeighGross, sc.last_g, kOk);
        if (sc.last_empty > 0) {
            metric_g(row, i18n::kWeighEmpty, sc.last_empty);
        } else if (sc.last_before >= 0 && sc.last_rest >= 0) {
            metric_g(row, i18n::kWeighBefore, sc.last_before);
            metric_g(row, i18n::kWeighDiff, sc.last_rest - sc.last_before, kFg, true);
        }
        if (missing) wrapped(c, tr(i18n::kEmptyMissing), &sw_font_14, kDim);
    }
    Action acts[3];
    int k = 0;
    const bool can = sc.can_undo && !failed;
    const int others = !failed && !sc.undone && sc.last_empty > 0 ? others_lacking(sp) : 0;
    const bool bag = can && others == 0 && !sc.last_bag && sc.bag_g > 0 && sc.last_g > sc.bag_g;
    if (others > 0) acts[k++] = {fill_text(others, can), on_fill_others, kAccent};   // three buttons with "Undo"
    if (bag) acts[k++] = {tr(i18n::kDone), on_weighed_done, kAccent};   // three buttons: the first one is the wide one
    if (can) acts[k++] = {tr(i18n::kWeighUndo), on_weigh_undo};
    if (bag) acts[k++] = {tr(i18n::kWeighBag), on_weigh_bag};
    if (!bag) acts[k++] = {tr(i18n::kDone), on_weighed_done, others > 0 ? kLine : kAccent};
    card_buttons(card, acts, k);
    g_weighed_close_ms = lv_tick_get() + (others > 0 || missing ? 30000 : 15000);
}

// --- Weighed without an empty weight: is the spool new or opened? The weight itself is already saved.

constexpr uint32_t kFirstMs = 60000;
uint32_t g_first_close_ms = 0;
bool g_first_asked = false;   // question about the spool on the scale: the one about its place comes afterwards

bool first_open(const state::Scale &sc) { return sc.first_full > 0 || sc.first_usual > 0; }

void on_first(lv_event_t *e)
{
    const auto a = static_cast<scale::First>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    scale::first(a);   // refused: the spool was changed in the browser, the card shows what holds now
    show_weighed_card(state::read([](const state::Common &s) { return s.scale; }));
}

void show_first_card(const state::Scale &sc)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    if (!find_spool(sc.last_spool, sp)) return;
    if (g_card_kind != CardKind::WeighAsk && g_card_kind != CardKind::Weighed && g_card_kind != CardKind::FirstWeigh) g_back_to_tag = g_card_kind == CardKind::Tag;
    const bool full = sc.first_full > 0, usual = sc.first_usual > 0;
    lv_obj_t *card = open_card(CardKind::FirstWeigh, kAccent);
    lv_obj_t *c = card_body(card);
    g_card_spool = sp.id;
    wrapped(c, tr(full ? i18n::kFirstAsk : i18n::kFirstTake), &sw_font_20, kAccent);
    spool_head_compact(c, sp);
    lv_obj_t *row = metric_row(c);
    metric_g(row, i18n::kWeighGross, sc.last_g, kOk);
    if (full) metric_g(row, i18n::kFirstIfNew, sc.first_full);
    if (usual) metric_g(row, sc.first_est ? i18n::kFirstUsualEst : i18n::kFirstUsual, sc.first_usual);
    wrapped(c, tr(i18n::kFirstHint), &sw_font_14, kDim);
    const auto act = [](i18n::Key k, scale::First a, uint32_t color = kLine) {
        return Action{tr(k), on_first, color, reinterpret_cast<void *>(static_cast<uintptr_t>(a))};
    };
    Action acts[3];
    int k = 0;
    if (full) acts[k++] = act(i18n::kFirstFull, scale::First::Full, kAccent);
    if (usual) acts[k++] = act(full ? i18n::kFirstOpened : i18n::kUseTagData, scale::First::Usual, full ? kLine : kAccent);
    acts[k++] = act(full && !usual ? i18n::kFirstOpened : i18n::kBambuLater, scale::First::Later);
    card_buttons(card, acts, k);
    g_first_asked = true;
    g_first_close_ms = lv_tick_get() + kFirstMs;
}

void on_weigh_change(lv_event_t *) { show_weighed_card(state::read([](const state::Common &s) { return s.scale; })); }

// --- A weight that does not fit the spool: ask before anything is saved

uint32_t g_seen_ask_seq = 0;
void open_which_card();

void on_ask_save(lv_event_t *) { scale::answer(scale::Answer::Save); }   // the result shows up as a new weight
void on_ask_bag(lv_event_t *) { scale::answer(scale::Answer::Bag); }

void on_ask_drop(lv_event_t *)
{
    scale::answer(scale::Answer::Drop);
    leave_weighing();
}

void on_ask_other(lv_event_t *)
{
    scale::answer(scale::Answer::Other);
    open_which_card();
}

void show_ask_card(const state::Scale &sc)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    if (!find_spool(sc.ask_spool, sp)) return;
    if (g_card_kind != CardKind::WeighAsk) g_back_to_tag = g_card_kind == CardKind::Tag;
    const bool light = sc.ask == static_cast<uint8_t>(core::weigh::Doubt::Light);
    lv_obj_t *card = open_card(CardKind::WeighAsk, kWarn);
    lv_obj_t *c = card_body(card);
    g_card_spool = sp.id;
    char buf[64];
    if (light) {
        strlcpy(buf, tr(i18n::kAskLight), sizeof(buf));
    } else {
        snprintf(buf, sizeof(buf), tr(i18n::kAskHeavy), static_cast<long>(sc.ask_g - sc.ask_expected));
    }
    wrapped(c, buf, &sw_font_20, kWarn);
    spool_head_compact(c, sp);
    lv_obj_t *row = metric_row(c);
    metric_g(row, i18n::kAskOnScale, sc.ask_g);
    if (sc.ask_expected >= 0) metric_g(row, i18n::kAskExpected, sc.ask_expected);
    wrapped(c, tr(light ? i18n::kAskLightHint : i18n::kAskHeavyHint), &sw_font_14, kFg);
    const bool bag = !light && sc.bag_g > 0 && sc.ask_g > sc.bag_g;
    if (!light && sc.bag_g <= 0) wrapped(c, tr(i18n::kAskBagHint), &sw_font_14, kDim);
    Action acts[3];
    int k = 0;
    if (light) {
        acts[k++] = {tr(i18n::kAskDrop), on_ask_drop, kAccent};
    } else {
        if (bag) acts[k++] = {tr(i18n::kWeighBag), on_ask_bag, kAccent};
        acts[k++] = {tr(i18n::kAskOther), on_ask_other};
    }
    acts[k++] = {tr(i18n::kAskSave), on_ask_save};
    card_buttons(card, acts, k);
}

// --- Weighing only: large display with tare (tap the footer), also without an empty spool picked by the user

core::weigh::Empty g_net;      // subtracted from the large display; g = 0: nothing
int32_t g_cal_ref_g = 0;       // reference weight that has just been calibrated with

void on_tare(lv_event_t *) { scale::tare(); }

// "Bambu Lab (1000 g)", or the name of a spool type.
void empty_name(const core::weigh::Empty &e, char *buf, size_t cap)
{
    if (e.label_g > 0) snprintf(buf, cap, "%s (%ld g)", e.name, static_cast<long>(e.label_g));
    else strlcpy(buf, e.name, cap);
}

void refresh_big_weight(const state::Scale &sc)
{
    if (g_big_weight == nullptr) return;
    char buf[32];
    const char *state_text = "";
    if (!sc.connected) {
        snprintf(buf, sizeof(buf), "-");   // the large font only has ASCII
        state_text = tr(i18n::kScaleNotConnected);
    } else if (!sc.calibrated) {
        snprintf(buf, sizeof(buf), "%ld", static_cast<long>(sc.raw));
        state_text = tr(i18n::kScaleNotCalibrated);
    } else {
        snprintf(buf, sizeof(buf), "%ld g", lroundf(sc.grams));
        state_text = sc.stable ? "" : "~";
    }
    if (strcmp(lv_label_get_text(g_big_weight), buf) != 0) lv_label_set_text(g_big_weight, buf);
    if (strcmp(lv_label_get_text(g_big_state), state_text) != 0) lv_label_set_text(g_big_state, state_text);
    if (g_card_kind == CardKind::CalCheck) {   // green while it shows the reference weight
        const bool fits = sc.stable && std::fabs(sc.grams - g_cal_ref_g) <= std::max(2.0f, g_cal_ref_g * 0.005f);
        lv_obj_set_style_text_color(g_big_weight, lv_color_hex(fits ? kOk : kFg), 0);
    }
    if (g_net_label == nullptr) return;
    if (sc.connected && sc.calibrated && sc.grams >= g_net.g) {
        snprintf(buf, sizeof(buf), tr(i18n::kNetFilament), std::lround(sc.grams) - static_cast<long>(g_net.g));
    } else {
        strlcpy(buf, "-", sizeof(buf));
    }
    if (strcmp(lv_label_get_text(g_net_label), buf) != 0) lv_label_set_text(g_net_label, buf);
}

// --- Calibration on the display: zero point, then the reference weight through a keypad.
// Runs in the LVGL task (internal stack), so it may write to the NVS.

void cal_message(const char *text, uint32_t color)
{
    if (g_cal_msg == nullptr) return;
    lv_label_set_text(g_cal_msg, text);
    lv_obj_set_style_text_color(g_cal_msg, lv_color_hex(color), 0);
}

void on_cal_zero(lv_event_t *)
{
    if (scale::cal_zero()) {
        cal_message(tr(i18n::kCalZeroDone), kOk);
    } else {
        cal_message(tr(i18n::kScaleNotConnected), kBad);
    }
}

void open_cal_check();

void on_cal_ref(lv_event_t *)
{
    if (g_cal_ta == nullptr) return;
    const float grams = strtof(lv_textarea_get_text(g_cal_ta), nullptr);
    const char *err = scale::cal_ref(grams);
    if (err == nullptr) {
        g_cal_ref_g = static_cast<int32_t>(grams);
        open_cal_check();
        return;
    }
    i18n::Key k = i18n::kCalImplausible;
    if (strcmp(err, "no_zero") == 0) {
        k = i18n::kCalNoZero;
    } else if (strcmp(err, "no_signal") == 0) {
        k = i18n::kScaleNotConnected;
    } else if (strcmp(err, "storage") == 0) {
        k = i18n::kCalStorage;
    }
    cal_message(tr(k), kBad);
}

void on_cal_back(lv_event_t *) { open_weight_card(nullptr); }

void big_weight(lv_obj_t *c)
{
    g_big_weight = label(c, "", &sw_digits_48);
    lv_obj_set_width(g_big_weight, lv_pct(100));
    lv_obj_set_style_text_align(g_big_weight, LV_TEXT_ALIGN_CENTER, 0);
    g_big_state = label(c, "", &sw_font_14, kDim);
    lv_obj_set_width(g_big_state, lv_pct(100));
    lv_obj_set_style_text_align(g_big_state, LV_TEXT_ALIGN_CENTER, 0);
}

lv_obj_t *wrapped(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = label(parent, text, font, color);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    return l;
}

// Input field and keypad (calibration, spool by number).
lv_obj_t *number_field(lv_obj_t *parent, int max_len)
{
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_accepted_chars(ta, "0123456789");
    lv_textarea_set_max_length(ta, max_len);
    lv_obj_set_width(ta, 120);
    lv_obj_set_style_text_font(ta, &sw_font_20, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(kFg), 0);
    lv_obj_set_style_bg_color(ta, lv_color_hex(kBg), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(kLine), 0);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);   // cursor visible
    return ta;
}

void number_pad(lv_obj_t *parent, lv_obj_t *ta, lv_event_cb_t on_ok)
{
    static const char *const kMap[] = {"1", "2", "3", "\n", "4", "5", "6", "\n", "7", "8", "9", "\n",
                                       LV_SYMBOL_BACKSPACE, "0", LV_SYMBOL_OK, ""};
    constexpr auto W = static_cast<lv_buttonmatrix_ctrl_t>(1);   // button width 1
    static const lv_buttonmatrix_ctrl_t kCtrl[] = {W, W, W, W, W, W, W, W, W, W, W, W};

    lv_obj_t *kb = lv_keyboard_create(parent);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, kMap, kCtrl);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_set_size(kb, 190, 196);
    lv_obj_set_style_bg_color(kb, lv_color_hex(kCard), 0);
    lv_obj_set_style_border_width(kb, 0, 0);
    lv_obj_set_style_pad_all(kb, 0, 0);
    lv_obj_set_style_pad_gap(kb, 6, 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(kLine), LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(kFg), LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, &sw_font_20, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(kAccent), static_cast<uint32_t>(LV_PART_ITEMS) | static_cast<uint32_t>(LV_STATE_PRESSED));
    lv_obj_add_event_cb(kb, on_ok, LV_EVENT_READY, nullptr);
}

void open_calibrate_card(lv_event_t *)
{
    lv_obj_t *c = open_card(CardKind::Calibrate, kAccent);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(c, 16, 0);

    lv_obj_t *left = plain(c);
    lv_obj_set_size(left, 200, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 6, 0);
    label(left, tr(i18n::kCalibrate), &sw_font_20);
    wrapped(left, tr(i18n::kCalStep1), &sw_font_14, kDim);
    button(left, tr(i18n::kCalZero), on_cal_zero, kLine);
    wrapped(left, tr(i18n::kCalStep2), &sw_font_14, kDim);
    lv_obj_t *row = plain(left);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 8, 0);
    g_cal_ta = number_field(row, 5);
    label(row, "g", &sw_font_20);
    g_cal_msg = wrapped(left, "", &sw_font_14, kDim);

    lv_obj_t *right = plain(c);
    lv_obj_set_size(right, 190, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 8, 0);
    number_pad(right, g_cal_ta, on_cal_ref);
    button(right, tr(i18n::kBack), on_cal_back, kLine);
    close_x(c);
}

// Third step: does the calibrated scale show what it should?
void open_cal_check()
{
    lv_obj_t *card = open_card(CardKind::CalCheck, kAccent);
    lv_obj_t *c = card_body(card);
    label(c, tr(i18n::kCalCheck), &sw_font_20);
    big_weight(c);
    char buf[160];
    snprintf(buf, sizeof(buf), tr(i18n::kCalCheckHint), static_cast<long>(g_cal_ref_g));
    wrapped(c, buf, &sw_font_14, kFg);
    const Action acts[] = {{tr(i18n::kCalAgain), open_calibrate_card}, {tr(i18n::kCalFits), on_close_button, kAccent}};
    card_buttons(card, acts, 2);
    refresh_big_weight(state::read([](const state::Common &s) { return s.scale; }));
}

// --- Spool by its number: for spools without a tag

lv_obj_t *g_num_ta = nullptr;
lv_obj_t *g_num_msg = nullptr;
bool g_num_weigh = false;   // asked for the spool on the scale

void on_number_ok(lv_event_t *)
{
    const auto id = static_cast<uint32_t>(strtoul(lv_textarea_get_text(g_num_ta), nullptr, 10));
    static core::Spool &sp = keep<core::Spool>();
    if (id == 0 || !find_spool(id, sp)) {
        char buf[64];
        snprintf(buf, sizeof(buf), tr(i18n::kNoSuchSpool), static_cast<unsigned>(id));
        lv_label_set_text(g_num_msg, buf);
        lv_textarea_set_text(g_num_ta, "");
        return;
    }
    if (g_num_weigh) {
        if (sp.stock()) {   // cannot be weighed as long as it is a stock
            lv_label_set_text(g_num_msg, tr(i18n::kStockHint));
            return;
        }
        close_card();
        scale::weigh_now(id);   // the result shows up as a new weight or question
        return;
    }
    light_if_stored(id);
    show_spool_card(id);
}

void number_card(i18n::Key title, i18n::Key hint)
{
    lv_obj_t *c = open_card(CardKind::Number, kAccent);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(c, 16, 0);
    lv_obj_t *left = plain(c);
    lv_obj_set_size(left, 200, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 10, 0);
    label(left, tr(title), &sw_font_20);
    wrapped(left, tr(hint), &sw_font_14, kDim);
    g_num_ta = number_field(left, 6);
    g_num_msg = wrapped(left, "", &sw_font_14, kBad);
    lv_obj_t *right = plain(c);
    lv_obj_set_size(right, 190, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 8, 0);
    number_pad(right, g_num_ta, on_number_ok);
    button(right, tr(i18n::kClose), on_close_button, kLine);
    close_x(c);
}

void open_number_card(lv_event_t *)
{
    g_num_weigh = false;
    number_card(i18n::kNumberTitle, i18n::kNumberHint);
}

void open_which_card()
{
    g_num_weigh = true;
    number_card(i18n::kWhichTitle, i18n::kWhichHint);
}

// --- Card of a spool opened by its number

void on_tag_view(lv_event_t *);
void on_erase_confirmed(lv_event_t *e)
{
    on_tag_view(e);   // the result shows up there
    if (g_card_kind != CardKind::TagView) return;
    g_write_seq = state::read([](const state::Common &s) { return s.nfc.write_seq; });
    g_write_kind = WriteKind::Erase;
    show_write_result(nfc::request_erase(g_card_uid), false);
}

void on_erase_tag(lv_event_t *)
{
    char uid[24], buf[64];
    strlcpy(uid, g_card_uid, sizeof(uid));
    const uint32_t id = g_card_spool;
    lv_obj_t *card = open_card(CardKind::EraseAsk, kWarn);
    lv_obj_t *c = card_body(card);
    strlcpy(g_card_uid, uid, sizeof(g_card_uid));
    g_card_spool = id;
    label(c, tr(i18n::kEraseAsk), &sw_font_20, kWarn);
    label(c, uid, &sw_font_14, kDim);
    wrapped(c, tr(i18n::kEraseMeans), &sw_font_14, kFg);
    if (id != 0) {
        snprintf(buf, sizeof(buf), tr(i18n::kEraseUnlinks), static_cast<unsigned>(id));
        wrapped(c, buf, &sw_font_14, kFg);
    }
    const Action acts[] = {{tr(i18n::kEraseYes), on_erase_confirmed, kBad}, {tr(i18n::kBack), on_tag_view}};
    card_buttons(card, acts, 2);
}

// If the empty spool is on the scale, its weight becomes its empty weight on confirmation.
void refresh_empty(const state::Scale &sc)
{
    if (g_empty_label == nullptr) return;
    if (!sc.connected || !sc.calibrated) {
        g_empty_g = 0;
        lv_obj_set_hidden(g_empty_label, true);
        return;
    }
    if (sc.stable) {
        int32_t label_g = core::kUnknown;
        inv::read([&](const core::Inventory &i) {
            if (const core::Spool *s = i.find(g_card_spool)) label_g = s->label_g;
        });
        const int32_t g = core::empty::from_empty(label_g, sc.grams);
        g_empty_g = g == core::kUnknown ? 0 : g;
    }
    char buf[96];
    if (g_empty_g > 0) snprintf(buf, sizeof(buf), tr(i18n::kEmptyOnScale), static_cast<long>(g_empty_g));
    else strlcpy(buf, tr(i18n::kEmptyPut), sizeof(buf));
    if (strcmp(lv_label_get_text(g_empty_label), buf) != 0) lv_label_set_text(g_empty_label, buf);
    lv_obj_set_style_text_color(g_empty_label, lv_color_hex(g_empty_g > 0 ? kOk : kDim), 0);
    lv_obj_set_hidden(g_empty_label, false);
}

void on_empty_confirmed(lv_event_t *)
{
    const uint32_t id = g_card_spool;
    const int32_t empty_g = g_empty_g > 0 ? g_empty_g : core::kUnknown;
    uint16_t slot;
    if (ams::slot_of(id, &slot)) ams::assign(slot, 0);
    staging::forget(id);
    const core::Result r = inv::mark_empty(id, empty_g);
    g_shown_sig = UINT32_MAX;
    if (r != core::Result::Ok) {
        show_store_error(tr(i18n::kSaveFailed));
        return;
    }
    events::add(events::Kind::Empty, {.spool = id});
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    const int others = empty_g > 0 && find_spool(id, sp) ? others_lacking(sp) : 0;
    lv_obj_t *card = open_card(CardKind::Stored, kOk);
    lv_obj_t *c = card_body(card);
    g_card_spool = id;
    char buf[96];
    snprintf(buf, sizeof(buf), tr(i18n::kEmptyDone), static_cast<unsigned>(id));
    wrapped(c, buf, &sw_font_20, kOk);
    wrapped(c, tr(i18n::kEmptyDoneHint), &sw_font_14, kDim);
    if (others > 0) {   // now their empty weight is known too
        snprintf(buf, sizeof(buf), tr(i18n::kFillHint), others);
        wrapped(c, buf, &sw_font_14, kFg);
        const Action acts[] = {{fill_text(others, false), on_fill_others, kAccent}, {tr(i18n::kClose), on_close_button}};
        card_buttons(card, acts, 2);
    } else {
        close_x(card);
    }
    g_stored_close_ms = lv_tick_get() + (others > 0 ? 30000 : 6000);
}

void show_staged_card(uint32_t spool, uint16_t slot);
uint16_t g_staged_slot = kNoSlot;   // slot named on the card of the spool just taken out

// Back to the card on which the question or the choice was opened. If another tag was scanned meanwhile, the
// spool on this card counts again, for the scale and for the AMS.
void on_back_to_origin(lv_event_t *)
{
    const uint32_t id = g_card_spool;
    switch (g_origin) {
    case CardKind::Tag: {
        static state::Nfc &n = keep<state::Nfc>();   // not on the stack of the LVGL task
        n = state::read([](const state::Common &s) { return s.nfc; });
        g_tag_close_ms = 0;
        if (strcmp(n.uid, shown_tag().uid) == 0) {
            show_tag_card(n);   // perhaps written meanwhile
            break;
        }
        show_tag_card(shown_tag());
        staging::scanned(g_card_uid);
        scale::set_target(id);
        break;
    }
    case CardKind::Staged:
        if (staging::info().spool == id) show_staged_card(id, g_staged_slot);
        else show_spool_card(id);
        break;
    case CardKind::Spool: show_spool_card(id); break;
    case CardKind::LocPicker:   // the question that came by itself
        open_loc_picker(id);
        g_loc_close_ms = lv_tick_get() + kPlaceAskMs;
        break;
    default: close_card(); break;
    }
}

void on_empty(lv_event_t *)
{
    const uint32_t id = g_card_spool;
    const CardKind from = g_card_kind;
    static core::Spool &sp = keep<core::Spool>();
    if (!find_spool(id, sp)) return;
    lv_obj_t *card = open_card(CardKind::Spool, kWarn);
    lv_obj_t *c = card_body(card);
    g_card_spool = id;
    g_origin = from;
    label(c, tr(i18n::kEmptyAsk), &sw_font_20, kWarn);
    spool_lines(c, sp);
    wrapped(c, tr(i18n::kEmptyMeans), &sw_font_14, kFg);
    g_empty_label = wrapped(c, "", &sw_font_14, kDim);
    refresh_empty(state::read([](const state::Common &s) { return s.scale; }));
    const Action acts[] = {{tr(i18n::kEmptyYes), on_empty_confirmed, kBad}, {tr(i18n::kBack), on_back_to_origin}};
    card_buttons(card, acts, 2);
}

// Marked as used up by mistake, or refilled: from now on it is a spool like any other, still in the user's hand.
void on_reuse(lv_event_t *)
{
    const uint32_t id = g_card_spool;
    if (inv::reuse(id) != core::Result::Ok) {
        show_store_error(tr(i18n::kSaveFailed));
        return;
    }
    ESP_LOGI(TAG, "Spool %u in use again", static_cast<unsigned>(id));
    if (g_card_kind == CardKind::Spool) {   // opened by its number
        g_shown_sig = UINT32_MAX;
        show_spool_card(id);
        return;
    }
    staging::scanned(g_card_uid);
    scale::set_target_here(id);
    g_shown_sig = UINT32_MAX;
    static state::Nfc &n = keep<state::Nfc>();   // not on the stack of the LVGL task
    n = state::read([](const state::Common &s) { return s.nfc; });
    g_tag_close_ms = 0;
    show_tag_card(n);
}

// --- What is on the tag on the reader, and does it fit the spool?

const char *format_text(core::ndef::Format f)
{
    using F = core::ndef::Format;
    switch (f) {
    case F::Spulwart: return "Spulwart";
    case F::OpenSpool: return "OpenSpool";
    case F::OpenPrintTag: return "OpenPrintTag";
    case F::Bambu: return "Bambu Lab";
    case F::Blank: return tr(i18n::kFmtBlank);
    case F::Url: return tr(i18n::kFmtUrl);
    case F::Other: return tr(i18n::kFmtOther);
    case F::NoKey:
    case F::Locked:
    case F::Unread: break;
    }
    return tr(i18n::kFmtLocked);
}

void on_view_back(lv_event_t *)
{
    static state::Nfc &n = keep<state::Nfc>();   // not on the stack of the LVGL task
    n = state::read([](const state::Common &s) { return s.nfc; });
    if (strcmp(n.uid, g_card_uid) == 0) {
        g_tag_close_ms = 0;
        show_tag_card(n);
    } else {
        close_card();
    }
}

void show_tag_view(const state::Nfc &n)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    const core::ndef::TagData &d = n.tag;
    bool known = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *p = inv.find_by_tag(n.uid);
        if (p == nullptr) return;
        sp = *p;
        known = true;
    });
    using core::ndef::Format;
    const bool data = d.format == Format::Spulwart || d.format == Format::OpenSpool || d.format == Format::OpenPrintTag || d.format == Format::Bambu;
    const bool other = known && data && d.spool_id != 0 && d.spool_id != sp.id;
    const uint8_t diff = known && data ? core::ndef::differences(d, sp) : 0;
    lv_obj_t *card = open_card(CardKind::TagView, other || diff != 0 ? kWarn : kAccent);
    lv_obj_t *c = card_body(card);
    g_card_spool = known ? sp.id : 0;
    strlcpy(g_card_uid, n.uid, sizeof(g_card_uid));
    label(c, tr(i18n::kTagOnReader), &sw_font_20);
    lv_obj_t *row = metric_row(c);
    metric(row, tr(i18n::kTagChip), n.kind);
    metric(row, tr(i18n::kTagHolds), format_text(d.format));
    label(c, n.uid, &sw_font_14, kDim);
    tag_content_line(c, d);
    if (other) {
        char buf[64];
        snprintf(buf, sizeof(buf), tr(i18n::kTagOther), static_cast<unsigned>(d.spool_id));
        wrapped(c, buf, &sw_font_14, kWarn);
    } else if (diff != 0) {
        char list[96] = "", buf[160];
        const struct { uint8_t bit; i18n::Key name; } names[] = {
            {core::ndef::kDiffMaterial, i18n::kDifMaterial}, {core::ndef::kDiffType, i18n::kDifType}, {core::ndef::kDiffBrand, i18n::kDifBrand},
            {core::ndef::kDiffColor, i18n::kDifColor}, {core::ndef::kDiffTemp, i18n::kDifTemp}, {core::ndef::kDiffWeight, i18n::kDifWeight}};
        for (const auto &x : names) {
            if ((diff & x.bit) == 0) continue;
            if (list[0] != '\0') strlcat(list, ", ", sizeof(list));
            strlcat(list, tr(x.name), sizeof(list));
        }
        snprintf(buf, sizeof(buf), tr(i18n::kTagDiffers), static_cast<unsigned>(sp.id), list);
        wrapped(c, buf, &sw_font_14, kWarn);
    } else if (known && data) {
        char buf[64];
        snprintf(buf, sizeof(buf), tr(i18n::kTagSame), static_cast<unsigned>(sp.id));
        wrapped(c, buf, &sw_font_14, kOk);
    }
    g_write_label = wrapped(c, "", &sw_font_14, kDim);
    lv_obj_set_hidden(g_write_label, true);
    g_write_seq = n.write_seq;
    Action acts[3];
    int k = 0;
    if (known && n.writable) acts[k++] = {tr(i18n::kWriteTag), on_write_tag, other || diff != 0 || !data ? kAccent : kLine};
    if (n.writable) acts[k++] = {tr(i18n::kEraseTag), on_erase_tag};
    acts[k++] = {tr(i18n::kBack), on_view_back};
    card_buttons(card, acts, k);
}

void on_tag_view(lv_event_t *)
{
    static state::Nfc &n = keep<state::Nfc>();   // not on the stack of the LVGL task
    n = state::read([](const state::Common &s) { return s.nfc; });
    if (n.present || strcmp(n.uid, g_card_uid) == 0) show_tag_view(n);
}

void show_spool_card(uint32_t id)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    if (!find_spool(id, sp)) return;
    lv_obj_t *card = open_card(CardKind::Spool, kAccent);
    lv_obj_t *c = card_body(card);
    g_card_spool = id;
    spool_lines(c, sp);
    char buf[64];
    uint16_t slot;
    if (ams::slot_of(id, &slot)) {
        char name[16];
        ams::slot_name(slot, name, sizeof(name));
        snprintf(buf, sizeof(buf), tr(i18n::kInSlot), name);
        label(c, buf, &sw_font_14, kAccent);
    }
    if (sp.stock()) {
        snprintf(buf, sizeof(buf), tr(i18n::kStockN), static_cast<unsigned>(sp.count));
        label(c, buf, &sw_font_20, kAccent);
        wrapped(c, tr(i18n::kStockHint), &sw_font_14, kDim);
    }
    if (sp.archived) label(c, tr(i18n::kIsEmpty), &sw_font_14, kWarn);
    label_note(c);
    Action acts[4];
    int k = 0;
    const bool usable = !sp.stock() && !sp.archived;
    const bool put_away = ams::slot_of(id, &slot) || (sp.location[0] != '\0' && !sp.out);
    if (sp.archived) acts[k++] = {tr(i18n::kReuse), on_reuse, kAccent};
    else acts[k++] = {tr(i18n::kStore), on_store_button, put_away ? kLine : kAccent};
    if (usable) acts[k++] = {tr(i18n::kPutInAms), on_put_in_ams};
    if (usable) acts[k++] = {tr(i18n::kSpoolEmpty), on_empty};
    acts[k++] = {tr(i18n::kClose), on_close_button};
    card_buttons(card, acts, k);
    if (!sp.archived) print_icon(card);
}

// Empty spools to choose from; the names in the buttons live as long as the card.
constexpr size_t kEmptyMax = 7;   // with "Back" four rows
std::vector<core::weigh::Empty> g_empties;
void show_weight_card();

void on_empty_pick(lv_event_t *e)
{
    const auto i = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
    if (i < g_empties.size()) g_net = g_empties[i];
    show_weight_card();
}

void open_empty_pick(lv_event_t *)
{
    g_empties = spooltypes::list(kEmptyMax);
    lv_obj_t *card = open_card(CardKind::EmptyPick, kAccent);
    lv_obj_t *c = card_body(card);
    label(c, tr(i18n::kNetTitle), &sw_font_20);
    if (g_empties.empty()) wrapped(c, tr(i18n::kNetNone), &sw_font_14, kDim);
    EXT_RAM_BSS_ATTR static char text[kEmptyMax][80];
    Action acts[kEmptyMax + 1];
    int k = 0;
    for (size_t i = 0; i < g_empties.size(); i++) {
        char name[64];
        empty_name(g_empties[i], name, sizeof(name));
        snprintf(text[i], sizeof(text[i]), "%s: %ld g", name, static_cast<long>(g_empties[i].g));
        acts[k++] = {text[i], on_empty_pick, kLine, reinterpret_cast<void *>(i)};
    }
    acts[k++] = {tr(i18n::kBack), [](lv_event_t *) { show_weight_card(); }, k % 2 == 0 && k > 0 ? kLine : kAccent};
    card_buttons(card, acts, k);
}

void show_weight_card()
{
    lv_obj_t *card = open_card(CardKind::Weight, kAccent);
    lv_obj_t *c = card_body(card);
    label(c, tr(i18n::kScale), &sw_font_20, kDim);
    big_weight(c);
    if (g_net.g > 0) {
        g_net_label = label(c, "", &sw_font_28, kOk);
        lv_obj_set_width(g_net_label, lv_pct(100));
        lv_obj_set_style_text_align(g_net_label, LV_TEXT_ALIGN_CENTER, 0);
        char name[64], buf[128];
        empty_name(g_net, name, sizeof(name));
        snprintf(buf, sizeof(buf), tr(i18n::kNetWithout), name, static_cast<long>(g_net.g));
        lv_obj_set_style_text_align(wrapped(c, buf, &sw_font_14, kDim), LV_TEXT_ALIGN_CENTER, 0);
    }
    const Action acts[] = {{tr(i18n::kTare), on_tare, kAccent},
                           {tr(i18n::kNetPick), open_empty_pick},
                           {tr(i18n::kCalibrateShort), open_calibrate_card},
                           {tr(i18n::kClose), on_close_button}};
    card_buttons(card, acts, 4);
    refresh_big_weight(state::read([](const state::Common &s) { return s.scale; }));
}

// --- The running print needs more than is left on a spool

void on_short_slot(lv_event_t *) { reopen_slot_card(g_card_slot); }

void open_short_card(lv_event_t *)
{
    static core::enough::Short all[core::enough::kMax];
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    int n = 0;
    state::read_printer(g_shown_printer, [&](const state::Printer &p) {
        n = p.short_count;
        memcpy(all, p.shorts, sizeof(all));
    });
    if (n == 0) return;
    const core::enough::Short &s = all[0];
    lv_obj_t *card = open_card(CardKind::Short, s.refill_helps() ? kAccent : kWarn);
    lv_obj_t *c = card_body(card);
    g_card_slot = s.slot;
    char buf[72];
    short_text(s, buf, sizeof(buf));
    wrapped(c, buf, &sw_font_20, kFg);
    if (find_spool(s.spool, sp)) spool_head_compact(c, sp);
    lv_obj_t *row = metric_row(c);
    snprintf(buf, sizeof(buf), "%ld g", static_cast<long>(s.missing_g));
    metric(row, tr(i18n::kShortMissing), buf, s.refill_helps() ? kFg : kWarn);
    snprintf(buf, sizeof(buf), "%ld g", static_cast<long>(s.reserve_g));
    metric(row, tr(i18n::kShortReserve), buf);
    wrapped(c, tr(s.refill_helps() ? i18n::kShortHintRefill : i18n::kShortHint), &sw_font_14, kDim);
    for (int i = 1; i < n; ++i) {   // the others in one line each
        short_text(all[i], buf, sizeof(buf));
        wrapped(c, buf, &sw_font_14, all[i].refill_helps() ? kDim : kWarn);
    }
    const Action acts[] = {{tr(i18n::kShortSlot), on_short_slot, kAccent}, {tr(i18n::kClose), on_close_button}};
    card_buttons(card, acts, 2);
}

void open_weight_card(lv_event_t *)
{
    g_net = {};
    show_weight_card();
}

// --- What is wrong with the reader or the scale, and what helps

void on_scale_line(lv_event_t *)
{
    using core::health::Finding;
    const Finding f = state::read([](const state::Common &s) { return finding(s.nfc, s.scale); });
    if (f == Finding::None) {
        open_weight_card(nullptr);
        return;
    }
    const DiagTexts t = diag_texts(f);
    lv_obj_t *card = open_card(CardKind::Diag, kWarn);
    lv_obj_t *c = card_body(card);
    wrapped(c, tr(t.title), &sw_font_20, kWarn);
    wrapped(c, tr(t.fix), &sw_font_14, kFg);
    // The button that helps right away, otherwise the scale itself.
    Action help = {tr(i18n::kShowScale), open_weight_card, kAccent};
    if (f == Finding::ScaleUncalibrated) help = {tr(i18n::kCalibrateShort), open_calibrate_card, kAccent};
    if (f == Finding::ScaleOffZero) {
        help = {tr(i18n::kTare), [](lv_event_t *) { scale::tare(); open_weight_card(nullptr); }, kAccent};
    }
    const Action acts[] = {help, {tr(i18n::kClose), on_close_button}};
    card_buttons(card, acts, 2);
}

uint32_t g_lift_spool = 0;   // weighed and still on the scale
// Not shown yet, because the user is still busy with another card: a saved weight, a question about one.
bool g_result_waiting = false;
bool g_ask_waiting = false;

void handle_scale(const state::Scale &sc)
{
    if (g_card_kind == CardKind::Weight || g_card_kind == CardKind::CalCheck) refresh_big_weight(sc);
    if (sc.capture_seq != g_seen_capture_seq) {
        g_seen_capture_seq = sc.capture_seq;
        g_saved_ms = std::max<uint32_t>(lv_tick_get(), 1);
        g_lift_spool = sc.last_spool;
        wake_up();
        g_first_asked = false;
        g_result_waiting = true;
    }
    // The place question that came by itself may go; so may the second tag, but not for the next question.
    const bool busy = (choosing() && g_loc_close_ms == 0) || (g_card_kind == CardKind::SecondTag && first_open(sc));
    if (g_result_waiting && !busy) {
        g_result_waiting = false;
        const bool own_card = (g_card_kind == CardKind::Tag || g_card_kind == CardKind::Stored ||
                               g_card_kind == CardKind::Staged || g_card_kind == CardKind::SecondTag) &&
                              g_card_spool == sc.last_spool;
        if (first_open(sc)) {
            show_first_card(sc);
        } else if (g_card_kind == CardKind::Slot && ams::spool_in(g_card_slot) == sc.last_spool) {
            refresh_slot_card(true);   // card of the slot with this spool stays, with the new weight
        } else if (own_card) {
            g_card_capture_seq = sc.capture_seq - 1;   // opened after the weighing: show it there too
        } else {
            show_weighed_card(sc);
        }
    }
    if (sc.ask == 0) {
        g_ask_waiting = false;
        if (g_card_kind == CardKind::WeighAsk) leave_weighing();   // taken off, or answered in the browser
    } else {
        if (sc.ask_seq != g_seen_ask_seq) {
            g_seen_ask_seq = sc.ask_seq;
            wake_up();
            g_ask_waiting = true;
        }
        // Also when another card was on top of it and is gone now.
        if (!busy && (g_ask_waiting || (g_card_kind == CardKind::None && !g_asleep && lv_screen_active() == g_main))) {
            g_ask_waiting = false;
            show_ask_card(sc);
        }
    }
    if (g_card_kind == CardKind::Tag || g_card_kind == CardKind::Stored || g_card_kind == CardKind::Staged ||
        g_card_kind == CardKind::SecondTag) {
        refresh_weight(sc);
    }
    refresh_empty(sc);
    if (g_card_kind == CardKind::FirstWeigh) {
        if (!first_open(sc)) show_weighed_card(sc);   // answered in the browser
        else if (time_up(g_first_close_ms)) leave_weighing();
    }
    const bool answering = g_card_kind == CardKind::FirstWeigh || (g_first_asked && g_card_kind == CardKind::Weighed);
    if (!answering && g_lift_spool != 0 && sc.connected && sc.grams < 50) {   // weighed and lifted off again
        const uint32_t spool = g_lift_spool;
        g_lift_spool = 0;
        ask_place_of(spool);
    }
    if (g_card_kind == CardKind::LocPicker && g_loc_close_ms != 0 && time_up(g_loc_close_ms)) close_card();
    if (g_card_kind == CardKind::Weighed && time_up(g_weighed_close_ms)) leave_weighing();
}

// Found again while the user is busy with this very spool? Held in the hand or lifted off the scale, a tag
// is often lost and found again for a moment: that is nothing new and must not take the card away.
bool same_matter(const state::Nfc &n)
{
    if (g_card_kind == CardKind::Calibrate || g_card_kind == CardKind::CalCheck) return true;
    if (g_card_kind == CardKind::NewSpool || g_card_kind == CardKind::NewFromSlot ||
        (g_card_kind == CardKind::SpoolPick && g_pick_for != PickFor::Slot)) {
        return strcasecmp(n.uid, g_new_nfc.uid) == 0;
    }
    if (g_card_kind == CardKind::TagView || g_card_kind == CardKind::EraseAsk) return strcasecmp(n.uid, g_card_uid) == 0;
    if (g_card_kind == CardKind::SecondAsk && strcasecmp(n.uid, second_nfc().uid) == 0) return true;
    // Opened by its number: the tag is new there and brings the card with "Write tag".
    if (g_card_kind == CardKind::Spool && g_empty_label == nullptr) return false;
    if ((!choosing() && !only_by_button()) || g_card_spool == 0) return false;
    uint32_t spool = 0;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *s = inv.find_by_tag(n.uid)) spool = s->id;
    });
    return spool == g_card_spool;
}

// The user has opened a choice and another tag comes near the reader: the choice stays, only its title mentions
// the tag. Where that tag is an answer to the choice, it counts as one.
bool keep_choice(const state::Nfc &n)
{
    const bool list = g_card_kind == CardKind::SpoolPick, where = g_card_kind == CardKind::LocPicker;
    const bool open = g_card_kind == CardKind::NewSpool || g_card_kind == CardKind::NewFromSlot || list ||
                      (where && g_loc_close_ms == 0) || (g_card_kind == CardKind::Picker && g_origin != CardKind::None);
    if (!open) return false;
    uint32_t spool = 0;
    bool usable = false;
    char loc[32] = {};
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *s = inv.find_by_tag(n.uid)) {
            spool = s->id;
            usable = !s->archived;
        } else if (const core::Location *l = inv.find_location_by_tag(n.uid)) {
            strlcpy(loc, l->name, sizeof(loc));
        }
    });
    if (list && g_pick_for == PickFor::Slot && usable) {
        assign_from_card(g_card_slot, spool);
        return true;
    }
    if (where && loc[0] != '\0') {
        do_store(g_card_spool, loc);
        return true;
    }
    char buf[80];
    if (spool != 0) snprintf(buf, sizeof(buf), tr(i18n::kKeepSpool), static_cast<unsigned>(spool));
    else strlcpy(buf, tr(i18n::kKeepUnknown), sizeof(buf));
    mention(buf);
    return true;
}

// New tag on the reader: show the card. It stays while the tag is on the reader and for
// another 30 s afterwards or after the last touch; tapping its text closes it at once.
constexpr uint32_t kTagStayMs = 30000;

void handle_tag(const state::Nfc &n)
{
    if (n.scans != g_tag_scans) {
        g_tag_scans = n.scans;
        wake_up();
        if (!same_matter(n) && !take_second_tag(n) && !keep_choice(n) && !handle_storage_scan(n) && !scan_into_slot(n)) show_tag_card(n);
        g_tag_close_ms = 0;
    }
    const uint32_t tick = lv_tick_get();
    if (g_store_until_ms != 0 && static_cast<int32_t>(tick - g_store_until_ms) >= 0) {
        disarm_store();
        if (g_card_kind == CardKind::Location || g_card_kind == CardKind::Stored) close_card();   // both offer to store the next one
    }
    if (g_card_kind == CardKind::Stored && time_up(g_stored_close_ms)) close_card();
    if (g_card_kind == CardKind::SecondTag && time_up(g_second_close_ms)) {
        if (n.present && strcasecmp(n.uid, g_new_nfc.uid) == 0) back_to_tag_card();   // still there: go on with the spool
        else close_card();
    }
    refresh_title();
    refresh_write(n);
    refresh_label();
    if (g_card_kind != CardKind::Tag) return;
    if (n.present) {
        g_tag_close_ms = 0;
    } else if (g_tag_close_ms == 0) {
        g_tag_close_ms = tick + kTagStayMs;
    } else if (time_up(g_tag_close_ms)) {
        close_card();
    }
}

// Newly inserted unknown Bambu spool: light on and, if no card is open,
// show the card of the slot with "Add".
uint32_t g_seen_bambu_seq = 0;

void handle_bambu()
{
    uint16_t slot = 0;
    const uint32_t seq = bambu::announce_seq(&slot);
    if (seq == g_seen_bambu_seq) return;
    g_seen_bambu_seq = seq;
    static bambu::Info &bi = keep<bambu::Info>();
    if (!bambu::get(slot, &bi) || bi.spool != 0) return;
    // The spool just scanned: it gets the identifier when it is assigned, nothing to ask.
    const core::staging::Info st = staging::info();
    if (st.slot == slot && st.source == core::staging::Source::Scanned) return;
    wake_up();
    if (g_card_kind == CardKind::None && lv_screen_active() == g_main) reopen_slot_card(slot);
}

// --- Spool in hand: just removed from the AMS or scanned (core/staging.hpp)

void on_stage_discard(lv_event_t *)
{
    staging::forget(g_card_spool);
    g_shown_sig = UINT32_MAX;
    close_card();
}

// slot = slot it came from (kNoSlot: opened from the printer view).
void show_staged_card(uint32_t spool, uint16_t slot)
{
    static core::Spool &sp = keep<core::Spool>();   // not on the stack of the LVGL task
    if (!find_spool(spool, sp)) return;
    lv_obj_t *card = open_card(CardKind::Staged, kAccent);
    lv_obj_t *c = card_body(card);
    g_card_spool = sp.id;
    g_staged_slot = slot;
    if (slot != kNoSlot) {
        char name[16], buf[64];
        ams::slot_name(slot, name, sizeof(name));
        snprintf(buf, sizeof(buf), tr(i18n::kStageRemoved), name);
        label(c, buf, &sw_font_14, kDim);
    }
    lv_obj_t *material = spool_lines(c, sp);
    stage_line(c);
    weight_row(c, material);
    g_card_capture_seq = weight_shown_from(sp.id);
    refresh_weight(state::read([](const state::Common &s) { return s.scale; }));
    const Action acts[] = {{tr(i18n::kStore), on_store_button, kAccent},
                           {tr(i18n::kSpoolEmpty), on_empty},
                           {tr(i18n::kStageDiscard), on_stage_discard},
                           {tr(i18n::kClose), on_close_button}};
    card_buttons(card, acts, 4);
}

void open_staged_card(lv_event_t *)
{
    const core::staging::Info st = staging::info();
    if (st.spool != 0) show_staged_card(st.spool, kNoSlot);
}

// Show a card without being asked only if it does not displace what the user is doing: no card
// open, the card of the spool itself, or one that closes by itself anyway.
bool may_show_for(uint32_t spool)
{
    if (lv_screen_active() != g_main) return false;
    switch (g_card_kind) {
    case CardKind::None: return true;
    case CardKind::Tag:
    case CardKind::Staged:
    case CardKind::Weighed: return g_card_spool == spool;
    case CardKind::Slot: return g_auto_close_ms != 0;
    case CardKind::LocPicker: return g_loc_close_ms != 0;
    default: return false;
    }
}

void handle_staging()
{
    staging::Notice n;
    while (staging::next(n)) {
        using K = core::staging::Event::Kind;
        const uint32_t spool = n.event.spool;
        wake_up();
        g_shown_sig = UINT32_MAX;
        if (!may_show_for(spool)) continue;
        switch (n.event.kind) {
        case K::Assign:
            g_assigned_spool = spool;
            reopen_slot_card(n.event.slot);
            g_assigned_spool = 0;
            show_set_result(n.result, n.base_seq);
            g_auto_close_ms = lv_tick_get() + kAutoCloseMs;
            break;
        case K::Removed: show_staged_card(spool, n.event.slot); break;
        case K::Ask: open_picker(spool); break;
        }
    }
    refresh_stage();
    if (g_card_kind == CardKind::Staged && staging::info().spool != g_card_spool) {
        close_card();   // put back or time limit expired
    } else if (g_card_kind == CardKind::Slot && g_auto_close_ms != 0 && time_up(g_auto_close_ms)) {
        close_card();
    }
}

// Signature over everything the main view shows. If it does not change, nothing is
// redrawn (the printer report arrives about once per second, mostly without a visible change).
void sig_add(uint32_t &h, const void *data, size_t len)
{
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < len; i++) h = (h ^ p[i]) * 16777619u;
}
template <typename T>
void sig_val(uint32_t &h, const T &v) { sig_add(h, &v, sizeof(v)); }
void sig_str(uint32_t &h, const char *s) { sig_add(h, s, strlen(s) + 1); }

void sig_trays(uint32_t &h, const state::Tray *trays, int count)
{
    for (int i = 0; i < count; i++) {
        const state::Tray &t = trays[i];
        sig_val(h, t.id);
        sig_val(h, t.loaded);
        sig_val(h, t.present);
        sig_val(h, t.rgb);
        sig_val(h, t.remain_pct);
        sig_str(h, t.material);
    }
}

void sig_plug(uint32_t &h, const plug::Info &i)
{
    sig_val(h, i.configured);
    sig_val(h, i.known);
    sig_val(h, i.on);
    sig_val(h, i.busy);
    sig_val(h, i.after);
}

void sig_auto(uint32_t &h, const autodry::Info &a)
{
    sig_val(h, a.on);
    sig_val(h, a.ready);
    sig_val(h, a.heating);
    sig_val(h, a.wait_window);
    sig_val(h, a.more);
    sig_val(h, a.window.start);
    for (int i = 0; a.on && i < a.count; i++) {
        const autodry::UnitInfo &u = a.units[i];
        for (int v : {u.id, u.rh, u.goal, u.pass, int{u.blocked}, int{u.heating}, static_cast<int>(u.phase)}) sig_val(h, v);
    }
}

uint32_t content_sig(const state::Snapshot &s)
{
    uint32_t h = 2166136261u;
    sig_val(h, s.index);
    char found[24] = {};
    updater::available(found, sizeof(found));
    sig_str(h, found);
    if (state::several()) {   // dots of the other printers in the header
        for (int i = 0; i < state::kMaxPrinters; i++) {
            const uint32_t color = state::configured(i) ? state::read_printer(i, printer_color) : 0;
            sig_val(h, color);
        }
    }
    // Mode
    const uint8_t mode = (s.net.ap_active && !s.net.sta_connected) ? 0
                         : (s.printer.link == state::PrinterLink::NotConfigured ? 1 : 2);
    sig_val(h, mode);
    sig_str(h, s.lang);
    sig_str(h, s.net.setup_code);
    if (mode == 0) {   // setup
        sig_val(h, s.net.sta_configured);
        sig_str(h, s.net.ap_ssid);
        sig_str(h, s.net.ap_pass);
        return h;
    }
    if (mode == 1) {   // no printer
        sig_str(h, s.net.hostname);
        sig_str(h, s.net.ip);
        return h;
    }
    const state::Printer &p = s.printer;
    sig_str(h, p.name);
    sig_val(h, p.link);
    sig_str(h, p.job_state);
    sig_val(h, p.percent);
    sig_val(h, p.layer);
    sig_val(h, p.total_layers);
    sig_val(h, p.remaining_min);
    sig_val(h, p.finish_at);
    const plug::Info socket = plug::info(s.index);
    sig_plug(h, socket);
    sig_auto(h, autodry::info(s.index));
    sig_val(h, p.unit_count);
    for (int i = 0; i < p.unit_count; i++) {
        const state::Unit &u = p.units[i];
        sig_val(h, u.id);
        const int temp = std::isnan(u.temp_c) ? -1000 : static_cast<int>(u.temp_c);   // only the integer shown
        sig_val(h, temp);
        sig_val(h, u.humidity_pct);
        sig_val(h, u.kind);
        sig_val(h, u.dry_min);
        sig_trays(h, u.trays, u.tray_count);
    }
    sig_val(h, p.external_shown());
    sig_trays(h, p.external, p.external_shown());
    sig_val(h, p.hms_count);
    sig_add(h, p.hms, p.hms_count * sizeof(p.hms[0]));
    sig_val(h, p.print_error);
    sig_val(h, p.active_slot);
    for (const uint16_t slot : p.nozzle_slot) sig_val(h, slot);
    for (int i = 0; i < p.short_count; i++) {
        sig_val(h, p.shorts[i].spool);
        sig_val(h, p.shorts[i].missing_g);
        sig_val(h, p.shorts[i].reserve_g);
    }
    sig_val(h, p.short_count);
    sig_str(h, p.job_name);
    const core::staging::Info st = staging::info();
    sig_val(h, st.spool);
    sig_val(h, st.slot);
    // The slot label depends on assignment and inventory (spool number, remaining weight).
    const uint32_t ig = inv::generation(), ag = ams::generation(), bg = bambu::generation();
    sig_val(h, ig);
    sig_val(h, ag);
    sig_val(h, bg);
    // Consumption line
    static usage::Current &u = keep<usage::Current>();   // not on the stack of the LVGL task
    u = usage::current(g_shown_printer);
    sig_val(h, u.active);
    sig_val(h, u.source);
    sig_val(h, u.percent);
    sig_val(h, u.count);
    sig_val(h, u.layer);
    sig_val(h, u.layers);
    for (int i = 0; i < u.count; i++) {
        sig_val(h, u.lines[i].slot);
        sig_val(h, u.lines[i].grams);
        sig_val(h, u.lines[i].from_layer);
    }
    return h;
}

// Finger on the display or the list is still scrolling: don't rebuild then,
// otherwise the rebuild cuts off the scrolling.
bool touch_busy()
{
    for (lv_indev_t *in = lv_indev_get_next(nullptr); in != nullptr; in = lv_indev_get_next(in)) {
        if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED || lv_indev_get_scroll_obj(in) != nullptr) return true;
    }
    return false;
}

// ------------------------------------------------------------ How smoothly it scrolls

std::atomic<uint32_t> g_scroll_n{0}, g_scroll_sum_ms{0}, g_scroll_max_us{0};

void on_refresh(lv_event_t *e)
{
    static int64_t since = 0;
    static uint32_t rest_us = 0;
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) {
        since = esp_timer_get_time();
        return;
    }
    if (since == 0) return;   // nothing was drawn
    const auto us = static_cast<uint32_t>(esp_timer_get_time() - since);
    since = 0;
    bool moving = false;
    for (lv_indev_t *in = lv_indev_get_next(nullptr); in != nullptr; in = lv_indev_get_next(in)) {
        moving |= lv_indev_get_scroll_obj(in) != nullptr;
    }
    if (!moving) return;
    rest_us += us;
    g_scroll_sum_ms += rest_us / 1000;
    rest_us %= 1000;
    g_scroll_n++;
    if (us > g_scroll_max_us) g_scroll_max_us = us;
}

// ------------------------------------------------------------ Display off
// After the configured time without a touch the backlight goes off, and an
// invisible area on top of everything (system layer, above the cards) catches the
// first tap: it only turns on the light and reaches nothing below. The area
// disappears only after the finger is lifted. A new tag on the reader or a spool
// on the scale turns on the light without a tap; the next tap then already
// applies to the card shown.

lv_display_t *g_display = nullptr;
lv_obj_t *g_wake_shield = nullptr;
core::scale::LoadWake g_load_wake;

void drop_shield()
{
    if (g_wake_shield != nullptr) {
        lv_obj_delete_async(g_wake_shield);   // may be called from an event of the area
        g_wake_shield = nullptr;
    }
}

bool g_dimmed = false;   // announces that the display is about to go off

void light_on()
{
    if (g_asleep || g_dimmed) board_backlight_set(g_brightness.load());
    g_asleep = g_dimmed = false;
}

// Dimmed for the last seconds before the display goes off: a touch in time keeps it on.
uint32_t dim_ms(uint32_t limit_s) { return std::min<uint32_t>(limit_s / 4, 20) * 1000u; }

void dim(bool on)
{
    if (on == g_dimmed) return;
    g_dimmed = on;
    board_backlight_set(on ? std::max(g_brightness.load() / 4, 5) : g_brightness.load());
}

void wake_up()
{
    lv_display_trigger_activity(nullptr);
    light_on();
    if (!touch_busy()) drop_shield();   // if a finger is on the display right now: when it is lifted
}

void on_shield(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        light_on();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        drop_shield();
    }
}

void go_to_sleep()
{
    g_asleep = true;
    g_dimmed = false;
    board_backlight_set(0);
    // Show the main view on wake-up. A calibration in progress and an open question are kept.
    disarm_store();
    g_result_waiting = g_ask_waiting = false;
    if (!only_by_button()) close_card();
    if (lv_screen_active() != g_main) lv_screen_load(g_main);
    if (g_wake_shield == nullptr) {
        g_wake_shield = lv_obj_create(lv_layer_sys());
        lv_obj_remove_style_all(g_wake_shield);   // transparent
        lv_obj_set_size(g_wake_shield, lv_pct(100), lv_pct(100));
        lv_obj_set_scrollable(g_wake_shield, false);
        lv_obj_set_scroll_chain_hor(g_wake_shield, false);
        lv_obj_set_scroll_chain_ver(g_wake_shield, false);
        lv_obj_set_gesture_bubble(g_wake_shield, false);
        lv_obj_set_clickable(g_wake_shield, true);
        lv_obj_add_event_cb(g_wake_shield, on_shield, LV_EVENT_ALL, nullptr);
    }
}

void handle_sleep(const state::Snapshot &s)
{
    const state::Scale &sc = s.scale;
    core::scale::Reading r;
    r.valid = sc.connected;
    r.raw = sc.raw;
    r.calibrated = sc.calibrated;
    r.grams = sc.grams;
    r.stable = sc.stable;
    if (g_load_wake.feed(r)) wake_up();   // spool put on the scale (also with the display on: restart the timer)

    // Setup: the QR code for the setup Wi-Fi stays visible.
    const bool setup = s.net.ap_active && !s.net.sta_connected;
    const uint32_t limit_s = setup ? 0 : g_screen_off_s.load();
    if (g_asleep) {
        if (limit_s == 0) wake_up();   // just set to "never", or setup
        return;
    }
    const uint32_t idle = lv_display_get_inactive_time(nullptr);
    if (limit_s != 0 && idle >= limit_s * 1000u) go_to_sleep();
    else dim(limit_s != 0 && idle >= limit_s * 1000u - dim_ms(limit_s));
}

// ------------------------------------------------------------ Job control
// Card for the current print (tap the header): pause, resume, stop with confirmation.
// Sending happens in the printer's write task; the card shows the printer's response.
// With a configured smart plug (plug.cpp) it also opens without a print and switches the power.

enum class Ask : uint8_t { None, Stop, PowerOff };   // confirmation question on the card
Ask g_job_ask = Ask::None;
uint32_t g_job_sig = 0;       // as drawn

uint32_t job_sig(const state::Printer &p)
{
    uint32_t h = 2166136261u;
    sig_val(h, p.link);
    sig_val(h, p.can_write);
    sig_str(h, p.job_state);
    sig_str(h, p.job_name);
    sig_val(h, p.percent);
    sig_val(h, p.layer);
    sig_val(h, p.total_layers);
    sig_val(h, p.remaining_min);
    sig_val(h, p.finish_at);
    if (const plug::Info i = plug::info(g_shown_printer); i.configured) {
        sig_plug(h, i);
        sig_str(h, i.error);
        sig_val(h, i.fault);
        const int watts = static_cast<int>(i.watts + 0.5f), nozzle = plug::view_of(p).nozzle_c;
        const auto block = core::plug::off_block(plug::view_of(p));
        const bool dry = dry_first(p, g_shown_printer);
        sig_val(h, watts);
        sig_val(h, block);
        sig_val(h, dry);
        if (block == plug::Block::Hot) sig_val(h, nozzle);
    }
    return h;
}

void show_job_card(const state::Printer &p, Ask ask);
void reopen_job_card(Ask ask)
{
    static state::Printer &p = keep<state::Printer>();   // not on the stack of the LVGL task
    state::read_printer(g_shown_printer, [](const state::Printer &from) { p = from; });
    show_job_card(p, ask);
}

// State of the smart plug as a line; its color goes to color.
void plug_line(const plug::Info &i, char *out, size_t cap, uint32_t &color)
{
    char what[64];
    color = i.on ? kOk : kDim;
    const auto text = [&](i18n::Key k, uint32_t c) {
        strlcpy(what, tr(k), sizeof(what));
        color = c;
    };
    if (i.busy) text(i18n::kPlugBusy, kDim);
    else if (strcmp(i.error, "plug_auth") == 0) text(i18n::kPlugAuth, kBad);
    else if (strcmp(i.error, "plug_answer") == 0) text(i18n::kPlugAnswer, kBad);
    else if (strcmp(i.error, "plug_switch") == 0) text(i18n::kPlugSwitch, kBad);
    else if (strcmp(i.error, "plug_blocked") == 0) text(i18n::kPlugBlocked, kWarn);
    else if (i.error[0] != '\0') text(i18n::kPlugConnect, kBad);
    else if (i.fault) text(i18n::kPlugFault, kBad);
    else if (!i.known) text(i18n::kPlugAsking, kDim);
    else if (i.on && i.watts >= 0) snprintf(what, sizeof(what), "%s  ·  %.0f W", tr(i18n::kPlugOn), static_cast<double>(i.watts));
    else text(i.on ? i18n::kPlugOn : i18n::kPlugOff, i.on ? kOk : kDim);
    snprintf(out, cap, tr(i18n::kPlugLine), what);
}

void block_text(plug::Block b, int nozzle_c, char *out, size_t cap)
{
    switch (b) {
    case plug::Block::Hot: snprintf(out, cap, tr(i18n::kPlugHot), nozzle_c); return;
    case plug::Block::Drying: strlcpy(out, tr(i18n::kPlugDrying), cap); return;
    case plug::Block::Updating: strlcpy(out, tr(i18n::kPlugUpdating), cap); return;
    case plug::Block::Unknown: strlcpy(out, tr(i18n::kPlugUnknown), cap); return;
    case plug::Block::Printing: strlcpy(out, tr(i18n::kPlugBlocked), cap); return;
    case plug::Block::None: break;
    }
    out[0] = '\0';
}

void on_plug_turn(lv_event_t *e)
{
    const bool on = lv_event_get_user_data(e) != nullptr;
    plug::Block b;
    const plug::Result r = plug::turn(g_shown_printer, on, &b);
    reopen_job_card(Ask::None);
    if (r == plug::Result::Blocked) {
        char text[96];
        block_text(b, state::read_printer(g_shown_printer, [](const state::Printer &p) { return plug::view_of(p).nozzle_c; }), text,
                   sizeof(text));
        cmd_feedback(text, kWarn);
    }
}

void on_plug_after(lv_event_t *e)
{
    plug::after_print(g_shown_printer, lv_event_get_user_data(e) != nullptr);
    reopen_job_card(Ask::None);
}

void on_job_action(lv_event_t *e)
{
    const auto a = static_cast<core::jobctl::Action>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    const uint32_t base = cmd_seq(g_shown_printer);
    const printer::Control r = printer::job_control(g_shown_printer, a);
    if (g_job_ask != Ask::None) reopen_job_card(Ask::None);
    g_cmd_deadline_ms = 0;
    g_cmd_base_seq = base;
    switch (r) {
    case printer::Control::Sent:
        g_cmd_deadline_ms = lv_tick_get() + 15000;
        cmd_feedback(tr(i18n::kJobSending), kDim);
        break;
    case printer::Control::NotAllowed: cmd_feedback(tr(i18n::kJobNotAllowed), kWarn); break;
    case printer::Control::Offline: cmd_feedback(tr(i18n::kSetOffline), kBad); break;
    case printer::Control::NoSigning: cmd_feedback(tr(i18n::kJobNeedsSigning), kWarn); break;
    }
}

void show_job_card(const state::Printer &p, Ask ask)
{
    using core::jobctl::Action;
    const auto data = [](Action a) { return reinterpret_cast<void *>(static_cast<uintptr_t>(a)); };
    const bool online = p.link == state::PrinterLink::Online;
    const bool can = online && p.can_write;
    const bool running = core::jobctl::allowed(Action::Stop, p.job_state);
    const plug::Info socket = plug::info(g_shown_printer);
    const core::plug::View view = plug::view_of(p);
    const plug::Block block = core::plug::off_block(view);
    const bool can_off = socket.known && socket.on && !socket.busy && block == plug::Block::None;
    if ((ask == Ask::Stop && !(can && running)) || (ask == Ask::PowerOff && !can_off)) ask = Ask::None;
    lv_obj_t *card = open_card(CardKind::Job, ask != Ask::None ? kBad : kAccent);
    lv_obj_t *c = card_body(card);
    g_job_ask = ask;
    g_job_sig = job_sig(p);
    char buf[128];
    const auto wrapped_label = [&](const char *text, const lv_font_t *font, uint32_t color) {
        lv_obj_t *l = label(c, text, font, color);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, lv_pct(100));
        return l;
    };
    void *const yes = reinterpret_cast<void *>(uintptr_t{1});
    char socket_text[96] = "";
    uint32_t socket_color = kDim;
    if (socket.configured) plug_line(socket, socket_text, sizeof(socket_text), socket_color);
    if (ask == Ask::PowerOff) {
        wrapped_label(tr(i18n::kPlugAsk), &sw_font_28, kFg);
        lv_obj_t *n = label(c, p.name, &sw_font_20, kDim);
        lv_obj_set_width(n, lv_pct(100));
        one_line(n);
        wrapped_label(socket_text, &sw_font_14, kDim);
        if (!online) {
            wrapped_label(tr(i18n::kPlugAskGone), &sw_font_20, kWarn);
            if (p.job_fresh && core::plug::working(p.job_state)) wrapped_label(tr(i18n::kPlugAskLast), &sw_font_20, kBad);
        }
        const ui::Action acts[] = {{tr(i18n::kPlugYes), on_plug_turn, kBad},
                                {tr(i18n::kBack), [](lv_event_t *) { reopen_job_card(Ask::None); }}};
        card_buttons(card, acts, 2);
        return;
    }
    if (ask == Ask::Stop) {
        wrapped_label(tr(i18n::kJobStopAsk), &sw_font_28, kFg);
        if (p.job_name[0] != '\0') {
            lv_obj_t *n = label(c, p.job_name, &sw_font_20, kDim);
            lv_obj_set_width(n, lv_pct(100));
            one_line(n);
        }
        wrapped_label(tr(i18n::kJobStopText), &sw_font_14, kWarn);
        const ui::Action acts[] = {{tr(i18n::kJobStopYes), on_job_action, kBad, data(Action::Stop)},
                                {tr(i18n::kBack), [](lv_event_t *) { reopen_job_card(Ask::None); }}};
        card_buttons(card, acts, 2);
        return;
    }
    snprintf(buf, sizeof(buf), "%s  ·  %s", p.name, socket.known && !socket.on ? tr(i18n::kPlugIsOff) : online ? job_text(p.job_state) : link_text(p.link));
    lv_obj_t *head = label(c, buf, &sw_font_14, strcmp(p.job_state, "PAUSE") == 0 ? kWarn : kDim);
    lv_obj_set_width(head, lv_pct(100));
    one_line(head);
    if (online && !job_idle(p.job_state) && p.job_name[0] != '\0') {
        lv_obj_t *n = label(c, p.job_name, &sw_font_20);
        lv_obj_set_width(n, lv_pct(100));
        one_line(n);
    }
    if (online && running && p.percent >= 0) {
        int n = snprintf(buf, sizeof(buf), "%d %%", p.percent);
        if (p.layer >= 0 && p.total_layers > 0) {
            snprintf(buf + n, sizeof(buf) - n, "  ·  %s %d/%d", tr(i18n::kLayer), p.layer, p.total_layers);
        }
        label(c, buf, &sw_font_20);
    }
    if (online && running && p.remaining_min >= 0) {
        int n = snprintf(buf, sizeof(buf), "%s %d:%02d", tr(i18n::kRemaining), p.remaining_min / 60, p.remaining_min % 60);
        char at[20];
        finish_text(p.finish_at, at, sizeof(at));
        if (at[0] != '\0') {
            n += snprintf(buf + n, sizeof(buf) - n, "  ·  ");
            snprintf(buf + n, sizeof(buf) - n, tr(i18n::kFinishAt), at);
        }
        label(c, buf, &sw_font_20, kOk);
    }
    if (online && running && !p.can_write) wrapped_label(tr(i18n::kJobNeedsSigning), &sw_font_14, kWarn);
    if (socket.configured) {
        wrapped_label(socket_text, online && running ? &sw_font_14 : &sw_font_20, socket_color);
        if (socket.after != plug::After::Off) {
            wrapped_label(after_text(socket, p, g_shown_printer), &sw_font_14, kAccent);
        }
        if (socket.known && socket.on && block != plug::Block::Printing) {
            block_text(block, view.nozzle_c, buf, sizeof(buf));
            if (buf[0] != '\0') wrapped_label(buf, &sw_font_14, kWarn);
        }
    }
    g_cmd_label = wrapped_label("", &sw_font_14, kDim);
    lv_obj_set_hidden(g_cmd_label, true);
    ui::Action acts[4];
    int n = 0;
    if (can && core::jobctl::allowed(Action::Resume, p.job_state)) {
        acts[n++] = {tr(i18n::kJobResumeBtn), on_job_action, kAccent, data(Action::Resume)};
    } else if (can && core::jobctl::allowed(Action::Pause, p.job_state)) {
        acts[n++] = {tr(i18n::kJobPauseBtn), on_job_action, kAccent, data(Action::Pause)};
    }
    if (can && running) acts[n++] = {tr(i18n::kJobStopBtn), [](lv_event_t *) { reopen_job_card(Ask::Stop); }, kBad};
    if (socket.known && !socket.busy) {
        if (!socket.on) acts[n++] = {tr(i18n::kPlugTurnOn), on_plug_turn, kAccent, yes};
        else if (can_off) acts[n++] = {tr(i18n::kPlugTurnOff), [](lv_event_t *) { reopen_job_card(Ask::PowerOff); }, kBad};
        if (socket.after != plug::After::Off) acts[n++] = {tr(i18n::kPlugKeepOn), on_plug_after};
        else if (block == plug::Block::Printing) acts[n++] = {tr(i18n::kPlugAfter), on_plug_after, kLine, yes};
        else if (block == plug::Block::Hot || block == plug::Block::Drying) acts[n++] = {tr(i18n::kPlugWhenCool), on_plug_after, kLine, yes};
    }
    acts[n++] = {tr(i18n::kClose), on_close_button};
    card_buttons(card, acts, n);
}

void open_job_card(lv_event_t *) { reopen_job_card(Ask::None); }

// An open card follows the report; confirmation question and feedback stay.
void refresh_job_card(const state::Printer &p)
{
    if (g_card_kind != CardKind::Job || touch_busy() || job_sig(p) == g_job_sig) return;
    const uint32_t deadline = g_cmd_deadline_ms;
    std::string text;
    uint32_t color = kDim;
    if (g_cmd_label != nullptr && !lv_obj_is_hidden(g_cmd_label)) {
        text = lv_label_get_text(g_cmd_label);
        color = lv_color_to_u32(lv_obj_get_style_text_color(g_cmd_label, LV_PART_MAIN)) & 0xFFFFFF;
    }
    show_job_card(p, g_job_ask);
    g_cmd_deadline_ms = deadline;
    if (!text.empty()) cmd_feedback(text.c_str(), color);
}

// ------------------------------------------------------------ Drying
// Card of an AMS with a heater (tap the AMS header): choose temperature and duration and
// start, or the drying in progress with the remaining time and a stop button.

int g_dry_unit = -1;
int g_dry_temp = 0, g_dry_hours = 0;   // selected; 0 = suggestion
bool g_dry_starting = false;           // last command sent: start (otherwise stop)
uint32_t g_dry_sig = 0;
bool g_dry_on = false;                 // as drawn: drying

uint32_t dry_sig(const state::Printer &p)
{
    uint32_t h = 2166136261u;
    sig_val(h, p.link);
    sig_val(h, p.can_write);
    const state::Unit *u = drying::find(p, g_dry_unit);
    if (u == nullptr) return h;
    const drying::Load load(g_shown_printer, *u);
    const core::dry::Plan plan = drying::plan(*u, load);
    const int temp = std::isnan(u->temp_c) ? -1000 : static_cast<int>(u->temp_c);
    for (int v : {temp, u->humidity_pct, u->dry_min, int{u->dry_temp}, int{u->dry_hours}, int{u->dry_reasons}, plan.temp, plan.hours,
                  plan.max_temp, plan.limit_tray}) {
        sig_val(h, v);
    }
    for (int i = 0; i < u->tray_count; i++) {   // only the material in the slot that sets the limit is named
        if (u->trays[i].id == plan.limit_tray) sig_str(h, load.material(plan.limit_tray));
    }
    return h;
}

const char *dry_why_text(core::dry::Why w)
{
    using core::dry::Why;
    switch (w) {
    case Why::PrinterBusy: return tr(i18n::kDryWhyBusy);
    case Why::Power: return tr(i18n::kDryWhyPower);
    case Why::AmsBusy: return tr(i18n::kDryWhyAms);
    case Why::Outlet: return tr(i18n::kDryWhyOutlet);
    case Why::Mode2d: return tr(i18n::kDryWhy2d);
    case Why::Updating: return tr(i18n::kDryWhyUpdate);
    case Why::Adapter: return tr(i18n::kDryWhyAdapter);
    case Why::None: break;
    }
    return "";
}

void show_dry_card(const state::Printer &p);
void reopen_dry_card()
{
    static state::Printer &p = keep<state::Printer>();   // not on the stack of the LVGL task
    state::read_printer(g_shown_printer, [](const state::Printer &from) { p = from; });
    show_dry_card(p);
}

void on_dry_step(lv_event_t *e)
{
    const int step = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    if (step > 1 || step < -1) g_dry_temp += step;
    else g_dry_hours += step;
    reopen_dry_card();   // also limits it to the allowed range
}

void on_dry_send(lv_event_t *e)
{
    g_dry_starting = lv_event_get_user_data(e) != nullptr;
    const uint32_t base = cmd_seq(g_shown_printer);
    const printer::Dry r = g_dry_starting ? printer::dry_start(g_shown_printer, g_dry_unit, g_dry_temp, g_dry_hours)
                                          : printer::dry_stop(g_shown_printer, g_dry_unit);
    g_cmd_deadline_ms = 0;
    g_cmd_base_seq = base;
    switch (r) {
    case printer::Dry::Sent:
        g_cmd_deadline_ms = lv_tick_get() + 15000;
        cmd_feedback(tr(i18n::kJobSending), kDim);
        break;
    case printer::Dry::Offline: cmd_feedback(tr(i18n::kSetOffline), kBad); break;
    case printer::Dry::NoSigning: cmd_feedback(tr(i18n::kJobNeedsSigning), kWarn); break;
    default: cmd_feedback(tr(i18n::kDryNotNow), kWarn); break;   // the content has just changed
    }
}

// Label, below it minus, value, plus. step = step size in on_dry_step.
void dry_stepper(lv_obj_t *parent, const char *caption, const char *value, int step, bool can_less, bool can_more)
{
    lv_obj_t *col = plain(parent);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 4, 0);
    label(col, caption, &sw_font_14, kDim);
    lv_obj_t *row = plain(col);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    const auto key = [&](const char *text, int by, bool can) {
        lv_obj_t *b = button(row, text, on_dry_step, kLine, reinterpret_cast<void *>(static_cast<intptr_t>(by)));
        lv_obj_set_size(b, 52, 48);
        lv_obj_set_style_pad_all(b, 0, 0);
        if (!can) {
            lv_obj_add_state(b, LV_STATE_DISABLED);
            lv_obj_set_style_opa(b, LV_OPA_40, 0);
        }
    };
    key(LV_SYMBOL_MINUS, -step, can_less);
    lv_obj_t *v = label(row, value, &sw_font_28);
    lv_obj_set_flex_grow(v, 1);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_CENTER, 0);
    key(LV_SYMBOL_PLUS, step, can_more);
}

void show_dry_card(const state::Printer &p)
{
    const state::Unit *u = drying::find(p, g_dry_unit);
    const bool online = p.link == state::PrinterLink::Online;
    if (u == nullptr || !drying::shown(*u)) return close_card();
    lv_obj_t *card = open_card(CardKind::Dry, u->dry_min > 0 ? kWarn : kAccent);
    lv_obj_t *c = card_body(card);
    g_dry_sig = dry_sig(p);
    g_dry_on = u->dry_min > 0;
    char buf[160], name[16];
    const auto wrapped_label = [&](const char *text, const lv_font_t *font, uint32_t color) {
        lv_obj_t *l = label(c, text, font, color);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, lv_pct(100));
        return l;
    };
    ams::unit_name(u->id, name, sizeof(name));
    lv_obj_t *head = plain(c);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    snprintf(buf, sizeof(buf), tr(i18n::kDryTitle), name);
    label(head, buf, &sw_font_20);
    int n = 0;
    buf[0] = '\0';
    if (!std::isnan(u->temp_c)) n = snprintf(buf, sizeof(buf), "%.0f °C", static_cast<double>(u->temp_c));
    if (u->humidity_pct >= 0) snprintf(buf + n, sizeof(buf) - n, "%s%d %%", n > 0 ? "  ·  " : "", u->humidity_pct);
    label(head, buf, &sw_font_14, kDim);

    ui::Action acts[2];
    int na = 0;
    if (u->dry_min > 0) {
        snprintf(buf, sizeof(buf), tr(i18n::kDryRunning), u->dry_min / 60, u->dry_min % 60);
        wrapped_label(buf, &sw_font_28, kWarn);
        if (u->dry_temp > 0 && u->dry_hours > 0) {
            snprintf(buf, sizeof(buf), tr(i18n::kDrySet), u->dry_temp, u->dry_hours);
            wrapped_label(buf, &sw_font_20, kDim);
        }
        if (online && p.can_write) acts[na++] = {tr(i18n::kDryStop), on_dry_send, kBad};
    } else {
        const drying::Load load(g_shown_printer, *u);
        const core::dry::Plan plan = drying::plan(*u, load);
        if (g_dry_temp == 0) g_dry_temp = plan.temp, g_dry_hours = plan.hours;
        g_dry_temp = std::clamp(g_dry_temp, core::dry::kMinTemp, plan.max_temp);
        g_dry_hours = std::clamp(g_dry_hours, core::dry::kMinHours, core::dry::kMaxHours);
        lv_obj_t *row = plain(c);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, 20, 0);
        lv_obj_set_style_pad_ver(row, 6, 0);
        snprintf(buf, sizeof(buf), "%d °C", g_dry_temp);
        dry_stepper(row, tr(i18n::kDryTemp), buf, core::dry::kTempStep, g_dry_temp > core::dry::kMinTemp, g_dry_temp < plan.max_temp);
        snprintf(buf, sizeof(buf), "%d h", g_dry_hours);
        dry_stepper(row, tr(i18n::kDryHours), buf, 1, g_dry_hours > core::dry::kMinHours, g_dry_hours < core::dry::kMaxHours);
        for (int i = 0; i < u->tray_count; i++) {
            const state::Tray &t = u->trays[i];
            if (t.id != plan.limit_tray) continue;
            char where[16];
            ams::short_name(ams::key(g_shown_printer, u->id, t.id), where, sizeof(where));
            if (const char *m = load.material(t.id); m[0] != '\0') snprintf(buf, sizeof(buf), tr(i18n::kDryLimit), plan.max_temp, where, m);
            else snprintf(buf, sizeof(buf), tr(i18n::kDryLimitUnknown), plan.max_temp, where);
            wrapped_label(buf, &sw_font_14, kDim);
        }
        if (const core::dry::Why w = core::dry::why(u->dry_reasons); online && w != core::dry::Why::None) {
            wrapped_label(dry_why_text(w), &sw_font_14, kWarn);
        }
        if (!online) wrapped_label(tr(i18n::kSetOffline), &sw_font_14, kWarn);
        else if (!p.can_write) wrapped_label(tr(i18n::kJobNeedsSigning), &sw_font_14, kWarn);
        else acts[na++] = {tr(i18n::kDryStart), on_dry_send, kAccent, reinterpret_cast<void *>(uintptr_t{1})};
    }
    g_cmd_label = wrapped_label("", &sw_font_14, kDim);
    lv_obj_set_hidden(g_cmd_label, true);
    acts[na++] = {tr(i18n::kClose), on_close_button};
    card_buttons(card, acts, na);
}

void open_dry_card(lv_event_t *e)
{
    g_dry_unit = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    g_dry_temp = g_dry_hours = 0;
    reopen_dry_card();
}

// An open card follows the report; selected values and feedback stay. When drying starts
// or ends, the feedback is outdated.
void refresh_dry_card(const state::Printer &p)
{
    if (g_card_kind != CardKind::Dry || touch_busy() || dry_sig(p) == g_dry_sig) return;
    const uint32_t deadline = g_cmd_deadline_ms;
    std::string text;
    uint32_t color = kDim;
    if (g_cmd_label != nullptr && !lv_obj_is_hidden(g_cmd_label)) {
        text = lv_label_get_text(g_cmd_label);
        color = lv_color_to_u32(lv_obj_get_style_text_color(g_cmd_label, LV_PART_MAIN)) & 0xFFFFFF;
    }
    const state::Unit *u = drying::find(p, g_dry_unit);
    const bool turned = (u != nullptr && u->dry_min > 0) != g_dry_on;
    show_dry_card(p);
    if (g_card_kind != CardKind::Dry || turned) return;
    g_cmd_deadline_ms = deadline;
    if (!text.empty()) cmd_feedback(text.c_str(), color);
}

// ------------------------------------------------------------ Automatic drying
// Line in the printer view and card with the AMS concerned: approve, stop, desiccant replaced.

uint32_t g_auto_sig = 0;

// Whether an AMS is worth a line; text = what is going on.
const char *auto_phase(const autodry::UnitInfo &u, uint32_t &color)
{
    using autodry::Phase;
    color = kFg;
    switch (u.phase) {
    case Phase::Due: color = kWarn; return tr(i18n::kAutoDue);
    case Phase::Queued: return tr(u.blocked ? i18n::kAutoBlocked : i18n::kAutoQueued);
    case Phase::Starting:
    case Phase::Drying: color = kAccent; return u.heating ? tr(i18n::kAutoDrying) : nullptr;
    case Phase::Cooling: color = kDim; return u.pass > 0 ? tr(i18n::kAutoCooling) : nullptr;
    case Phase::Stuck: color = kWarn; return tr(i18n::kAutoStuck);
    case Phase::Idle: break;
    }
    return nullptr;
}

// Names of the AMS in this phase, or of those being dried (heating): "AMS-A, AMS HT-A".
void auto_names(const autodry::Info &a, autodry::Phase phase, char *out, size_t cap, bool heating = false)
{
    size_t n = 0;
    out[0] = '\0';
    for (int i = 0; i < a.count && n + 1 < cap; i++) {
        if (heating ? !a.units[i].heating : a.units[i].phase != phase) continue;
        char name[16];
        ams::unit_name(a.units[i].id, name, sizeof(name));
        n += snprintf(out + n, cap - n, "%s%s", n > 0 ? ", " : "", name);
    }
}

// false = nothing to report. Something running goes first, then what needs the user.
bool auto_line(const autodry::Info &a, char *out, size_t cap)
{
    char names[56], text[88];
    if (a.heating > 0) {
        auto_names(a, autodry::Phase::Drying, names, sizeof(names), true);
        snprintf(text, sizeof(text), tr(i18n::kAutoBannerRun), names);
    } else if (a.queued > 0) {
        auto_names(a, autodry::Phase::Queued, names, sizeof(names));
        snprintf(text, sizeof(text), tr(i18n::kAutoBannerWait), names);
    } else if (a.due > 0) {
        auto_names(a, autodry::Phase::Due, names, sizeof(names));
        snprintf(text, sizeof(text), tr(i18n::kAutoBannerDue), names);
    } else if (a.stuck > 0) {
        auto_names(a, autodry::Phase::Stuck, names, sizeof(names));
        snprintf(text, sizeof(text), tr(i18n::kAutoBannerStuck), names);
    } else {
        return false;
    }
    snprintf(out, cap, LV_SYMBOL_TINT "  %s", text);
    return true;
}

uint32_t auto_sig(const state::Printer &p, const autodry::Info &a)
{
    uint32_t h = 2166136261u;
    sig_val(h, p.link);
    sig_val(h, p.can_write);
    sig_auto(h, a);
    return h;
}

void show_auto_card(const state::Printer &p, const autodry::Info &a)
{
    char buf[96], name[16];
    if (p.link != state::PrinterLink::Online || !auto_line(a, buf, sizeof(buf))) return close_card();
    lv_obj_t *card = open_card(CardKind::AutoDry, a.active() ? kAccent : kWarn);
    lv_obj_t *c = card_body(card);
    g_auto_sig = auto_sig(p, a);
    label(c, tr(i18n::kAutoTitle), &sw_font_20);
    for (int i = 0; i < a.count; i++) {
        const autodry::UnitInfo &u = a.units[i];
        uint32_t color;
        const char *what = auto_phase(u, color);
        if (what == nullptr) continue;
        lv_obj_t *row = plain(c);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, 8, 0);
        ams::unit_name(u.id, name, sizeof(name));
        lv_obj_set_width(label(row, name, &sw_font_14), 84);
        if (u.phase == autodry::Phase::Due || u.phase == autodry::Phase::Queued || u.phase == autodry::Phase::Stuck) {
            snprintf(buf, sizeof(buf), tr(i18n::kAutoLine), u.rh, u.goal);
        } else {
            buf[0] = '\0';   // while it is warm the value says nothing
        }
        lv_obj_set_width(label(row, buf, &sw_font_14, kDim), 126);
        lv_obj_t *l = label(row, what, &sw_font_14, color);
        one_line(l);
        lv_obj_set_flex_grow(l, 1);
    }
    const auto wrapped = [&](const char *text, uint32_t color) {
        lv_obj_t *l = label(c, text, &sw_font_14, color);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, lv_pct(100));
        return l;
    };
    if (a.queued > 0 && a.heating == 0 && (a.wait_window || !a.ready)) wrapped(tr(a.wait_window ? i18n::kAutoWaitWindow : i18n::kAutoWaitPrinter), kFg);
    if (a.window.start > 0) {
        char from[20], to[8];
        const time_t end = static_cast<time_t>(a.window.end);
        struct tm tm_end;
        finish_text(a.window.start, from, sizeof(from));
        strftime(to, sizeof(to), "%H:%M", localtime_r(&end, &tm_end));
        snprintf(buf, sizeof(buf), tr(i18n::kAutoWindow), from, to);
        wrapped(buf, kDim);
    }
    if (a.due > 0) wrapped(tr(i18n::kAutoHint), kDim);
    if (a.due > 0 && !p.can_write) wrapped(tr(i18n::kJobNeedsSigning), kWarn);
    g_cmd_label = wrapped("", kDim);
    lv_obj_set_hidden(g_cmd_label, true);
    ui::Action acts[4];
    int n = 0;
    if (a.due > 0 && p.can_write) {
        acts[n++] = {tr(i18n::kAutoGo), [](lv_event_t *) { autodry::approve(g_shown_printer); }, kAccent};
    }
    if (a.active()) {
        acts[n++] = {tr(i18n::kAutoStop), [](lv_event_t *) {
            if (!autodry::halt(g_shown_printer)) cmd_feedback(tr(i18n::kAutoNotStopped), kBad);
        }, kBad};
    }
    if (a.stuck > 0) {
        acts[n++] = {tr(i18n::kAutoRetry), [](lv_event_t *) {
            const autodry::Info now = autodry::info(g_shown_printer);
            for (int i = 0; i < now.count; i++) {
                if (now.units[i].phase == autodry::Phase::Stuck) autodry::retry(g_shown_printer, now.units[i].id);
            }
        }};
    }
    acts[n++] = {tr(i18n::kClose), on_close_button};
    card_buttons(card, acts, n);
}

void open_auto_card(lv_event_t *)
{
    static state::Printer &p = keep<state::Printer>();   // not on the stack of the LVGL task
    state::read_printer(g_shown_printer, [](const state::Printer &from) { p = from; });
    show_auto_card(p, autodry::info(g_shown_printer));
}

// The open card follows what happens; it closes when there is nothing left to say.
void refresh_auto_card(const state::Printer &p)
{
    if (g_card_kind != CardKind::AutoDry || touch_busy()) return;
    const autodry::Info a = autodry::info(g_shown_printer);
    if (auto_sig(p, a) != g_auto_sig) show_auto_card(p, a);
}

// Show the printer's response to "Set at the printer" or to job control while the card is open.
void handle_cmd()
{
    const bool dry = g_card_kind == CardKind::Dry, job = g_card_kind == CardKind::Job || dry;   // concerns the printer shown
    if (g_card_kind == CardKind::Slot && g_cmd_later) follow_waiting();
    if ((g_card_kind != CardKind::Slot && !job) || g_cmd_deadline_ms == 0) return;
    char r[sizeof(state::Printer::last_cmd_result)];
    const uint32_t seq = state::read_printer(job ? g_shown_printer : core::slot::printer_of(g_card_slot), [&](const state::Printer &p) {
        strlcpy(r, p.last_cmd_result, sizeof(r));
        return p.cmd_seq;
    });
    if (seq != g_cmd_base_seq) {
        g_cmd_deadline_ms = 0;
        if (strcmp(r, "success") == 0) {
            cmd_feedback(tr(dry && g_dry_starting ? i18n::kDryAccepted : job ? i18n::kJobAccepted : i18n::kSetDone), kOk);
        } else if (strstr(r, "verif") != nullptr) {
            cmd_feedback(tr(i18n::kSetAuthFail), kBad);
        } else if (strcmp(r, "not_sent") == 0) {
            cmd_feedback(tr(i18n::kSetNotSent), kBad);
        } else {
            char b[72];
            snprintf(b, sizeof(b), tr(i18n::kPrinterSays), r);
            cmd_feedback(b, kWarn);
        }
    } else if (g_cmd_deadline_ms != 0 && static_cast<int32_t>(lv_tick_get() - g_cmd_deadline_ms) >= 0) {
        g_cmd_deadline_ms = 0;
        cmd_feedback(tr(i18n::kSetNoAnswer), kBad);
    }
}

void on_tick(lv_timer_t *)
{
    if (!state::configured(g_shown_printer)) on_next_printer(nullptr);   // removed, or only another one is configured
    const state::Snapshot s = state::get(g_shown_printer);
    handle_tag(s.nfc);
    handle_scale(s.scale);
    handle_sleep(s);
    handle_hms(s.printer);
    handle_cmd();
    refresh_job_card(s.printer);
    refresh_dry_card(s.printer);
    refresh_auto_card(s.printer);
    refresh_slot_card();
    handle_bambu();
    handle_staging();
    if (lv_screen_active() != g_main) {
        refresh_settings(s);
        return;
    }
    refresh_bars(s);
    // Rebuild only if the content shown has changed and no finger is scrolling.
    const uint32_t sig = content_sig(s);
    if (sig != g_shown_sig && !touch_busy()) {
        g_shown_sig = sig;
        rebuild_content(s);
    }
}

}  // namespace

namespace {
void take_settings(lv_display_t *display)
{
    const std::string off = settings::get_str(settings::kScreenOff);
    if (!off.empty()) {
        char *end = nullptr;
        const unsigned long v = strtoul(off.c_str(), &end, 10);
        if (end != nullptr && *end == '\0' && valid_screen_off(static_cast<uint32_t>(v))) {
            g_screen_off_s = static_cast<uint32_t>(v);
        }
    }
    const int bright = atoi(settings::get_str(settings::kBrightness).c_str());
    if (valid_brightness(bright)) g_brightness = bright;
    board_backlight_set(g_brightness.load());
    g_ask_second = settings::get_str(settings::kAskSecond) != "0";
    g_ask_place = settings::get_str(settings::kAskPlace) != "0";
    g_display = display;
    g_rotated = settings::get_str(settings::kRotated) == "1";
    if (g_rotated.load()) lv_display_set_rotation(display, LV_DISPLAY_ROTATION_180);
}
}  // namespace

void start(lv_display_t *display)
{
    g_seen_capture_seq = state::read([](const state::Common &s) { return s.scale.capture_seq; });
    g_seen_ask_seq = state::read([](const state::Common &s) { return s.scale.ask_seq; });
    g_seen_bambu_seq = bambu::announce_seq();
    for (int i = 0; i < state::kMaxPrinters; i++) {
        state::read_printer(i, [i](const state::Printer &p) { printer_calls(p, g_seen_printer[i]); });
    }
    take_settings(display);
    build_main();
    lv_screen_load(g_main);
    lv_display_trigger_activity(nullptr);
    lv_timer_create(on_tick, 250, nullptr);
    lv_display_add_event_cb(display, on_refresh, LV_EVENT_RENDER_START, nullptr);
    lv_display_add_event_cb(display, on_refresh, LV_EVENT_REFR_READY, nullptr);
}

void start_safe(lv_display_t *display)
{
    take_settings(display);
    lv_obj_t *s = lv_screen_active();
    lv_obj_set_style_bg_color(s, lv_color_hex(kBg), 0);
    lv_obj_t *title = label(s, tr(i18n::kSafeTitle), &sw_font_28, kWarn);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 20, 18);
    lv_obj_t *text = label(s, tr(i18n::kSafeText), &sw_font_20);
    lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(text, 440);
    lv_obj_align(text, LV_ALIGN_TOP_LEFT, 20, 62);
    lv_obj_t *address = label(s, "", &sw_font_20, kAccent);
    lv_obj_align(address, LV_ALIGN_BOTTOM_LEFT, 20, -28);
    lv_obj_align(button(s, tr(i18n::kSafeLeave), on_restart), LV_ALIGN_BOTTOM_RIGHT, -20, -18);
    const auto show = [](lv_timer_t *t) {
        char line[64];
        state::read([&](const state::Common &c) {
            if (c.net.ip[0] != '\0') snprintf(line, sizeof(line), "http://%s", c.net.ip);
            else strlcpy(line, tr(c.net.sta_configured ? i18n::kWifiConnecting : i18n::kNoWifi), sizeof(line));
        });
        auto *l = static_cast<lv_obj_t *>(lv_timer_get_user_data(t));
        if (strcmp(lv_label_get_text(l), line) != 0) lv_label_set_text(l, line);
    };
    show(lv_timer_create(show, 1000, address));
}

Scrolling scrolling()
{
    const uint32_t n = g_scroll_n;
    return {n, n > 0 ? static_cast<uint32_t>(uint64_t{g_scroll_sum_ms} * 1000 / n) : 0, g_scroll_max_us};
}

bool valid_screen_off(uint32_t seconds) { return seconds == 0 || (seconds >= 10 && seconds <= 86400); }

uint32_t screen_off() { return g_screen_off_s.load(); }

bool valid_brightness(int percent) { return percent >= 10 && percent <= 100; }

int brightness() { return g_brightness.load(); }

bool set_brightness(int percent)
{
    if (!valid_brightness(percent)) return false;
    if (percent != g_brightness.load() && settings::set_str(settings::kBrightness, std::to_string(percent)) != ESP_OK) return false;
    g_brightness = percent;
    if (!lvgl_port_lock(1000)) return true;   // takes effect the next time the display turns on then
    if (!g_asleep) board_backlight_set(percent);
    g_dimmed = false;
    lvgl_port_unlock();
    return true;
}

bool rotated() { return g_rotated.load(); }

bool set_rotated(bool on)
{
    if (on == g_rotated.load()) return true;
    // First the display, then the setting: if the display is busy, nothing has changed and the caller
    // reports it. Saved without turning, the picture would stand on its head after the next start.
    if (!lvgl_port_lock(1000)) return false;
    const bool saved = settings::set_str(settings::kRotated, on ? "1" : "") == ESP_OK;
    if (saved) {
        g_rotated = on;
        // Image: the display layer reconfigures the panel. Touch: LVGL rotates the points as well.
        lv_display_set_rotation(g_display, on ? LV_DISPLAY_ROTATION_180 : LV_DISPLAY_ROTATION_0);
        lv_obj_invalidate(lv_screen_active());
    }
    lvgl_port_unlock();
    return saved;
}

bool set_screen_off(uint32_t seconds)
{
    if (!valid_screen_off(seconds)) return false;
    if (seconds != g_screen_off_s.load() || settings::get_str(settings::kScreenOff).empty()) {
        if (settings::set_str(settings::kScreenOff, std::to_string(seconds)) != ESP_OK) return false;
    }
    g_screen_off_s = seconds;
    return true;
}

bool ask_second() { return g_ask_second.load(); }
bool ask_place() { return g_ask_place.load(); }

namespace {
bool set_ask(std::atomic<bool> &what, const char *key, bool on)
{
    if (on == what.load()) return true;
    if (settings::set_str(key, on ? "1" : "0") != ESP_OK) return false;
    what = on;
    return true;
}
lv_obj_t *g_update_overlay = nullptr;
std::atomic<bool> g_update_shown{false};
constexpr int kShowUpdateMs = 2000;   // the display task looks at the latest every 500 ms and draws for up to 0.5 s

// Runs in the display task. LVGL needs 640 bytes of stack per level of nested objects, and it draws what
// lies behind the notice too: the main view (7 levels, up to 8 during a print) took all of the 8 KB of the
// task that writes the update, the device crashed (0.41.2).
void show_update(void *)
{
    if (g_update_overlay == nullptr) return;   // aborted meanwhile
    lv_refr_now(nullptr);
    lvgl_port_stop();
    g_update_shown = true;
}
}  // namespace

bool set_ask_second(bool on) { return set_ask(g_ask_second, settings::kAskSecond, on); }
bool set_ask_place(bool on) { return set_ask(g_ask_place, settings::kAskPlace, on); }

void update_begin()
{
    if (!lvgl_port_lock(1000)) {
        return;
    }
    light_on();   // the notice should be visible
    drop_shield();
    if (g_update_overlay == nullptr) {
        g_update_overlay = lv_obj_create(lv_layer_top());
        lv_obj_set_size(g_update_overlay, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_bg_color(g_update_overlay, lv_color_hex(kBg), 0);
        lv_obj_set_style_bg_opa(g_update_overlay, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(g_update_overlay, 0, 0);
        lv_obj_set_style_radius(g_update_overlay, 0, 0);
        lv_obj_t *l = lv_label_create(g_update_overlay);
        lv_label_set_text(l, tr(i18n::kUpdating));
        lv_obj_set_style_text_font(l, &sw_font_28, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(kFg), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    g_update_shown = false;
    const bool asked = lv_async_call(show_update, nullptr) == LV_RESULT_OK;
    if (!asked) lvgl_port_stop();
    lvgl_port_unlock();
    // The notice must stand before writing to the flash starts.
    for (int ms = 0; asked && !g_update_shown && ms < kShowUpdateMs; ms += 10) vTaskDelay(pdMS_TO_TICKS(10));
    if (!asked || g_update_shown || !lvgl_port_lock(1000)) return;
    lv_async_call_cancel(show_update, nullptr);
    lvgl_port_stop();
    lvgl_port_unlock();
}

void update_end()
{
    if (!lvgl_port_lock(1000)) {
        return;
    }
    lvgl_port_resume();
    if (g_update_overlay != nullptr) {
        lv_obj_delete(g_update_overlay);
        g_update_overlay = nullptr;
    }
    lvgl_port_unlock();
}

}  // namespace ui
