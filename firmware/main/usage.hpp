// Filament consumption while printing.
//
// How it works: the printer report signals the start and end of a job and, per
// filament, the slot ("mapping"). At the start, the print file is searched for on
// the printer (FTPS) and the grams per filament are read from
// Metadata/slice_info.config. At the end they are deducted from the spools in
// these slots: in full on FINISH, on a cancel by the layer reached (G-code of the
// plate, otherwise by progress). Without a file the spool is marked
// "please weigh". If the printer goes on with another spool of the same filament
// during the print (automatic refill, core/refill.hpp), that spool gets a line of its
// own "from layer n" and each spool is charged with its part. The running job is stored in NVS (namespace "usage"),
// so that a restart in the middle of a print loses nothing and counts
// nothing twice.
#pragma once

#include "sdkconfig.h"

#include <cstdint>
#include <string>
#include <vector>

#include "core/job.hpp"

namespace usage {

// After inv::start() and ams::start().
void start();

// Each printer has its own job and history (printer: number from 0).
//
// For every report (internal stack: may write to NVS).
void on_report(int printer, const core::job::Report &r);
void forget_printer(int printer);
// Start command as echoed by the printer (OpenBambuAPI, print.project_file): for files on its
// storage it names the path. Internet addresses are discarded.
void on_print_command(int printer, const char *url, const char *file);
// Follow-up work in the printer task, e.g. accounting after the file has been read.
void poll(int printer);

enum class Source : uint8_t {
    Pending,    // still searching for the file
    File,       // grams from the print file
    NoFile,     // no print file on SD/USB (e.g. cloud print to the internal storage)
    Mismatch,   // file found, but the material does not match the slot
    NoAccess,   // printer not set up or certificate not pinned yet
    Error,      // connection to the printer failed
    Layers,     // only in the history: cancel, accounted by the layer reached
};
const char *source_name(Source s);

// Consumption per layer from the G-code (for cancels): evaluated after the print
// file has been read, and not saved (read again after a restart).
enum class LayerState : uint8_t {
    None,       // no print file or not started yet
    Pending,    // G-code is being evaluated
    Ready,      // table is ready
    Failed,     // not readable or implausible: a cancel is accounted by progress
};
const char *layer_state_name(LayerState s);

enum class Outcome : uint8_t { Finished, Failed, Unknown };
const char *outcome_name(Outcome o);

inline constexpr int kMaxLines = 12;   // filaments of the job plus refills

struct Line {
    uint16_t slot = 0;      // ams::key
    uint8_t filament = 0;   // filament number in the project (1-based)
    uint32_t spool = 0;     // 0 = no spool assigned to the slot
    float grams = -1;       // of the filament in the whole print, from the print file; -1 = unknown
    // Refill: this spool took over the filament at this point (0 = from the start).
    uint16_t from_layer = 0;
    uint8_t from_percent = 0;
    uint8_t flags = 0;
};
inline constexpr uint8_t kRefill = 1;   // Line::flags: took over during the print
inline constexpr uint8_t kRunout = 2;   // the printer reported that the spool before ran empty
inline constexpr uint8_t kEmpty = 4;    // this spool ran empty (the rest in the tube may still be printed)

// Change of the slot that feeds the extruder during a print, for diagnostics.
struct Switch {
    uint16_t from = 0xFFFF, to = 0xFFFF;   // 0xFFFF = none
    uint16_t layer = 0;
    uint8_t percent = 0;
    uint8_t refill = 0;     // 0 = no, otherwise kRefill, possibly with kRunout
};
inline constexpr int kMaxSwitches = 8;

struct Current {
    bool active = false;
    char name[64] = {};
    int plate = 0;
    int percent = 0;
    Source source = Source::Pending;
    char file[64] = {};     // name of the file that was read (without path)
    char gcode_file[96] = {};   // from the printer, for diagnostics
    int scan_checked = 0;   // without a matching name: number of files looked through
    int scan_matches = 0;
    bool from_command = false;  // start command named the print file
    bool scan_titled = false;   // project title in the file matches the job
    int count = 0;
    Line lines[kMaxLines];
    int mapping_count = 0;  // raw, for diagnostics
    uint16_t mapping[core::job::kMaxFilaments] = {};
    LayerState layers = LayerState::None;
    int layer = 0;          // layer the job has reached, -1 = not known
    int layer_count = 0;    // from the G-code
    float live[kMaxLines] = {};   // used so far (by layer, otherwise by progress); only if grams >= 0
    bool live_exact[kMaxLines] = {};
    int switch_count = 0;   // the latest changes of the active slot, oldest first
    Switch switches[kMaxSwitches];
    int switches_total = 0;
};
Current current(int printer);
// AMS (printer's identifiers) from which the running job takes filament, possibly several times the same one;
// returns their number, 0 = only the external spool, -1 = no job or not known (yet).
int used_units(int printer, int (&units)[core::job::kMaxFilaments]);
// Search again for the print file of the running job (e.g. after it was uploaded).
bool refetch(int printer);

struct Item {
    uint32_t spool = 0;
    int32_t dg = 0;         // deducted in 0.1 g; -1 = "please weigh" set
    uint16_t from_layer = 0;   // refill: took over at this layer
    uint8_t flags = 0;
};
inline constexpr uint8_t kItemRefill = 1;    // Item::flags: took over during the print
inline constexpr uint8_t kItemEmptied = 2;   // ran empty according to the printer: remaining amount set to 0
inline constexpr uint8_t kItemWeigh = 4;     // amount estimated, "please weigh" set as well
inline constexpr int kMaxItems = 6;

struct Record {
    int64_t time = 0;       // Unix time, 0 = unknown, < 0 = recorded before the clock was set
    char name[48] = {};
    Outcome outcome = Outcome::Unknown;
    Source source = Source::Pending;
    uint8_t percent = 0;
    uint8_t count = 0;
    Item items[kMaxItems];
};
inline constexpr int kHistory = 10;
std::vector<Record> history(int printer);   // newest first
void spools(std::vector<uint32_t> &out);     // adds every spool of the running jobs and of the history, all printers

#if CONFIG_SPULWART_DEV_API
// Test run: reads the G-code of a print file n times in the task "usage", without booking anything.
// prio = priority of the task during the test, 0 = as usual.
struct ReadTest {
    char path[200] = {};
    int plate = 0, runs = 0, prio = 0;
    int done = 0, ok = 0;       // runs so far and successful runs
    int layers = 0;
    uint32_t ms = 0;            // duration of the last run
    uint32_t longest_ms = 0;    // longest time without idle on core 1 during the test
    uint32_t max_prio = 0;      // priority after reading; higher than usual = inherited and not given back
    char error[48] = {};
};
bool start_read_test(int printer, const std::string &path, int plate, int runs, int prio);   // false = already running
bool read_test(int printer, ReadTest &out);   // false = none yet
#endif

}  // namespace usage
