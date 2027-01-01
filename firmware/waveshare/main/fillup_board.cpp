#include "fillup_board.hpp"
#include "mfd/fillup_entry.hpp"  // entry_unit
#include <atomic>
#include <cinttypes>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

namespace {
using namespace mfd::fillup;
constexpr const char *TAG = "fill";
constexpr const char *ns = "fillup";
constexpr std::uint32_t unread = UINT32_MAX;
constexpr std::uint64_t load_retry_ms = 1000;

const char *key_name(Key key) { return key == Key::Totals ? "totals" : "history"; }

class NvsStorage : public Storage {
public:
    ReadResult read(Key key, std::uint8_t *out, std::size_t cap, std::size_t &size) override {
        nvs_handle_t h;
        esp_err_t e = nvs_open(ns, NVS_READONLY, &h);
        if (e == ESP_ERR_NVS_NOT_FOUND) return ReadResult::Absent;  // nothing stored yet
        if (e != ESP_OK) return fail("open", key, e);
        std::size_t n = 0;
        e = nvs_get_blob(h, key_name(key), nullptr, &n);
        if (e == ESP_OK && n <= cap) e = nvs_get_blob(h, key_name(key), out, &n);
        nvs_close(h);
        if (e == ESP_ERR_NVS_NOT_FOUND) return ReadResult::Absent;
        if (e != ESP_OK) return fail("read", key, e);
        size = n;
        return ReadResult::Ok;
    }
    bool write(Key key, const std::uint8_t *data, std::size_t size) override {
        nvs_handle_t h;
        esp_err_t e = nvs_open(ns, NVS_READWRITE, &h);
        if (e == ESP_OK) {
            e = nvs_set_blob(h, key_name(key), data, size);
            if (e == ESP_OK) e = nvs_commit(h);
            nvs_close(h);
        }
        if (e != ESP_OK) ESP_LOGW(TAG, "FILL write key=%s err=%s", key_name(key), esp_err_to_name(e));
        return e == ESP_OK;
    }

private:
    static ReadResult fail(const char *what, Key key, esp_err_t e) {
        ESP_LOGW(TAG, "FILL %s key=%s err=%s", what, key_name(key), esp_err_to_name(e));
        return ReadResult::Failed;
    }
};

NvsStorage storage;
TripCounter counter{storage};  // static: about 4.5 KB
SemaphoreHandle_t lock;
std::atomic<std::uint32_t> shown_m{unread};
std::uint64_t next_load_ms;

struct Locked {
    Locked() { xSemaphoreTake(lock, portMAX_DELAY); }
    ~Locked() { xSemaphoreGive(lock); }
};
void publish() { shown_m.store(counter.loaded() ? counter.distance_m() : unread, std::memory_order_relaxed); }
} // namespace

void fillup_init() {
    if (!lock) lock = xSemaphoreCreateMutex();
}

void fillup_speed(std::uint64_t acquired_ms, double speed_kmh) {
    Locked l;
    counter.speed(acquired_ms, speed_kmh);
    publish();
}

void fillup_service(std::uint64_t now_ms) {
    Locked l;
    if (!counter.loaded()) {
        if (now_ms < next_load_ms) return;
        next_load_ms = now_ms + load_retry_ms;
        if (!counter.load(0)) return;  // gap time counts from power-on
        ESP_LOGI(TAG, "FILL loaded distance_m=%" PRIu32 " gap_s=%" PRIu32 " fillups=%u history=%s", counter.distance_m(),
                 counter.gap_s(), unsigned(counter.history().count), counter.history_readable() ? "ok" : "unreadable");
    }
    counter.tick(now_ms);
    publish();
}

std::optional<std::uint32_t> fillup_distance_m() {
    const auto m = shown_m.load(std::memory_order_relaxed);
    if (m == unread) return std::nullopt;
    return m;
}

Confirm fillup_confirm(std::uint16_t rider_tenths, const mfd::Timestamp &time, std::uint64_t now_ms) {
    Locked l;
    const auto board_m = counter.distance_m();
    const auto gap_s = counter.gap_s();
    const auto result = counter.confirm(rider_tenths, entry_unit, time, now_ms);
    publish();
    ESP_LOGI(TAG, "FILL confirm result=%u board_m=%" PRIu32 " rider_tenths=%u unit=%s gap_s=%" PRIu32 " seq=%" PRIu32,
             unsigned(result), board_m, unsigned(rider_tenths), unit_text, gap_s, counter.history().last_seq());
    return result;
}

bool fillup_history(History &out) {
    Locked l;
    if (!counter.history_readable()) return false;
    out = counter.history();
    return true;
}
