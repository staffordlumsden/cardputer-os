#include "FileServerManager.h"

#include <SD.h>
#include <esp_system.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>

#include "FileServerHtml.h"

namespace cardputer_os {

namespace {

constexpr size_t kQueryCapacity = 768;
constexpr size_t kFormCapacity = 1024;

struct DirEntry {
    char name[kFileServerMaxName + 1] = {0};
    bool isDir = false;
    uint64_t size = 0;
};

void copyBounded(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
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

const char* baseNameOf(const char* path) {
    if (!path) return "file";
    const char* slash = std::strrchr(path, '/');
    return slash ? slash + 1 : path;
}

bool headerValue(httpd_req_t* request, const char* name, char* out, size_t outCap) {
    if (!request || !name || !out || outCap == 0) return false;
    const size_t length = httpd_req_get_hdr_value_len(request, name);
    if (length == 0 || length >= outCap) return false;
    return httpd_req_get_hdr_value_str(request, name, out, outCap) == ESP_OK;
}

String headerString(httpd_req_t* request, const char* name) {
    char value[256] = {0};
    return headerValue(request, name, value, sizeof(value)) ? String(value) : String();
}

bool queryRaw(httpd_req_t* request,
              const char* key,
              char* out,
              size_t outCap) {
    if (!request || !key || !out || outCap == 0) return false;
    const size_t length = httpd_req_get_url_query_len(request);
    if (length == 0 || length >= kQueryCapacity) return false;
    char query[kQueryCapacity] = {0};
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) {
        return false;
    }
    return httpd_query_key_value(query, key, out, outCap) == ESP_OK;
}

bool queryDecoded(httpd_req_t* request,
                  const char* key,
                  char* out,
                  size_t outCap) {
    char raw[kQueryCapacity] = {0};
    return queryRaw(request, key, raw, sizeof(raw)) &&
           urlDecodeSafe(raw, out, outCap);
}

bool readBody(httpd_req_t* request, char* out, size_t outCap) {
    if (!request || !out || outCap == 0) return false;
    const size_t length = request->content_len;
    if (length >= outCap) return false;
    size_t receivedTotal = 0;
    unsigned timeouts = 0;
    while (receivedTotal < length) {
        const int received = httpd_req_recv(
            request, out + receivedTotal, length - receivedTotal);
        if (received == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 4) continue;
        if (received <= 0) return false;
        timeouts = 0;
        receivedTotal += static_cast<size_t>(received);
    }
    out[receivedTotal] = '\0';
    return true;
}

bool formRaw(const char* body, const char* key, char* out, size_t outCap) {
    if (!body || !key || !out || outCap == 0) return false;
    return httpd_query_key_value(body, key, out, outCap) == ESP_OK;
}

bool formDecoded(const char* body,
                 const char* key,
                 char* out,
                 size_t outCap) {
    char raw[kFormCapacity] = {0};
    return formRaw(body, key, raw, sizeof(raw)) && urlDecodeSafe(raw, out, outCap);
}

bool parseCookieToken(const String& cookieHeader,
                      const char* key,
                      char* out,
                      size_t outCap) {
    if (!key || !out || outCap == 0) return false;
    const size_t keyLen = std::strlen(key);
    const char* raw = cookieHeader.c_str();
    while (*raw) {
        while (*raw == ' ' || *raw == ';') ++raw;
        if (std::strncmp(raw, key, keyLen) == 0 && raw[keyLen] == '=') {
            const char* valueStart = raw + keyLen + 1;
            const char* valueEnd = std::strchr(valueStart, ';');
            const size_t length = valueEnd ? static_cast<size_t>(valueEnd - valueStart)
                                           : std::strlen(valueStart);
            if (length >= outCap) return false;
            std::memcpy(out, valueStart, length);
            out[length] = '\0';
            return true;
        }
        const char* next = std::strchr(raw, ';');
        if (!next) break;
        raw = next + 1;
    }
    return false;
}

const char* statusText(int code) {
    switch (code) {
        case 200: return "200 OK";
        case 201: return "201 Created";
        case 303: return "303 See Other";
        case 400: return "400 Bad Request";
        case 401: return "401 Unauthorized";
        case 404: return "404 Not Found";
        case 409: return "409 Conflict";
        case 423: return "423 Locked";
        case 500: return "500 Internal Server Error";
        case 503: return "503 Service Unavailable";
        default: return "500 Internal Server Error";
    }
}

esp_err_t sendText(httpd_req_t* request,
                   int code,
                   const char* type,
                   const char* body) {
    httpd_resp_set_status(request, statusText(code));
    httpd_resp_set_type(request, type);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, body, body ? std::strlen(body) : 0);
}

}  // namespace

