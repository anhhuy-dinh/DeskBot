// Muse credentials in NVS (namespace "muse"). Secrets are never logged: only their
// length and a short SHA-256 prefix (Fingerprint).
#pragma once

#include <string>

namespace pet::muse {

// The Muse Gadgets SDK token ("mgst_..."), from gadgets.muse.ai. Set at run time over
// the USB console (`muse token <t>`); never built into the firmware.
bool SetSdkToken(const std::string& token);
std::string SdkToken();  // empty when none is stored
bool ClearSdkToken();

// "48 chars, sha256 9290cc7d" (or "none").
std::string Fingerprint(const std::string& secret);

}  // namespace pet::muse
