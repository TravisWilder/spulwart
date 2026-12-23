// Reads the filament usage of a print job from the print file on the printer.
// The file is not loaded as a whole: only the end of the file (ZIP directory),
// the central directory and the entry Metadata/slice_info.config; for the
// consumption per layer, also the G-code of the plate as a data stream.
#pragma once

#include <string>

#include "core/gcode_layers.hpp"
#include "core/slice_info.hpp"
#include "ftps.hpp"

namespace printjob {

// Valid path for FTP commands (no line breaks, not too long).
bool safe_path(const std::string &p);

// Reads plate `plate` (0 = first) of the 3MF file `path`. err: reason if false.
bool read_plate(ftps::Session &s, const char *path, int plate, core::slice::Plate &out, std::string &err);

// Layer count of the plate from the header of its G-code, without reading all of it. 0 = not found.
int header_layers(ftps::Session &s, const char *path, int plate_index);

// Project title (3D/3dmodel.model); empty if there is none.
std::string project_title(ftps::Session &s, const char *path);

// Evaluates the G-code of the plate (Metadata/plate_<index>.gcode) layer by layer,
// for the filaments with consumption according to `plate`. The file is not loaded:
// it arrives in chunks, is decompressed (CRC checked) and only counted.
bool read_layers(ftps::Session &s, const char *path, const core::slice::Plate &plate, core::gcode::Layers &out,
                 std::string &err);

}  // namespace printjob
