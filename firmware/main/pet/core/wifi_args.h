// Parses the USB console's `wifi` arguments. Pure logic, host-testable.
#pragma once

#include <string>

namespace pet {

// Two forms:
//   <ssid> <password>      the password is the last word, so the SSID may contain spaces
//                          (no spaces in the password; no password if there is no space)
//   "<ssid>" [<password>]  quoted SSID (\" and \\ escape a quote and a backslash); the
//                          password is the rest of the line after one space, verbatim, so
//                          it may contain spaces or be empty (an open network)
// Returns false for a malformed line, an empty or too long SSID (> 32 bytes) or a too long
// password (> 64 bytes).
bool ParseWifiArgs(const std::string& args, std::string* ssid, std::string* password);

}  // namespace pet
