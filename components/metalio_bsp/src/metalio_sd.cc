// inkdesk: microSD over SDMMC 4-bit, mounted as FAT at METALIO_SD_MOUNT.
// Adapted from CloudZao v2.0.83 boards/common/storage/SdCardManager.cc
// (Mount/Unmount, S31 transfer buffer, 400 -> 100 kHz probing retry). Left
// out: USB mass storage hand-over, the standby drain (sd_access), the log
// writer and the vendor's SD directory layout.

#include "metalio_bsp.h"

#include "config.h"
#include "metalio_sd_internal.h"

#include <atomic>
#include <cstdlib>

#include <driver/gpio.h>
#include <esp_private/esp_gpio_reserve.h>
#include <esp_rom_gpio.h>
#include <soc/gpio_sig_map.h>
#if CONFIG_IDF_TARGET_ESP32S31
#include <soc/cnnt_io_mux_struct.h>
#endif
#include <driver/sdmmc_defs.h>
#include <driver/sdmmc_host.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_memory_utils.h>
#include <esp_private/esp_cache_private.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>

#define TAG "MetalioSd"

namespace {

sdmmc_card_t* s_card = nullptr;
void* s_dma_buffer = nullptr;
bool s_mounted = false;
std::atomic<uint32_t> s_init_khz{SDMMC_FREQ_PROBING};
bool s_pads_parked = false; // metalio_sd_park changed the SDIO pad pulls

// inkdesk: undo metalio_sd_park's SDIO pad pulls before the card is used again.
// The SDMMC driver selects the dedicated pad routing again on init but never
// touches these pulls, so after the first standby CMD/DATA ran with pull-downs
// instead of their reset pull-ups. Reset values: CLK no pull, CMD/DATA pull-up.
void RestoreParkedPads() {
    if (!s_pads_parked) return;
#if CONFIG_IDF_TARGET_ESP32S31
    CNNT_PAD_CTRL.sdio_clk.sdio_clk_fun_wpd = 0;
    CNNT_PAD_CTRL.sdio_clk.sdio_clk_fun_wpu = 0;
    CNNT_PAD_CTRL.sdio_cmd.sdio_cmd_fun_wpd = 0;
    CNNT_PAD_CTRL.sdio_cmd.sdio_cmd_fun_wpu = 1;
    CNNT_PAD_CTRL.sdio_data0.sdio_data0_fun_wpd = 0;
    CNNT_PAD_CTRL.sdio_data0.sdio_data0_fun_wpu = 1;
    CNNT_PAD_CTRL.sdio_data1.sdio_data1_fun_wpd = 0;
    CNNT_PAD_CTRL.sdio_data1.sdio_data1_fun_wpu = 1;
    CNNT_PAD_CTRL.sdio_data2.sdio_data2_fun_wpd = 0;
    CNNT_PAD_CTRL.sdio_data2.sdio_data2_fun_wpu = 1;
    CNNT_PAD_CTRL.sdio_data3.sdio_data3_fun_wpd = 0;
    CNNT_PAD_CTRL.sdio_data3.sdio_data3_fun_wpu = 1;
#endif
    s_pads_parked = false;
}

bool CheckDmaBuffer(int slot, const void* buffer, size_t size) {
    return esp_ptr_internal(buffer) && sdmmc_host_check_buffer_alignment(slot, buffer, size);
}

esp_err_t DoTransaction(int slot, sdmmc_command_t* command) {
    // Identification runs at the clock of this attempt; data transfers use
    // the frequency the SDK negotiates afterwards.
    if (command->opcode == MMC_GO_IDLE_STATE) {
        const esp_err_t err = sdmmc_host_set_card_clk(slot, s_init_khz.load());
        if (err != ESP_OK) return err;
    }
    return sdmmc_host_do_transaction(slot, command);
}

bool PrepareDmaBuffer(sdmmc_host_t& host) {
    host.do_transaction = DoTransaction;
    const uint32_t caps = MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL;
    size_t bytes = 512;
#if CONFIG_IDF_TARGET_ESP32S31
    // Vendor fix: keep SDMMC DMA off the PSRAM/cache path; PSRAM data is
    // bounced through this fixed internal buffer by the SDK.
    bytes = 4096;
    host.check_buffer_alignment = CheckDmaBuffer;
#endif
    size_t alignment = 0;
    if (esp_cache_get_alignment(caps, &alignment) != ESP_OK) return false;
    if (alignment < 4) alignment = 4;
    s_dma_buffer = heap_caps_aligned_alloc(alignment, bytes, caps);
    if (s_dma_buffer == nullptr) return false;
    host.dma_aligned_buffer = s_dma_buffer;
    host.unaligned_multi_block_rw_max_chunk_size = bytes / 512;
    return true;
}

} // namespace

