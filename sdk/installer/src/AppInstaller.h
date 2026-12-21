#pragma once

#include <Arduino.h>
#include <cstddef>
#include <cstdint>

#include "AppManifest.h"
#include "StorageManager.h"

namespace cardputer_os {

enum class InstallPhase : uint8_t {
    Idle = 0,
    Scanning,
    ErasingAndWriting,
    VerifyingReadback,
    Complete,
    Failed,
};

struct CatalogueEntry {
    AppManifest manifest{};
    char dirPath[64] = {0};
    char binPath[128] = {0};
    bool valid = false;
    bool installedInOta0 = false;
    char statusReason[40] = {0};
};

using InstallProgressCallback = void (*)(InstallPhase phase,
                                         const char* appName,
                                         uint32_t doneBytes,
                                         uint32_t totalBytes,
                                         void* context);

class AppInstaller {
public:
    static constexpr size_t kMaxCatalogueApps = 24;
    static constexpr size_t kMaxManifestBytes = 2048;
    static constexpr size_t kChunkSize = 4096;

    void begin(StorageManager& storage);
    bool scanCatalogue();

    size_t count() const { return count_; }
    const CatalogueEntry* entryAt(size_t index) const;

    bool hasInstalledApp() const { return installedId_[0] != '\0'; }
    const char* installedId() const { return installedId_; }
    const char* installedName() const { return installedName_; }
    const char* installedVersion() const { return installedVersion_; }
    const char* installedSha256() const { return installedSha256_; }

    // Installs the selected valid SD package into ota_0, verifies its
    // SHA-256 on flash readback, persists metadata, and optionally reboots.
    bool install(size_t index,
                 bool launchAfter,
                 InstallProgressCallback progressCb = nullptr,
                 void* progressCtx = nullptr);

    // Boots the currently installed ota_0 partition if an app is recorded.
    bool launchInstalled();

    InstallPhase phase() const { return phase_; }
    const char* lastError() const { return lastError_; }

private:
    static constexpr const char* kNvsNamespace = "adv_apps";

    void loadInstalledMetadata();
    void saveInstalledMetadata(const AppManifest& manifest);
    void refreshInstalledFlags();
    void setError(const char* message);

    StorageManager* storage_ = nullptr;
    CatalogueEntry entries_[kMaxCatalogueApps]{};
    size_t count_ = 0;
    InstallPhase phase_ = InstallPhase::Idle;
    char lastError_[80] = {0};
    char installedId_[33] = {0};
    char installedName_[49] = {0};
    char installedVersion_[25] = {0};
    char installedSha256_[65] = {0};
};

}  // namespace cardputer_os
