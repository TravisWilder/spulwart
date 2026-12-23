// Backup of the settings.
//
// Two ways, one file format (JSON envelope, content encrypted with AES-256-GCM):
//  - automatically to the microSD card, key derived from device-specific eFuse values.
//    If the internal storage is empty at boot, the settings are restored from the card.
//    Protects only if the card alone gets lost, not the device together with the card.
//  - export/import through the web interface, key derived with PBKDF2 from a
//    password chosen by the user. Works on any Spulwart device.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "esp_err.h"

namespace backup {

// Largest backup file that is written, exported, restored and imported. The settings of this
// device stay far below it (about 10 KB with a slicer certificate, key and revocation list).
inline constexpr size_t kMaxFile = 48 * 1024;

// Mounts the SD card, restores if the internal storage is empty and starts the backup
// task. Call after settings::init() and before everything else.
void start();

// true if the settings came from the SD card at boot.
bool restored_at_boot();

struct SdInfo {
    bool mounted = false;
    bool backup_present = false;
    bool pending = false;          // change not backed up yet
    bool last_failed = false;
    int64_t last_write_age_s = -1; // -1: not written since boot
};
SdInfo sd_info();

// Factory reset: turn off the automatic backup and delete the files on the card.
void forget_sd();

// Export with password; out receives the file (JSON).
esp_err_t export_file(const std::string &passphrase, std::string &out);

enum class ImportResult { Ok, BadFile, WrongPassphrase, Failed };
// Checks and decrypts the file and replaces all settings. Restart afterwards.
ImportResult import_file(const std::string &file, const std::string &passphrase);

}  // namespace backup
