// microSD card on the Waveshare ESP32-S3-Touch-AMOLED-1.43 (development logging, owner 2026-12-03).
//
// Wiring from Waveshare's own example (examples/esp-idf/04_SD_Card, sd_card_bsp.c), SPI mode on SPI3:
// CS GPIO38, MOSI GPIO39, MISO GPIO40, SCLK GPIO41. The panel uses SPI2, so SPI3 is free.
//
// Console commands (run in their own task, so the console's 4 KB stack is not used):
//   sd probe    mount without formatting, print the card and free space, write and read back a test file,
//               then unmount. A card that is not FAT (for example exFAT, which ESP-IDF's FatFs does not
//               support) reports mount=fail and is left untouched.
//   sd format   ERASES the card and creates FAT32 (explicit only; nothing ever formats automatically).
//   sd ls, sd get <name>   list and send the ride logs over USB (sd_log.c, tools/bike/fetch.py).
//   sd status   the ride logger's state (sd_log.c). probe and format are refused while the logger has the card.
// Every line starts with "SD ".
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "ff.h"
#include "sd_card.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#ifdef MFD_SD_LOG
#include "sd_log.h"
#endif

#define SD_HOST SPI3_HOST
#define PIN_CS 38
#define PIN_MOSI 39
#define PIN_MISO 40
#define PIN_SCLK 41
#define MOUNT_POINT SD_MOUNT_POINT

static volatile bool running;
static bool bus_ready;

static esp_err_t bus_init(void) {
    if (bus_ready)
        return ESP_OK;
    const spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = PIN_MISO,
        .sclk_io_num = PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };
    const esp_err_t err = spi_bus_initialize(SD_HOST, &bus, SDSPI_DEFAULT_DMA);
    bus_ready = err == ESP_OK;
    return err;
}

static esp_err_t mount(bool format, sdmmc_card_t **card) {
    esp_err_t err = bus_init();
    if (err != ESP_OK)
        return err;
    const esp_vfs_fat_sdmmc_mount_config_t config = {
        .format_if_mount_failed = format,
#ifdef MFD_SCANNER
        .max_files = 6, // the scanner holds three files open; `sd get` needs one more (#130)
#else
#ifdef MFD_PICTURES
        .max_files = 5, // the ride log, the IMU record, `sd get`, and a picture being read or written
#else
        .max_files = 3,
#endif
#endif
        .allocation_unit_size = 32 * 1024,
    };
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SD_HOST;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = PIN_CS;
    slot.host_id = SD_HOST;
    return esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot, &config, card);
}

static void print_card(const sdmmc_card_t *card) {
    const uint64_t bytes = (uint64_t)card->csd.capacity * card->csd.sector_size;
    printf("SD card name=%s size_mb=%" PRIu64 " freq_khz=%d type=%s\n", card->cid.name, bytes / (1024 * 1024),
           card->real_freq_khz, (card->ocr & (1u << 30)) ? "SDHC/SDXC" : "SDSC");
    uint64_t total = 0, free = 0;
    if (esp_vfs_fat_info(MOUNT_POINT, &total, &free) == ESP_OK)
        printf("SD fs total_mb=%" PRIu64 " free_mb=%" PRIu64 "\n", total / (1024 * 1024), free / (1024 * 1024));
}

