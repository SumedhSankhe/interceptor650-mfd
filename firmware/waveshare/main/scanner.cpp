// The #130 identifier scanner image (MFD_SCANNER, variant `scanner`, local only): read-only UDS service 0x22 scan of
// the ECU through the Vgate, resumable across short ignition-on sessions. Design: docs/research/did-scanner.md.
//
// This module replaces obd_bench.cpp in the scanner variant. It keeps the dashboard's glue (the shared Application, the
// Tripper pod and phone-time hooks) so the board still draws the face and the RE app still sets the clock, but the
// adapter link is owned by the scan session (firmware/include/mfd/uds_session.hpp), not by the OBD acquisition: the
// adapter can have only one request outstanding, so the face shows the ECU as missing during a scan.
//
// Files on the card (private, never committed): /sdcard/SCAN/ANS.TXT (identifiers that answered, cumulative) and one
// /sdcard/SCAN/SCnnnnn.LOG per session. Every line is a checksummed record (uds_scan.hpp). Progress is saved to NVS
// (namespace "scan", key "progress") only after the log has been flushed to the card.
//
// Every byte written to the adapter comes from uds::make_wire() through the session; nothing here composes a command.
#include "obd_bench.hpp"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_app_desc.h"
#include "lvgl.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mfd/uds_session.hpp"
#include "nvs.h"
#include "nvs_flash.h"
#include "rtc.hpp"
#include "scanner.h"
#include "sd_log.h"
#include "vgate_bench.h"

extern "C" bool mfd_lvgl_lock(int timeout_ms);
extern "C" void mfd_lvgl_unlock(void);

