// Tests for mfd/imu_digest.hpp (ADR-019, option d1): the 10 s text digest of the IMU sidecar. Field order and units, "-" for
// values that cannot be computed, the measured set rate from sensor timestamps, missed and repeated sets, lost samples,
// 24-bit timestamp wrap, truncation safety and the line width recorded in docs/verification/rides/adr019-2026-12-07.md.
#include "mfd/imu_digest.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace mfd::imu;

namespace {
constexpr unsigned acc_lsb = 4096, gyr_lsb = 32, temp_lsb = 256; // the header's scales at +-8 g, +-1024 dps

LogSample make(std::int16_t ax, std::int16_t ay, std::int16_t az, std::int16_t gx, std::int16_t gy, std::int16_t gz,
               std::uint32_t ts, std::uint32_t host_ms, std::int16_t temp = 0x2000) {
    LogSample s;
    s.raw.acc = {ax, ay, az};
    s.raw.gyr = {gx, gy, gz};
    s.raw.sensor_ts = ts;
    s.raw.temperature = temp;
    s.host_ms = host_ms;
    return s;
}

std::string line(const Digest &d, std::optional<std::uint32_t> id = 0x1a2b3c4du, const char *file = "LOG00049.IMU") {
    char buf[digest_max_line + 1];
    const std::size_t n = format_digest(buf, sizeof(buf), file, d, id);
    assert(n == std::strlen(buf) && n < digest_max_line);
    return std::string(buf, n);
}

void empty_interval_prints_dashes_never_zero_values() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    const std::string l = line(acc.take(), std::nullopt);
    assert(l == "imu_digest file=LOG00049.IMU blocks=- samples=0 lost=0 missed=0 repeated=0 sets_per_s=- a_min_g=- a_max_g=- "
                "gyro_max_dps=- temp_c=- boot_id=-");
}

void a_clean_interval() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    // 101 sample sets at exactly 100 sets/s: the timestamp advances by 1 and the board clock by 10 ms per set. |a| is
    // exactly 1 g (z only); gyro x is 4 counts except one reading of -100 counts (3.125 dps, printed 3.1); the sensor
    // temperature counts 0x2000 / 256 = 32.0 degC. The blocks written were numbers 400 to 404.
    for (std::uint32_t i = 0; i < 101; ++i)
        acc.add(make(0, 0, 4096, i == 50 ? -100 : 4, 0, 0, 1000 + i, 5000 + 10 * i));
    for (std::uint16_t b = 400; b <= 404; ++b) acc.note_block(b);
    const Digest d = acc.take();
    assert(d.has_blocks && d.first_block == 400 && d.last_block == 404);
    assert(d.samples == 101 && d.lost == 0 && d.missed == 0 && d.repeated == 0);
    assert(line(d) == "imu_digest file=LOG00049.IMU blocks=400-404 samples=101 lost=0 missed=0 repeated=0 sets_per_s=100.00 "
                      "a_min_g=1.000 a_max_g=1.000 gyro_max_dps=3.1 temp_c=32.0 boot_id=1a2b3c4d");
    // take() resets the interval: the next one, with no samples, is empty again.
    assert(line(acc.take()).find(" blocks=- samples=0 ") != std::string::npos);
}

void missed_repeated_and_lost() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    // The soak's outage, in miniature: after the set with timestamp 10 the next read has timestamp 140, so 129 sets in
    // between were produced by the sensor and never read. Then one set is read twice (same timestamp).
    std::uint32_t host = 0;
    for (std::uint32_t ts : {5u, 6u, 10u, 140u, 141u, 141u, 142u}) {
        acc.add(make(0, 0, 4096, 0, 0, 0, ts, host));
        host += 9;
    }
    acc.note_lost(3);
    acc.note_lost(4);
    const Digest d = acc.take();
    assert(d.samples == 7);
    assert(d.missed == (10 - 6 - 1) + (140 - 10 - 1)); // 3 + 129 sets skipped by the timestamp
    assert(d.repeated == 1);
    assert(d.lost == 7); // the sampler's own drops, a separate count
    assert(line(d).find(" lost=7 missed=132 repeated=1 ") != std::string::npos);
    // 137 timestamp counts covered in 54 ms of test clock: only the arithmetic is pinned (137 * 1000 / 54 = 2537.04).
    assert(d.sets_per_s_centi && *d.sets_per_s_centi == 253704);
}

void timestamp_wraps_at_24_bits_without_a_miss() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    std::uint32_t host = 0;
    for (std::uint32_t ts : {0xFFFFFEu, 0xFFFFFFu, 0x000000u, 0x000001u}) {
        acc.add(make(0, 0, 4096, 0, 0, 0, ts, host));
        host += 10;
    }
    const Digest d = acc.take();
    assert(d.missed == 0 && d.repeated == 0 && acc.backwards() == 0);
    assert(d.sets_per_s_centi && *d.sets_per_s_centi == 10000);
}

void a_timestamp_that_goes_back_is_counted_not_invented() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    acc.add(make(0, 0, 4096, 0, 0, 0, 5000, 0));
    acc.add(make(0, 0, 4096, 0, 0, 0, 100, 10)); // the sensor restarted: not a 16-million-set gap
    acc.add(make(0, 0, 4096, 0, 0, 0, 101, 20));
    const Digest d = acc.take();
    assert(acc.backwards() == 1 && d.missed == 0 && d.repeated == 0);
    assert(d.sets_per_s_centi && *d.sets_per_s_centi == 10000); // only the 100 -> 101 step: 1 set in 10 ms
}