static void probe(void) {
    sdmmc_card_t *card = NULL;
    const size_t heap_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    esp_err_t err = mount(false, &card);
    printf("SD mount=%s err=%s internal_used=%d\n", err == ESP_OK ? "ok" : "fail", esp_err_to_name(err),
           (int)(heap_before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    if (err != ESP_OK)
        return;
    print_card(card);
    const char *path = MOUNT_POINT "/MFDTEST.TXT";
    char line[64];
    snprintf(line, sizeof(line), "mfd sd probe uptime_us=%lld\n", (long long)esp_timer_get_time());
    const int64_t t0 = esp_timer_get_time();
    FILE *f = fopen(path, "w");
    bool wrote = f && fputs(line, f) >= 0;
    if (f)
        wrote = (fclose(f) == 0) && wrote;
    const int64_t t1 = esp_timer_get_time();
    char back[64] = {0};
    f = fopen(path, "r");
    const bool read = f && fgets(back, sizeof(back), f) != NULL;
    if (f)
        fclose(f);
    printf("SD write=%s read=%s match=%s write_us=%lld\n", wrote ? "ok" : "fail", read ? "ok" : "fail",
           read && !strcmp(back, line) ? "yes" : "no", (long long)(t1 - t0));
    err = esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
    printf("SD unmount=%s\n", esp_err_to_name(err));
}

static void format_card(void) {
    sdmmc_card_t *card = NULL;
    printf("SD format starting (erases the card)\n");
    const int64_t t0 = esp_timer_get_time();
    esp_err_t err = mount(false, &card);
    if (err == ESP_OK) {
        err = esp_vfs_fat_sdcard_format(MOUNT_POINT, card); // a FAT card: reformat it in place
    } else {
        err = mount(true, &card); // not mountable (for example exFAT): format while mounting
    }
    printf("SD format=%s err=%s ms=%lld\n", err == ESP_OK ? "ok" : "fail", esp_err_to_name(err),
           (long long)((esp_timer_get_time() - t0) / 1000));
    if (err == ESP_OK && card) {
        print_card(card);
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
    }
}

static void worker(void *arg) {
    const int what = (int)(intptr_t)arg;
    if (what == 1)
        probe();
    else
        format_card();
    running = false;
    vTaskDelete(NULL);
}

bool sd_mount_for_log(void) {
    sdmmc_card_t *card = NULL;
    const esp_err_t err = mount(false, &card);
    printf("SD mount=%s err=%s\n", err == ESP_OK ? "ok" : "fail", esp_err_to_name(err));
    if (err == ESP_OK)
        print_card(card);
    return err == ESP_OK;
}

// ---- Maintenance mode (maint_server.c): mount without formatting, report the card, free space.
static sdmmc_card_t *maint_card;

esp_err_t sd_maint_mount(void) {
    if (maint_card)
        return ESP_OK;
    sdmmc_card_t *card = NULL;
    const esp_err_t err = mount(false, &card); // never formats
    if (err == ESP_OK)
        maint_card = card;
    return err;
}

void sd_maint_unmount(void) {
    if (maint_card) {
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, maint_card);
        maint_card = NULL;
    }
}

bool sd_maint_list(const char *folder, void (*each)(void *context, const char *name, uint32_t bytes), void *context) {
    if (!maint_card)
        return false;
    char path[24];
    snprintf(path, sizeof(path), "%u:/%s", (unsigned)ff_diskio_get_pdrv_card(maint_card), folder);
    FF_DIR dir;
    if (f_opendir(&dir, path) != FR_OK)
        return false;
    FILINFO info;
    FRESULT r;
    while ((r = f_readdir(&dir, &info)) == FR_OK && info.fname[0])
        if (!(info.fattrib & AM_DIR))
            each(context, info.fname, (uint32_t)info.fsize);
    f_closedir(&dir);
    return r == FR_OK;
}

bool sd_maint_info(uint64_t *total_bytes, uint64_t *free_bytes, char *name, size_t name_size) {
    if (!maint_card)
        return false;
    if (name && name_size)
        snprintf(name, name_size, "%.8s", maint_card->cid.name);
    uint64_t total = 0, free = 0;
    if (esp_vfs_fat_info(MOUNT_POINT, &total, &free) != ESP_OK)
        return false;
    *total_bytes = total;
    *free_bytes = free;
    return true;
}

esp_err_t sd_command(const char *argument) {
#ifdef MFD_SD_LOG
    if (argument && !strcmp(argument, "status")) {
        sd_log_status();
        return ESP_OK;
    }
    if (sd_log_command(argument))
        return ESP_OK;
    if (sd_log_active()) {
        printf("SD busy: the ride logger has the card\n");
        return ESP_ERR_INVALID_STATE;
    }
#endif
    int what = 0;
    if (argument && !strcmp(argument, "probe"))
        what = 1;
    else if (argument && !strcmp(argument, "format"))
        what = 2;
    if (!what) {
        printf("SD usage: sd probe | sd format\n");
        return ESP_ERR_INVALID_ARG;
    }
    if (running)
        return ESP_ERR_INVALID_STATE;
    running = true;
    if (xTaskCreate(worker, "sd", 8192, (void *)(intptr_t)what, 2, NULL) != pdPASS) {
        running = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