namespace {
using namespace mfd;
constexpr const char *TAG = "scan";
constexpr const char *SCAN_DIR = "/sdcard/SCAN";
constexpr const char *ANS_PATH = "/sdcard/SCAN/ANS.TXT";

std::unique_ptr<Application> app;
SemaphoreHandle_t app_lock;

std::uint64_t now_ms() { return std::uint64_t(esp_timer_get_time() / 1000); }

// ---- the console commands ask, the task acts --------------------------------------------------------------------
enum Request : int { None, Reset, FullOn, FullOff, Rescan };
volatile int request = None;

// ---- real time ------------------------------------------------------------------------------------------------
std::int64_t anchor_unix_ms = 0, anchor_us = 0;
ClockQuality anchor_quality = ClockQuality::Unknown;
std::uint64_t anchor_at_ms = 0;
void refresh_clock(std::uint64_t now) {
    if (anchor_at_ms && now < anchor_at_ms + 30000) return;
    anchor_at_ms = now;
    if (!mfd_lvgl_lock(200)) return;
    const RtcSample sample = rtc_read();
    mfd_lvgl_unlock();
    const auto ts = sample.reading.timestamp();
    if (sample.error == ESP_OK && ts.unix_ms && ts.quality != ClockQuality::Unknown) {
        anchor_unix_ms = *ts.unix_ms;
        anchor_us = sample.monotonic_us;
        anchor_quality = ts.quality;
    }
}
std::uint64_t unix_ms() {
    if (anchor_quality == ClockQuality::Unknown) return 0;
    return std::uint64_t(anchor_unix_ms + (esp_timer_get_time() - anchor_us) / 1000);
}

// ---- NVS progress ----------------------------------------------------------------------------------------------
bool load_progress(uds::Progress &out) {
    nvs_handle_t h;
    if (nvs_open("scan", NVS_READONLY, &h) != ESP_OK) return false;
    std::uint8_t blob[uds::progress_size];
    std::size_t size = sizeof blob;
    const bool ok = nvs_get_blob(h, "progress", blob, &size) == ESP_OK;
    nvs_close(h);
    if (!ok) return false;
    const auto p = uds::decode_progress(blob, size);
    if (!p) return false;
    out = *p;
    return true;
}
esp_err_t save_progress(const uds::Progress &p) {
    nvs_handle_t h;
    esp_err_t err = nvs_open("scan", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    const auto blob = uds::encode(p);
    err = nvs_set_blob(h, "progress", blob.data(), blob.size());
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}
esp_err_t erase_progress() {
    nvs_handle_t h;
    esp_err_t err = nvs_open("scan", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_erase_key(h, "progress");
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// ---- the card --------------------------------------------------------------------------------------------------
FILE *log_file, *ans_file;
std::uint64_t seq;
std::uint64_t last_sync_ms;
bool card;

unsigned next_log_index() {
    unsigned best = 0;
    if (DIR *d = opendir(SCAN_DIR)) {
        for (dirent *e; (e = readdir(d));) {
            unsigned v;
            if (std::sscanf(e->d_name, "SC%5u", &v) == 1 && v > best) best = v;
        }
        closedir(d);
    }
    return best + 1;
}

void emit(char kind, const char *body) {
    char line[420];
    const auto n = uds::format_record(line, sizeof line, kind, seq++, now_ms(), unix_ms(), body);
    if (!n) return;
    line[n - 1] = '\0';  // the console copy carries no newline of its own
    std::printf("SCAN %s\n", line);
    if (log_file) {
        line[n - 1] = '\n';
        if (std::fwrite(line, 1, n, log_file) != n) {
            std::fclose(log_file);
            log_file = nullptr;
            std::printf("SCAN log write failed; card logging stopped\n");
        }
    }
}
void sync_files() {
    if (log_file) { std::fflush(log_file); fsync(fileno(log_file)); }
    if (ans_file) { std::fflush(ans_file); fsync(fileno(ans_file)); }
    last_sync_ms = now_ms();
}
void header(const uds::Progress &p, bool resumed) {
    static char elf[65];
    if (!elf[0]) esp_app_get_elf_sha256(elf, sizeof elf);
    char body[220];
    const char *q = anchor_quality == ClockQuality::Trusted ? "trusted" : anchor_quality == ClockQuality::Unverified ? "unverified" : "unset";
    std::snprintf(body, sizeof body, "scanner=1 elf=%.8s clock=%s resumed=%d ordinal=%u sessions=%u flags=%u gap_level=%u synthetic=0", elf, q,
                  resumed ? 1 : 0, unsigned(p.ordinal), unsigned(p.sessions), unsigned(p.flags), unsigned(p.gap_level));
    emit('H', body);
}
void open_log(const uds::Progress &p, bool resumed) {
    if (!card || log_file) return;
    char path[48];
    std::snprintf(path, sizeof path, "%s/SC%05u.LOG", SCAN_DIR, next_log_index());
    log_file = std::fopen(path, "w");
    if (!log_file) std::printf("SCAN open failed %s\n", path);
    seq = 0;
    header(p, resumed);
}
void close_log() {
    sync_files();
    if (log_file) { std::fclose(log_file); log_file = nullptr; }
}

// Identifiers that answered in earlier sessions. Lines that fail their checksum (a partial last line) are ignored.
std::size_t load_answered(uds::Key *out, std::size_t cap) {
    std::size_t n = 0;
    FILE *f = std::fopen(ANS_PATH, "r");
    if (!f) return 0;
    char line[420];
    while (std::fgets(line, sizeof line, f)) {
        const std::size_t len = std::strlen(line);
        if (!len || line[len - 1] != '\n') continue;  // incomplete: no newline
        const auto rec = uds::parse_record(std::string_view(line, len - 1));
        if (!rec || rec->kind != 'A') continue;
        const auto key = uds::parse_key_text(rec->body.substr(0, rec->body.find(',')));
        if (!key) continue;
        bool known = false;
        for (std::size_t i = 0; i < n; ++i) known |= out[i] == *key;
        if (!known && n < cap) out[n++] = *key;
    }
    std::fclose(f);
    return n;
}

// ---- the on-screen status (the owner has no console at the bike) -------------------------------------------------
// The scan task writes a snapshot; an LVGL timer draws it on the top layer, over the face. Nothing here touches the link.
struct Ui {
    std::uint8_t phase = 0, link = 0, card = 0, clock = 0, up = 0;
    std::uint32_t ordinal = 0, end = 0, answered = 0, gap = 0, replies = 0;
    float volts = 0;
} ui;
portMUX_TYPE ui_lock = portMUX_INITIALIZER_UNLOCKED;
void publish_ui(const uds::Session &s, bool link_ready) {
    Ui u;
    u.phase = std::uint8_t(s.phase());
    u.link = link_ready;
    u.card = card && log_file;
    u.clock = anchor_quality == ClockQuality::Unknown ? 0 : anchor_quality == ClockQuality::Trusted ? 2 : 1;
    u.ordinal = s.ordinal();
    u.end = uds::tier_end(s.progress().flags & uds::Progress::Full ? uds::Tier::C : uds::Tier::X);
    u.answered = std::uint32_t(s.answered_count());
    u.gap = s.tuner().gap_ms();
    u.replies = s.reply_count();
    u.volts = float(s.volts());
    u.up = std::uint8_t(now_ms() / 1000 > 255 ? 255 : now_ms() / 1000);
    portENTER_CRITICAL(&ui_lock);
    ui = u;
    portEXIT_CRITICAL(&ui_lock);
}
lv_obj_t *ui_banner, *ui_detail, *ui_bar;
// Rate of the sweep, smoothed, for the time-left estimate (LVGL task only).
float eta_rate = 0;
std::uint32_t eta_last_ordinal = 0;
std::int64_t eta_last_us = 0;
void draw_ui(lv_timer_t *) {
    Ui u;
    portENTER_CRITICAL(&ui_lock);
    u = ui;
    portEXIT_CRITICAL(&ui_lock);
    using uds::Phase;
    const auto phase = Phase(u.phase);
    char banner[40], detail[200], hint[64] = "";
    lv_color_t color = lv_color_hex(0xffb020);
    const unsigned pct = u.end ? unsigned(std::uint64_t(u.ordinal) * 100 / u.end) : 0;
    switch (phase) {
    case Phase::Idle: case Phase::Setup:
        if (!u.link) { std::snprintf(banner, sizeof banner, "WAIT: VGATE"); std::snprintf(hint, sizeof hint, "phone Bluetooth off"); }
        else std::snprintf(banner, sizeof banner, "LINKING");
        break;
    case Phase::DtcStart: std::snprintf(banner, sizeof banner, "READING CODES"); color = lv_color_hex(0x40a0ff); break;
    case Phase::DtcEnd: std::snprintf(banner, sizeof banner, "READING CODES"); color = lv_color_hex(0x40a0ff); break;
    case Phase::Probe: case Phase::Sweep:
        std::snprintf(banner, sizeof banner, "SCANNING %u%%", pct); color = lv_color_hex(0x40a0ff);
        break;
    case Phase::Poll:
        if (u.answered == 0) {
            // The sweep finished and nothing answered: polling has nothing to watch, so scenarios would show nothing.
            std::snprintf(banner, sizeof banner, "NOTHING FOUND"); color = lv_color_hex(0xff4040);
            std::snprintf(hint, sizeof hint, "0 answered: scenarios useless");
        } else {
            std::snprintf(banner, sizeof banner, "POLLING"); color = lv_color_hex(0x30d060);
            std::snprintf(hint, sizeof hint, "START SCENARIOS");
        }
        break;
    case Phase::Waiting:
        std::snprintf(banner, sizeof banner, "ECU SILENT"); std::snprintf(hint, sizeof hint, "saved; ignition on?");
        break;
    case Phase::Stopped:
        std::snprintf(banner, sizeof banner, "NO 0x22"); color = lv_color_hex(0xff4040);
        std::snprintf(hint, sizeof hint, "stopped, nothing sent");
        break;
    default: std::snprintf(banner, sizeof banner, "?"); break;
    }
    char volts[16] = "-";
    if (u.volts > 0) std::snprintf(volts, sizeof volts, "%.1f V", double(u.volts));
    std::snprintf(detail, sizeof detail, "%s\n\nvgate: %s\npos %u/%u  found %u\ngap %u ms  replies %u\nclock: %s   log: %s\nbattery: %s",
                  hint, u.link ? "linked" : "no link", unsigned(u.ordinal), unsigned(u.end), unsigned(u.answered),
                  unsigned(u.gap), unsigned(u.replies), u.clock == 2 ? "set" : u.clock == 1 ? "unverified" : "not set",
                  u.card ? "on" : "NO CARD", volts);
    // Progress bar and time left, during the probe and sweep only.
    const bool scanning = phase == Phase::Probe || phase == Phase::Sweep;
    const std::int64_t t_us = esp_timer_get_time();
    if (scanning && u.ordinal >= eta_last_ordinal && eta_last_us) {
        const float dt = float(t_us - eta_last_us) / 1e6f;
        if (dt > 0.2f) {
            const float inst = float(u.ordinal - eta_last_ordinal) / dt;
            eta_rate = eta_rate > 0 ? 0.8f * eta_rate + 0.2f * inst : inst;
        }
    } else if (!scanning) {
        eta_rate = 0;
    }
    eta_last_ordinal = u.ordinal;
    eta_last_us = t_us;
    if (scanning) {
        lv_bar_set_value(ui_bar, int(u.end ? std::uint64_t(u.ordinal) * 1000 / u.end : 0), LV_ANIM_OFF);
        lv_obj_clear_flag(ui_bar, LV_OBJ_FLAG_HIDDEN);
        if (eta_rate > 0.5f && u.end > u.ordinal) {
            const unsigned left = unsigned(float(u.end - u.ordinal) / eta_rate);
            if (left >= 90) std::snprintf(hint, sizeof hint, "about %u min left", (left + 30) / 60);
            else std::snprintf(hint, sizeof hint, "about %u s left", left);
        } else {
            std::snprintf(hint, sizeof hint, "estimating time left");
        }
    } else {
        lv_obj_add_flag(ui_bar, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(ui_banner, banner);
    lv_obj_set_style_text_color(ui_banner, color, 0);
    lv_label_set_text(ui_detail, detail);
}

// ---- the task --------------------------------------------------------------------------------------------------
uds::Session *session;
alignas(uds::Session) std::uint8_t session_storage[sizeof(uds::Session)];

void status_line(std::uint64_t now) {
    std::uint32_t c[7];
    vgate_link_counters(c);
    ESP_LOGI(TAG, "SCAN status t_s=%" PRIu64 " phase=%.*s ordinal=%u/%u answered=%u gap_ms=%u replies=%u events_dropped=%u card=%d log=%d scans=%u connects=%u drops=%u",
             now / 1000, int(uds::name(session->phase()).size()), uds::name(session->phase()).data(),
             unsigned(session->ordinal()), unsigned(uds::tier_end(session->progress().flags & uds::Progress::Full ? uds::Tier::C : uds::Tier::X)),
             unsigned(session->answered_count()), unsigned(session->tuner().gap_ms()), unsigned(session->reply_count()),
             unsigned(session->events_dropped()), card ? 1 : 0, log_file ? 1 : 0, unsigned(c[0]), unsigned(c[1]), unsigned(c[2]));
}

void handle(const uds::Event &e) {
    switch (e.kind) {
    case uds::Event::Kind::Record: emit(e.tag, std::string(e.text()).c_str()); break;
    case uds::Event::Kind::Answered: {
        char line[420];
        const auto n = uds::format_record(line, sizeof line, 'A', seq++, now_ms(), unix_ms(), e.text());
        if (n && ans_file) { std::fwrite(line, 1, n, ans_file); std::fflush(ans_file); }
        if (n) { line[n - 1] = '\0'; std::printf("SCAN %s\n", line); if (log_file) { line[n - 1] = '\n'; std::fwrite(line, 1, n, log_file); } }
        break;
    }
    case uds::Event::Kind::Checkpoint: {
        // Flush to the card first, then move the marker: the marker never gets ahead of the records.
        sync_files();
        const auto err = save_progress(e.progress);
        std::printf("SCAN checkpoint ordinal=%u answered=%u flags=%u gap_level=%u nvs=%s\n", unsigned(e.progress.ordinal),
                    unsigned(e.progress.answered), unsigned(e.progress.flags), unsigned(e.progress.gap_level), esp_err_to_name(err));
        break;
    }
    case uds::Event::Kind::CloseLog: close_log(); break;
    case uds::Event::Kind::OpenLog: open_log(session->progress(), true); break;
    }
}

void task(void *) {
    // The card: mounted by the console logger (sd_log.c). Wait for it, but do not depend on it.
    for (int i = 0; i < 200 && !sd_log_active(); ++i) vTaskDelay(pdMS_TO_TICKS(100));
    card = sd_log_active();
    if (card) {
        mkdir(SCAN_DIR, 0775);
        ans_file = std::fopen(ANS_PATH, "a");
        if (ans_file) { std::fputc('\n', ans_file); std::fflush(ans_file); }  // a partial last line cannot merge with the next
    } else {
        std::printf("SCAN no card: progress is kept in NVS, the answered list and the log are not\n");
    }
    uds::Progress progress;
    const bool resumed = load_progress(progress);
    uds::Key answered[uds::Session::max_answered];
    const std::size_t answered_count = card ? load_answered(answered, uds::Session::max_answered) : 0;
    refresh_clock(now_ms());
    session = new (session_storage) uds::Session(uds::Config{}, progress, answered, answered_count, resumed);
    open_log(session->progress(), resumed);
    std::printf("SCAN start resumed=%d ordinal=%u answered=%u phase=%.*s\n", resumed ? 1 : 0, unsigned(progress.ordinal),
                unsigned(answered_count), int(uds::name(session->phase()).size()), uds::name(session->phase()).data());
    vgate_link_attach();

    std::uint32_t current = 0;
    std::uint64_t next_status = now_ms() + 5000;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2));
        const auto now = now_ms();

        const int asked = request;
        if (asked != None) {
            request = None;
            uds::Progress p = session->progress();
            p.ordinal = session->ordinal();
            if (asked == Reset) {
                erase_progress();
                if (card) { close_log(); if (ans_file) { std::fclose(ans_file); ans_file = nullptr; } rename(ANS_PATH, "/sdcard/SCAN/ANS.OLD"); }
                std::printf("SCAN reset: progress erased, answer list moved to ANS.OLD; restarting\n");
            } else if (asked == Rescan) {
                // Scan tiers A and B again from the start, keeping the answer list (for example with the engine running).
                p.ordinal = 0;
                p.flags &= std::uint8_t(~(uds::Progress::SweepDone | uds::Progress::ProbeDone));
                sync_files();
                save_progress(p);
                std::printf("SCAN rescan saved; restarting\n");
            } else {
                if (asked == FullOn) p.flags |= uds::Progress::Full;
                else p.flags &= std::uint8_t(~uds::Progress::Full);
                p.flags &= std::uint8_t(~uds::Progress::SweepDone);
                sync_files();
                save_progress(p);
                std::printf("SCAN full=%d saved; restarting\n", asked == FullOn ? 1 : 0);
            }
            std::fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(200));
            esp_restart();
        }

        refresh_clock(now);
        const auto gen = vgate_link_ready();
        if (gen != current) {
            if (current) session->link_down(now);
            current = gen;
            if (gen) session->link_up(now);
        }
        vgate_link_poll(!current);

        char text[256];
        std::int64_t at_us = 0;
        if (current && vgate_link_take_reply(text, sizeof text, &at_us)) {
            // The reply runs up to and including the prompt; the session reads what precedes it.
            const std::string_view whole(text);
            const auto prompt = whole.find('>');
            session->notify(whole.substr(0, prompt), prompt != std::string_view::npos, whole.size() >= sizeof text - 1,
                            std::max<std::uint64_t>(std::uint64_t(at_us / 1000), now));
        }
        session->tick(now);
        if (current) {
            if (const auto wire = session->next_write(now)) {
                const int rc = vgate_link_write(wire->text.data(), wire->size, gen);
                if (rc) {
                    ESP_LOGW(TAG, "SCAN tx rc=%d", rc);
                    session->write_failed(now_ms());
                }
            }
        }
        if (session->want_drop()) {
            session->clear_drop();
            vgate_link_drop("scanner");
        }
        uds::Event e;
        while (session->take_event(e)) handle(e);
        if (log_file && now - last_sync_ms >= 1000) sync_files();
        publish_ui(*session, current != 0);
        if (now >= next_status) {
            next_status += 5000;
            status_line(now);
        }
    }
}
} // namespace

LV_FONT_DECLARE(gen3_l22);  // Liberation Sans Bold, printable ASCII (tools/fonts/gen3_fonts.py); gen3_l40 is linked in this image only
LV_FONT_DECLARE(gen3_l40);

// Called from dashboard_start with the LVGL lock held: a full-screen status page on the top layer.
extern "C" void scanner_screen_init(void) {
    lv_obj_t *page = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, 466, 466);
    lv_obj_set_style_bg_color(page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    ui_banner = lv_label_create(page);
    lv_obj_set_style_text_font(ui_banner, &gen3_l40, 0);
    lv_obj_set_width(ui_banner, 360);
    lv_obj_set_style_text_align(ui_banner, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui_banner, LV_ALIGN_TOP_MID, 0, 70);
    ui_detail = lv_label_create(page);
    lv_obj_set_style_text_font(ui_detail, &gen3_l22, 0);
    lv_obj_set_style_text_color(ui_detail, lv_color_hex(0xd0d0d0), 0);
    lv_obj_set_width(ui_detail, 340);
    lv_obj_set_style_text_align(ui_detail, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui_detail, LV_ALIGN_TOP_MID, 0, 160);
    ui_bar = lv_bar_create(page);
    lv_bar_set_range(ui_bar, 0, 1000);
    lv_obj_set_size(ui_bar, 300, 18);
    lv_obj_align(ui_bar, LV_ALIGN_TOP_MID, 0, 130);
    // No theme in the image (image cleanup 2026-12-13): the track and the indicator are styled here, round as the default theme drew them.
    lv_obj_set_style_bg_color(ui_bar, lv_color_hex(0x303030), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ui_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(ui_bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui_bar, lv_color_hex(0x40a0ff), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ui_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(ui_bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_add_flag(ui_bar, LV_OBJ_FLAG_HIDDEN);
    draw_ui(nullptr);
    lv_timer_create(draw_ui, 500, nullptr);
}

// ---- console ---------------------------------------------------------------------------------------------------
extern "C" esp_err_t scanner_command(const char *argument) {
    if (!argument) argument = "status";
    if (!std::strcmp(argument, "status")) {
        if (!session) { std::printf("SCAN not started\n"); return ESP_ERR_INVALID_STATE; }
        status_line(now_ms());
        return ESP_OK;
    }
    if (!std::strcmp(argument, "reset")) { request = Reset; return ESP_OK; }
    if (!std::strcmp(argument, "rescan")) { request = Rescan; return ESP_OK; }
    if (!std::strcmp(argument, "full on")) { request = FullOn; return ESP_OK; }
    if (!std::strcmp(argument, "full off")) { request = FullOff; return ESP_OK; }
    std::printf("SCAN usage: scan status | scan rescan | scan full on | scan full off | scan reset | live\n");
    return ESP_ERR_INVALID_ARG;
}

// ---- the dashboard's glue, as obd_bench.cpp provides it --------------------------------------------------------
void obd_bench_init(const Settings &settings, const ClockSettings &clock) {
    app_lock = xSemaphoreCreateMutex();
    app = std::make_unique<Application>(now_ms(), settings);
    app->apply_clock_settings(clock, now_ms());
}

ApplicationSnapshot obd_bench_snapshot(Timestamp clock) {
    xSemaphoreTake(app_lock, portMAX_DELAY);
    const auto now = now_ms();
    app->set_clock(clock, now);
    app->tick(now);
    app->publish();
    const auto snap = app->latest();
    xSemaphoreGive(app_lock);
    return snap;
}

#ifdef MFD_POD_LISTEN
std::uint64_t obd_bench_phone_link(bool connected) {
    xSemaphoreTake(app_lock, portMAX_DELAY);
    const auto link = app->set_phone(connected, now_ms(), NavFreshness::EveryState);
    xSemaphoreGive(app_lock);
    return link;
}

bool obd_bench_navigation(const NavigationEvent &event) {
    xSemaphoreTake(app_lock, portMAX_DELAY);
    const bool ok = app->ingest(event, now_ms());
    xSemaphoreGive(app_lock);
    return ok;
}
#endif

// Started from vgate_client_start() once cts_bench.c has started the shared NimBLE host.
extern "C" void obd_bench_supervisor_start(void) {
    xTaskCreate(task, "scan", 10240, nullptr, 3, nullptr);
}
extern "C" void obd_bench_start(void) {}