void FileServerManager::begin(StorageManager& storage) {
    storage_ = &storage;
    sdStatsValid_ = false;
    regenerateAccessCode();
}

void FileServerManager::regenerateAccessCode() {
    const uint32_t value = esp_random() % 100000000UL;
    std::snprintf(accessCode_, sizeof(accessCode_), "%08lu",
                  static_cast<unsigned long>(value));
    ++revision_;
}

void FileServerManager::setRequireAccessCode(bool required) {
    if (requireAccessCode_ != required) {
        requireAccessCode_ = required;
        ++revision_;
    }
}

void FileServerManager::requestCancel() {
    cancelRequested_ = true;
}

bool FileServerManager::start(uint16_t port) {
    if (running_) return true;
    port_ = port;
    cancelRequested_ = false;
    lastError_[0] = '\0';
    activeFile_[0] = '\0';
    transferDone_ = 0;
    transferTotal_ = 0;
    sdStatsValid_ = false;
    copyBounded(lastEvent_, sizeof(lastEvent_), "READY");

    requestMutex_ = xSemaphoreCreateMutex();
    if (!requestMutex_) {
        setError("Failed to create HTTP mutex");
        state_ = FileServerState::Error;
        return false;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = port_;
    config.stack_size = 16384;
    config.max_uri_handlers = 16;
    config.max_open_sockets = 2;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 10;

    if (httpd_start(&server_, &config) != ESP_OK) {
        server_ = nullptr;
        vSemaphoreDelete(requestMutex_);
        requestMutex_ = nullptr;
        setError("Failed to start HTTP server");
        state_ = FileServerState::Error;
        return false;
    }
    if (!registerRoutes()) {
        httpd_stop(server_);
        server_ = nullptr;
        vSemaphoreDelete(requestMutex_);
        requestMutex_ = nullptr;
        setError("Failed to register HTTP routes");
        state_ = FileServerState::Error;
        return false;
    }

    running_ = true;
    state_ = FileServerState::Listening;
    ++revision_;
    return true;
}

void FileServerManager::stop() {
    cancelRequested_ = true;
    running_ = false;
    if (server_) {
        httpd_stop(server_);
        server_ = nullptr;
    }
    if (uploadActive_) {
        SpiBusLock lock(storage_ ? storage_->spiMutex() : nullptr);
        if (uploadFile_) uploadFile_.close();
        uploadActive_ = false;
    }
    if (requestMutex_) {
        vSemaphoreDelete(requestMutex_);
        requestMutex_ = nullptr;
    }
    cancelRequested_ = false;
    state_ = FileServerState::Stopped;
    activeFile_[0] = '\0';
    transferDone_ = 0;
    transferTotal_ = 0;
    ++revision_;
}

void FileServerManager::update() {
    // esp_http_server owns its request task; no main-loop polling is required.
}

bool FileServerManager::registerRoutes() {
    struct RouteSpec {
        const char* uri;
        httpd_method_t method;
        RouteId id;
    };
    const RouteSpec specs[] = {
        {"/", HTTP_GET, RouteId::Root},
        {"/health", HTTP_GET, RouteId::Health},
        {"/unlock", HTTP_POST, RouteId::Unlock},
        {"/lock", HTTP_POST, RouteId::Lock},
        {"/api/list", HTTP_GET, RouteId::List},
        {"/api/download", HTTP_GET, RouteId::Download},
        {"/api/upload", HTTP_POST, RouteId::Upload},
        {"/api/mkdir", HTTP_POST, RouteId::Mkdir},
        {"/api/delete", HTTP_POST, RouteId::Delete},
        {"/api/status", HTTP_GET, RouteId::Status},
    };

    for (const RouteSpec& spec : specs) {
        RouteBinding& binding = routeBindings_[static_cast<size_t>(spec.id)];
        binding.manager = this;
        binding.route = spec.id;
        httpd_uri_t uri = {};
        uri.uri = spec.uri;
        uri.method = spec.method;
        uri.handler = dispatchThunk;
        uri.user_ctx = &binding;
        if (httpd_register_uri_handler(server_, &uri) != ESP_OK) return false;
    }
    return true;
}

esp_err_t FileServerManager::dispatchThunk(httpd_req_t* request) {
    auto* binding = static_cast<RouteBinding*>(request->user_ctx);
    return binding && binding->manager
               ? binding->manager->dispatch(binding->route, request)
               : ESP_FAIL;
}

esp_err_t FileServerManager::dispatch(RouteId route, httpd_req_t* request) {
    if (requestMutex_) xSemaphoreTake(requestMutex_, portMAX_DELAY);
    esp_err_t result = ESP_FAIL;
    switch (route) {
        case RouteId::Root: result = handleRoot(request); break;
        case RouteId::Health: result = handleHealth(request); break;
        case RouteId::Unlock: result = handleUnlock(request); break;
        case RouteId::Lock: result = handleLock(request); break;
        case RouteId::List: result = handleList(request); break;
        case RouteId::Download: result = handleDownload(request); break;
        case RouteId::Upload: result = handleUpload(request); break;
        case RouteId::Mkdir: result = handleMkdir(request); break;
        case RouteId::Delete: result = handleDelete(request); break;
        case RouteId::Status: result = handleStatus(request); break;
        default: break;
    }
    if (requestMutex_) xSemaphoreGive(requestMutex_);
    return result;
}

bool FileServerManager::isAuthorized(httpd_req_t* request) {
    if (!requireAccessCode_) return true;

    char value[256] = {0};
    if (headerValue(request, "X-Access-Code", value, sizeof(value)) &&
        constantTimeEquals(value, accessCode_)) {
        return true;
    }

    const String cookie = headerString(request, "Cookie");
    char token[32] = {0};
    if (!cookie.isEmpty() &&
        parseCookieToken(cookie, "adv_fs_auth", token, sizeof(token)) &&
        constantTimeEquals(token, accessCode_)) {
        return true;
    }

    char code[32] = {0};
    if (queryRaw(request, "code", code, sizeof(code)) &&
        constantTimeEquals(code, accessCode_)) {
        return true;
    }
    return false;
}

esp_err_t FileServerManager::sendJson(httpd_req_t* request,
                                      int code,
                                      const String& body) {
    httpd_resp_set_status(request, statusText(code));
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, body.c_str(), body.length());
}

