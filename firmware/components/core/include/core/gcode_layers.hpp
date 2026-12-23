// Filament consumption per layer from the G-code of a plate, so that a
// cancelled print can be accounted for by the layer it reached (instead of
// grams × progress). Plain C++, testable on the PC. The G-code arrives in
// pieces (unpacked from the 3MF) and is not stored, only counted.
//
// Sources: RepRap wiki "G-code" (G0–G3 with E, G92, M82/M83, T<n>); M73 with
// parameter L = layer number for the printer's display (Bambu printers
// report it as layer_num); layer comments of the slicers ("; CHANGE_LAYER"
// in Bambu Studio, ";LAYER_CHANGE" in OrcaSlicer and PrusaSlicer) as a fallback
// if there is no M73 L. T<n> selects filament n+1 of the project (the same
// numbers as in slice_info.config and in "mapping" of the printer's report).
//
// Assumptions, to be checked on the device: E counts
// millimeters of filament; G90/G91 do not change the E mode (only M82/M83 do);
// T values from 255 up are special commands and do not change the filament.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/psram_alloc.hpp"

namespace core::gcode {

inline constexpr int kMaxColumns = 8;
inline constexpr size_t kMaxCells = 40000;   // layers × columns per table (160 KB)

// Number of layers from the G-code header ("; total layer number: N"), 0 = not found.
int header_layers(const char *data, size_t n);

class Layers {
public:
    // Filament numbers (1-based) of the plate. Extrusion of other filaments only
    // counts in the statistics.
    void reset(const int *ids, int count);
    // Pieces of any size, may also split in the middle of a line.
    void feed(const char *data, size_t n);
    // After the last piece: evaluate the open line, sum up the layers.
    void finish();

    int columns() const { return cols_; }
    int id_of(int col) const { return col >= 0 && col < cols_ ? ids_[col] : 0; }
    int column_of(int filament_id) const;
    // After finish():
    int layer_count() const;               // highest layer number
    bool uses_m73() const { return m73_seen_; }
    bool usable() const;                   // layers found, in order, no overflow
    float total_mm(int col) const;
    // Extrusion of column col up to the end of layer `layer` (0 = before the first one).
    float done_mm(int col, int layer) const;
    // Share that had been used if the print was cancelled during layer `layer`:
    // finished layers in full, the current one by half. -1 = cannot be determined
    // (table unusable, column without extrusion, layer <= 0).
    float fraction(int col, int layer) const;

    struct Stats {
        uint32_t lines = 0;
        uint32_t tool_changes = 0;
        uint32_t special_tools = 0;   // T from 255 up
        float other_mm = 0;           // filaments that are not on the plate
        int header_layers = 0;        // "; total layer number: N", 0 = missing
        bool absolute_e = false;      // M82 was seen
    };
    const Stats &stats() const { return stats_; }

private:
    struct Table {
        std::vector<float, PsramAlloc<float>> cells;   // (layer + 1) × columns
        int layer = 0;
        bool ordered = true;
        bool overflow = false;
        void clear(int cols);
        void set_layer(int layer, int cols);
        void add(int col, float mm, int cols);
        void accumulate(int cols);
    };
    void line(char *s, size_t n);
    void comment(const char *s);
    void extrude(float mm);
    const Table &table() const { return m73_seen_ ? m73_ : marks_; }

    int ids_[kMaxColumns] = {};
    int cols_ = 0;
    int col_ = 0;              // current column, -1 = filament not on the plate
    bool absolute_ = false;
    float e_pos_ = 0;
    bool m73_seen_ = false;
    bool finished_ = false;
    Table m73_, marks_;
    Stats stats_;
    char buf_[128] = {};
    size_t len_ = 0;
    bool skip_ = false;        // line too long: discard the rest up to the end of the line
};

}  // namespace core::gcode
