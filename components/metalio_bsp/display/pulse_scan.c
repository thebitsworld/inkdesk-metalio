// inkdesk: fast game scan, see pulse_scan.h and pulse_plan.h.

#include "pulse_scan.h"

#include "pulse_plan.h"
#include "lcd_driver.h"

#include <string.h>

#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#define TAG "pulse_scan"

static struct {
    bool open;
    EpdRect area;       // native, x and width whole line bytes
    int row_bytes;      // area.width / 4
    int line_bytes;     // a whole panel line, 2 bits a pixel
    PulsePlan plan;
    uint8_t charge[16];
    uint8_t* drive[2];  // rows * row_bytes each
    uint8_t* has[2];    // rows each
    bool drive_psram;
    // The scan in flight (read by the line source).
    const uint8_t* scan_drive;
    const uint8_t* scan_has;
    int scan_line;
    SemaphoreHandle_t mu;
    StaticSemaphore_t mu_storage;
    SemaphoreHandle_t done;
    StaticSemaphore_t done_storage;
} s;

static void ensure_sync(void) {
    if (!s.mu) s.mu = xSemaphoreCreateMutexStatic(&s.mu_storage);
    if (!s.done) s.done = xSemaphoreCreateBinaryStatic(&s.done_storage);
}

static void* alloc_drive(size_t bytes, bool* psram) {
    void* p = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (p) return p;
    *psram = true;
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void free_all(void) {
    heap_caps_free(s.plan.pos);
    heap_caps_free(s.plan.target);
    heap_caps_free(s.plan.moving);
    for (int i = 0; i < 2; ++i) {
        heap_caps_free(s.drive[i]);
        heap_caps_free(s.has[i]);
        s.drive[i] = s.has[i] = NULL;
    }
    s.plan = (PulsePlan){0};
    s.area = (EpdRect){0};
    s.open = false;
}

bool pulse_scan_open(EpdRect area, const uint8_t charge_of_gray[16]) {
    ensure_sync();
    xSemaphoreTake(s.mu, portMAX_DELAY);
    if (s.open) free_all();
    // Whole bytes of the panel line: four pixels a byte.
    const int x0 = area.x & ~3;
    const int x1 = (area.x + area.width + 3) & ~3;
    s.area = (EpdRect){.x = x0, .y = area.y, .width = x1 - x0, .height = area.height};
    s.row_bytes = s.area.width / 4;
    s.line_bytes = epd_width() / 4;
    memcpy(s.charge, charge_of_gray, sizeof(s.charge));
    const size_t pixels = (size_t)s.area.width * s.area.height;
    s.plan.cols = s.area.width;
    s.plan.rows = s.area.height;
    s.plan.pos = heap_caps_calloc(pixels, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s.plan.target = heap_caps_calloc(pixels, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s.plan.moving = heap_caps_calloc(s.area.height, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s.drive_psram = false;
    bool ok = s.plan.pos && s.plan.target && s.plan.moving && s.area.width > 0 && s.area.height > 0;
    for (int i = 0; ok && i < 2; ++i) {
        s.drive[i] = alloc_drive((size_t)s.row_bytes * s.area.height, &s.drive_psram);
        s.has[i] = heap_caps_calloc(s.area.height, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        ok = s.drive[i] && s.has[i];
    }
    if (!ok) {
        free_all();
        xSemaphoreGive(s.mu);
        ESP_LOGE(TAG, "no memory for %dx%d", area.width, area.height);
        return false;
    }
    s.open = true;
    xSemaphoreGive(s.mu);
    ESP_LOGI(TAG, "open %d,%d %dx%d (drive frames in %s)", s.area.x, s.area.y, s.area.width, s.area.height,
             s.drive_psram ? "PSRAM" : "internal RAM");
    return true;
}

void pulse_scan_close(void) {
    if (!s.mu) return;
    xSemaphoreTake(s.mu, portMAX_DELAY);
    if (s.open) free_all();
    xSemaphoreGive(s.mu);
}

bool pulse_scan_is_open(void) {
    return s.open;
}

EpdRect pulse_scan_area(void) {
    return s.open ? s.area : (EpdRect){0};
}

bool pulse_scan_drive_in_psram(void) {
    return s.drive_psram;
}

void pulse_scan_take(const uint8_t* fb, int fb_stride, EpdRect rect, bool settled) {
    if (!s.mu) return;
    xSemaphoreTake(s.mu, portMAX_DELAY);
    if (s.open) {
        pulse_plan_take(&s.plan, fb, fb_stride, s.area.x, s.area.y, rect.x - s.area.x, rect.y - s.area.y, rect.width,
                        rect.height, s.charge, settled);
    }
    xSemaphoreGive(s.mu);
}

int pulse_scan_plan(int buf) {
    if (!s.mu) return 0;
    xSemaphoreTake(s.mu, portMAX_DELAY);
    const int rows = s.open ? pulse_plan_scan(&s.plan, s.drive[buf & 1], s.has[buf & 1]) : 0;
    xSemaphoreGive(s.mu);
    return rows;
}

bool pulse_scan_moving(void) {
    if (!s.mu) return false;
    xSemaphoreTake(s.mu, portMAX_DELAY);
    const bool moving = s.open && pulse_plan_moving(&s.plan);
    xSemaphoreGive(s.mu);
    return moving;
}

// LCD line source (bounce-buffer ISR; the first lines from the task in
// epd_lcd_start_frame). Lines outside the area, and rows without a push,
// hold every pixel (code 0).
static bool IRAM_ATTR pulse_line(void* arg, uint8_t* buf) {
    (void)arg;
    const int row = s.scan_line - s.area.y;
    ++s.scan_line;
    memset(buf, 0, s.line_bytes);
    if (row >= 0 && row < s.area.height && s.scan_has[row]) {
        memcpy(buf + s.area.x / 4, s.scan_drive + (size_t)row * s.row_bytes, s.row_bytes);
    }
    return false;
}

static void IRAM_ATTR pulse_frame_done(void* arg) {
    (void)arg;
    epd_lcd_frame_done_cb(NULL, NULL);
    epd_lcd_line_source_cb(NULL, NULL);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s.done, &woken);
    if (woken) portYIELD_FROM_ISR();
}

void pulse_scan_start(int buf) {
    ensure_sync();
    xSemaphoreTake(s.done, 0);
    s.scan_drive = s.drive[buf & 1];
    s.scan_has = s.has[buf & 1];
    s.scan_line = 0;
    epd_lcd_frame_done_cb(&pulse_frame_done, NULL);
    epd_lcd_line_source_cb(&pulse_line, NULL);
    epd_lcd_start_frame();
}

bool pulse_scan_wait(void) {
    // A scan of the whole panel takes ~12 ms.
    if (xSemaphoreTake(s.done, pdMS_TO_TICKS(500)) == pdTRUE) return true;
    epd_lcd_abort_frame();
    epd_lcd_line_source_cb(NULL, NULL);
    epd_lcd_frame_done_cb(NULL, NULL);
    ESP_LOGE(TAG, "scan stalled");
    return false;
}
