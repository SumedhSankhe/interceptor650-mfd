// Raw IMU record tests (#150): CRC, header text, block encoder and decoder round trip, loss and corruption handling,
// the sample ring, and a golden block that tools/imu/test_decode_imu_log.py decodes from the same bytes.
#include "mfd/imu_log.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace mfd::imu;

namespace {
// Three samples, host_ms 0x01020304 for the first, lost = 7, first block of a file. The same hex is in the Python test.
// The bytes were produced by an independent Python encoder (not this header), then pasted here and into the test.
constexpr const char *golden_hex =
    "A503000004030201100000FFFFFF0019070100FEFF0300FCFF0500FAFF0010000000F02000E0FF0000FF7F008000000000000001007B42";

LogSample make(std::int16_t ax, std::int16_t ay, std::int16_t az, std::int16_t gx, std::int16_t gy, std::int16_t gz,
               std::uint32_t ts, std::uint32_t host_ms, std::int16_t temp = 0x1900) {
    LogSample s;
    s.raw.acc = {ax, ay, az};
    s.raw.gyr = {gx, gy, gz};
    s.raw.sensor_ts = ts;
    s.raw.temperature = temp;
    s.host_ms = host_ms;
    return s;
}

std::string hex(const std::uint8_t *p, std::size_t n) {
    std::string out;
    char b[3];
    for (std::size_t i = 0; i < n; ++i) {
        std::snprintf(b, sizeof(b), "%02X", p[i]);
        out += b;
    }
    return out;
}

void test_crc() {
    const char *check = "123456789";
    assert(crc16(reinterpret_cast<const std::uint8_t *>(check), 9) == 0x29B1); // CRC-16/CCITT-FALSE check value
    assert(crc16(nullptr, 0) == 0xFFFF);
}

void test_header() {
    Probe p;
    p.ok = true;
    p.address = 0x6a;
    p.who_am_i = 0x05;
    p.revision = 0x7c;
    p.config = default_config;
    p.config_verified = true;
    p.readback = {0x60, 0x26, 0x66, 0x00, 0x03};
    char buf[1024];
    const std::size_t n = header_text(buf, sizeof(buf), p, "v0.1.0-test");
    assert(n > 0 && buf[n] == '\0' && n == std::strlen(buf));
    const std::string h(buf);
    for (const char *line : {"mfd_imu_log=1\n", "sensor=QMI8658\n", "address=0x6a\n", "who_am_i=0x05\n",
                             "revision=0x7c\n", "acc_range_g=8\n", "acc_lsb_per_g=4096\n", "gyr_range_dps=1024\n",
                             "gyr_lsb_per_dps=32\n", "temperature_lsb_per_c=256\n", "odr_hz=125\n", "ctrl1=0x60\n",
                             "ctrl2=0x26\n", "ctrl3=0x66\n", "ctrl5=0x00\n", "ctrl7=0x03\n", "config_verified=1\n",
                             "block_samples=25\n", "sample_bytes=12\n", "sample_order=ax,ay,az,gx,gy,gz\n",
                             "sample_type=i16le\n", "app=v0.1.0-test\n"})
        assert(h.find(line) != std::string::npos);
    assert(h.size() >= 12 && h.compare(h.size() - 12, 12, "data=blocks\n") == 0); // the header ends with the marker
    assert(header_text(buf, 40, p, "x") == 0); // too small a buffer is reported, not truncated silently
    assert(header_text(buf, sizeof(buf), p, nullptr) > 0 && std::string(buf).find("app=unknown\n") != std::string::npos);
}

// ADR-019: the header may carry boot_id= and text_log= after app= and before the terminator; without them it is the
// header #153 wrote (version 1 either way).
void test_header_pairing() {
    Probe p;
    p.ok = true;
    p.address = 0x6b;
    p.who_am_i = 0x05;
    p.revision = 0x7c;
    p.config = default_config;
    p.config_verified = true;
    char plain[1024], paired[1024];
    const std::size_t plain_n = header_text(plain, sizeof(plain), p, "v-test");
    const Pairing pairing{0x0000abcdu, "LOG00049.TXT"};
    const std::size_t paired_n = header_text(paired, sizeof(paired), p, "v-test", &pairing);
    assert(plain_n > 0 && paired_n > plain_n);
    const std::string a(plain), b(paired);
    assert(a.find("boot_id=") == std::string::npos && a.find("text_log=") == std::string::npos);
    assert(b.find("app=v-test\nboot_id=0000abcd\ntext_log=LOG00049.TXT\ndata=blocks\n") != std::string::npos);
    assert(b.find("mfd_imu_log=1\n") == 0);
    // Only the two keys differ.
    assert(b.size() - a.size() == std::strlen("boot_id=0000abcd\ntext_log=LOG00049.TXT\n"));
    // A boot id with no text log name still prints the id; a name that is too long is refused, not cut.
    const Pairing id_only{0xffffffffu, nullptr};
    assert(header_text(paired, sizeof(paired), p, "v-test", &id_only) > 0);
    assert(std::string(paired).find("boot_id=ffffffff\ndata=blocks") != std::string::npos);
    const Pairing too_long{1u, "LOG00049.TXT.and.a.very.long.name.that.cannot.be.a.fat.name.at.all.0123456789"};
    assert(header_text(paired, sizeof(paired), p, "v-test", &too_long) == 0);
}

void test_golden_block() {
    BlockEncoder enc;
    assert(!enc.add(make(1, -2, 3, -4, 5, -6, 0x000010, 0x01020304)));
    assert(!enc.add(make(4096, 0, -4096, 32, -32, 0, 0x000020, 0x01020400)));
    assert(!enc.add(make(32767, -32768, 0, 0, 0, 1, 0xFFFFFF, 0x01020500)));
    enc.note_lost(7);
    const std::size_t n = enc.take();
    assert(n == block_header_bytes + 3 * sample_bytes + block_crc_bytes);
    const std::string got = hex(enc.data(), n);
    assert(got == std::string(golden_hex));
}

void test_round_trip() {
    BlockEncoder enc;
    std::vector<std::uint8_t> file;
    std::vector<LogSample> sent;
    // 60 samples: two full blocks of 25 and a partial one of 10, with a loss reported in the second.
    for (unsigned i = 0; i < 60; ++i) {
        const LogSample s = make(static_cast<std::int16_t>(i), static_cast<std::int16_t>(-int(i)),
                                 static_cast<std::int16_t>(4096 + i), static_cast<std::int16_t>(i * 3), 0,
                                 static_cast<std::int16_t>(-int(i) * 7), (i * 1000u) & 0xFFFFFFu, 5000 + i * 8,
                                 static_cast<std::int16_t>(0x1900 + i));
        sent.push_back(s);
        if (i == 30) enc.note_lost(300); // saturates at 255
        if (enc.add(s) || i == 59) {
            const std::size_t n = enc.take();
            file.insert(file.end(), enc.data(), enc.data() + n);
        }
    }
    assert(enc.pending() == 0 && enc.take() == 0);
    assert(file.size() == 2 * (block_header_bytes + 25 * sample_bytes + block_crc_bytes) +
                              (block_header_bytes + 10 * sample_bytes + block_crc_bytes));
    std::size_t offset = 0, index = 0;
    unsigned expected_seq = 0;
    while (offset < file.size()) {
        BlockInfo info;
        RawSample out[255];
        assert(decode_block(file.data() + offset, file.size() - offset, info, out));
        assert(info.seq == expected_seq++);
        assert(info.lost == (info.seq == 1 ? 255u : 0u));
        assert(info.host_ms == sent[index].host_ms && info.ts_first == sent[index].raw.sensor_ts);
        assert(info.ts_last == sent[index + info.count - 1].raw.sensor_ts);
        assert(info.temperature == sent[index].raw.temperature);
        for (unsigned i = 0; i < info.count; ++i, ++index) {
            assert(out[i].acc == sent[index].raw.acc && out[i].gyr == sent[index].raw.gyr);
        }
        offset += info.bytes;
    }
    assert(index == 60 && expected_seq == 3);
}

void test_sequence_wraps() {
    BlockEncoder enc;
    BlockInfo info;
    RawSample out[255];
    for (unsigned i = 0; i < 65538; ++i) {
        enc.add(make(0, 0, 0, 0, 0, 0, 0, 0));
        const std::size_t n = enc.take();
        if (i == 65535 || i == 65536 || i == 65537) {
            assert(decode_block(enc.data(), n, info, out));
            assert(info.seq == (i & 0xFFFF));
        }
    }
}

void test_corruption_is_rejected() {
    BlockEncoder enc;
    enc.add(make(1, 2, 3, 4, 5, 6, 7, 8));
    enc.add(make(1, 2, 3, 4, 5, 6, 9, 16));
    const std::size_t n = enc.take();
    std::vector<std::uint8_t> block(enc.data(), enc.data() + n);
    BlockInfo info;
    RawSample out[255];
    assert(decode_block(block.data(), block.size(), info, out));
    for (std::size_t i = 0; i < block.size(); ++i) {
        auto bad = block;
        bad[i] ^= 0x01;
        assert(!decode_block(bad.data(), bad.size(), info, out)); // any single flipped bit is caught
    }
    assert(!decode_block(block.data(), block.size() - 1, info, out)); // truncated
    assert(!decode_block(block.data(), 0, info, out));
}

void test_ring() {
    SampleRing<4> ring; // capacity 3
    LogSample s, out;
    assert(SampleRing<4>::capacity() == 3);
    assert(!ring.pop(out));
    for (unsigned i = 0; i < 3; ++i) {
        s.host_ms = i;
        assert(ring.push(s));
    }
    s.host_ms = 99;
    assert(!ring.push(s) && !ring.push(s)); // full: dropped and counted, never overwriting unread samples
    assert(ring.take_dropped() == 2 && ring.take_dropped() == 0);
    for (unsigned i = 0; i < 3; ++i) {
        assert(ring.pop(out) && out.host_ms == i); // in order, the dropped ones are gone
    }
    assert(!ring.pop(out));
    for (unsigned round = 0; round < 10; ++round) { // wraps without loss
        s.host_ms = 1000 + round;
        assert(ring.push(s) && ring.pop(out) && out.host_ms == 1000 + round);
    }
}

void test_size_budget() {
    // Bytes per hour at 125 Hz: whole blocks of 25 samples, 200 ms each.
    const double block = block_header_bytes + block_samples * sample_bytes + block_crc_bytes;
    const double per_hour = block * (125.0 / block_samples) * 3600.0;
    assert(block == 319);
    assert(per_hour > 5.7e6 && per_hour < 5.8e6);
}
} // namespace

int main() {
    test_crc();
    test_header();
    test_header_pairing();
    test_golden_block();
    test_round_trip();
    test_sequence_wraps();
    test_corruption_is_rejected();
    test_ring();
    test_size_budget();
    std::puts("imu_log_test: ok");
    return 0;
}
