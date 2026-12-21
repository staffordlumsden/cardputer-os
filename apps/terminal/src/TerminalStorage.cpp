#include "TerminalStorage.h"

#include <Preferences.h>
#include <cstdio>
#include <cstring>

namespace terminal_app {

bool TerminalStorage::load(ProfileCatalog& outProfiles, TerminalSettings& outSettings) {
    outProfiles.clear();
    outSettings = TerminalSettings{};

    Preferences prefs;
    if (!prefs.begin(kNvsNamespace, true)) {
        return false;
    }

    const uint8_t ver = prefs.getUChar("ver", 0);
    if (ver != kSchemaVersion) {
        prefs.end();
        return false;
    }

    outSettings.backspaceMode =
        (prefs.getUChar("bs", 0) == 1) ? BackspaceMode::Bs : BackspaceMode::Del;
    outSettings.enterMode =
        (prefs.getUChar("cr", 0) == 1) ? EnterMode::CrLf : EnterMode::Cr;
    outSettings.localEcho = prefs.getBool("echo", false);
    outSettings.textScale = clampTextScale(prefs.getUChar("zoom", 1));

    uint8_t count = prefs.getUChar("cnt", 0);
    if (count > kMaxProfiles) count = static_cast<uint8_t>(kMaxProfiles);

    for (uint8_t i = 0; i < count; ++i) {
        char key[12] = {};
        HostProfile p{};

        std::snprintf(key, sizeof(key), "p%u_n", static_cast<unsigned>(i));
        copyBounded(p.name, sizeof(p.name), prefs.getString(key, "").c_str());

        std::snprintf(key, sizeof(key), "p%u_h", static_cast<unsigned>(i));
        copyBounded(p.host, sizeof(p.host), prefs.getString(key, "").c_str());

        std::snprintf(key, sizeof(key), "p%u_p", static_cast<unsigned>(i));
        p.port = prefs.getUShort(key, 22);

        std::snprintf(key, sizeof(key), "p%u_u", static_cast<unsigned>(i));
        copyBounded(p.username, sizeof(p.username), prefs.getString(key, "").c_str());

        std::snprintf(key, sizeof(key), "p%u_f", static_cast<unsigned>(i));
        copyBounded(p.pinnedFingerprint, sizeof(p.pinnedFingerprint),
                    prefs.getString(key, "").c_str());

        std::snprintf(key, sizeof(key), "p%u_k", static_cast<unsigned>(i));
        copyBounded(p.keyType, sizeof(p.keyType), prefs.getString(key, "").c_str());

        p.authMode = AuthMode::Password;
        outProfiles.add(p);
    }

    prefs.end();
    return true;
}

bool TerminalStorage::save(const ProfileCatalog& profiles, const TerminalSettings& settings) {
    Preferences prefs;
    if (!prefs.begin(kNvsNamespace, false)) {
        return false;
    }

    prefs.clear();
    prefs.putUChar("ver", kSchemaVersion);
    prefs.putUChar("bs", settings.backspaceMode == BackspaceMode::Bs ? 1 : 0);
    prefs.putUChar("cr", settings.enterMode == EnterMode::CrLf ? 1 : 0);
    prefs.putBool("echo", settings.localEcho);
    prefs.putUChar("zoom", clampTextScale(settings.textScale));

    const uint8_t count = static_cast<uint8_t>(profiles.count());
    prefs.putUChar("cnt", count);

    for (uint8_t i = 0; i < count; ++i) {
        const HostProfile* p = profiles.at(i);
        if (!p) continue;
        char key[12] = {};

        std::snprintf(key, sizeof(key), "p%u_n", static_cast<unsigned>(i));
        prefs.putString(key, p->name);

        std::snprintf(key, sizeof(key), "p%u_h", static_cast<unsigned>(i));
        prefs.putString(key, p->host);

        std::snprintf(key, sizeof(key), "p%u_p", static_cast<unsigned>(i));
        prefs.putUShort(key, p->port);

        std::snprintf(key, sizeof(key), "p%u_u", static_cast<unsigned>(i));
        prefs.putString(key, p->username);

        std::snprintf(key, sizeof(key), "p%u_f", static_cast<unsigned>(i));
        prefs.putString(key, p->pinnedFingerprint);

        std::snprintf(key, sizeof(key), "p%u_k", static_cast<unsigned>(i));
        prefs.putString(key, p->keyType);
    }

    prefs.end();
    return true;
}

}  // namespace terminal_app
