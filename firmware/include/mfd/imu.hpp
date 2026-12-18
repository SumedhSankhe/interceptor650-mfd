#pragma once
// QMI8658 six-axis motion sensor: register constants, raw decoding, unit conversion, a missing/stale monitor,
// the register-level driver over an abstract bus, and a mock provider (#150, first slice: read and record raw data).
//
// Portable: no RTOS, no I2C driver, no rendering, no logging. Time is an argument. The ESP-IDF bus and the sampling
// task are in firmware/waveshare/main/imu_task.cpp; the record format is in imu_log.hpp.
//
// SOURCES. Every register address, bit position, code and scale factor below is from one place: the Waveshare
// example driver, repository waveshareteam/ESP32-S3-Touch-AMOLED-1.43 at commit
// 39154b69667ae35597c326768c9811de727f7e3f (the commit firmware/docker pins), files
//   examples/esp-idf/03_I2C_QMI8658/components/qmi8658c/qmi8658c.h   (register enum, range/ODR codes, enable bits)
//   examples/esp-idf/03_I2C_QMI8658/components/qmi8658c/qmi8658c.c   (scale factors, init sequence, data layout)
// The QST QMI8658C data sheet was not consulted: it is not in the repository and no revision of it has been
// confirmed. Where the vendor driver gives a value but not its meaning (CTRL1 = 0x60), the comment says so. Values
// the vendor driver does not give (timestamp unit, self-test, FIFO behaviour, on-demand calibration) are not used.
// The vendor tree that firmware/build.sh keeps (07_LVGL_Test/components) does not contain this example; the file
// above is read from the same pinned commit.
#include <array>
#include <cstddef>
#include <cstdint>