esp_err_t FileServerManager::sendJsonError(httpd_req_t* request,
                                           int code,
                                           const char* message) {
    char escaped[160] = {0};
    jsonEscape(message ? message : "Error", escaped, sizeof(escaped));
    char body[200] = {0};
    std::snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", escaped);
    return sendJson(request, code, String(body));
}

esp_err_t FileServerManager::handleRoot(httpd_req_t* request) {
    const bool authorized = isAuthorized(request);
    Serial.printf("[files] HTTP GET / auth=%s\n", authorized ? "yes" : "code");
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const char* html = authorized ? kFileServerIndexHtml : kFileServerUnlockHtml;
    return httpd_resp_send(request, html, strlen_P(html));
}

esp_err_t FileServerManager::handleHealth(httpd_req_t* request) {
    return sendText(request, 200, "text/plain; charset=utf-8",
                    "ADV FILE SERVER OK\n");
}

esp_err_t FileServerManager::handleUnlock(httpd_req_t* request) {
    char body[kFormCapacity] = {0};
    char code[32] = {0};
    if (!readBody(request, body, sizeof(body)) ||
        !formRaw(body, "code", code, sizeof(code))) {
        return sendJsonError(request, 400, "Invalid access code");
    }
    if (!constantTimeEquals(code, accessCode_)) {
        httpd_resp_set_status(request, "303 See Other");
        httpd_resp_set_hdr(request, "Location", "/?err=1");
        return httpd_resp_send(request, "", 0);
    }
    char cookie[128] = {0};
    std::snprintf(cookie, sizeof(cookie),
                  "adv_fs_auth=%s; Path=/; HttpOnly; SameSite=Lax", accessCode_);
    httpd_resp_set_status(request, "303 See Other");
    httpd_resp_set_hdr(request, "Set-Cookie", cookie);
    httpd_resp_set_hdr(request, "Location", "/");
    setEvent("SESSION UNLOCKED");
    return httpd_resp_send(request, "", 0);
}

