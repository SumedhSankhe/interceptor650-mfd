// Ride log on the microSD card (development, owner 2026-12-03): everything the board prints on its console is also
// written to the card, so a ride needs no laptop. One new file per boot: /sdcard/LOGS/LOGnnnnn.TXT.
//
// Capture: stdout is replaced by a tee (funopen) before other tasks start. The tee writes every byte to the console
// device unchanged (USB logging with tools/bike/session.sh keeps working) and appends a copy, each line prefixed with
// the board uptime as "+SSSSS.mmm ", to a ring buffer in PSRAM. ESP_LOG output is routed through the same tee.
// Writer: a low-priority task mounts the card (never formats; see sd_card.c for `sd format`), drains the ring into
// the file every 0.5 s and fsyncs every 2 s, so an ignition-off loses at most about 2 s. With no card or an
// unreadable one, logging switches off and the ring is freed. If the ring fills (card stalled), bytes are dropped,
// counted and reported in the file. The display, telemetry and Bluetooth never wait for the card.
#include "sd_log.h"
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_card.h"
#include "esp_rom_crc.h"
#include "mbedtls/base64.h"
#ifdef MFD_HEALTH_LOG
#include "esp_vfs_fat.h"
#endif

#define RING_SIZE (128 * 1024)
// The writer's chunk is in PSRAM, which the SD host cannot read by DMA: each fwrite of it makes the SD driver allocate a temporary
// DMA buffer in internal RAM as large as the write (sdmmc_write_sectors, halving only when that fails). In live-nav, with less
// internal RAM, 8 KB writes took the DMA-capable low to 276 B during start-up (2026-12-14); 4 KB halved it, and 1 KB (memory pass
// Build A, 2026-12-15) caps the dip at 1 KB: the log averages about 1.3 KB/s, so most 500 ms drains are one or two pieces.
// Compared with a fixed DMA buffer for the card host (sdmmc_host_t.dma_aligned_buffer): no permanent internal RAM, and card reads
// (the maintenance download) keep their own larger temporary buffer.
#ifdef MFD_MAPNAV
#define CHUNK 1024
#else
#define CHUNK 8192
#endif
#define DRAIN_MS 500
#define SYNC_MS 2000
#define LOG_DIR SD_MOUNT_POINT "/LOGS"
#define COREDUMP_DIR SD_MOUNT_POINT "/COREDUMP" // CDnnnnn.BIN and .TXT from coredump_save.cpp; not part of /LOGS

static char *ring;
static size_t head, tail;           // head: next write; tail: next read
static portMUX_TYPE ring_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile bool capture;       // copy console output into the ring
static volatile bool active;        // the card is mounted and a file is open
static bool line_start = true;
static int console_fd = -1;
static volatile uint32_t dropped, written_kb;
static char file_name[32];
static volatile unsigned file_index;  // nnnnn of file_name, set before `active`
static volatile int log_state;        // 0 mount pending, 1 file open, -1 logging off (written by the writer task only)
static volatile int64_t last_sync_us;
static volatile bool flush_req;     // sd_log_flush(): the writer drains the ring and syncs at its next pass
static volatile bool mute_console;  // while a file is sent over USB, other output stays out of the stream
static volatile bool sending;

#ifdef MFD_HEALTH_LOG
// Board health (issue #151, logging only): read by board_health.c through sd_log_health(). Written by the writer task
// only, except where noted; every field is a 32-bit load or store, atomic on this core.
#define HEALTH_NONE UINT32_MAX
#define FREE_REFRESH_MS 60000
static volatile int health_state;                      // 0 mount pending, 1 file open, 2 logging off
static volatile uint32_t health_werr;                  // fwrite short counts and failed fflush/fsync, since boot
static volatile uint32_t health_wslow_ms = HEALTH_NONE; // slowest timed write since the last read (reader resets)
static volatile uint32_t health_free_kb = HEALTH_NONE;

static inline void health_note_ms(int64_t from_us) {
    const int64_t d = (esp_timer_get_time() - from_us) / 1000;
    const uint32_t ms = d < 0 ? 0 : (d > 0xFFFFFFF0 ? 0xFFFFFFF0u : (uint32_t)d);
    const uint32_t cur = health_wslow_ms;
    if (cur == HEALTH_NONE || ms > cur)
        health_wslow_ms = ms;
}