namespace mfd::imu {

// ---- Register map (qmi8658c.h, enum Qmi8658Register; the vendor lists decimal values, shown here in hex) ----
namespace reg {
constexpr std::uint8_t who_am_i = 0x00;
constexpr std::uint8_t revision = 0x01;
constexpr std::uint8_t ctrl1 = 0x02;
constexpr std::uint8_t ctrl2 = 0x03; // accelerometer range and ODR
constexpr std::uint8_t ctrl3 = 0x04; // gyroscope range and ODR
constexpr std::uint8_t ctrl5 = 0x06; // low-pass filter settings
constexpr std::uint8_t ctrl7 = 0x08; // sensor enables
constexpr std::uint8_t status0 = 0x2E;
constexpr std::uint8_t timestamp_l = 0x30; // 24 bits, 0x30..0x32; the unit is not stated by the vendor files
constexpr std::uint8_t temperature_l = 0x33; // 16 bits, 0x33..0x34
constexpr std::uint8_t ax_l = 0x35;          // Ax, Ay, Az, Gx, Gy, Gz: 16 bits each, low byte first, 0x35..0x40
} // namespace reg

constexpr std::uint8_t who_am_i_value = 0x05; // qmi8658_get_id() accepts only this
constexpr std::uint8_t address_low = 0x6a;    // QMI8658_SLAVE_ADDR_L; hardware/README.md: the board answered here
constexpr std::uint8_t address_high = 0x6b;   // QMI8658_SLAVE_ADDR_H; the vendor example's I2C helper uses this one
constexpr std::uint8_t ctrl1_value = 0x60;    // qmi8658_get_id() writes 0x60 | QMI8658_INT1_ENABLE | QMI8658_INT2_ENABLE;
                                              // this keeps 0x60 and leaves the two INT enables (0x08, 0x10) clear
                                              // because INT is not used. The vendor files give no meaning for 0x60.
constexpr std::uint8_t ctrl5_value = 0x00;    // both filters disabled: the result of qmi8658_config_acc/gyro with
                                              // Qmi8658Lpf_Disable (bits 0-3 and 4-7 cleared)
constexpr std::uint8_t ctrl7_acc_enable = 0x01; // QMI8658_ACC_ENABLE
constexpr std::uint8_t ctrl7_gyr_enable = 0x02; // QMI8658_GYR_ENABLE
constexpr std::uint8_t status0_data_ready_mask = 0x03; // qmi8658_read_xyz(): "status & 0x03" means data ready

// ---- Ranges and output data rates (qmi8658c.h enums; qmi8658c.c qmi8658_config_acc / qmi8658_config_gyro) ----
enum class AccRange : std::uint8_t { G2 = 0, G4 = 1, G8 = 2, G16 = 3 };
enum class GyrRange : std::uint8_t { Dps16 = 0, Dps32 = 1, Dps64 = 2, Dps128 = 3, Dps256 = 4, Dps512 = 5,
                                     Dps1024 = 6, Dps2048 = 7 };
// Normal-mode output data rates, the same codes for both sensors. The vendor's low-power accelerometer codes
// (0x0c..0x0f) are not used.
enum class Odr : std::uint8_t { Hz8000 = 0, Hz4000 = 1, Hz2000 = 2, Hz1000 = 3, Hz500 = 4, Hz250 = 5, Hz125 = 6,
                                Hz62_5 = 7, Hz31_25 = 8 };

// Scale factors, from the vendor's ssvt_a and ssvt_g: 1<<14, 1<<13, 1<<12, 1<<11 counts per g for +-2, 4, 8, 16 g,
// and 2048, 1024, ... 16 counts per dps for +-16 ... 2048 dps.
constexpr unsigned acc_lsb_per_g(AccRange r) { return 16384u >> static_cast<unsigned>(r); }
constexpr unsigned acc_full_scale_g(AccRange r) { return 2u << static_cast<unsigned>(r); }
constexpr unsigned gyr_lsb_per_dps(GyrRange r) { return 2048u >> static_cast<unsigned>(r); }
constexpr unsigned gyr_full_scale_dps(GyrRange r) { return 16u << static_cast<unsigned>(r); }
constexpr double odr_hz(Odr o) { return 8000.0 / static_cast<double>(1u << static_cast<unsigned>(o)); }
// qmi8658_readTemp(): the 16-bit value divided by 256 is degrees Celsius.
constexpr unsigned temperature_lsb_per_c = 256;

struct Config {
    AccRange acc_range = AccRange::G8;
    GyrRange gyr_range = GyrRange::Dps1024;
    Odr odr = Odr::Hz125;
    // Register values: CTRL2 = range << 4 | ODR (self-test bit 7 clear), CTRL3 likewise, CTRL7 enables both sensors.
    constexpr std::uint8_t ctrl2() const {
        return static_cast<std::uint8_t>(static_cast<unsigned>(acc_range) << 4 | static_cast<unsigned>(odr));
    }
    constexpr std::uint8_t ctrl3() const {
        return static_cast<std::uint8_t>(static_cast<unsigned>(gyr_range) << 4 | static_cast<unsigned>(odr));
    }
    constexpr double period_us() const { return 1e6 / odr_hz(odr); }
};
// The pair the vendor's qmi8658_config_reg(0) selects (+-8 g, +-1024 dps) at 125 Hz, the vendor's table entry nearest
// the 100 Hz asked for in #150 (the vendor's own default ODR is 250 Hz). Rationale: docs/verification/board/imu.md.
constexpr Config default_config{};

// ---- Raw data ----
constexpr std::size_t burst_length = 17; // 0x30..0x40 in one read: timestamp 3, temperature 2, accel 6, gyro 6

struct RawSample {
    std::array<std::int16_t, 3> acc{}; // counts; x, y, z of the sensor, not of the motorcycle
    std::array<std::int16_t, 3> gyr{};
    std::int16_t temperature = 0;      // counts, 1/256 degC
    std::uint32_t sensor_ts = 0;       // 24-bit counter from the sensor, unit unknown, wraps at 2^24
};

constexpr std::int16_t le16(const std::uint8_t *p) {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(p[0] | (p[1] << 8)));
}

// Decodes registers 0x30..0x40. Offsets: 0..2 timestamp, 3..4 temperature, 5..10 accel, 11..16 gyro.
constexpr RawSample decode_burst(const std::array<std::uint8_t, burst_length> &b) {
    RawSample s;
    s.sensor_ts = static_cast<std::uint32_t>(b[0]) | static_cast<std::uint32_t>(b[1]) << 8 |
                  static_cast<std::uint32_t>(b[2]) << 16;
    s.temperature = le16(&b[3]);
    for (std::size_t i = 0; i < 3; ++i) {
        s.acc[i] = le16(&b[5 + 2 * i]);
        s.gyr[i] = le16(&b[11 + 2 * i]);
    }
    return s;
}

// Conversion to physical units, a pure function of the raw count and the range it was taken at.
constexpr double to_g(std::int16_t counts, AccRange r) { return static_cast<double>(counts) / acc_lsb_per_g(r); }
constexpr double to_dps(std::int16_t counts, GyrRange r) { return static_cast<double>(counts) / gyr_lsb_per_dps(r); }
constexpr double to_celsius(std::int16_t counts) { return static_cast<double>(counts) / temperature_lsb_per_c; }