esp_err_t FileServerManager::handleLock(httpd_req_t* request) {
    httpd_resp_set_hdr(request, "Set-Cookie",
                       "adv_fs_auth=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
    setEvent("SESSION LOCKED");
    return sendJson(request, 200, String("{\"ok\":true}"));
}

esp_err_t FileServerManager::handleList(httpd_req_t* request) {
    if (!isAuthorized(request)) return sendJsonError(request, 401, "Unauthorized");
    if (!storage_ || !storage_->isMounted()) {
        return sendJsonError(request, 503, "SD card not mounted");
    }

    char rawPath[kFileServerMaxPath + 1] = "/";
    if (!queryDecoded(request, "path", rawPath, sizeof(rawPath))) {
        const size_t length = httpd_req_get_url_query_len(request);
        if (length > 0) return sendJsonError(request, 400, "Invalid path encoding");
        copyBounded(rawPath, sizeof(rawPath), "/");
    }
    char cleanPath[kFileServerMaxPath + 1] = {0};
    if (!normalizeSdPath(rawPath, cleanPath, sizeof(cleanPath))) {
        return sendJsonError(request, 400, "Invalid path");
    }
    char parentPath[kFileServerMaxPath + 1] = {0};
    parentSdPath(cleanPath, parentPath, sizeof(parentPath));

    std::vector<DirEntry> entries;
    bool truncated = false;
    uint64_t totalBytes = 0;
    uint64_t usedBytes = 0;
    {
        SpiBusLock lock(storage_->spiMutex());
        if (!lock.locked()) return sendJsonError(request, 503, "SD bus busy");
        File directory = SD.open(cleanPath);
        if (!directory || !directory.isDirectory()) {
            if (directory) directory.close();
            return sendJsonError(request, 404, "Folder not found");
        }
        File child = directory.openNextFile();
        while (child) {
            char name[kFileServerMaxName + 1] = {0};
            const char* rawName = baseNameOf(child.name());
            const bool isDir = child.isDirectory();
            const uint64_t size = isDir ? 0 : child.size();
            copyBounded(name, sizeof(name), rawName);
            child.close();
            child = directory.openNextFile();
            if (name[0] == '\0' || name[0] == '.' || std::strncmp(name, "._", 2) == 0) {
                continue;
            }
            if (entries.size() >= kMaxDirEntries) {
                truncated = true;
                break;
            }
            DirEntry entry;
            copyBounded(entry.name, sizeof(entry.name), name);
            entry.isDir = isDir;
            entry.size = size;
            entries.push_back(entry);
        }
        directory.close();
        if (!sdStatsValid_) {
            cachedTotalBytes_ = SD.totalBytes();
            cachedUsedBytes_ = SD.usedBytes();
            sdStatsValid_ = true;
        }
        totalBytes = cachedTotalBytes_;
        usedBytes = cachedUsedBytes_;
    }

    std::sort(entries.begin(), entries.end(), [](const DirEntry& a, const DirEntry& b) {
        if (a.isDir != b.isDir) return a.isDir;
        return compareIgnoreCase(a.name, b.name) < 0;
    });

    char escapedPath[kFileServerMaxPath * 2 + 1] = {0};
    char escapedParent[kFileServerMaxPath * 2 + 1] = {0};
    jsonEscape(cleanPath, escapedPath, sizeof(escapedPath));
    jsonEscape(parentPath, escapedParent, sizeof(escapedParent));

    String json;
    json.reserve(512 + entries.size() * 64);
    json += "{\"ok\":true,\"path\":\"";
    json += escapedPath;
    json += "\",\"parent\":\"";
    json += escapedParent;
    json += "\",\"authRequired\":";
    json += requireAccessCode_ ? "true" : "false";
    json += ",\"truncated\":";
    json += truncated ? "true" : "false";
    json += ",\"totalBytes\":";
    json += String(static_cast<unsigned long long>(totalBytes));
    json += ",\"usedBytes\":";
    json += String(static_cast<unsigned long long>(usedBytes));
    json += ",\"entries\":[";

    char escapedName[kFileServerMaxName * 2 + 1] = {0};
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i > 0) json += ',';
        jsonEscape(entries[i].name, escapedName, sizeof(escapedName));
        json += "{\"name\":\"";
        json += escapedName;
        json += "\",\"isDir\":";
        json += entries[i].isDir ? "true" : "false";
        json += ",\"size\":";
        json += String(static_cast<unsigned long long>(entries[i].size));
        json += '}';
    }
    json += "]}";
    return sendJson(request, 200, json);
}

