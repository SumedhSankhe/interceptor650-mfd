// Saves the previous boot's core dump to the SD card (logging only; build option MFD_HEALTH_LOG, which needs MFD_SD_LOG).
//
// The `coredump` flash partition holds one dump, so a second crash overwrites the first. Once per boot, a short-lived
// task does this:
//   1. Looks at the partition. Blank (first word 0xFFFFFFFF): nothing is printed and the task ends. Anything else that
//      esp_core_dump_image_check() rejects: one `COREDUMP found=1 valid=0 ...` line; nothing is copied or erased.
//   2. Reads the summary (esp_core_dump_get_summary) and waits for this boot's SD log file (sd_log_ready), at most
//      kCardWaitMs, so the line and the file name carry this boot's log number.
//   3. Copies the raw dump to /sdcard/COREDUMP/CDnnnnn.BIN in 1 KiB chunks, flushes, syncs, closes, reads the file back
//      (length and CRC-32 against the flash bytes) and writes the CDnnnnn.TXT sidecar. nnnnn is this boot's log number;
//      the dump is of the boot BEFORE it. An existing CD file is never overwritten (the next free number is used).
//   4. Only if the read-back matches, erases the dump with esp_core_dump_image_erase(). Any failure keeps the dump in
//      flash and says why on the line (saved=none reason=...).
//   5. Prints the one COREDUMP line (format in mfd/coredump_save.hpp) and deletes itself.
// Why a task and not the boot path: the card is mounted by the SD writer task some time after boot, and the copy and the
// flash erase take time that must not delay the display, the links or the log. The task has priority 1 (as the SD
// writer and the health sampler), is not pinned, starts kStartDelayMs after board_health_start() and frees its stack
// when it ends. Nothing is held after it: no heap, no file, no handle.
//
// Nothing here changes the panic behaviour, the partition table or any other path; the only writes are the two files
// on the card and the erase of the copied dump.
#include "coredump_save.h"

#include "sdkconfig.h"

#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH && CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF && CONFIG_IDF_TARGET_ARCH_XTENSA && \
    !defined(MFD_LIVE_COREDUMP_TEST)

#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "esp_core_dump.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mfd/coredump_save.hpp"
#include "sd_card.h"
#include "sd_log.h"