// FatFs keeps the free-cluster count after mount, so this is a lookup once the first call has found it. The first call
// can scan the FAT when the card has no valid FSINFO; it runs in the writer task before the file opens, and its duration
// is logged once ("health sd_free_first_ms") because it has not been measured on the board.
static void health_refresh_free(void) {
    uint64_t total = 0, free_bytes = 0;
    if (esp_vfs_fat_info(SD_MOUNT_POINT, &total, &free_bytes) == ESP_OK)
        health_free_kb = (uint32_t)(free_bytes / 1024 > 0xFFFFFFF0u ? 0xFFFFFFF0u : free_bytes / 1024);
    else
        health_free_kb = HEALTH_NONE;
}

void sd_log_health(struct sd_log_health *out) {
    out->state = health_state == 1 ? 1 : health_state == 2 ? 2 : 0;
    out->write_errors = health_werr;
    const uint32_t w = __atomic_exchange_n(&health_wslow_ms, HEALTH_NONE, __ATOMIC_RELAXED);
    out->slowest_write_valid = w != HEALTH_NONE;
    out->slowest_write_ms = w;
    out->free_valid = health_free_kb != HEALTH_NONE;
    out->free_kb = health_free_kb;
}
#endif

static void ring_put(const char *data, size_t n) {
    portENTER_CRITICAL(&ring_lock);
    for (size_t i = 0; i < n; ++i) {
        const size_t next = (head + 1) % RING_SIZE;
        if (next == tail) {
            dropped += (uint32_t)(n - i);
            break;
        }
        ring[head] = data[i];
        head = next;
    }
    portEXIT_CRITICAL(&ring_lock);
}

static size_t ring_take(char *out, size_t max) {
    size_t n = 0;
    portENTER_CRITICAL(&ring_lock);
    while (tail != head && n < max) {
        out[n++] = ring[tail];
        tail = (tail + 1) % RING_SIZE;
    }
    portEXIT_CRITICAL(&ring_lock);
    return n;
}

static int tee_write(void *cookie, const char *buf, int n) {
    (void)cookie;
    if (n <= 0)
        return 0;
    if (console_fd >= 0 && !mute_console)
        write(console_fd, buf, n); // the console device, exactly as before
    if (capture && ring) {
        // Copy into the ring with "+uptime " at each line start (the console copy stays unprefixed).
        int from = 0;
        for (int i = 0; i < n; ++i) {
            if (line_start) {
                char stamp[24];
                const int64_t us = esp_timer_get_time();
                const int len = snprintf(stamp, sizeof(stamp), "+%lld.%03lld ", (long long)(us / 1000000),
                                         (long long)((us / 1000) % 1000));
                ring_put(stamp, (size_t)len);
                line_start = false;
            }
            if (buf[i] == '\n') {
                ring_put(buf + from, (size_t)(i + 1 - from));
                from = i + 1;
                line_start = true;
            }
        }
        if (from < n)
            ring_put(buf + from, (size_t)(n - from));
    }
    return n;
}

static FILE *tee;

static int tee_vprintf(const char *fmt, va_list args) { return vfprintf(tee, fmt, args); }

static unsigned next_index(void) {
    unsigned best = 0;
    DIR *d = opendir(LOG_DIR);
    if (!d)
        return 1;
    for (struct dirent *e; (e = readdir(d));) {
        unsigned v;
        if (sscanf(e->d_name, "LOG%5u", &v) == 1 && v > best)
            best = v;
    }
    closedir(d);
    return best + 1;
}

static void stop(const char *why) {
    capture = false;
    active = false;
    log_state = -1;
#ifdef MFD_HEALTH_LOG
    health_state = 2;
#endif
    printf("SD log=off reason=%s\n", why);
    portENTER_CRITICAL(&ring_lock);
    char *r = ring;
    ring = NULL;
    head = tail = 0;
    portEXIT_CRITICAL(&ring_lock);
    heap_caps_free(r);
}

static void writer(void *param) {
    (void)param;
    if (!sd_mount_for_log()) {
        stop("no-card-or-not-fat");
        vTaskDelete(NULL);
    }
#ifdef MFD_HEALTH_LOG
    {
        const int64_t t0 = esp_timer_get_time();
        health_refresh_free();
        printf("health sd_free_first_ms=%lld\n", (long long)((esp_timer_get_time() - t0) / 1000));
    }
#endif
    mkdir(LOG_DIR, 0775);
    const unsigned index = next_index();
    snprintf(file_name, sizeof(file_name), "LOG%05u.TXT", index);
    char path[64];
    snprintf(path, sizeof(path), LOG_DIR "/%s", file_name);
    FILE *f = fopen(path, "w");
    if (!f) {
        stop("open-failed");
        vTaskDelete(NULL);
    }
    file_index = index;
    active = true;
    log_state = 1;
#ifdef MFD_HEALTH_LOG
    health_state = 1;
#endif
    const esp_app_desc_t *app = esp_app_get_description();
    printf("SD log=on file=%s elf=%02x%02x%02x%02x compiled=%s_%s\n", file_name, app->app_elf_sha256[0],
           app->app_elf_sha256[1], app->app_elf_sha256[2], app->app_elf_sha256[3], app->date, app->time);
    char *chunk = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM);
    uint32_t reported_drops = 0;
    size_t total = 0;
    int64_t last_sync = esp_timer_get_time();
