// inkdesk: the microSD card as a USB drive on the PC (TinyUSB MSC, S31 HS UTMI).
// Adapted from CloudZao v2.0.83 boards/common/storage/usb_virtual_disk.cc:
// descriptors, the HS/FS config, the ANA_SW (GPIO36) cable routing, the
// soft-disconnect re-enumeration and the TinyUSB task quiesce before
// teardown. Left out: the request queue/worker, the "APP" shared mount and
// the power policy hooks; inkdesk switches synchronously from its UI.
//
// While the drive is active the cable is routed to the USB OTG controller,
// so the USB Serial/JTAG port (COM port, logs, flashing) disappears until
// metalio_usb_disk_stop() routes it back.

#include "metalio_bsp.h"

#include "epd_board_metalio_eink4_plus.h"
#include "metalio_sd_internal.h"

#include <atomic>
#include <cstdio>

#include <esp_check.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <driver/gpio.h>
#include <hal/usb_serial_jtag_ll.h>
#include <soc/reg_base.h>
#include <soc/soc.h>

#include "config.h"

#include "device/usbd_pvt.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"

#define TAG "MetalioUsbDisk"

namespace {

constexpr uint32_t kUsbDisconnectMs = 250;
constexpr uint32_t kUsbRouteSettleMs = 100;
constexpr uint32_t kUsbUnplugMs = 600; // long enough for any hub to report the unplug

// Synopsys DWC OTG registers of the S31 HS controller (diagnostics, VBUS override).
constexpr uint32_t kOtgBase = DR_REG_USB_OTGHS_BASE;
constexpr uint32_t kGotgctl = 0x000;
constexpr uint32_t kGintsts = 0x014;
constexpr uint32_t kDctl = 0x804;
constexpr uint32_t kDsts = 0x808;
constexpr uint32_t kBSesVld = 1u << 19;
// VbvalidOvEn|VbvalidOvVal|AValidOvEn|AValidOvVal|BValidOvEn|BValidOvVal
constexpr uint32_t kVbusOverride = (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7);

enum { kItfNumMsc = 0, kItfNumTotal };
enum { kEdptMscOut = 0x01, kEdptMscIn = 0x81 };
constexpr int kTusbDescTotalLen = TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN;

const tusb_desc_device_t s_device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x303A,
    .idProduct = 0x4002,
    .bcdDevice = 0x0100,
    .iManufacturer = 0x01,
    .iProduct = 0x02,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01,
};

const uint8_t s_msc_fs_config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, kItfNumTotal, 0, kTusbDescTotalLen, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_MSC_DESCRIPTOR(kItfNumMsc, 0, kEdptMscOut, kEdptMscIn, 64),
};

const uint8_t s_msc_hs_config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, kItfNumTotal, 0, kTusbDescTotalLen, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_MSC_DESCRIPTOR(kItfNumMsc, 0, kEdptMscOut, kEdptMscIn, 512),
};

const char* s_string_desc[] = {
    (const char[]){0x09, 0x04}, // English
    "inkdesk",
    "Metalio E-INK4 Plus",
    "000001",
    "SD card", // ASCII only: TinyUSB widens each byte to UTF-16
};

char s_msc_base_path[] = "/usbsd"; // only used if TinyUSB mounts the card for the app

tinyusb_msc_storage_handle_t s_storage = nullptr;
sdmmc_card_t* s_card = nullptr;
std::atomic<bool> s_active{false};
std::atomic<bool> s_host_connected{false};
bool s_forced_vbus = false;

enum class StopState { Running, Requested, Parked };
std::atomic<StopState> s_stop{StopState::Running};

void UsbEventCb(tinyusb_event_t* event, void*) {
    if (event == nullptr) return;
    if (event->id == TINYUSB_EVENT_ATTACHED) {
        s_host_connected = true;
        ESP_LOGI(TAG, "host configured the drive");
    } else if (event->id == TINYUSB_EVENT_DETACHED) {
        s_host_connected = false;
        ESP_LOGI(TAG, "host detached");
    }
}

