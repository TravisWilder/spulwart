#include "core/job.hpp"

#include <cstdio>
#include <cstring>

#include "core/slice_info.hpp"

namespace core::job {
namespace {

template <size_t N>
void copy(char (&dst)[N], const char *src)
{
    const size_t n = strnlen(src, N - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

}  // namespace

bool is_active_state(const char *s)
{
    return strcmp(s, "PREPARE") == 0 || strcmp(s, "RUNNING") == 0 || strcmp(s, "PAUSE") == 0 ||
           strcmp(s, "SLICING") == 0;
}

void file_title(const char *file, char *out, size_t cap)
{
    if (cap == 0) return;
    size_t n = strlen(file);
    for (const char *end : {".3mf", ".gcode"}) {
        const size_t k = strlen(end);
        if (n > k && strncmp(file + n - k, end, k) == 0) n -= k;
    }
    if (n >= cap) n = cap - 1;
    memcpy(out, file, n);
    out[n] = '\0';
}

bool name_counts(const char *name, const char *state)
{
    return name[0] != '\0' || strcmp(state, "IDLE") == 0;
}

int plate_of(const char *gcode_file, int plate_idx)
{
    const int p = slice::plate_from_gcode_path(gcode_file);
    if (p > 0) return p;
    return plate_idx > 0 ? plate_idx : 0;
}

void LayerTrack::report(int layer, int64_t now_us)
{
    if (layer >= 0 && layer != stale_) {
        stale_ = kUnknown;
        if (layer >= reached_ || (low_ != kUnknown && layer > low_)) {
            // Higher than before, or it rises again after a drop: that is this job.
            sure_ |= reached_ != kUnknown && layer != reached_;
            reached_ = layer;
            low_ = kUnknown;
        } else if (!sure_) {
            if (low_ == kUnknown) low_us_ = now_us;
            low_ = layer;
        }
    }
    // Reports often contain only changes: a 0 comes once. A job that goes on after it has just begun.
    if (low_ != kUnknown && now_us - low_us_ >= kDropUs) {
        reached_ = low_;
        low_ = kUnknown;
        sure_ = true;
    }
}

void Tracker::resume(const Job &j)
{
    active_ = true;
    job_ = j;
    layer_.resume();
}

Event Tracker::apply(const Report &r, int64_t now_us)
{
    // Until state, name and file are known, a layer may belong to any job.
    const bool known = seen_state_ && seen_name_ && seen_file_;
    const int before = last_layer_;
    if (r.layer >= 0) last_layer_ = r.layer;
    if (r.has_state) {
        copy(state_, r.state);
        seen_state_ = true;
    }
    if (r.has_file) {
        copy(file_, r.gcode_file);
        seen_file_ = true;
    }
    if (r.has_name) {
        copy(name_, r.name);
        seen_name_ = true;
    }
    if (r.has_task) copy(task_, r.task);
    if (r.percent >= 0 && r.percent <= 100) percent_ = r.percent;
    if (r.plate_idx >= 0) plate_idx_ = r.plate_idx;
    bool mapping_changed = false;
    if (r.has_mapping) {
        const int n = r.mapping_count < kMaxFilaments ? r.mapping_count : kMaxFilaments;
        mapping_changed = n != mapping_count_ || memcmp(mapping_, r.mapping, n * sizeof(uint16_t)) != 0;
        mapping_count_ = n;
        memcpy(mapping_, r.mapping, n * sizeof(uint16_t));
    }

    if (!seen_state_ || !seen_name_ || !seen_file_) return Event::None;

    char key[sizeof(Job::key)];
    snprintf(key, sizeof(key), "%s|%s|%s", task_, name_, file_);

    if (is_active_state(state_)) {
        if (!active_ || strcmp(key, job_.key) != 0) {
            active_ = true;
            job_ = Job{};
            copy(job_.key, key);
            copy(job_.name, name_);
            copy(job_.gcode_file, file_);
            job_.plate = plate_of(file_, plate_idx_);
            job_.mapping_count = mapping_count_;
            memcpy(job_.mapping, mapping_, sizeof(mapping_));
            job_.percent = percent_;
            if (known) {
                layer_.start(before);
            } else {
                layer_.resume();
            }
            layer_.report(last_layer_, now_us);
            return Event::Started;
        }
        job_.percent = percent_;
        layer_.report(known ? r.layer : last_layer_, now_us);
        if (job_.plate == 0) job_.plate = plate_of(file_, plate_idx_);
        if (mapping_changed) {
            job_.mapping_count = mapping_count_;
            memcpy(job_.mapping, mapping_, sizeof(mapping_));
            return Event::MappingChanged;
        }
        return Event::None;
    }
    if (!active_) return Event::None;
    active_ = false;
    if (strcmp(key, job_.key) != 0) return Event::Unknown;
    if (r.layer > layer_.reached()) layer_.report(r.layer, now_us);   // a 0 at the end says nothing
    if (strcmp(state_, "FINISH") == 0) {
        job_.percent = 100;
        return Event::Finished;
    }
    return Event::Failed;   // FAILED, IDLE without FINISH, unknown
}

}  // namespace core::job
