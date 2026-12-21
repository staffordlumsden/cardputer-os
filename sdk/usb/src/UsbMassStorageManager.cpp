#include "UsbMassStorageManager.h"

#include <algorithm>
#include <cstring>

#include <driver/periph_ctrl.h>
#include <esp_private/usb_phy.h>
#include <soc/periph_defs.h>
#include <soc/rtc_cntl_reg.h>
#include <tusb.h>

namespace {

constexpr uint8_t kUsbItfMsc = 0;
constexpr uint8_t kUsbEpOut = 0x01;
constexpr uint8_t kUsbEpIn = 0x81;
constexpr uint16_t kUsbEpSize = 64;

constexpr tusb_desc_device_t kDeviceDescriptor = {
    sizeof(tusb_desc_device_t), TUSB_DESC_DEVICE, 0x0200,
    0x00, 0x00, 0x00, CFG_TUD_ENDPOINT0_SIZE,
    0x303A, 0x1001, 0x0100, 0x01, 0x02, 0x03, 0x01,
};

constexpr uint8_t kConfigDescriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0,
                          TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN,
                          TUSB_DESC_CONFIG_ATT_SELF_POWERED, 500),
    TUD_MSC_DESCRIPTOR(kUsbItfMsc, 4, kUsbEpOut, kUsbEpIn, kUsbEpSize),
};

const char* const kUsbStrings[] = {
    "", "M5Stack", "ADV Console SD", "ADV-SD", "MSC",
};

void resetUsbPeripheral() {
    REG_CLR_BIT(RTC_CNTL_USB_CONF_REG, RTC_CNTL_IO_MUX_RESET_DISABLE);
    REG_CLR_BIT(RTC_CNTL_USB_CONF_REG, RTC_CNTL_USB_RESET_DISABLE);
    periph_module_reset(PERIPH_USB_MODULE);
    periph_module_enable(PERIPH_USB_MODULE);
}

}  // namespace

extern "C" uint8_t const* tud_descriptor_device_cb(void) {
    return reinterpret_cast<uint8_t const*>(&kDeviceDescriptor);
}

extern "C" uint8_t const* tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return kConfigDescriptor;
}

extern "C" uint16_t const* tud_descriptor_string_cb(uint8_t index,
                                                      uint16_t languageId) {
    (void)languageId;
    static uint16_t descriptor[32];
    uint8_t count = 0;
    if (index == 0) {
        descriptor[1] = 0x0409;
        count = 1;
    } else {
        if (index >= sizeof(kUsbStrings) / sizeof(kUsbStrings[0])) return nullptr;
        const char* value = kUsbStrings[index];
        count = static_cast<uint8_t>(std::min<size_t>(std::strlen(value), 31));
        for (uint8_t i = 0; i < count; ++i) descriptor[1 + i] = value[i];
    }
    descriptor[0] = static_cast<uint16_t>((TUSB_DESC_STRING << 8) |
                                           (2 * count + 2));
    return descriptor;
}

extern "C" uint8_t tud_msc_get_maxlun_cb(void) { return 0; }

extern "C" void tud_msc_inquiry_cb(uint8_t lun,
                                    uint8_t vendorId[8],
                                    uint8_t productId[16],
                                    uint8_t productRevision[4]) {
    (void)lun;
    std::memset(vendorId, ' ', 8);
    std::memset(productId, ' ', 16);
    std::memset(productRevision, ' ', 4);
    std::memcpy(vendorId, "M5Stack", 7);
    std::memcpy(productId, "ADV Console SD", 14);
    std::memcpy(productRevision, "1.0", 3);
}

extern "C" bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    (void)lun;
    return cardputer_os::UsbMassStorageManager::mediaReady();
}

extern "C" void tud_msc_capacity_cb(uint8_t lun,
                                     uint32_t* blockCount,
                                     uint16_t* blockSize) {
    (void)lun;
    *blockCount = cardputer_os::UsbMassStorageManager::sectorCount();
    *blockSize = cardputer_os::UsbMassStorageManager::sectorSize();
}

extern "C" bool tud_msc_start_stop_cb(uint8_t lun,
                                       uint8_t powerCondition,
                                       bool start,
                                       bool loadEject) {
    (void)lun;
    return cardputer_os::UsbMassStorageManager::handleStartStop(
        powerCondition, start, loadEject);
}

