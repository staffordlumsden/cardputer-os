#include "AppInstaller.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <SD.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <mbedtls/sha256.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "AppLifecycle.h"

namespace cardputer_os {

namespace {

void copyBounded(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

const char* baseNameOf(const char* path) {
    if (!path) return "";
    const char* slash = std::strrchr(path, '/');
    return slash ? slash + 1 : path;
}

int compareIgnoreCase(const char* a, const char* b) {
    while (*a && *b) {
        const char ca = static_cast<char>(std::tolower(static_cast<unsigned char>(*a)));
        const char cb = static_cast<char>(std::tolower(static_cast<unsigned char>(*b)));
        if (ca != cb) return ca < cb ? -1 : 1;
        ++a;
        ++b;
    }
    if (*a == *b) return 0;
    return *a ? 1 : -1;
}

}  // namespace

void AppInstaller::begin(StorageManager& storage) {
    storage_ = &storage;
    loadInstalledMetadata();
}

void AppInstaller::loadInstalledMetadata() {
    installedId_[0] = '\0';
    installedName_[0] = '\0';
    installedVersion_[0] = '\0';
    installedSha256_[0] = '\0';

    Preferences prefs;
    if (!prefs.begin(kNvsNamespace, true)) {
        return;
    }
    copyBounded(installedId_, sizeof(installedId_), prefs.getString("id", "").c_str());
    copyBounded(installedName_, sizeof(installedName_), prefs.getString("name", "").c_str());
    copyBounded(installedVersion_, sizeof(installedVersion_), prefs.getString("ver", "").c_str());
    copyBounded(installedSha256_, sizeof(installedSha256_), prefs.getString("sha256", "").c_str());
    prefs.end();
}

void AppInstaller::saveInstalledMetadata(const AppManifest& manifest) {
    copyBounded(installedId_, sizeof(installedId_), manifest.id);
    copyBounded(installedName_, sizeof(installedName_),
                manifest.name[0] ? manifest.name : manifest.id);
    copyBounded(installedVersion_, sizeof(installedVersion_),
                manifest.version[0] ? manifest.version : "0.1.0");
    copyBounded(installedSha256_, sizeof(installedSha256_), manifest.sha256);

    Preferences prefs;
    if (prefs.begin(kNvsNamespace, false)) {
        prefs.putString("id", installedId_);
        prefs.putString("name", installedName_);
        prefs.putString("ver", installedVersion_);
        prefs.putString("sha256", installedSha256_);
        prefs.end();
    }
    refreshInstalledFlags();
}

void AppInstaller::refreshInstalledFlags() {
    for (size_t i = 0; i < count_; ++i) {
        entries_[i].installedInOta0 =
            entries_[i].valid &&
            installedSha256_[0] != '\0' &&
            std::strcmp(entries_[i].manifest.sha256, installedSha256_) == 0;
    }
}

void AppInstaller::setError(const char* message) {
    copyBounded(lastError_, sizeof(lastError_), message);
}

const CatalogueEntry* AppInstaller::entryAt(size_t index) const {
    return index < count_ ? &entries_[index] : nullptr;
}

bool AppInstaller::scanCatalogue() {
    count_ = 0;
    lastError_[0] = '\0';
    phase_ = InstallPhase::Scanning;

    if (!storage_ || !storage_->isMounted()) {
        setError("SD card is not mounted");
        phase_ = InstallPhase::Idle;
        return false;
    }

    char rawManifest[kMaxManifestBytes + 1];

    {
        SpiBusLock lock(storage_->spiMutex());
        if (!lock.locked()) {
            setError("SD bus busy");
            phase_ = InstallPhase::Idle;
            return false;
        }

        File appsDir = SD.open("/apps");
        if (!appsDir || !appsDir.isDirectory()) {
            if (appsDir) appsDir.close();
            phase_ = InstallPhase::Idle;
            return true;
        }

        File child = appsDir.openNextFile();
        while (child && count_ < kMaxCatalogueApps) {
            // File::name() may refer to storage owned by the File object. Copy
            // it before close(), because the catalogue keeps using the name.
            char folderName[33] = {0};
            const char* rawFolderName = baseNameOf(child.name());
            if (rawFolderName && std::strlen(rawFolderName) < sizeof(folderName)) {
                copyBounded(folderName, sizeof(folderName), rawFolderName);
            }
            const bool isDir = child.isDirectory();
            child.close();

            if (isDir && folderName[0] != '\0' && folderName[0] != '.' &&
                std::strncmp(folderName, "._", 2) != 0) {
                CatalogueEntry& entry = entries_[count_];
                entry = CatalogueEntry{};
                std::snprintf(entry.dirPath, sizeof(entry.dirPath), "/apps/%s", folderName);

                char manifestPath[96] = {0};
                std::snprintf(manifestPath, sizeof(manifestPath), "%s/manifest.json",
                              entry.dirPath);

                File mf = SD.open(manifestPath, FILE_READ);
                if (!mf || mf.isDirectory()) {
                    if (mf) mf.close();
                    copyBounded(entry.manifest.id, sizeof(entry.manifest.id), folderName);
                    copyBounded(entry.manifest.name, sizeof(entry.manifest.name), folderName);
                    copyBounded(entry.statusReason, sizeof(entry.statusReason), "NO MANIFEST");
                    ++count_;
                } else {
                    const size_t mfSize = mf.size();
                    if (mfSize == 0 || mfSize > kMaxManifestBytes) {
                        mf.close();
                        copyBounded(entry.manifest.id, sizeof(entry.manifest.id), folderName);
                        copyBounded(entry.manifest.name, sizeof(entry.manifest.name), folderName);
                        copyBounded(entry.statusReason, sizeof(entry.statusReason),
                                    "MANIFEST SIZE INVALID");
                        ++count_;
                    } else {
                        const size_t readLen =
                            mf.read(reinterpret_cast<uint8_t*>(rawManifest), mfSize);
                        mf.close();
                        rawManifest[readLen] = '\0';

                        JsonDocument doc;
                        const DeserializationError err = deserializeJson(doc, rawManifest);
                        if (err) {
                            copyBounded(entry.manifest.id, sizeof(entry.manifest.id), folderName);
                            copyBounded(entry.manifest.name, sizeof(entry.manifest.name),
                                        folderName);
                            copyBounded(entry.statusReason, sizeof(entry.statusReason),
                                        "JSON PARSE ERROR");
                            ++count_;
                        } else {
                            entry.manifest.schemaVersion = doc["schema_version"] | 0;
                            copyBounded(entry.manifest.id, sizeof(entry.manifest.id),
                                        doc["id"] | "");
                            copyBounded(entry.manifest.name, sizeof(entry.manifest.name),
                                        doc["name"] | entry.manifest.id);
                            copyBounded(entry.manifest.version, sizeof(entry.manifest.version),
                                        doc["version"] | "0.1.0");
                            copyBounded(entry.manifest.target, sizeof(entry.manifest.target),
                                        doc["target"] | "");
                            copyBounded(entry.manifest.binary, sizeof(entry.manifest.binary),
                                        doc["binary"] | "");
                            entry.manifest.sdkVersion = doc["sdk_version"] | 0;
                            entry.manifest.size = doc["size"] | 0U;
                            copyBounded(entry.manifest.sha256, sizeof(entry.manifest.sha256),
                                        doc["sha256"] | "");
                            copyBounded(entry.manifest.category, sizeof(entry.manifest.category),
                                        doc["category"] | "");
                            entry.manifest.externalDisplay = doc["external_display"] | true;
                            entry.manifest.internalDisplay = doc["internal_display"] | true;

                            char errMsg[40] = {0};
                            if (!validateManifestFields(entry.manifest, errMsg, sizeof(errMsg))) {
                                copyBounded(entry.statusReason, sizeof(entry.statusReason), errMsg);
                            } else {
                                std::snprintf(entry.binPath, sizeof(entry.binPath), "%s/%s",
                                              entry.dirPath, entry.manifest.binary);
                                File bf = SD.open(entry.binPath, FILE_READ);
                                if (!bf || bf.isDirectory()) {
                                    if (bf) bf.close();
                                    copyBounded(entry.statusReason, sizeof(entry.statusReason),
                                                "MISSING BINARY");
                                } else if (bf.size() != entry.manifest.size) {
                                    bf.close();
                                    copyBounded(entry.statusReason, sizeof(entry.statusReason),
                                                "SIZE MISMATCH");
                                } else {
                                    uint8_t magic = 0;
                                    const size_t n = bf.read(&magic, 1);
                                    bf.close();
                                    if (n != 1 || magic != kEspImageMagic) {
                                        copyBounded(entry.statusReason, sizeof(entry.statusReason),
                                                    "BAD ESP IMAGE MAGIC");
                                    } else {
                                        entry.valid = true;
                                        copyBounded(entry.statusReason, sizeof(entry.statusReason),
                                                    "READY");
                                    }
                                }
                            }
                            ++count_;
                        }
                    }
                }
            }
            child = appsDir.openNextFile();
        }
        appsDir.close();
    }

    std::sort(entries_, entries_ + count_, [](const CatalogueEntry& a, const CatalogueEntry& b) {
        if (a.valid != b.valid) return a.valid;
        return compareIgnoreCase(a.manifest.name, b.manifest.name) < 0;
    });
    refreshInstalledFlags();
    phase_ = InstallPhase::Idle;
    return true;
}

bool AppInstaller::install(size_t index,
                           bool launchAfter,
                           InstallProgressCallback progressCb,
                           void* progressCtx) {
    lastError_[0] = '\0';
    if (index >= count_ || !entries_[index].valid) {
        setError("Selected package is not valid");
        phase_ = InstallPhase::Failed;
        return false;
    }
    if (!storage_ || !storage_->isMounted()) {
        setError("SD card is not mounted");
        phase_ = InstallPhase::Failed;
        return false;
    }

    const CatalogueEntry& entry = entries_[index];
    uint8_t expectedDigest[32];
    if (!parseSha256Hex(entry.manifest.sha256, expectedDigest)) {
        setError("Invalid manifest SHA-256");
        phase_ = InstallPhase::Failed;
        return false;
    }

    const esp_partition_t* ota0 = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, "ota_0");
    if (!ota0 || entry.manifest.size > ota0->size) {
        setError("ota_0 partition missing or too small");
        phase_ = InstallPhase::Failed;
        return false;
    }