void StorageEventCb(tinyusb_msc_storage_handle_t, tinyusb_msc_event_t* event, void*) {
    if (event == nullptr) return;
    if (event->id == TINYUSB_MSC_EVENT_FORMAT_REQUIRED) {
        ESP_LOGE(TAG, "card has no FAT filesystem");
    } else if (event->id == TINYUSB_MSC_EVENT_MOUNT_FAILED) {
        ESP_LOGE(TAG, "mount switch failed");
    }
}

void RoutePhyToUsj() {
    // Let the host see the serial port disconnect first, then route the cable
    // back and reconnect, so it does not reuse the drive's enumeration.
    usb_serial_jtag_ll_enable_bus_clock(true);
    usb_serial_jtag_ll_phy_enable_pad(false);
    epd_board_metalio_eink4_plus_ana_sw_set(true);
    vTaskDelay(pdMS_TO_TICKS(kUsbDisconnectMs));
    usb_serial_jtag_ll_phy_set_defaults();
    usb_serial_jtag_ll_phy_enable_pad(true);
    vTaskDelay(pdMS_TO_TICKS(kUsbRouteSettleMs));
    ESP_LOGI(TAG, "USB Serial/JTAG restored");
}

// Runs inside the TinyUSB task: drain queued events (SD reads/writes) and park.
void ParkUsbTask(void*) {
    if (s_stop.load() != StopState::Requested) return;
    if (tud_task_event_ready()) {
        usbd_defer_func(ParkUsbTask, nullptr, false);
        return;
    }
    StopState expected = StopState::Requested;
    if (!s_stop.compare_exchange_strong(expected, StopState::Parked)) return;
    vTaskSuspend(nullptr);
}

esp_err_t QuiesceUsbTask() {
    s_stop = StopState::Requested;
    tud_disconnect();
    usbd_defer_func(ParkUsbTask, nullptr, false);
    const TickType_t start = xTaskGetTickCount();
    while (s_stop.load() != StopState::Parked) {
        if (xTaskGetTickCount() - start >= pdMS_TO_TICKS(2000)) {
            StopState expected = StopState::Requested;
            if (s_stop.compare_exchange_strong(expected, StopState::Running)) {
                tud_connect();
                ESP_LOGE(TAG, "USB I/O did not finish; drive kept active");
                return ESP_ERR_TIMEOUT;
            }
        }
        vTaskDelay(1);
    }
    return ESP_OK;
}

void ReleaseCardAndRemount() {
    if (s_storage != nullptr) {
        tinyusb_msc_delete_storage(s_storage);
        s_storage = nullptr;
    }
    tinyusb_msc_uninstall_driver();
    metalio_sd_release_raw_card(s_card);
    s_card = nullptr;
    metalio_sd_mount();
}

} // namespace