extern "C" esp_err_t metalio_sd_mount(void) {
    if (s_mounted) return ESP_OK;
    const gpio_num_t pins[] = {SDMMC_CLK_PIN, SDMMC_CMD_PIN, SDMMC_D0_PIN, SDMMC_D1_PIN, SDMMC_D2_PIN, SDMMC_D3_PIN};
    for (gpio_num_t pin : pins) gpio_hold_dis(pin);
    RestoreParkedPads();

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    if (!PrepareDmaBuffer(host)) {
        ESP_LOGE(TAG, "transfer buffer allocation failed");
        return ESP_ERR_NO_MEM;
    }
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = SDMMC_CLK_PIN;
    slot.cmd = SDMMC_CMD_PIN;
    slot.d0 = SDMMC_D0_PIN;
    slot.d1 = SDMMC_D1_PIN;
    slot.d2 = SDMMC_D2_PIN;
    slot.d3 = SDMMC_D3_PIN;
    slot.width = 4;
    slot.flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_vfs_fat_sdmmc_mount_config_t cfg = {};
    cfg.format_if_mount_failed = false; // never format the owner's card
    cfg.max_files = 8;
    cfg.allocation_unit_size = 16 * 1024;

    s_init_khz = SDMMC_FREQ_PROBING;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(METALIO_SD_MOUNT, &host, &slot, &cfg, &s_card);
    if (err != ESP_OK && err != ESP_FAIL && err != ESP_ERR_NO_MEM) {
        ESP_LOGW(TAG, "init at 400 kHz failed (%s); retry at 100 kHz", esp_err_to_name(err));
        s_init_khz = 100;
        err = esp_vfs_fat_sdmmc_mount(METALIO_SD_MOUNT, &host, &slot, &cfg, &s_card);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mount failed: %s%s", esp_err_to_name(err),
                 err == ESP_FAIL ? " (no FAT filesystem?)" : err == ESP_ERR_TIMEOUT ? " (no card?)" : "");
        s_card = nullptr;
        heap_caps_free(s_dma_buffer);
        s_dma_buffer = nullptr;
        return err;
    }
    s_mounted = true;
    ESP_LOGI(TAG, "mounted at %s: %s, %llu MB, %u kHz", METALIO_SD_MOUNT, s_card->cid.name,
             static_cast<unsigned long long>(s_card->csd.capacity) * s_card->csd.sector_size / (1024 * 1024),
             static_cast<unsigned>(s_card->real_freq_khz));
    return ESP_OK;
}

extern "C" void metalio_sd_unmount(void) {
    if (!s_mounted) return;
    esp_vfs_fat_sdcard_unmount(METALIO_SD_MOUNT, s_card);
    s_card = nullptr;
    s_mounted = false;
    heap_caps_free(s_dma_buffer);
    s_dma_buffer = nullptr;
}

extern "C" bool metalio_sd_mounted(void) {
    return s_mounted;
}

// ---- Raw card for USB mass storage (metalio_sd_internal.h) ------------------