#ifdef MFD_HEALTH_LOG
    int64_t last_free_us = last_sync;
#endif
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(DRAIN_MS));
        if (dropped != reported_drops) {
            reported_drops = dropped;
            printf("SD log dropped_bytes=%" PRIu32 "\n", reported_drops);
        }
        for (size_t n; chunk && (n = ring_take(chunk, CHUNK)) > 0;) {
#ifdef MFD_HEALTH_LOG
            const int64_t w0 = esp_timer_get_time();
#endif
            const size_t wrote = fwrite(chunk, 1, n, f);
#ifdef MFD_HEALTH_LOG
            health_note_ms(w0);
#endif
            if (wrote != n) {
#ifdef MFD_HEALTH_LOG
                ++health_werr;
#endif
                fclose(f);
                stop("write-failed");
                heap_caps_free(chunk);
                vTaskDelete(NULL);
            }
            total += n;
        }
        written_kb = (uint32_t)(total / 1024);
        const int64_t now = esp_timer_get_time();
        if (flush_req || now - last_sync >= SYNC_MS * 1000) {
#ifdef MFD_HEALTH_LOG
            const int64_t s0 = esp_timer_get_time();
            const int flush_rc = fflush(f);
            const int sync_rc = fsync(fileno(f));
            health_note_ms(s0);
            if (flush_rc != 0 || sync_rc != 0)
                ++health_werr;
            if ((now - last_free_us) / 1000 >= FREE_REFRESH_MS) {
                health_refresh_free();
                last_free_us = now;
            }
#else
            fflush(f);
            fsync(fileno(f));
#endif
            last_sync = now;
            last_sync_us = now;
            flush_req = false;
        }
    }
}

void sd_log_start(void) {
    ring = heap_caps_malloc(RING_SIZE, MALLOC_CAP_SPIRAM);
    if (!ring)
        return;
    console_fd = fileno(stdout);
    tee = funopen(NULL, NULL, tee_write, NULL, NULL);
    if (!tee) {
        heap_caps_free(ring);
        ring = NULL;
        return;
    }
    setvbuf(tee, NULL, _IOLBF, 256);
    // Tasks created from now on inherit the global stdout; the current task switches now.
    _GLOBAL_REENT->_stdout = tee;
    stdout = tee;
    esp_log_set_vprintf(tee_vprintf);
    capture = true;
    xTaskCreate(writer, "sd_log", 4096, NULL, 1, NULL);
}

bool sd_log_active(void) { return active; }

// 1 and the log number (nnnnn of LOGnnnnn.TXT) once this boot's file is open; 0 while the card is still being mounted;
// -1 when logging is off. Does not touch the health counters.
int sd_log_ready(unsigned *index) {
    const int st = log_state;
    if (st == 1 && index)
        *index = file_index;
    return st;
}

// Asks the writer to drain the ring and sync now, and waits (up to timeout_ms) until it has. Used before a deliberate
// restart so the last console lines (for example the maintenance entry decision) reach the card: the writer otherwise
// drains every DRAIN_MS and syncs every SYNC_MS, and a restart 100 ms later loses everything in between.
void sd_log_flush(uint32_t timeout_ms) {
    if (!active)
        return;
    flush_req = true;
    for (uint32_t waited = 0; flush_req && active && waited < timeout_ms; waited += 20)
        vTaskDelay(pdMS_TO_TICKS(20));
}

void sd_log_status(void) {
    if (!active) {
        printf("SD log=off\n");
        return;
    }
    printf("SD log=on file=%s written_kb=%" PRIu32 " dropped_bytes=%" PRIu32 " last_sync_ms_ago=%lld\n", file_name,
           written_kb, dropped, (long long)((esp_timer_get_time() - last_sync_us) / 1000));
}

