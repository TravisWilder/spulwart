#pragma once
// ArduinoJson 7 stores a const char array like a string literal, only as a pointer,
// and reads the text when serializing. If the array comes from a temporary copy
// or from the inventory (which can change after it has been unlocked), the JSON
// then contains garbage (seen in 0.10.1: name in the print history). Through
// a plain pointer, ArduinoJson copies the text into the document:
//   o["name"] = core::text(l.name);
// Non-const arrays and std::string are copied by ArduinoJson anyway.

namespace core {

inline const char *text(const char *s) { return s; }

}  // namespace core