esp_err_t FileServerManager::handleDownload(httpd_req_t* request) {
    if (!isAuthorized(request)) return sendText(request, 401, "text/plain", "Unauthorized");
    if (!storage_ || !storage_->isMounted()) {
        return sendText(request, 503, "text/plain", "SD card not mounted");
    }

    char rawPath[kFileServerMaxPath + 1] = {0};
    char cleanPath[kFileServerMaxPath + 1] = {0};
    if (!queryDecoded(request, "path", rawPath, sizeof(rawPath)) ||
        !normalizeSdPath(rawPath, cleanPath, sizeof(cleanPath)) ||
        std::strcmp(cleanPath, "/") == 0) {
        return sendText(request, 400, "text/plain", "Invalid file path");
    }

    File file;
    uint64_t fileSize = 0;
    {
        SpiBusLock lock(storage_->spiMutex());
        if (!lock.locked()) return sendText(request, 503, "text/plain", "SD bus busy");
        file = SD.open(cleanPath, FILE_READ);
        if (!file || file.isDirectory()) {
            if (file) file.close();
            return sendText(request, 404, "text/plain", "File not found");
        }
        fileSize = file.size();
    }

    const char* name = baseNameOf(cleanPath);
    char disposition[kFileServerMaxName + 48] = {0};
    std::snprintf(disposition, sizeof(disposition),
                  "attachment; filename=\"%s\"", name);
    httpd_resp_set_type(request, guessMimeType(name));
    httpd_resp_set_hdr(request, "Content-Disposition", disposition);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");

    cancelRequested_ = false;
    state_ = FileServerState::Downloading;
    copyBounded(activeFile_, sizeof(activeFile_), name);
    transferDone_ = 0;
    transferTotal_ = fileSize;
    ++revision_;

    uint8_t buffer[kChunkSize];
    bool failed = false;
    while (transferDone_ < fileSize) {
        if (cancelRequested_) break;
        size_t bytesRead = 0;
        {
            SpiBusLock lock(storage_->spiMutex());
            if (!lock.locked()) {
                failed = true;
                break;
            }
            bytesRead = file.read(buffer, sizeof(buffer));
        }
        if (bytesRead == 0) {
            failed = true;
            break;
        }
        if (httpd_resp_send_chunk(request, reinterpret_cast<const char*>(buffer),
                                  bytesRead) != ESP_OK) {
            failed = true;
            break;
        }
        transferDone_ += bytesRead;
        const uint32_t now = millis();
        if (now - lastProgressRevisionMs_ >= 200) {
            lastProgressRevisionMs_ = now;
            ++revision_;
        }
    }
    {
        SpiBusLock lock(storage_->spiMutex());
        if (file) file.close();
    }

    state_ = FileServerState::Listening;
    cancelRequested_ = false;
    if (failed) {
        activeFile_[0] = '\0';
        ++revision_;
        setError("Download connection interrupted");
        return ESP_FAIL;
    }
    const esp_err_t endResult = httpd_resp_send_chunk(request, nullptr, 0);
    ++transferCount_;
    char sizeText[24] = {0};
    formatByteSize(transferDone_, sizeText, sizeof(sizeText));
    char event[64] = {0};
    std::snprintf(event, sizeof(event), "DN: %s (%s)", activeFile_, sizeText);
    setEvent(event);
    activeFile_[0] = '\0';
    ++revision_;
    return endResult;
}