extern "C" int32_t tud_msc_read10_cb(uint8_t lun,
                                      uint32_t lba,
                                      uint32_t offset,
                                      void* buffer,
                                      uint32_t size) {
    (void)lun;
    return cardputer_os::UsbMassStorageManager::handleRead(
        lba, offset, buffer, size);
}

extern "C" int32_t tud_msc_write10_cb(uint8_t lun,
                                       uint32_t lba,
                                       uint32_t offset,
                                       uint8_t* buffer,
                                       uint32_t size) {
    (void)lun;
    return cardputer_os::UsbMassStorageManager::handleWrite(
        lba, offset, buffer, size);
}

extern "C" bool tud_msc_is_writable_cb(uint8_t lun) {
    (void)lun;
    return true;
}

extern "C" int32_t tud_msc_scsi_cb(uint8_t lun,
                                    uint8_t const command[16],
                                    void* buffer,
                                    uint16_t bufferSize) {
    (void)buffer;
    (void)bufferSize;
    switch (command[0]) {
        case SCSI_CMD_PREVENT_ALLOW_MEDIUM_REMOVAL:
        case 0x35:  // SYNCHRONIZE CACHE (10), issued by macOS.
            return 0;
        default:
            tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);
            return -1;
    }
}

namespace cardputer_os {

UsbMassStorageManager* UsbMassStorageManager::instance_ = nullptr;

UsbMassStorageManager::UsbMassStorageManager() { instance_ = this; }

void UsbMassStorageManager::begin(StorageManager& storage) { storage_ = &storage; }

bool UsbMassStorageManager::activate() {
    if (active_) return true;
    if (!storage_) {
        setError("USB STORAGE IS NOT INITIALISED");
        return false;
    }
    if (!storage_->beginUsbAccess()) {
        setError("SD CARD NOT AVAILABLE");
        return false;
    }

    active_ = true;
    ejectPending_ = false;
    usbMounted_ = false;
    animationPhase_ = 0;
    lastAnimationMs_ = millis();
    lastError_[0] = '\0';
    setState(UsbStorageState::WaitingForHost);
    if (!beginUsbDevice()) {
        active_ = false;
        storage_->endUsbAccess();
        setError("USB MSC START FAILED");
        return false;
    }
    return true;
}

bool UsbMassStorageManager::deactivate() {
    if (!active_) {
        setState(UsbStorageState::Idle);
        return true;
    }
    if (connected()) return false;

    endUsbDevice();
    const bool remounted = storage_ && storage_->isUsbOwned()
                               ? storage_->endUsbAccess()
                               : true;
    active_ = false;
    ejectPending_ = false;
    if (!remounted) {
        setError("SD REMOUNT FAILED");
        return false;
    }
    setState(UsbStorageState::Idle);
    return true;
}

void UsbMassStorageManager::update() {
    if (!active_) return;

    if (ejectPending_) {
        ejectPending_ = false;
        endUsbDevice();
        if (storage_ && storage_->isUsbOwned() && !storage_->endUsbAccess()) {
            setError("SD REMOUNT FAILED");
            return;
        }
        setState(UsbStorageState::Ejected);
    }

    if (state_ == UsbStorageState::WaitingForHost) {
        const uint32_t now = millis();
        if (now - lastAnimationMs_ >= 180) {
            lastAnimationMs_ = now;
            animationPhase_ = static_cast<uint8_t>((animationPhase_ + 1) % 8);
            revision_++;
        }
    }
}

bool UsbMassStorageManager::beginUsbDevice() {
    Serial.flush();
    Serial.end();
    resetUsbPeripheral();
    vTaskDelay(pdMS_TO_TICKS(20));

    usb_phy_config_t config = {};
    config.controller = USB_PHY_CTRL_OTG;
    config.target = USB_PHY_TARGET_INT;
    config.otg_mode = USB_OTG_MODE_DEVICE;
    config.otg_speed = USB_PHY_SPEED_FULL;
    config.gpio_conf = nullptr;
    usb_phy_handle_t phy = nullptr;
    if (usb_new_phy(&config, &phy) != ESP_OK) {
        Serial.begin(115200);
        return false;
    }
    usbPhy_ = phy;

    if (!tusb_init()) {
        usb_del_phy(phy);
        usbPhy_ = nullptr;
        resetUsbPeripheral();
        Serial.begin(115200);
        return false;
    }
    tud_connect();
    if (xTaskCreate(usbTask, "adv_usb_msc", 4096, this,
                    configMAX_PRIORITIES - 1, &usbTaskHandle_) != pdPASS) {
        tud_disconnect();
        usb_del_phy(phy);
        usbPhy_ = nullptr;
        resetUsbPeripheral();
        Serial.begin(115200);
        return false;
    }
    return true;
}

void UsbMassStorageManager::endUsbDevice() {
    usbMounted_ = false;
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(30));
    if (usbTaskHandle_) {
        vTaskDelete(usbTaskHandle_);
        usbTaskHandle_ = nullptr;
    }
    if (usbPhy_) {
        usb_del_phy(static_cast<usb_phy_handle_t>(usbPhy_));
        usbPhy_ = nullptr;
    }
    resetUsbPeripheral();
    Serial.begin(115200);
}