// ---- Samples, state and the monitor ----
enum class Source { None, Mock, Sensor };
enum class State { Missing, Ok, Stale };

struct Sample {
    RawSample raw;
    std::int64_t acquired_us = 0; // monotonic time the transfer completed
    std::uint32_t sequence = 0;   // counts samples taken since boot, from 1
};

struct Probe {
    bool ok = false;
    std::uint8_t address = 0;
    std::uint8_t who_am_i = 0;
    std::uint8_t revision = 0;
    bool config_verified = false;                // CTRL1, CTRL2, CTRL3, CTRL5 and CTRL7 read back as written
    std::array<std::uint8_t, 5> readback{};      // those five registers as read back (CTRL1, 2, 3, 5, 7)
    Config config{};
};

struct Reading {
    State state = State::Missing;
    Source source = Source::None;
    Sample sample{};
    Config config{};
    bool probe_ok = false;
    std::uint32_t consecutive_errors = 0;
};

// Missing: no sample since boot (the probe failed, or nothing has been read yet). Ok: the newest sample is at most
// stale_after_periods output periods old. Stale: a sample has been taken but none for longer than that. Samples are
// never invented: a Stale or Missing reading still carries the last real sample (all zero while Missing), and
// callers must test `state` first.
class Monitor {
public:
    static constexpr unsigned stale_after_periods = 10; // 80 ms at 125 Hz; a design choice, not a measured limit

    void set_source(Source s) { source_ = s; }
    void on_probe(const Probe &p) {
        probe_ = p;
        config_ = p.config;
    }
    void on_sample(const Sample &s) {
        latest_ = s;
        have_sample_ = true;
        errors_ = 0;
    }
    void on_error() { ++errors_; ++total_errors_; }
    Reading reading(std::int64_t now_us) const {
        Reading r;
        r.source = source_;
        r.config = config_;
        r.probe_ok = probe_.ok;
        r.consecutive_errors = errors_;
        if (!have_sample_) return r; // Missing
        r.sample = latest_;
        const double stale_us = stale_after_periods * config_.period_us();
        r.state = (now_us - latest_.acquired_us) > static_cast<std::int64_t>(stale_us) ? State::Stale : State::Ok;
        return r;
    }
    std::uint32_t total_errors() const { return total_errors_; }

private:
    Source source_ = Source::None;
    Probe probe_{};
    Config config_{};
    Sample latest_{};
    bool have_sample_ = false;
    std::uint32_t errors_ = 0;
    std::uint32_t total_errors_ = 0;
};

// ---- Provider and bus ----
enum class PollStatus { NoData, Sample, Error };

// What a source of IMU samples offers: poll it, at most once per output period; it returns a new sample when one
// is ready. It knows nothing about rendering, storage or time zones.
class Provider {
public:
    virtual ~Provider() = default;
    virtual PollStatus poll(std::int64_t now_us, Sample &out) = 0;
    virtual Source source() const = 0;
};

// One I2C master, as the driver needs it. Each call is one bus transaction; the implementation owns locking.
class Bus {
public:
    virtual ~Bus() = default;
    virtual bool read(std::uint8_t address, std::uint8_t reg, std::uint8_t *out, std::size_t length) = 0;
    virtual bool write(std::uint8_t address, std::uint8_t reg, std::uint8_t value) = 0;
    virtual void delay_ms(unsigned ms) = 0;
};

// The register-level driver. probe_and_configure() runs once at boot; poll() is then called at the output rate.
class Qmi8658 final : public Provider {
public:
    static constexpr unsigned who_am_i_attempts = 3; // per address (the vendor tries 5)

    explicit Qmi8658(Bus &bus) : bus_(bus) {}

