#pragma once

#include "HostProfile.h"
#include "TerminalTypes.h"

namespace terminal_app {

// Persists bounded host profiles, pinned SHA-256 host-key fingerprints, and
// terminal settings in the dedicated NVS namespace "adv_terminal".
// Passwords are NEVER persisted.
class TerminalStorage {
public:
    static constexpr const char* kNvsNamespace = "adv_terminal";
    static constexpr uint8_t kSchemaVersion = 1;

    bool load(ProfileCatalog& outProfiles, TerminalSettings& outSettings);
    bool save(const ProfileCatalog& profiles, const TerminalSettings& settings);
};

}  // namespace terminal_app