void UsbMassStorageManager::usbTask(void* argument) {
    auto* manager = static_cast<UsbMassStorageManager*>(argument);
    for (;;) {
        tud_task();
        const bool mounted = tud_mounted();
        if (mounted != manager->usbMounted_) {
            manager->usbMounted_ = mounted;
            if (mounted) manager->noteHostActivity();
            else if (manager->active_ && !manager->ejectPending_)
                manager->setState(UsbStorageState::WaitingForHost);
        }
        vTaskDelay(1);
    }
}

const char* UsbMassStorageManager::statusText() const {
    switch (state_) {
        case UsbStorageState::Idle: return "READY";
        case UsbStorageState::WaitingForHost: return "CONNECTING...";
        case UsbStorageState::Connected: return "CONNECTED";
        case UsbStorageState::Ejected: return "EJECTED";
        case UsbStorageState::Error: return "ERROR";
        default: return "--";
    }
}

int32_t UsbMassStorageManager::handleRead(uint32_t lba,
                                          uint32_t offset,
                                          void* buffer,
                                          uint32_t size) {
    if (!instance_ || !instance_->active_ || !instance_->storage_) return -1;
    if (!instance_->storage_->readUsb(lba, offset, buffer, size)) {
        tud_msc_set_sense(0, SCSI_SENSE_MEDIUM_ERROR, 0x11, 0x00);
        instance_->setError("SD READ FAILED");
        return -1;
    }
    instance_->noteHostActivity();
    return static_cast<int32_t>(size);
}

int32_t UsbMassStorageManager::handleWrite(uint32_t lba,
                                           uint32_t offset,
                                           uint8_t* buffer,
                                           uint32_t size) {
    if (!instance_ || !instance_->active_ || !instance_->storage_) return -1;
    if (!instance_->storage_->writeUsb(lba, offset, buffer, size)) {
        tud_msc_set_sense(0, SCSI_SENSE_MEDIUM_ERROR, 0x03, 0x00);
        instance_->setError("SD WRITE FAILED");
        return -1;
    }
    instance_->noteHostActivity();
    return static_cast<int32_t>(size);
}

bool UsbMassStorageManager::handleStartStop(uint8_t powerCondition,
                                            bool start,
                                            bool loadEject) {
    (void)powerCondition;
    if (!instance_ || !instance_->active_) return false;
    if (start) {
        instance_->noteHostActivity();
    } else if (loadEject) {
        instance_->ejectPending_ = true;
        instance_->revision_++;
    }
    return true;
}

bool UsbMassStorageManager::mediaReady() {
    return instance_ && instance_->active_ && instance_->storage_ &&
           instance_->storage_->isUsbOwned();
}

uint32_t UsbMassStorageManager::sectorCount() {
    return mediaReady() ? instance_->storage_->usbSectorCount() : 0;
}

uint16_t UsbMassStorageManager::sectorSize() {
    return mediaReady() ? instance_->storage_->usbSectorSize() : 0;
}

void UsbMassStorageManager::setState(UsbStorageState state) {
    if (state_ == state) return;
    state_ = state;
    revision_++;
}

void UsbMassStorageManager::setError(const char* message) {
    std::strncpy(lastError_, message ? message : "USB STORAGE ERROR",
                 sizeof(lastError_) - 1);
    lastError_[sizeof(lastError_) - 1] = '\0';
    setState(UsbStorageState::Error);
}

void UsbMassStorageManager::noteHostActivity() {
    if (active_) setState(UsbStorageState::Connected);
}

}  // namespace cardputer_os