esp_err_t FileServerManager::handleUpload(httpd_req_t* request) {
    if (!isAuthorized(request)) return sendJsonError(request, 401, "Unauthorized");
    if (!storage_ || !storage_->isMounted()) {
        return sendJsonError(request, 503, "SD card not mounted");
    }
    if (request->content_len == 0) {
        return sendJsonError(request, 400, "Empty upload");
    }

    char directory[kFileServerMaxPath + 1] = "/";
    char filename[kFileServerMaxName + 1] = {0};
    if (httpd_req_get_url_query_len(request) > 0 &&
        !queryDecoded(request, "path", directory, sizeof(directory))) {
        return sendJsonError(request, 400, "Invalid directory path");
    }
    char encodedName[kFileServerMaxName * 3 + 1] = {0};
    if (!queryRaw(request, "filename", encodedName, sizeof(encodedName)) ||
        !urlDecodeSafe(encodedName, filename, sizeof(filename)) ||
        !isValidEntryName(filename)) {
        return sendJsonError(request, 400, "Invalid filename");
    }

    if (!joinSdPath(directory, filename, uploadPath_, sizeof(uploadPath_))) {
        return sendJsonError(request, 400, "Invalid upload path");
    }
    copyBounded(uploadName_, sizeof(uploadName_), filename);

    {
        SpiBusLock lock(storage_->spiMutex());
        if (!lock.locked()) return sendJsonError(request, 503, "SD bus busy");
        File existing = SD.open(uploadPath_, FILE_READ);
        if (existing && existing.isDirectory()) {
            existing.close();
            return sendJsonError(request, 409, "Target is a directory");
        }
        if (existing) existing.close();
        if (SD.exists(uploadPath_)) SD.remove(uploadPath_);
        uploadFile_ = SD.open(uploadPath_, FILE_WRITE);
        if (!uploadFile_) return sendJsonError(request, 500, "Failed to open SD file");
    }

    uploadActive_ = true;
    cancelRequested_ = false;
    state_ = FileServerState::Uploading;
    copyBounded(activeFile_, sizeof(activeFile_), uploadName_);
    transferDone_ = 0;
    transferTotal_ = request->content_len;
    lastProgressRevisionMs_ = millis();
    ++revision_;
    Serial.printf("[files] upload start %s (%llu bytes)\n", uploadPath_,
                  static_cast<unsigned long long>(request->content_len));

    uint8_t buffer[kChunkSize];
    bool failed = false;
    unsigned timeouts = 0;
    while (transferDone_ < transferTotal_) {
        if (cancelRequested_) {
            failed = true;
            break;
        }
        const size_t wanted = std::min<size_t>(sizeof(buffer), transferTotal_ - transferDone_);
        const int received = httpd_req_recv(
            request, reinterpret_cast<char*>(buffer), wanted);
        if (received == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 4) continue;
        if (received <= 0) {
            failed = true;
            break;
        }
        timeouts = 0;
        size_t written = 0;
        {
            SpiBusLock lock(storage_->spiMutex());
            if (!lock.locked()) {
                failed = true;
                break;
            }
            written = uploadFile_.write(buffer, static_cast<size_t>(received));
        }
        if (written != static_cast<size_t>(received)) {
            failed = true;
            break;
        }
        transferDone_ += written;
        const uint32_t now = millis();
        if (now - lastProgressRevisionMs_ >= 200) {
            lastProgressRevisionMs_ = now;
            ++revision_;
        }
    }

    {
        SpiBusLock lock(storage_->spiMutex());
        if (uploadFile_) uploadFile_.close();
        if (failed && SD.exists(uploadPath_)) SD.remove(uploadPath_);
    }
    uploadActive_ = false;
    cancelRequested_ = false;
    state_ = FileServerState::Listening;
    activeFile_[0] = '\0';
    if (failed) {
        ++revision_;
        setError("Upload connection interrupted");
        return sendJsonError(request, 500, "Upload connection interrupted");
    }
    sdStatsValid_ = false;
    ++transferCount_;
    char event[64] = {0};
    std::snprintf(event, sizeof(event), "UP: %s", uploadName_);
    setEvent(event);
    String body = String("{\"ok\":true,\"bytes\":") +
                  String(static_cast<unsigned long long>(transferDone_)) + "}";
    ++revision_;
    return sendJson(request, 201, body);
}

