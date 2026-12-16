// Raw IMU writer (MFD_IMU_LOG, #150): drains the sampler's ring into /sdcard/LOGS/LOGnnnnn.IMU, the compact binary
// record defined in include/mfd/imu_log.hpp, next to the boot's LOGnnnnn.TXT.
//
// It does not touch sd_log.c. It waits until the console logger has mounted the card and opened its file
// (sd_log_active()), takes the highest LOGnnnnn index in /LOGS (that is this boot's text log; sd_log.c numbers its
// next file from the highest index of any name, so the two stay paired), and writes LOGnnnnn.IMU. No file is
// created if no sensor answered. The card is shared with sd_log.c through the VFS; neither waits for the other
// beyond the filesystem's own locking. The display, telemetry and the sampler never wait for this task: a stalled
// card fills the ring and the sampler drops (and counts) samples, reported in the next block's `lost` field.
// Like sd_log.c, data is flushed and synced every 2 s, so an ignition-off loses at most about 2 s.
// Log convention (ADR-019): the header names this boot's text log (text_log=) and carries the boot id (boot_id=, the id
// on the text log's reset-reason line), and every 10 s one "imu_digest" line (mfd/imu_digest.hpp) goes through the
// console into the text log, so the text log shows the sidecar's name, block range, losses and rate.
#include <dirent.h>
#include <cstdio>
#include <cstring>
#include <new>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "imu_task.hpp"
#include "mfd/imu_digest.hpp"
#if MFD_HEALTH_LOG
#include "board_health.h"
#endif
#include "sd_card.h"
#include "sd_log.h"
#include "imu_mem.h"

namespace {
using namespace mfd::imu;
constexpr const char *TAG = "imu_log";
constexpr const char *dir_path = SD_MOUNT_POINT "/LOGS";
constexpr int drain_ms = 100;
constexpr int64_t sync_us = 2000000;
constexpr int wait_probe_ms = 15000;
constexpr int wait_card_ms = 60000;

#ifdef MFD_MAPNAV
// 1 KB in live-nav (memory pass Build A, 2026-12-15): the card host copies every write from this PSRAM buffer into a temporary
// internal DMA buffer as large as the write, so the stdio buffer size is the size of that dip in internal RAM. About 1.4 KB/s of
// blocks: a 1 KB flush every 0.7 s instead of up to 4 KB at each 2 s sync. Other images keep 4 KB.
constexpr std::size_t io_buffer_bytes = 1024;
#else
constexpr std::size_t io_buffer_bytes = 4096;
#endif
constexpr std::size_t header_bytes = 1024;
// The encoder's block buffer, the stdio buffer and the header text are written or read only by this task, in slow
// bursts, and need neither DMA nor interrupt-safe memory: PSRAM, allocated when the writer starts (#150). Bytes headed
// for the card from a PSRAM buffer go through the SD host driver's own bounce buffer.
void *psram_alloc(std::size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

unsigned highest_index() {
    unsigned best = 0;
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d));) {
        unsigned v;
        if (std::sscanf(e->d_name, "LOG%5u", &v) == 1 && v > best) best = v;
    }
    closedir(d);
    return best;
}

