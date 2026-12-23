// Filament needed for a plate, taken from the print file (3MF, entry
// Metadata/slice_info.config). Plain C++, testable on the PC.
//
// Source: structure of the 3MF files created by the slicer (our own files):
//   <config><plate>
//     <metadata key="index" value="1"/> ... <metadata key="weight" value="12.34"/>
//     <filament id="1" tray_info_idx="..." type="PLA" color="#FFFFFF" used_m="1.2" used_g="3.4"/>
//   </plate></config>
// Parsing is tolerant: unknown elements and attributes are skipped.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace core::slice {

inline constexpr int kMaxFilaments = 16;

struct Filament {
    int id = 0;               // filament number in the project (1-based)
    char type[16] = {};
    uint32_t rgb = 0;
    bool has_color = false;
    float used_g = 0;
    float used_m = 0;
};

struct Plate {
    int index = 0;
    float weight_g = 0;       // total according to the slicer, 0 = unknown
    int count = 0;
    Filament filaments[kMaxFilaments];
    float total_g() const;
};

// Reads plate `plate` (1-based; 0 = the first one present). false = not found.
bool parse(const char *xml, size_t n, int plate, Plate &out);

// Project title from the start of 3D/3dmodel.model (<metadata name="Title">…</metadata>, 3MF Core
// Specification), character references resolved. false = not present or empty.
bool model_title(const char *xml, size_t n, std::string &out);

// Does the plate use exactly the filaments to which the printer has assigned a slot?
// mapping[i] = slot of filament i+1, no_slot = not used.
bool same_filaments(const Plate &p, const uint16_t *mapping, int count, uint16_t no_slot);

// "Metadata/plate_2.gcode" (also with a path in front) -> 2; otherwise 0.
int plate_from_gcode_path(const char *path);

}  // namespace core::slice
