// Built-in update source: the releases of the public repository, and the public key their
// update.json is signed with (tools/release.py). An own source under Settings, Update replaces
// both. The matching private key is not part of the project.
#pragma once

namespace updater {

inline constexpr const char *kDefaultUrl = "https://github.com/TravisWilder/spulwart/releases/latest/download/update.json";
inline constexpr const char *kDefaultKey =
    "-----BEGIN PUBLIC KEY-----\n"
    "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE1RjL5MeAmgCLF0NOkgQ5ycOmB5ep\n"
    "FOfkq+fV1nF8Oe0AaQrDi+FgQFdx5gUyl1nBp4/uY7ylcl1amuooL26jow==\n"
    "-----END PUBLIC KEY-----\n"
    ;

}  // namespace updater