extern "C" esp_err_t metalio_usb_disk_start(void) {
    if (s_active) return ESP_OK;
    s_card = metalio_sd_take_raw_card();
    if (s_card == nullptr) {
        metalio_sd_mount();
        return ESP_ERR_NOT_FOUND;
    }

    tinyusb_msc_driver_config_t msc_cfg = {};
    msc_cfg.user_flags.auto_mount_off = 1; // inkdesk decides who owns the card
    msc_cfg.callback = StorageEventCb;
    esp_err_t err = tinyusb_msc_install_driver(&msc_cfg);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "MSC driver install failed: %s", esp_err_to_name(err));
        metalio_sd_release_raw_card(s_card);
        s_card = nullptr;
        metalio_sd_mount();
        return err;
    }

    tinyusb_msc_storage_config_t storage_cfg = {};
    storage_cfg.medium.card = s_card;
    storage_cfg.fat_fs.base_path = s_msc_base_path;
    storage_cfg.fat_fs.config.max_files = 4;
    storage_cfg.fat_fs.config.format_if_mount_failed = false;
    storage_cfg.fat_fs.do_not_format = true; // never format the owner's card
    storage_cfg.mount_point = TINYUSB_MSC_STORAGE_MOUNT_USB;
    err = tinyusb_msc_new_storage_sdmmc(&storage_cfg, &s_storage);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MSC storage failed: %s", esp_err_to_name(err));
        s_storage = nullptr;
        ReleaseCardAndRemount();
        return err;
    }

    tinyusb_config_t tusb_cfg = TINYUSB_CONFIG_HIGH_SPEED(UsbEventCb, nullptr);
    tusb_cfg.task = TINYUSB_TASK_CUSTOM(TINYUSB_DEFAULT_TASK_SIZE, TINYUSB_DEFAULT_TASK_PRIO, 0);
    tusb_cfg.descriptor.device = &s_device_desc;
    tusb_cfg.descriptor.full_speed_config = s_msc_fs_config_desc;
    tusb_cfg.descriptor.high_speed_config = s_msc_hs_config_desc;
    tusb_cfg.descriptor.string = s_string_desc;
    tusb_cfg.descriptor.string_count = sizeof(s_string_desc) / sizeof(s_string_desc[0]);
    s_stop = StopState::Running;
    err = tinyusb_driver_install(&tusb_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TinyUSB install failed: %s", esp_err_to_name(err));
        ReleaseCardAndRemount();
        RoutePhyToUsj();
        return err;
    }

    // The controller starts connected: disconnect it. inkdesk: also take the
    // USB Serial/JTAG pull-up off the bus first (mirror of RoutePhyToUsj), so
    // the PC registers an unplug of the serial port; on the owner's PC the
    // port otherwise stayed "present but not responding" and the drive was
    // never enumerated.
    tud_disconnect();
    usb_serial_jtag_ll_phy_enable_pad(false);
    vTaskDelay(pdMS_TO_TICKS(kUsbUnplugMs));
    epd_board_metalio_eink4_plus_ana_sw_set(false); // releases a stale gpio_hold first (see board driver)
    vTaskDelay(pdMS_TO_TICKS(kUsbRouteSettleMs));
    s_active = true;
    tud_connect();
    vTaskDelay(pdMS_TO_TICKS(50));
    // inkdesk: the device controller only enables its D+ pull-up with a valid
    // B-session (VBUS). If the PHY does not report one, override it.
    uint32_t otg = REG_READ(kOtgBase + kGotgctl);
    if ((otg & kBSesVld) == 0) {
        REG_WRITE(kOtgBase + kGotgctl, otg | kVbusOverride);
        ESP_LOGW(TAG, "no B-session valid (GOTGCTL=0x%08lx): forcing VBUS/B-valid", static_cast<unsigned long>(otg));
        s_forced_vbus = true;
    }
    ESP_LOGI(TAG, "SD card exported as a USB drive");
    return ESP_OK;
}

extern "C" esp_err_t metalio_usb_disk_stop(void) {
    if (!s_active) return ESP_OK;
    ESP_RETURN_ON_ERROR(QuiesceUsbTask(), TAG, "USB task busy");
    const esp_err_t err = tinyusb_driver_uninstall();
    if (err != ESP_OK) ESP_LOGE(TAG, "TinyUSB uninstall failed: %s", esp_err_to_name(err));
    s_stop = StopState::Running;
    s_host_connected = false;
    s_active = false;
    if (s_forced_vbus) {
        REG_WRITE(kOtgBase + kGotgctl, REG_READ(kOtgBase + kGotgctl) & ~kVbusOverride);
        s_forced_vbus = false;
    }
    ReleaseCardAndRemount();
    RoutePhyToUsj();
    ESP_LOGI(TAG, "SD card back on the device (%s)", metalio_sd_mounted() ? "mounted" : "NOT mounted");
    return metalio_sd_mounted() ? ESP_OK : ESP_FAIL;
}

extern "C" bool metalio_usb_disk_active(void) {
    return s_active;
}

extern "C" bool metalio_usb_disk_host_connected(void) {
    return s_host_connected;
}

extern "C" void metalio_usb_disk_status(char* out, size_t size) {
    if (!s_active) {
        snprintf(out, size, "USB: off");
        return;
    }
    // Short enough for one line on the panel.
    snprintf(out, size, "c%d m%d sw%d v%d o%lx i%lx s%lx", tud_connected() ? 1 : 0, tud_mounted() ? 1 : 0,
             gpio_get_level(ANA_SW_GPIO), s_forced_vbus ? 1 : 0,
             static_cast<unsigned long>(REG_READ(kOtgBase + kGotgctl) >> 16),
             static_cast<unsigned long>(REG_READ(kOtgBase + kGintsts)),
             static_cast<unsigned long>(REG_READ(kOtgBase + kDsts)));
    (void)kDctl;
}