esp_err_t FileServerManager::handleMkdir(httpd_req_t* request) {
    if (!isAuthorized(request)) return sendJsonError(request, 401, "Unauthorized");
    if (!storage_ || !storage_->isMounted()) {
        return sendJsonError(request, 503, "SD card not mounted");
    }
    char body[kFormCapacity] = {0};
    if (!readBody(request, body, sizeof(body))) {
        return sendJsonError(request, 400, "Invalid request");
    }
    char directory[kFileServerMaxPath + 1] = "/";
    char name[kFileServerMaxName + 1] = {0};
    if (!formDecoded(body, "path", directory, sizeof(directory)) ||
        !formDecoded(body, "name", name, sizeof(name)) || !isValidEntryName(name)) {
        return sendJsonError(request, 400, "Invalid folder name");
    }
    char target[kFileServerMaxPath + 1] = {0};
    if (!joinSdPath(directory, name, target, sizeof(target))) {
        return sendJsonError(request, 400, "Unsafe folder name");
    }

    bool exists = false;
    bool created = false;
    {
        SpiBusLock lock(storage_->spiMutex());
        if (!lock.locked()) return sendJsonError(request, 503, "SD bus busy");
        exists = SD.exists(target);
        if (!exists) created = SD.mkdir(target);
    }
    if (exists) return sendJsonError(request, 409, "Already exists");
    if (!created) return sendJsonError(request, 500, "Failed to create folder");
    sdStatsValid_ = false;
    char event[64] = {0};
    std::snprintf(event, sizeof(event), "MKDIR: %s", name);
    setEvent(event);
    return sendJson(request, 200, String("{\"ok\":true}"));
}