    File binFile;
    {
        SpiBusLock lock(storage_->spiMutex());
        if (!lock.locked()) {
            setError("SD bus busy");
            phase_ = InstallPhase::Failed;
            return false;
        }
        binFile = SD.open(entry.binPath, FILE_READ);
        if (!binFile || binFile.isDirectory() || binFile.size() != entry.manifest.size) {
            if (binFile) binFile.close();
            setError("Binary missing or size changed");
            phase_ = InstallPhase::Failed;
            return false;
        }
    }

    esp_ota_handle_t otaHandle = 0;
    const esp_err_t beginErr = esp_ota_begin(ota0, entry.manifest.size, &otaHandle);
    if (beginErr != ESP_OK) {
        SpiBusLock lock(storage_->spiMutex());
        binFile.close();
        setError("esp_ota_begin failed");
        phase_ = InstallPhase::Failed;
        return false;
    }

    phase_ = InstallPhase::ErasingAndWriting;
    if (progressCb) {
        progressCb(phase_, entry.manifest.name, 0, entry.manifest.size, progressCtx);
    }

    uint8_t buffer[kChunkSize];
    mbedtls_sha256_context shaCtx;
    mbedtls_sha256_init(&shaCtx);
    mbedtls_sha256_starts_ret(&shaCtx, 0);