// ---- Reading the card over USB (no card reader needed): "sd ls" and "sd get <name>".
// Lines go straight to the console device, never into the ring, so the log does not record its own transfer. During
// "sd get" other console output is kept off USB (it is still logged) so the stream stays clean for tools/bike/fetch.py:
//   SD get begin name=<n> bytes=<size>
//   SDB <base64 of up to 1536 bytes>    (repeated)
//   SD get end name=<n> bytes=<sent> crc32=<hex>   (CRC-32 as zlib/binascii.crc32)
// "sd cdls" and "sd cdget <name>" are the same for the /COREDUMP folder (CDnnnnn.BIN, CDnnnnn.TXT).

static void raw(const char *fmt, ...) {
    char line[2200];
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    if (n > 0 && console_fd >= 0)
        write(console_fd, line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
}

// `prefix` is "LOG" for the ride logs and "CD" for the core dump folder.
static bool valid_name(const char *name, const char *prefix) {
    const size_t n = strlen(name);
    if (n < 5 || n > 12 || strncmp(name, prefix, strlen(prefix)))
        return false;
    for (size_t i = 0; i < n; ++i)
        if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'A' && name[i] <= 'Z') || name[i] == '.'))
            return false;
    return true;
}

static void list_files(const char *dir) {
    DIR *d = opendir(dir);
    int count = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[sizeof(COREDUMP_DIR) + 2 + sizeof(e->d_name)];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
            raw("SD file name=%s bytes=%ld%s" "%s", e->d_name, (long)st.st_size,
                !strcmp(e->d_name, file_name) && active ? " current=1" : "", "\n");
            ++count;
        }
    }
    if (d)
        closedir(d);
    raw("SD ls end count=%d\n", count);
}

static void send_file(const char *dir, const char *name) {
    char path[64];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    struct stat st;
    if (!f || stat(path, &st) != 0) {
        if (f)
            fclose(f);
        raw("SD get error name=%s reason=not-found\n", name);
        return;
    }
    static unsigned char in[1536];
    static unsigned char out[2100];
    uint32_t crc = 0;
    size_t sent = 0;
    mute_console = true;
    vTaskDelay(pdMS_TO_TICKS(50)); // let a line already being printed finish
    raw("\nSD get begin name=%s bytes=%ld\n", name, (long)st.st_size);
    for (size_t n; (n = fread(in, 1, sizeof(in), f)) > 0;) {
        size_t olen = 0;
        mbedtls_base64_encode(out, sizeof(out), &olen, in, n);
        out[olen] = 0;
        raw("SDB %s\n", out);
        crc = esp_rom_crc32_le(crc, in, n);
        sent += n;
    }
    fclose(f);
    raw("SD get end name=%s bytes=%u crc32=%08" PRIx32 "\n", name, (unsigned)sent, crc);
    mute_console = false;
}

static char get_name[16];

// op: 1 ls /LOGS, 2 get /LOGS, 3 ls /COREDUMP, 4 get /COREDUMP
static void transfer_task(void *arg) {
    switch ((intptr_t)arg) {
    case 1: list_files(LOG_DIR); break;
    case 2: send_file(LOG_DIR, get_name); break;
    case 3: list_files(COREDUMP_DIR); break;
    default: send_file(COREDUMP_DIR, get_name); break;
    }
    sending = false;
    vTaskDelete(NULL);
}

bool sd_log_command(const char *argument) {
    if (!argument)
        return false;
    // "ls" / "get <name>" read /LOGS; "cdls" / "cdget <name>" read /COREDUMP (read-only, same stream format).
    const bool cd = !strcmp(argument, "cdls") || !strncmp(argument, "cdget ", 6);
    const bool ls = !strcmp(argument, "ls") || !strcmp(argument, "cdls");
    const bool get = !strncmp(argument, "get ", 4) || !strncmp(argument, "cdget ", 6);
    if (!ls && !get)
        return false;
    if (!active) {
        raw("SD log=off (no card mounted)\n");
        return true;
    }
    if (get) {
        const char *name = argument + (cd ? 6 : 4);
        if (!valid_name(name, cd ? "CD" : "LOG")) {
            raw("SD get error reason=bad-name\n");
            return true;
        }
        snprintf(get_name, sizeof(get_name), "%s", name);
    }
    if (sending)
        return true;
    sending = true;
    if (xTaskCreate(transfer_task, "sd_get", 6144, (void *)(intptr_t)((cd ? 2 : 0) + (ls ? 1 : 2)), 1, NULL) != pdPASS)
        sending = false;
    return true;
}