void writer(void *) {
#if MFD_IMU_PSRAM_DATA
    BlockEncoder *encoder_ptr = nullptr;
    if (void *p = psram_alloc(sizeof(BlockEncoder))) encoder_ptr = new (p) BlockEncoder();
    char *header = static_cast<char *>(psram_alloc(header_bytes));
#else
    static BlockEncoder encoder_static;
    static char header_static[header_bytes];
    BlockEncoder *encoder_ptr = &encoder_static;
    char *header = header_static;
#endif
#if MFD_IMU_PSRAM_IOBUF
    char *io_buffer = static_cast<char *>(psram_alloc(io_buffer_bytes));
#else
    static char io_static[io_buffer_bytes];
    char *io_buffer = io_static;
#endif
    if (!encoder_ptr || !io_buffer || !header) {
        ESP_LOGW(TAG, "off reason=no-psram-for-buffers");
        vTaskDelete(nullptr);
        return;
    }
    BlockEncoder &encoder = *encoder_ptr;
    for (int waited = 0; imu_probe_state() == ImuProbePending && waited < wait_probe_ms; waited += 100)
        vTaskDelay(pdMS_TO_TICKS(100));
    if (imu_probe_state() != ImuProbeOk) {
        ESP_LOGW(TAG, "off reason=no-sensor (no file is created)");
        vTaskDelete(nullptr);
        return;
    }
    for (int waited = 0; !sd_log_active() && waited < wait_card_ms; waited += 100) vTaskDelay(pdMS_TO_TICKS(100));
    if (!sd_log_active()) {
        ESP_LOGW(TAG, "off reason=no-sd-log (no card, or the text log is off)");
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "mem before-open int_free=%u int_min=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    const unsigned index = highest_index();
    char name[16], text_name[16], path[64];
    std::snprintf(name, sizeof(name), "LOG%05u.IMU", index);
    std::snprintf(text_name, sizeof(text_name), "LOG%05u.TXT", index);
    std::snprintf(path, sizeof(path), "%s/%s", dir_path, name);
    FILE *f = std::fopen(path, "wb");
    if (!f) {
        ESP_LOGW(TAG, "off reason=open-failed path=%s", path);
        vTaskDelete(nullptr);
        return;
    }
    std::setvbuf(f, io_buffer, _IOFBF, io_buffer_bytes);
    const esp_app_desc_t *app = esp_app_get_description();
#if MFD_HEALTH_LOG
    const std::optional<std::uint32_t> boot_id = board_boot_id();
#else
    const std::optional<std::uint32_t> boot_id; // no reset-reason line without MFD_HEALTH_LOG: nothing to pair with
#endif
    Pairing pairing;
    pairing.text_log = text_name;
    if (boot_id) pairing.boot_id = *boot_id;
    const std::size_t header_len =
        header_text(header, header_bytes, imu_probe_result(), app->version, boot_id ? &pairing : nullptr);
    if (header_len == 0 || std::fwrite(header, 1, header_len, f) != header_len) {
        std::fclose(f);
        ESP_LOGW(TAG, "off reason=header-write-failed");
        vTaskDelete(nullptr);
        return;
    }
#if MFD_IMU_PSRAM_DATA
    heap_caps_free(header); // the header text is written; the buffer is not needed again
#endif
    ESP_LOGI(TAG, "mem after-open int_free=%u int_min=%u psram_bytes ring=%u encoder=%u io=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)sizeof(ImuRing), (unsigned)sizeof(BlockEncoder), (unsigned)io_buffer_bytes);
    ESP_LOGI(TAG, "on file=%s block_samples=%u odr=%gHz", name, static_cast<unsigned>(block_samples),
             odr_hz(imu_probe_result().config.odr));
    const Config &cfg = imu_probe_result().config;
    DigestAccumulator digest(acc_lsb_per_g(cfg.acc_range), gyr_lsb_per_dps(cfg.gyr_range), temperature_lsb_per_c);
    static char digest_line[digest_max_line + 1]; // static: the task stack has under 3 KB spare (docs/verification-soak-2026-12-07.md)
    constexpr int64_t digest_us = static_cast<int64_t>(digest_interval_ms) * 1000;
    std::uint32_t blocks = 0, lost_total = 0;
    int64_t last_sync = esp_timer_get_time();
    int64_t last_digest = last_sync;
    int64_t last_status = last_sync;
    constexpr int64_t status_us = 60LL * 1000000;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(drain_ms));
        LogSample s;
        while (imu_ring()->pop(s)) {
            digest.add(s);
            if (encoder.add(s)) {
                const std::size_t n = encoder.take();
                if (std::fwrite(encoder.data(), 1, n, f) != n) {
                    std::fclose(f);
                    ESP_LOGW(TAG, "off reason=write-failed blocks=%u", static_cast<unsigned>(blocks));
                    vTaskDelete(nullptr);
                    return;
                }
                digest.note_block(static_cast<std::uint16_t>(blocks)); // the block's `seq`: the encoder counts from 0
                ++blocks;
            }
        }
        // Samples the sampler had to drop (a stalled card filled the ring) are reported with the next block.
        if (const std::uint32_t dropped = imu_ring()->take_dropped()) {
            encoder.note_lost(dropped);
            digest.note_lost(dropped);
            lost_total += dropped;
            ESP_LOGW(TAG, "dropped=%u total=%u", static_cast<unsigned>(dropped), static_cast<unsigned>(lost_total));
        }
        const int64_t now = esp_timer_get_time();
        if (now - last_status >= status_us) {
            last_status = now;
            ESP_LOGI(TAG, "status blocks=%u dropped_total=%u stack_hwm_bytes=%u", static_cast<unsigned>(blocks),
                     static_cast<unsigned>(lost_total), static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        }
        if (now - last_digest >= digest_us) {
            last_digest = now;
            format_digest(digest_line, sizeof(digest_line), name, digest.take(), boot_id);
            ESP_LOGI(TAG, "%s", digest_line);
        }
        if (now - last_sync >= sync_us) {
            std::fflush(f);
            fsync(fileno(f));
            last_sync = now;
        }
    }
}
} // namespace

void imu_log_start(void) {
    // Priority 1, as sd_log.c's writer, so the card never competes with the display or the links.
    if (xTaskCreate(writer, "imu_log", 6144, nullptr, 1, nullptr) != pdPASS) ESP_LOGW(TAG, "off reason=task-not-created");
}