esp_err_t FileServerManager::handleDelete(httpd_req_t* request) {
    if (!isAuthorized(request)) return sendJsonError(request, 401, "Unauthorized");
    if (!storage_ || !storage_->isMounted()) {
        return sendJsonError(request, 503, "SD card not mounted");
    }
    char body[kFormCapacity] = {0};
    if (!readBody(request, body, sizeof(body))) {
        return sendJsonError(request, 400, "Invalid request");
    }
    char rawPath[kFileServerMaxPath + 1] = {0};
    char target[kFileServerMaxPath + 1] = {0};
    if (!formDecoded(body, "path", rawPath, sizeof(rawPath)) ||
        !normalizeSdPath(rawPath, target, sizeof(target)) ||
        std::strcmp(target, "/") == 0) {
        return sendJsonError(request, 400, "Cannot delete root");
    }

    bool found = false;
    bool removed = false;
    {
        SpiBusLock lock(storage_->spiMutex());
        if (!lock.locked()) return sendJsonError(request, 503, "SD bus busy");
        found = SD.exists(target);
        if (found) removed = removeEntryRecursive(target, 0);
    }
    if (!found) return sendJsonError(request, 404, "Not found");
    if (!removed) return sendJsonError(request, 500, "Delete failed");
    sdStatsValid_ = false;
    char event[64] = {0};
    std::snprintf(event, sizeof(event), "DEL: %s", baseNameOf(target));
    setEvent(event);
    return sendJson(request, 200, String("{\"ok\":true}"));
}

bool FileServerManager::removeEntryRecursive(const char* path, size_t depth) {
    if (depth > kMaxDeleteDepth || !path || std::strcmp(path, "/") == 0) {
        return false;
    }
    File entry = SD.open(path);
    if (!entry) return false;
    const bool isDir = entry.isDirectory();
    if (!isDir) {
        entry.close();
        return SD.remove(path);
    }

    std::vector<String> children;
    File child = entry.openNextFile();
    while (child) {
        char name[kFileServerMaxName + 1] = {0};
        const char* rawName = baseNameOf(child.name());
        copyBounded(name, sizeof(name), rawName);
        child.close();
        child = entry.openNextFile();
        if (name[0] == '\0') continue;
        char childPath[kFileServerMaxPath + 1] = {0};
        if (!joinSdPath(path, name, childPath, sizeof(childPath))) {
            entry.close();
            return false;
        }
        children.push_back(String(childPath));
    }
    entry.close();

    for (size_t i = 0; i < children.size(); ++i) {
        if (!removeEntryRecursive(children[i].c_str(), depth + 1)) return false;
    }
    return SD.rmdir(path);
}

esp_err_t FileServerManager::handleStatus(httpd_req_t* request) {
    if (!isAuthorized(request)) return sendJsonError(request, 401, "Unauthorized");
    const bool mounted = storage_ && storage_->isMounted();
    uint64_t total = 0;
    uint64_t used = 0;
    if (mounted) {
        SpiBusLock lock(storage_->spiMutex());
        if (lock.locked()) {
            if (!sdStatsValid_) {
                cachedTotalBytes_ = SD.totalBytes();
                cachedUsedBytes_ = SD.usedBytes();
                sdStatsValid_ = true;
            }
            total = cachedTotalBytes_;
            used = cachedUsedBytes_;
        }
    }
    char body[224] = {0};
    std::snprintf(
        body, sizeof(body),
        "{\"ok\":true,\"sdMounted\":%s,\"totalBytes\":%llu,\"usedBytes\":%llu,\"transfers\":%lu}",
        mounted ? "true" : "false",
        static_cast<unsigned long long>(total),
        static_cast<unsigned long long>(used),
        static_cast<unsigned long>(transferCount_));
    return sendJson(request, 200, String(body));
}

void FileServerManager::setEvent(const char* text) {
    copyBounded(lastEvent_, sizeof(lastEvent_), text);
    ++revision_;
}

void FileServerManager::setError(const char* text) {
    copyBounded(lastError_, sizeof(lastError_), text);
    state_ = FileServerState::Error;
    ++revision_;
}

}  // namespace cardputer_os