void the_reference_carries_across_intervals() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    for (std::uint32_t i = 0; i < 10; ++i) acc.add(make(0, 0, 4096, 0, 0, 0, i, 10 * i));
    const Digest first = acc.take();
    assert(first.samples == 10 && first.sets_per_s_centi && *first.sets_per_s_centi == 10000); // 9 steps in 90 ms
    for (std::uint32_t i = 10; i < 20; ++i) acc.add(make(0, 0, 4096, 0, 0, 0, i, 10 * i));
    const Digest second = acc.take();
    // Ten steps, the first of them across the seam, in 100 ms: no set is lost between two digests.
    assert(second.samples == 10 && second.missed == 0 && second.sets_per_s_centi && *second.sets_per_s_centi == 10000);
}

void magnitude_gyro_and_temperature_extremes() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    acc.add(make(0, 0, 4096, 0, 0, 0, 0, 0, -128));        // |a| = 1.000 g; temperature -0.5 degC
    acc.add(make(3000, 3000, 3000, -1, 32000, -2, 1, 10)); // |a| = 5196.15 / 4096 = 1.2686 g; gyro y 32000 / 32 = 1000 dps
    acc.add(make(-4096, 0, 0, 0, 0, 0, 2, 20, -128));      // |a| = 1.000 g again; temperature -0.5 degC (the newest sample)
    const std::string l = line(acc.take());
    assert(l.find(" a_min_g=1.000 a_max_g=1.269 gyro_max_dps=1000.0 temp_c=-0.5 ") != std::string::npos);
    // The extreme counts of the format cannot overflow the arithmetic.
    DigestAccumulator wide(acc_lsb, gyr_lsb, temp_lsb);
    wide.add(make(32767, 32767, 32767, -32768, 32767, 0, 0, 0, 32767));
    wide.add(make(-32768, -32768, -32768, 0, 0, 0, 1, 1, -32768));
    const std::string w = line(wide.take());
    assert(w.find(" a_min_g=13.856 a_max_g=13.856 gyro_max_dps=1024.0 temp_c=-128.0 ") != std::string::npos);
}

void blocks_range_is_first_and_last_sequence_number() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    acc.add(make(0, 0, 4096, 0, 0, 0, 0, 0));
    acc.note_block(65534);
    acc.note_block(65535);
    acc.note_block(0);
    assert(line(acc.take()).find(" blocks=65534-0 ") != std::string::npos); // as the file numbers them, wrap included
}

void widest_line_fits_and_sizes_are_recorded() {
    Digest d;
    d.has_blocks = true;
    d.first_block = 65535;
    d.last_block = 65535;
    d.samples = d.lost = d.missed = d.repeated = 4294967295u;
    d.sets_per_s_centi = 9223372036854775807ll;
    d.a_min_mg = d.a_max_mg = d.gyro_max_ddps = 9223372036854775807ll;
    d.temp_decic = -9223372036854775807ll;
    const std::size_t widest = line(d, 0xffffffffu, "LOG99999.IMU").size();
    assert(widest < digest_max_line);
    // A realistic line (a still board, 10 s) with the logger's "+SSSSS.mmm " stamp (11 B with the space) and the
    // ESP-IDF prefix "I (3600000) imu_log: " (21 B) and the newline.
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    for (std::uint32_t i = 0; i < 1109; ++i) acc.add(make(0, 100, 4180, 20, -30, 25, 1000 + i, 5000 + (i * 9025u) / 1000u));
    for (std::uint16_t b = 4300; b < 4344; ++b) acc.note_block(b);
    const std::size_t typical = line(acc.take()).size();
    const std::size_t per_line = typical + 11 + 21 + 1;
    const std::size_t per_hour = per_line * (3600000u / digest_interval_ms);
    std::printf("imu digest line: typical %zu B, widest %zu B, %zu B with prefixes, %zu B per hour at %u ms\n", typical,
                widest, per_line, per_hour, static_cast<unsigned>(digest_interval_ms));
    assert(per_hour < 128 * 1024);
}

void truncation_never_overruns() {
    DigestAccumulator acc(acc_lsb, gyr_lsb, temp_lsb);
    for (std::uint32_t i = 0; i < 20; ++i) acc.add(make(0, 0, 4096, 0, 0, 0, i, 10 * i));
    acc.note_block(7);
    const Digest d = acc.take();
    for (std::size_t cap : {1u, 2u, 11u, 60u, 120u}) {
        char buf[digest_max_line + 8];
        std::memset(buf, 'X', sizeof(buf));
        const std::size_t n = format_digest(buf, cap, "LOG00001.IMU", d, 1u);
        assert(n < cap && buf[n] == '\0' && buf[cap] == 'X');
    }
    char one;
    assert(format_digest(&one, 0, "x", d, 1u) == 0);
}

void interval_is_pinned() { assert(digest_interval_ms == 10000); }
} // namespace

int main() {
    empty_interval_prints_dashes_never_zero_values();
    a_clean_interval();
    missed_repeated_and_lost();
    timestamp_wraps_at_24_bits_without_a_miss();
    a_timestamp_that_goes_back_is_counted_not_invented();
    the_reference_carries_across_intervals();
    magnitude_gyro_and_temperature_extremes();
    blocks_range_is_first_and_last_sequence_number();
    widest_line_fits_and_sizes_are_recorded();
    truncation_never_overruns();
    interval_is_pinned();
    std::puts("imu_digest_test: ok");
    return 0;
}
