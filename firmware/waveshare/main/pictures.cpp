// The Pictures screen on the board: file list, background loading, the slideshow and the USB console command `pic`.
// See pictures.hpp. Hold and transition times are PLACEHOLDERS until the owner has seen them on the panel.
#include "pictures.hpp"
#include "mfd/dust.hpp"
#include "mfd/maintenance.h"
#include "display_rotation_flush.h"
#include "sd_card.h"
#include "sd_log.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

namespace {
#define PIC_DIR SD_MOUNT_POINT "/PICS"
constexpr int side = 466;
constexpr std::size_t frame_bytes = std::size_t(side) * side * 2;
constexpr std::int64_t hold_us = 8000000, dust_us = 1200000;
constexpr unsigned max_files = MFD_PICTURES_MAX;
constexpr std::size_t io_bytes = 4096;
static_assert(frame_bytes == MFD_PICTURE_BYTES);
using Dust = mfd::dust::Dust<side, 40, LV_COLOR_16_SWAP != 0>;
static_assert(sizeof(lv_color_t) == 2, "the picture files are RGB565");

// ---- The card side: one task lists the folder and loads files. A request is an index and a buffer; the result is an atomic.
char names[max_files][13];
std::atomic<unsigned> file_count{0}, generation{0};
enum class Load : int { Idle, Busy, Ready, Failed };
std::atomic<Load> load_state{Load::Idle};
std::atomic<bool> rescan{true};
unsigned load_index;
std::uint16_t *load_into, *load_turned;      // the picture as LVGL shows it (upright), and turned to the panel's frame
const std::uint16_t *load_from;              // the turned picture now showing, whose grains the next transition needs (null at first)
std::uint16_t *atlas;
TaskHandle_t card_task;

bool valid_name(const char *name) { return mfd_picture_name_valid(name); }

void scan() {
    unsigned n = 0;
    file_count = 0;
    if (DIR *d = opendir(PIC_DIR)) {
        while (const dirent *e = readdir(d)) {
            char path[sizeof(PIC_DIR) + 14];
            struct stat st;
            if (n == max_files || !valid_name(e->d_name)) continue;
            std::snprintf(path, sizeof(path), PIC_DIR "/%.12s", e->d_name);
            if (stat(path, &st) || std::size_t(st.st_size) != frame_bytes) {
                printf("PIC skip name=%.12s reason=size\n", e->d_name);
                continue;
            }
            std::snprintf(names[n++], sizeof(names[0]), "%.12s", e->d_name);
        }
        closedir(d);
    }
    std::qsort(names, n, sizeof(names[0]), [](const void *a, const void *b) { return std::strcmp(static_cast<const char *>(a), static_cast<const char *>(b)); });
    ++generation;
    file_count = n;
    printf("PIC files=%u\n", n);
}

bool load_file(unsigned index, std::uint16_t *into) {
    if (index >= file_count) return false;
    char path[sizeof(PIC_DIR) + 14];
    std::snprintf(path, sizeof(path), PIC_DIR "/%s", names[index]);
    const auto t0 = esp_timer_get_time();
    const int fd = open(path, O_RDONLY);
    // The card's DMA needs internal memory; each piece is then copied to PSRAM.
    auto *piece = static_cast<std::uint8_t *>(heap_caps_malloc(io_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    std::size_t got = 0;
    while (fd >= 0 && piece && got < frame_bytes) {
        const auto n = read(fd, piece, std::min(io_bytes, frame_bytes - got));
        if (n <= 0) break;
        std::memcpy(reinterpret_cast<std::uint8_t *>(into) + got, piece, std::size_t(n));
        got += std::size_t(n);
    }
    heap_caps_free(piece);
    if (fd >= 0) close(fd);
    const auto t1 = esp_timer_get_time();
    if (got == frame_bytes) {  // all the slow work of the transition, done here while the picture before it is showing
        mfd_rot_picture(into, load_turned);
        if (load_from) Dust::make_atlas(load_from, atlas);
    }
    printf("PIC load name=%s ok=%d ms=%lld prepare_ms=%lld\n", names[index], got == frame_bytes, (long long)((t1 - t0) / 1000),
           (long long)((esp_timer_get_time() - t1) / 1000));
    return got == frame_bytes;
}

void card_loop(void *) {
    unsigned log_index;
    int ready;
    while ((ready = sd_log_ready(&log_index)) == 0) vTaskDelay(pdMS_TO_TICKS(500));
    if (ready < 0) {
        printf("PIC off reason=no-card\n");
        card_task = nullptr;
        vTaskDelete(nullptr);
    }
    for (;;) {
        if (rescan.exchange(false)) scan();
        if (load_state == Load::Busy) load_state = load_file(load_index, load_into) ? Load::Ready : Load::Failed;
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

// ---- The screen side (LVGL task only). Each picture is held twice: upright for LVGL, and turned for the transition, which goes straight
// to the panel (mfd_rot_show_direct) because LVGL and a rotation in every frame are too slow for a full-screen movement.
enum class Show { Empty, First, Hold, Dusting };
struct Picture { std::uint16_t *upright, *turned; };
Show show = Show::Empty;
Picture now_px, next_px;
Dust *dust;
lv_img_dsc_t image_dsc;
lv_obj_t *image;
bool built, next_ready, no_memory;
unsigned index_now, index_next, seen_generation, failures;
std::int64_t shown_us, dust_from_us;
struct { unsigned frames; std::int64_t step_us, step_max, draw_us, draw_max, last_us, gap_max; int grains_max; } stat_;

bool buffers() {
    if (dust) return true;
    if (no_memory) return false;
    void *p[6];
    bool ok = true;
    for (int i = 0; i < 6; ++i) {
        p[i] = heap_caps_malloc(i < 4 ? frame_bytes : i == 4 ? Dust::atlas_pixels * 2 : sizeof(Dust), MALLOC_CAP_SPIRAM);
        ok &= p[i] != nullptr;
    }
    if (!ok) {
        for (void *q : p) heap_caps_free(q);
        no_memory = true;
        printf("PIC off reason=no-psram\n");
        return false;
    }
    const auto px = [&p](int i) { return static_cast<std::uint16_t *>(p[i]); };
    now_px = {px(0), px(1)}, next_px = {px(2), px(3)}, atlas = px(4), dust = new (p[5]) Dust;
    std::memset(now_px.upright, 0, frame_bytes);
    image_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    image_dsc.header.w = side, image_dsc.header.h = side;
    image_dsc.data_size = frame_bytes;
    image_dsc.data = reinterpret_cast<const std::uint8_t *>(now_px.upright);
    return true;
}

bool request(unsigned index) {  // into next_px
    if (!card_task || load_state != Load::Idle) return false;
    load_index = index, load_into = next_px.upright, load_turned = next_px.turned;
    load_from = show == Show::Empty ? nullptr : now_px.turned;
    load_state = Load::Busy;
    xTaskNotifyGive(card_task);
    return true;
}

void land() {  // the new picture is the current one from here on; LVGL draws the same pixels the last frame left
    std::swap(now_px, next_px);
    image_dsc.data = reinterpret_cast<const std::uint8_t *>(now_px.upright);
    if (built) lv_obj_invalidate(image);
    index_now = index_next;
    next_ready = false;
    show = Show::Hold;
    shown_us = esp_timer_get_time();
}

void dust_step() {
    const auto t0 = esp_timer_get_time();
    const float p = float(t0 - dust_from_us) / float(dust_us);
    dust->step(p);
    const auto t1 = esp_timer_get_time();
    mfd_rot_show_direct([](void *d, int x1, int y1, int x2, int y2, std::uint16_t *out) { static_cast<const Dust *>(d)->compose(x1, y1, x2, y2, out); }, dust);
    const auto t2 = esp_timer_get_time();
    ++stat_.frames;
    stat_.step_us += t1 - t0, stat_.step_max = std::max(stat_.step_max, t1 - t0);
    stat_.draw_us += t2 - t1, stat_.draw_max = std::max(stat_.draw_max, t2 - t1);
    if (stat_.last_us) stat_.gap_max = std::max(stat_.gap_max, t2 - stat_.last_us);
    stat_.last_us = t2;
    stat_.grains_max = std::max(stat_.grains_max, dust->grains());
    if (p < 1) return;
    printf("PIC dust from=%u to=%u frames=%u ms=%lld fps_x10=%lld step_avg_us=%lld step_max_us=%lld draw_avg_us=%lld draw_max_us=%lld "
           "gap_max_us=%lld grains_max=%d\n",
           index_now, index_next, stat_.frames, (long long)((t2 - dust_from_us) / 1000),
           (long long)(stat_.frames * 10000000LL / (t2 - dust_from_us)), (long long)(stat_.step_us / stat_.frames), (long long)stat_.step_max,
           (long long)(stat_.draw_us / stat_.frames), (long long)stat_.draw_max, (long long)stat_.gap_max, stat_.grains_max);
    land();
}
}  // namespace

void pictures_start() {
    if (!card_task) xTaskCreate(card_loop, "pictures", 5120, nullptr, 1, &card_task);
}

bool pictures_present() { return file_count > 0 && !no_memory; }

bool pictures_scene_built() { return built; }

void pictures_scene_build(lv_obj_t *screen) {
    if (!buffers()) return;
    image = lv_img_create(screen);
    lv_img_set_src(image, &image_dsc);
    lv_obj_set_pos(image, 0, 0);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);
    built = true;
    shown_us = esp_timer_get_time();
}

void pictures_scene_drop() {
    if (!built) return;
    built = false;
    image = nullptr;
    if (show == Show::Dusting) {  // left in mid-transition: the next visit starts on the new picture
        land();
    }
}

void pictures_tick(bool shown, bool near) {
    if ((!shown && !near) || !file_count || !buffers()) return;
    const auto state = load_state.load();
    if (seen_generation != generation) {  // the folder was listed again: start over once the loader is free
        if (state == Load::Busy) return;
        load_state = Load::Idle;
        seen_generation = generation;
        next_ready = false, failures = 0, index_now = 0;
        show = Show::Empty;
        return;
    }
    const unsigned count = file_count;
    if (show == Show::Empty) {
        index_next = failures % count;
        if (request(index_next)) show = Show::First;
        return;
    }
    if (state == Load::Ready) {
        load_state = Load::Idle;
        failures = 0;
        if (show == Show::First) {
            land();
        } else next_ready = true;
    } else if (state == Load::Failed) {
        load_state = Load::Idle;
        if (++failures >= count) { printf("PIC off reason=unreadable\n"); file_count = 0; return; }
        if (show == Show::First) { show = Show::Empty; return; }
        index_next = (index_next + 1) % count;
        if (index_next != index_now) request(index_next);
        return;
    }
    if (!shown || !built || count < 2) return;
    const auto now = esp_timer_get_time();
    if (show == Show::Hold) {
        if (!next_ready) {
            if (state == Load::Idle) { index_next = (index_now + 1) % count; request(index_next); }
            return;
        }
        if (now - shown_us < hold_us) return;
        dust->begin(now_px.turned, atlas, next_px.turned, MFD_ROT_PICTURE_DEG, std::uint32_t(now));
        dust_from_us = now;
        stat_ = {};
        show = Show::Dusting;
    } else if (show == Show::Dusting) dust_step();
}

// ---- USB console: `pic ls`, `pic del <name>`, `pic put <name> <crc32 hex>`. After "PICP ready" the host sends the 434,312 bytes in pieces
// of 240; each piece is answered with "PICP <pieces>" before the next is sent, so the driver's receive buffer never overflows.
// The file is written under a temporary name, read back, checked against the CRC-32 and only then given its name.
namespace {
constexpr std::size_t piece_bytes = 240;
struct Put { char name[13]; std::uint32_t crc; SemaphoreHandle_t done; const char *result; };

void say(const char *text) { usb_serial_jtag_write_bytes(text, std::strlen(text), pdMS_TO_TICKS(500)); }

const char *receive(const Put &put) {
    mkdir(PIC_DIR, 0775);
    auto *buf = static_cast<std::uint8_t *>(heap_caps_malloc(io_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    const int fd = buf ? open(PIC_DIR "/UPLOAD.TMP", O_WRONLY | O_CREAT | O_TRUNC, 0664) : -1;
    const char *result = fd < 0 ? "open-failed" : nullptr;
    std::size_t got = 0, held = 0;
    if (!result) say("\nPICP ready\n");
    for (unsigned pieces = 0; !result && got < frame_bytes;) {
        const std::size_t want = std::min(piece_bytes, frame_bytes - got);
        std::size_t have = 0;
        std::uint8_t piece[piece_bytes];
        while (have < want) {
            const int n = usb_serial_jtag_read_bytes(piece + have, want - have, pdMS_TO_TICKS(3000));
            if (n <= 0) { result = "timeout"; break; }
            have += std::size_t(n);
        }
        if (result) break;
        for (std::size_t from = 0; from < want && !result;) {
            const auto n = std::min(want - from, io_bytes - held);
            std::memcpy(buf + held, piece + from, n);
            held += n, from += n;
            if (held == io_bytes || (from == want && got + want == frame_bytes)) {
                if (write(fd, buf, held) != int(held)) result = "write-failed";
                held = 0;
            }
        }
        got += want;
        char ack[24];
        std::snprintf(ack, sizeof(ack), "\nPICP %u\n", ++pieces);
        say(ack);
    }
    if (fd >= 0 && close(fd) && !result) result = "close-failed";
    if (!result) {
        std::uint32_t crc = 0;
        const int back = open(PIC_DIR "/UPLOAD.TMP", O_RDONLY);
        for (int n; back >= 0 && (n = read(back, buf, io_bytes)) > 0;) crc = esp_rom_crc32_le(crc, buf, std::uint32_t(n));
        if (back >= 0) close(back);
        if (crc != put.crc) result = "crc-mismatch";
    }
    heap_caps_free(buf);
    char path[sizeof(PIC_DIR) + 14];
    std::snprintf(path, sizeof(path), PIC_DIR "/%s", put.name);
    if (!result) {
        unlink(path);
        if (rename(PIC_DIR "/UPLOAD.TMP", path)) result = "rename-failed";
    }
    if (result) unlink(PIC_DIR "/UPLOAD.TMP");
    return result ? result : "ok";
}

void put_task(void *arg) {  // FatFs needs more stack than the console task has
    auto *put = static_cast<Put *>(arg);
    put->result = receive(*put);
    xSemaphoreGive(put->done);
    vTaskDelete(nullptr);
}

void list_again() {
    rescan = true;
    if (card_task) xTaskNotifyGive(card_task);
}
}  // namespace

extern "C" int pictures_command(const char *argument) {
    if (!argument || !card_task || !sd_log_active()) { printf("PIC usage: pic ls | pic put NAME.565 CRC32 | pic del NAME.565 (needs the card)\n"); return -1; }
    if (!std::strcmp(argument, "ls")) {
        for (unsigned i = 0; i < file_count; ++i) printf("PIC file name=%s\n", names[i]);
        printf("PIC ls end count=%u\n", unsigned(file_count));
        return 0;
    }
    char name[13] = "", crc[9] = "";
    const bool del = std::sscanf(argument, "del %12s", name) == 1;
    const bool put = !del && std::sscanf(argument, "put %12s %8s", name, crc) == 2;
    if ((!del && !put) || !valid_name(name)) { printf("PIC error reason=bad-argument\n"); return -1; }
    if (del) {
        char path[sizeof(PIC_DIR) + 14];
        std::snprintf(path, sizeof(path), PIC_DIR "/%s", name);
        const int rc = unlink(path);
        printf("PIC del name=%s ok=%d\n", name, rc == 0);
        list_again();
        return rc;
    }
    static Put job;
    std::snprintf(job.name, sizeof(job.name), "%s", name);
    job.crc = std::uint32_t(std::strtoul(crc, nullptr, 16));
    job.result = "no-task";
    if (!job.done) job.done = xSemaphoreCreateBinary();
    if (job.done && xTaskCreate(put_task, "pic_put", 6144, &job, 2, nullptr) == pdPASS) xSemaphoreTake(job.done, portMAX_DELAY);
    printf("PIC put name=%s result=%s\n", job.name, job.result);
    list_again();
    return std::strcmp(job.result, "ok") ? -1 : 0;
}