namespace {
using namespace mfd::coredump;

constexpr const char *TAG = "coredump";
constexpr const char *kDir = SD_MOUNT_POINT "/COREDUMP";
constexpr std::uint32_t kStartDelayMs = 5000;   // let the display and the links settle first; the dump waits in flash
constexpr std::uint32_t kCardWaitMs = 120000;   // the SD writer mounts the card some seconds after boot
constexpr std::uint32_t kPollMs = 250;
constexpr std::size_t kChunk = 1024;            // flash reads and card writes; also the line and sidecar buffer
constexpr std::uint32_t kStackBytes = 6144;
static_assert(kMaxLine < kChunk && kMaxSidecar < kChunk, "the line and the sidecar are formatted in the chunk buffer");

std::uint32_t crc_update(std::uint32_t crc, const void *data, std::size_t n) {
    return esp_rom_crc32_le(crc, static_cast<const std::uint8_t *>(data), static_cast<std::uint32_t>(n));
}

bool exists(const char *name) {
    char path[48];
    struct stat st;
    std::snprintf(path, sizeof path, "%s/%s", kDir, name);
    return stat(path, &st) == 0;
}

// Writes `size` bytes at `offset` of the flash dump to `path`, in chunks. Fills flash_crc and the written flag.
Reason write_dump(const esp_partition_t *part, const char *path, std::uint32_t size, char *buf, Verify &v) {
    FILE *f = std::fopen(path, "wb");
    if (!f)
        return Reason::OpenFailed;
    Reason fail = Reason::None;
    std::uint32_t crc = 0;
    for (std::uint32_t off = 0; off < size && fail == Reason::None;) {
        const std::size_t n = size - off < kChunk ? size - off : kChunk;
        if (esp_partition_read(part, off, buf, n) != ESP_OK)
            fail = Reason::ReadFailed;
        else if (std::fwrite(buf, 1, n, f) != n)
            fail = Reason::WriteFailed;
        else
            crc = crc_update(crc, buf, n);
        off += static_cast<std::uint32_t>(n);
    }
    if (fail == Reason::None && std::fflush(f) != 0)
        fail = Reason::WriteFailed;
    if (fail == Reason::None && fsync(fileno(f)) != 0)
        fail = Reason::SyncFailed;
    if (std::fclose(f) != 0 && fail == Reason::None)
        fail = Reason::WriteFailed;
    v.flash_crc = crc;
    v.written = fail == Reason::None;
    return fail;
}

// Reads the file back from the card: its length and CRC-32.
void read_back(const char *path, char *buf, Verify &v) {
    FILE *f = std::fopen(path, "rb");
    if (!f)
        return;
    std::uint32_t crc = 0, total = 0;
    for (std::size_t n; (n = std::fread(buf, 1, kChunk, f)) > 0;) {
        crc = crc_update(crc, buf, n);
        total += static_cast<std::uint32_t>(n);
    }
    std::fclose(f);
    v.file_bytes = total;
    v.file_crc = crc;
}

bool write_text(const char *path, const char *text, std::size_t n) {
    FILE *f = std::fopen(path, "wb");
    if (!f)
        return false;
    bool ok = std::fwrite(text, 1, n, f) == n && std::fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = std::fclose(f) == 0 && ok;
    return ok;
}

void fill(Info &info, const esp_core_dump_summary_t &s) {
    info.summary_ok = true;
    info.exc_cause = s.ex_info.exc_cause;
    info.exc_vaddr = s.ex_info.exc_vaddr;
    info.pc = s.exc_pc;
    std::memcpy(info.task, s.exc_task, kTaskNameMax);
    info.task[kTaskNameMax] = 0;
    for (std::size_t r = 0; r < kRegs; ++r)
        info.a[r] = s.ex_info.exc_a[r];
    info.bt_depth = s.exc_bt_info.depth;
    for (std::size_t f = 0; f < kFrames; ++f)
        info.bt[f] = s.exc_bt_info.bt[f];
    info.bt_corrupted = s.exc_bt_info.corrupted;
    const std::size_t n = sizeof s.app_elf_sha256 < kShaMax ? sizeof s.app_elf_sha256 : kShaMax;
    std::memcpy(info.app_sha, s.app_elf_sha256, n);
    info.app_sha[n] = 0;
}

// Returns true when a dump was found (the task then logs its stack use).
bool run(char *buf) {
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
    if (!part)
        return false;
    std::uint32_t first = 0;
    if (esp_partition_read(part, 0, &first, sizeof first) != ESP_OK)
        return false;
    if (first == 0xFFFFFFFFu)
        return false;  // blank (never crashed, or erased after a copy): print nothing

    const esp_err_t check = esp_core_dump_image_check();
    std::size_t addr = 0, size = 0;
    const esp_err_t got = check == ESP_OK ? esp_core_dump_image_get(&addr, &size) : check;
    if (check != ESP_OK || got != ESP_OK || size == 0 || size > part->size) {
        format_invalid(buf, kChunk, esp_err_to_name(check != ESP_OK ? check : got != ESP_OK ? got : ESP_ERR_INVALID_SIZE));
        ESP_LOGI(TAG, "%s", buf);  // a dump that fails its CRC is neither copied nor erased
        return true;
    }

    Info info;
    info.dump_bytes = static_cast<std::uint32_t>(size);
    {
        esp_core_dump_summary_t summary;  // about 300 B: on this task's stack
        std::memset(&summary, 0, sizeof summary);
        if (esp_core_dump_get_summary(&summary) == ESP_OK)
            fill(info, summary);
    }
    char reason[kReasonMax + 1] = {};
    if (esp_core_dump_get_panic_reason(reason, sizeof reason) == ESP_OK)
        std::memcpy(info.panic_reason, reason, sizeof reason);

    Outcome out;
    unsigned log_number = 0;
    int ready = 0;
    for (std::uint32_t waited = 0; (ready = sd_log_ready(&log_number)) == 0 && waited < kCardWaitMs; waited += kPollMs)
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    if (ready < 0)
        out.reason = Reason::NoCard;
    else if (ready == 0)
        out.reason = Reason::CardTimeout;
    else if (mkdir(kDir, 0775) != 0 && errno != EEXIST)
        out.reason = Reason::MkdirFailed;
    else {
        const std::uint32_t number = pick_number(log_number, exists);
        char bin[16], txt[16], bin_path[40], txt_path[40];
        if (number == 0) {
            out.reason = Reason::NoFreeName;
        } else if (!file_name(bin, sizeof bin, number, "BIN") || !file_name(txt, sizeof txt, number, "TXT")) {
            out.reason = Reason::NoFreeName;
        } else {
            std::snprintf(bin_path, sizeof bin_path, "%s/%s", kDir, bin);
            std::snprintf(txt_path, sizeof txt_path, "%s/%s", kDir, txt);
            Verify v;
            v.dump_bytes = info.dump_bytes;
            Reason fail = write_dump(part, bin_path, info.dump_bytes, buf, v);
            if (fail == Reason::None) {
                read_back(bin_path, buf, v);
                fail = verify_reason(v);
            }
            if (fail != Reason::None) {
                remove(bin_path);  // never leave a partial or wrong file that looks like a dump
                out.reason = fail;
            } else {
                std::strcpy(out.bin, bin);
                const std::size_t n = format_sidecar(buf, kChunk, info, bin, static_cast<std::uint32_t>(log_number));
                out.sidecar = write_text(txt_path, buf, n);
                if (!out.sidecar)
                    remove(txt_path);
                out.erased = may_erase(v) && esp_core_dump_image_erase() == ESP_OK;
            }
        }
    }
    format_line(buf, kChunk, info, out);
    ESP_LOGI(TAG, "%s", buf);
    return true;
}

void save_task(void *) {
    vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));
    char buf[kChunk];
    if (run(buf))
        ESP_LOGI(TAG, "coredump_save stack_hwm_bytes=%u of %u", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                 static_cast<unsigned>(kStackBytes));
    vTaskDelete(nullptr);
}
}  // namespace

extern "C" void coredump_save_start(void) {
#ifdef MFD_MAPNAV
    // No task for a blank partition (run()'s first check, made here): its 6 KB stack was held for the 5 s start delay on every boot,
    // across the boot's internal-RAM low (live-nav, 2026-12-14). A dump of any other content still gets the task and run() decides.
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
    std::uint32_t first = 0;
    if (part && esp_partition_read(part, 0, &first, sizeof first) == ESP_OK && first == 0xFFFFFFFFu)
        return;
#endif
    xTaskCreate(save_task, "cd_save", kStackBytes, nullptr, 1, nullptr);
}

#else

extern "C" void coredump_save_start(void) {}

#endif