    uint32_t writtenTotal = 0;
    uint32_t lastProgressMs = millis();
    bool writeFailed = false;

    while (writtenTotal < entry.manifest.size) {
        size_t bytesRead = 0;
        {
            SpiBusLock lock(storage_->spiMutex());
            if (!lock.locked()) {
                writeFailed = true;
                setError("SD read lock timeout");
                break;
            }
            const size_t toRead = std::min<size_t>(sizeof(buffer),
                                                   entry.manifest.size - writtenTotal);
            bytesRead = binFile.read(buffer, toRead);
        }
        if (bytesRead == 0) {
            writeFailed = true;
            setError("Unexpected EOF reading SD binary");
            break;
        }

        mbedtls_sha256_update_ret(&shaCtx, buffer, bytesRead);
        if (esp_ota_write(otaHandle, buffer, bytesRead) != ESP_OK) {
            writeFailed = true;
            setError("esp_ota_write failed");
            break;
        }
        writtenTotal += static_cast<uint32_t>(bytesRead);

        const uint32_t now = millis();
        if (progressCb && (now - lastProgressMs >= 150 || writtenTotal == entry.manifest.size)) {
            lastProgressMs = now;
            progressCb(phase_, entry.manifest.name, writtenTotal, entry.manifest.size, progressCtx);
        }
        delay(0);
    }

