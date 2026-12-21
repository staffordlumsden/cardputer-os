#pragma once

#include <Arduino.h>
#include <FS.h>
#include <esp_http_server.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <cstdint>

#include "FileServerPath.h"
#include "StorageManager.h"

namespace cardputer_os {

enum class FileServerState : uint8_t {
    Stopped = 0,
    Listening,
    Uploading,
    Downloading,
    Error,
};

class FileServerManager {
public:
    static constexpr uint16_t kDefaultPort = 80;
    static constexpr size_t kChunkSize = 4096;
    static constexpr size_t kMaxDirEntries = 128;
    static constexpr size_t kMaxDeleteDepth = 8;

    void begin(StorageManager& storage);
    bool start(uint16_t port = kDefaultPort);
    void stop();
    void update();

    void regenerateAccessCode();
    void setRequireAccessCode(bool required);
    bool requireAccessCode() const { return requireAccessCode_; }
    const char* accessCode() const { return accessCode_; }

    void requestCancel();

    bool running() const { return running_; }
    FileServerState state() const { return state_; }
    uint16_t port() const { return port_; }
    uint32_t revision() const { return revision_; }

    const char* activeFile() const { return activeFile_; }
    uint64_t transferDone() const { return transferDone_; }
    uint64_t transferTotal() const { return transferTotal_; }
    uint32_t transferCount() const { return transferCount_; }
    const char* lastEvent() const { return lastEvent_; }
    const char* lastError() const { return lastError_; }

private:
    enum class RouteId : uint8_t {
        Root = 0,
        Health,
        Unlock,
        Lock,
        List,
        Download,
        Upload,
        Mkdir,
        Delete,
        Status,
        Count,
    };

    struct RouteBinding {
        FileServerManager* manager = nullptr;
        RouteId route = RouteId::Root;
    };

    static esp_err_t dispatchThunk(httpd_req_t* request);
    esp_err_t dispatch(RouteId route, httpd_req_t* request);
    bool registerRoutes();

    bool isAuthorized(httpd_req_t* request);
    esp_err_t sendJsonError(httpd_req_t* request, int code, const char* message);
    esp_err_t sendJson(httpd_req_t* request, int code, const String& body);

    esp_err_t handleRoot(httpd_req_t* request);
    esp_err_t handleHealth(httpd_req_t* request);
    esp_err_t handleUnlock(httpd_req_t* request);
    esp_err_t handleLock(httpd_req_t* request);
    esp_err_t handleList(httpd_req_t* request);
    esp_err_t handleDownload(httpd_req_t* request);
    esp_err_t handleUpload(httpd_req_t* request);
    esp_err_t handleMkdir(httpd_req_t* request);
    esp_err_t handleDelete(httpd_req_t* request);
    esp_err_t handleStatus(httpd_req_t* request);

    bool removeEntryRecursive(const char* path, size_t depth);
    void setEvent(const char* text);
    void setError(const char* text);

    StorageManager* storage_ = nullptr;
    httpd_handle_t server_ = nullptr;
    SemaphoreHandle_t requestMutex_ = nullptr;
    RouteBinding routeBindings_[static_cast<size_t>(RouteId::Count)]{};
    bool running_ = false;
    bool requireAccessCode_ = true;
    volatile bool cancelRequested_ = false;
    uint16_t port_ = kDefaultPort;
    FileServerState state_ = FileServerState::Stopped;
    uint32_t revision_ = 0;

    char accessCode_[9] = "00000000";
    char activeFile_[64] = {0};
    uint64_t transferDone_ = 0;
    uint64_t transferTotal_ = 0;
    uint32_t transferCount_ = 0;
    uint32_t lastProgressRevisionMs_ = 0;
    char lastEvent_[64] = "READY";
    char lastError_[80] = {0};
    uint64_t cachedTotalBytes_ = 0;
    uint64_t cachedUsedBytes_ = 0;
    bool sdStatsValid_ = false;

    File uploadFile_;
    char uploadPath_[kFileServerMaxPath + 1] = {0};
    char uploadName_[kFileServerMaxName + 1] = {0};
    bool uploadActive_ = false;
};

}  // namespace cardputer_os