sdmmc_card_t* metalio_sd_take_raw_card() {
    metalio_sd_unmount();
    const gpio_num_t pins[] = {SDMMC_CLK_PIN, SDMMC_CMD_PIN, SDMMC_D0_PIN, SDMMC_D1_PIN, SDMMC_D2_PIN, SDMMC_D3_PIN};
    for (gpio_num_t pin : pins) gpio_hold_dis(pin);
    RestoreParkedPads();

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    if (!PrepareDmaBuffer(host)) return nullptr;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = SDMMC_CLK_PIN;
    slot.cmd = SDMMC_CMD_PIN;
    slot.d0 = SDMMC_D0_PIN;
    slot.d1 = SDMMC_D1_PIN;
    slot.d2 = SDMMC_D2_PIN;
    slot.d3 = SDMMC_D3_PIN;
    slot.width = 4;
    slot.flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    auto* card = static_cast<sdmmc_card_t*>(calloc(1, sizeof(sdmmc_card_t)));
    if (card == nullptr) {
        heap_caps_free(s_dma_buffer);
        s_dma_buffer = nullptr;
        return nullptr;
    }
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 2 && err != ESP_OK; ++attempt) {
        s_init_khz = attempt == 0 ? SDMMC_FREQ_PROBING : 100;
        err = host.init();
        if (err == ESP_ERR_INVALID_STATE) { // left initialised: reset and retry
            sdmmc_host_deinit();
            err = host.init();
        }
        if (err != ESP_OK) break;
        err = sdmmc_host_init_slot(host.slot, &slot);
        if (err == ESP_OK) err = sdmmc_card_init(&host, card);
        if (err != ESP_OK) sdmmc_host_deinit();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "raw card init failed: %s", esp_err_to_name(err));
        free(card);
        heap_caps_free(s_dma_buffer);
        s_dma_buffer = nullptr;
        return nullptr;
    }
    ESP_LOGI(TAG, "raw card ready for USB (%u kHz)", static_cast<unsigned>(card->real_freq_khz));
    return card;
}

// ---- Standby parking (vendor MetalioSd_HoldPinsLow + LatchForSleep) ----------

void metalio_sd_park() {
    metalio_sd_unmount();
#if CONFIG_IDF_TARGET_ESP32S31
    // Release the dedicated SDIO pad routing: pull-ups off, pull-downs on.
    CNNT_PAD_CTRL.sdio_clk.sdio_clk_fun_wpu = 0;
    CNNT_PAD_CTRL.sdio_clk.sdio_clk_fun_wpd = 1;
    CNNT_PAD_CTRL.sdio_cmd.sdio_cmd_fun_wpu = 0;
    CNNT_PAD_CTRL.sdio_cmd.sdio_cmd_fun_wpd = 1;
    CNNT_PAD_CTRL.sdio_data0.sdio_data0_fun_wpu = 0;
    CNNT_PAD_CTRL.sdio_data0.sdio_data0_fun_wpd = 1;
    CNNT_PAD_CTRL.sdio_data1.sdio_data1_fun_wpu = 0;
    CNNT_PAD_CTRL.sdio_data1.sdio_data1_fun_wpd = 1;
    CNNT_PAD_CTRL.sdio_data2.sdio_data2_fun_wpu = 0;
    CNNT_PAD_CTRL.sdio_data2.sdio_data2_fun_wpd = 1;
    CNNT_PAD_CTRL.sdio_data3.sdio_data3_fun_wpu = 0;
    CNNT_PAD_CTRL.sdio_data3.sdio_data3_fun_wpd = 1;
    CNNT_PAD_CTRL.ctrl.sdio_pad_pin_ctrl_ded_sel = 0;
    s_pads_parked = true;
#endif
    const gpio_num_t pins[] = {SDMMC_CLK_PIN, SDMMC_CMD_PIN, SDMMC_D0_PIN, SDMMC_D1_PIN, SDMMC_D2_PIN, SDMMC_D3_PIN};
    for (gpio_num_t pin : pins) {
        gpio_hold_dis(pin);
        esp_gpio_revoke(1ULL << static_cast<unsigned>(pin));
        esp_rom_gpio_connect_out_signal(pin, SIG_GPIO_OUT_IDX, false, false);
        gpio_config_t conf = {};
        conf.pin_bit_mask = 1ULL << static_cast<unsigned>(pin);
        conf.mode = GPIO_MODE_INPUT_OUTPUT;
        conf.pull_up_en = GPIO_PULLUP_DISABLE;
        conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
        conf.intr_type = GPIO_INTR_DISABLE;
        gpio_config(&conf);
        gpio_set_drive_capability(pin, GPIO_DRIVE_CAP_3);
        gpio_set_level(pin, 0);
        gpio_hold_en(pin);
    }
    ESP_LOGI(TAG, "SD parked: pins held low");
}

void metalio_sd_release_raw_card(sdmmc_card_t* card) {
    if (card == nullptr) return;
    sdmmc_host_deinit();
    free(card);
    heap_caps_free(s_dma_buffer);
    s_dma_buffer = nullptr;
}
