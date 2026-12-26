// Track the print job from the printer's reports: start, end, cancel.
// Reports often contain only changes; the tracker remembers the last
// known value of every field. Plain C++, testable on the PC.
//
// Fields (observed on the H2C): gcode_state (IDLE, PREPARE,
// RUNNING, PAUSE, FINISH, FAILED, …), mapping (the slot per filament as
// unit × 256 + slot, 65535 = none), gcode_file, subtask_name, subtask_id,
// mc_percent, plate_idx.
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::job {

inline constexpr int kMaxFilaments = 16;
inline constexpr uint16_t kNoSlot = 0xFFFF;

// What a single report contains; has_* = field was present.
struct Report {
    bool has_state = false;
    char state[12] = {};
    bool has_mapping = false;
    int mapping_count = 0;
    uint16_t mapping[kMaxFilaments] = {};
    bool has_file = false;
    char gcode_file[96] = {};
    bool has_name = false;
    char name[64] = {};
    bool has_task = false;
    char task[32] = {};
    int percent = -1;      // -1 = not present
    int plate_idx = -1;
    int layer = -1;        // layer_num, -1 = not present
};

struct Job {
    char key[200] = {};    // task | name | file: identifies a new job
    char name[64] = {};
    char gcode_file[96] = {};
    int plate = 0;         // 1-based, 0 = unknown
    int mapping_count = 0;
    uint16_t mapping[kMaxFilaments] = {};
    int percent = 0;       // last reported progress
};

enum class Event : uint8_t {
    None,
    Started,         // new job is running
    MappingChanged,  // slot mapping of the running job arrived (later) or changed
    Finished,        // finished: full consumption
    Failed,          // cancelled or gone: consumption by progress
    Unknown,         // resumed job ended unobserved (another job is reported)
};

// The layer a job has reached. At its start the H2C still reports the last layer of the print before,
// and 0 only a while later; at the end it may report 0 again.
class LayerTrack {
public:
    static constexpr int kUnknown = -1;
    static constexpr int64_t kDropUs = 60'000'000;
    // A job begins. before: the last layer reported until then, kUnknown = none.
    void start(int before) { *this = LayerTrack{before > 0 ? before : kUnknown, before != kUnknown}; }
    // A job goes on after a restart of the device, or was already running when it started: the first
    // layer reported counts, but may still be the one of the print before.
    void resume() { *this = LayerTrack{kUnknown, false}; }
    // layer: kUnknown = not in this report. Call with every report, a drop is judged by time.
    void report(int layer, int64_t now_us);
    // kUnknown: not reported yet, 0: before the first layer (also as long as the printer still shows the
    // layer of the print before)
    int reached() const { return stale_ != kUnknown ? 0 : reached_; }

    LayerTrack() = default;

private:
    LayerTrack(int stale, bool sure) : stale_(stale), sure_(sure) {}
    int stale_ = kUnknown;     // layer of the print before, not counted until another one is reported
    bool sure_ = false;        // reached_ belongs to this job: it only rises
    int reached_ = kUnknown;
    int low_ = kUnknown;       // not sure yet and a lower layer was reported: this one, since low_us_
    int64_t low_us_ = 0;
};

class Tracker {
public:
    // Events only once state, name and file have been reported at least
    // once (after the start, often only partial reports arrive at first).
    Event apply(const Report &r, int64_t now_us = 0);
    // After a restart: resume the remembered running job.
    void resume(const Job &j);
    bool active() const { return active_; }
    const Job &job() const { return job_; }   // after Finished/Failed: the job that ended
    int layer() const { return layer_.reached(); }   // of this job, LayerTrack::kUnknown = not known (yet)

private:
    bool active_ = false;
    Job job_;
    // last known values
    char state_[12] = {};
    char file_[96] = {};
    char name_[64] = {};
    char task_[32] = {};
    int mapping_count_ = 0;
    uint16_t mapping_[kMaxFilaments] = {};
    int percent_ = 0;
    int plate_idx_ = -1;
    int last_layer_ = LayerTrack::kUnknown;   // reported last, of whatever job
    LayerTrack layer_;
    bool seen_state_ = false, seen_name_ = false, seen_file_ = false;
};

bool is_active_state(const char *state);
// Prints started from the printer's storage are reported without a name: the name of the print file
// stands in, without its ending ("Holder.gcode.3mf" -> "Holder").
void file_title(const char *file, char *out, size_t cap);
// Does a reported name replace the one shown? An empty one only while the printer is idle.
bool name_counts(const char *name, const char *state);
// Plate from gcode_file (".../plate_2.gcode"), otherwise plate_idx, otherwise 0.
int plate_of(const char *gcode_file, int plate_idx);

// When to search again for a print file that was missing when the print started: for
// cloud prints the printer only puts it on the external storage later.
class SearchRetry {
public:
    static constexpr int kMax = 4;
    void reset() { *this = SearchRetry{}; }
    // missing: a print is running and the last search found nothing. true = search now.
    bool due(int64_t now_us, bool missing)
    {
        constexpr int64_t kDelayUs[kMax] = {60'000'000, 180'000'000, 600'000'000, 1'800'000'000};
        if (!missing) {
            next_us_ = 0;
            return false;
        }
        if (count_ >= kMax) return false;
        if (next_us_ == 0) {
            next_us_ = now_us + kDelayUs[count_];
            return false;
        }
        if (now_us < next_us_) return false;
        next_us_ = 0;
        count_++;
        return true;
    }

private:
    int count_ = 0;
    int64_t next_us_ = 0;
};

}  // namespace core::job