    // WHO_AM_I at 0x6a, then 0x6b; on 0x05, read the revision, then follow the vendor's order: sensors off, CTRL1,
    // CTRL2, CTRL3, CTRL5, sensors on (CTRL7), one millisecond. The vendor's soft reset, on-demand gyro calibration
    // (about 2 s, needs the unit still) and CTRL8 write are deliberately not performed. Registers are then read
    // back and recorded.
    Probe probe_and_configure(const Config &config) {
        Probe p;
        p.config = config;
        const std::uint8_t addresses[] = {address_low, address_high};
        for (const auto address : addresses) {
            std::uint8_t id = 0;
            bool answered = false;
            for (unsigned i = 0; i < who_am_i_attempts && !(answered && id == who_am_i_value); ++i)
                answered = bus_.read(address, reg::who_am_i, &id, 1);
            if (!answered || id != who_am_i_value) {
                if (answered) p.who_am_i = id; // an answer that is not 0x05 is kept for the record
                continue;
            }
            p.address = address;
            p.who_am_i = id;
            if (!bus_.read(address, reg::revision, &p.revision, 1)) return p;
            if (!bus_.write(address, reg::ctrl7, 0x00) || !bus_.write(address, reg::ctrl1, ctrl1_value) ||
                !bus_.write(address, reg::ctrl2, config.ctrl2()) || !bus_.write(address, reg::ctrl3, config.ctrl3()) ||
                !bus_.write(address, reg::ctrl5, ctrl5_value) ||
                !bus_.write(address, reg::ctrl7, ctrl7_acc_enable | ctrl7_gyr_enable))
                return p;
            bus_.delay_ms(1);
            const std::array<std::uint8_t, 5> regs{reg::ctrl1, reg::ctrl2, reg::ctrl3, reg::ctrl5, reg::ctrl7};
            bool read_back = true;
            for (std::size_t i = 0; i < regs.size() && read_back; ++i)
                read_back = bus_.read(address, regs[i], &p.readback[i], 1);
            p.config_verified = read_back && p.readback[0] == ctrl1_value && p.readback[1] == config.ctrl2() &&
                                p.readback[2] == config.ctrl3() && p.readback[3] == ctrl5_value &&
                                p.readback[4] == (ctrl7_acc_enable | ctrl7_gyr_enable);
            p.ok = true;
            address_ = address;
            ready_ = true;
            return p;
        }
        return p;
    }

    PollStatus poll(std::int64_t now_us, Sample &out) override {
        if (!ready_) return PollStatus::Error;
        std::uint8_t status = 0;
        if (!bus_.read(address_, reg::status0, &status, 1)) return PollStatus::Error;
        if ((status & status0_data_ready_mask) == 0) return PollStatus::NoData;
        std::array<std::uint8_t, burst_length> b{};
        if (!bus_.read(address_, reg::timestamp_l, b.data(), b.size())) return PollStatus::Error;
        out.raw = decode_burst(b);
        out.acquired_us = now_us;
        out.sequence = ++sequence_;
        return PollStatus::Sample;
    }
    Source source() const override { return Source::Sensor; }

private:
    Bus &bus_;
    std::uint8_t address_ = 0;
    bool ready_ = false;
    std::uint32_t sequence_ = 0;
};

// Deterministic synthetic samples for host tests and the simulator. Never a measurement: source() is Mock.
// Motion is a fixed pattern (1 g on z, a small triangle wave on x, a constant yaw rate), not a model of the bike.
class MockProvider final : public Provider {
public:
    explicit MockProvider(const Config &config = default_config) : config_(config) {}
    void set_available(bool available) { available_ = available; }
    void fail_next(unsigned polls) { failures_ = polls; }

    PollStatus poll(std::int64_t now_us, Sample &out) override {
        if (failures_ > 0) {
            --failures_;
            return PollStatus::Error;
        }
        if (!available_) return PollStatus::Error;
        const auto period = static_cast<std::int64_t>(config_.period_us());
        if (started_ && now_us - last_us_ < period) return PollStatus::NoData;
        started_ = true;
        last_us_ = now_us;
        ++count_;
        out.sequence = static_cast<std::uint32_t>(count_);
        out.acquired_us = now_us;
        out.raw = RawSample{};
        out.raw.acc[2] = static_cast<std::int16_t>(acc_lsb_per_g(config_.acc_range)); // 1 g
        out.raw.acc[0] = static_cast<std::int16_t>((static_cast<int>(count_ % 20) - 10) * 20);
        out.raw.gyr[2] = static_cast<std::int16_t>(gyr_lsb_per_dps(config_.gyr_range) * 5); // 5 dps
        out.raw.temperature = static_cast<std::int16_t>(25 * temperature_lsb_per_c);
        out.raw.sensor_ts = static_cast<std::uint32_t>((count_ * 1000u) & 0xFFFFFFu);
        return PollStatus::Sample;
    }
    Source source() const override { return Source::Mock; }

private:
    Config config_;
    bool available_ = true;
    unsigned failures_ = 0;
    bool started_ = false;
    std::int64_t last_us_ = 0;
    std::uint64_t count_ = 0;
};

} // namespace mfd::imu