    {
        SpiBusLock lock(storage_->spiMutex());
        binFile.close();
    }

    uint8_t sdDigest[32];
    mbedtls_sha256_finish_ret(&shaCtx, sdDigest);
    mbedtls_sha256_free(&shaCtx);

    if (writeFailed) {
        esp_ota_abort(otaHandle);
        phase_ = InstallPhase::Failed;
        return false;
    }
    if (!digestsEqual(sdDigest, expectedDigest)) {
        esp_ota_abort(otaHandle);
        setError("SD binary SHA-256 mismatch");
        phase_ = InstallPhase::Failed;
        return false;
    }
    if (esp_ota_end(otaHandle) != ESP_OK) {
        setError("ESP32 image validation failed");
        phase_ = InstallPhase::Failed;
        return false;
    }

    // Full flash readback SHA-256 verification of ota_0 before arming boot.
    phase_ = InstallPhase::VerifyingReadback;
    if (progressCb) {
        progressCb(phase_, entry.manifest.name, 0, entry.manifest.size, progressCtx);
    }

    mbedtls_sha256_init(&shaCtx);
    mbedtls_sha256_starts_ret(&shaCtx, 0);
    uint32_t verifiedTotal = 0;
    lastProgressMs = millis();

    while (verifiedTotal < entry.manifest.size) {
        const size_t chunk = std::min<size_t>(sizeof(buffer),
                                              entry.manifest.size - verifiedTotal);
        if (esp_partition_read(ota0, verifiedTotal, buffer, chunk) != ESP_OK) {
            mbedtls_sha256_free(&shaCtx);
            setError("ota_0 readback failed");
            phase_ = InstallPhase::Failed;
            return false;
        }
        mbedtls_sha256_update_ret(&shaCtx, buffer, chunk);
        verifiedTotal += static_cast<uint32_t>(chunk);
        const uint32_t now = millis();
        if (progressCb && (now - lastProgressMs >= 150 || verifiedTotal == entry.manifest.size)) {
            lastProgressMs = now;
            progressCb(phase_, entry.manifest.name, verifiedTotal, entry.manifest.size, progressCtx);
        }
        delay(0);
    }

    uint8_t flashDigest[32];
    mbedtls_sha256_finish_ret(&shaCtx, flashDigest);
    mbedtls_sha256_free(&shaCtx);

    if (!digestsEqual(flashDigest, expectedDigest)) {
        setError("ota_0 readback SHA-256 mismatch");
        phase_ = InstallPhase::Failed;
        return false;
    }

    saveInstalledMetadata(entry.manifest);
    phase_ = InstallPhase::Complete;

    if (launchAfter) {
        if (!AppLifecycle::launchOtaPartition("ota_0")) {
            setError("Failed to arm ota_0 boot partition");
            phase_ = InstallPhase::Failed;
            return false;
        }
    }
    return true;
}

bool AppInstaller::launchInstalled() {
    lastError_[0] = '\0';
    if (!hasInstalledApp()) {
        setError("No installed app in ota_0");
        return false;
    }
    if (!AppLifecycle::launchOtaPartition("ota_0")) {
        setError("Failed to boot ota_0");
        return false;
    }
    return true;
}

}  // namespace cardputer_os
