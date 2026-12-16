// Host tests for the K1G handshake and heartbeat replies (mfd/k1g_session.hpp), with a fake RSA side. The packet layouts are those of
// mfd/k1g.hpp (docs/research/v1-v2-integration/6-app-source.md).
#include "mfd/k1g_mock.hpp"
#include "mfd/k1g_session.hpp"
#include <cassert>
#include <cstring>
#include <iostream>

namespace k = mfd::k1g;
using Bytes = std::vector<std::uint8_t>;

namespace {
constexpr char ssid[] = "RE_V2NV_000001";

// A fake key: the "ciphertext" is the plaintext itself, 128 bytes; the first `used` bytes are significant.
class FakeCrypto final : public k::Crypto {
public:
    bool is_ready = true;
    bool decrypt_ok = true;
    std::size_t plain_len = 0;
    std::array<std::uint8_t, 128> mod{};
    unsigned decrypts = 0;
    bool ready() const override { return is_ready; }
    const std::uint8_t *modulus() const override { return mod.data(); }
    std::optional<std::size_t> decrypt(const std::uint8_t *cipher, std::size_t size, std::uint8_t *out, std::size_t cap) override {
        ++decrypts;
        if (!decrypt_ok || size != 128 || plain_len > cap) return std::nullopt;
        std::memcpy(out, cipher, plain_len);
        return plain_len;
    }
};

Bytes request_pubkey(std::uint8_t seq = 0) {
    const Bytes none;
    return mfd::nav::sim::pack({{0x08, 0x04, none.data(), 0}}, seq);
}
Bytes session_key(const char *name, std::size_t aes = 32) {
    Bytes cipher(128, 0);
    const std::size_t n = std::strlen(name);
    std::memcpy(cipher.data(), name, n);
    for (std::size_t i = 0; i < aes; ++i) cipher[n + i] = static_cast<std::uint8_t>(0xA0 + i);
    return mfd::nav::sim::pack({{0x08, 0x00, cipher.data(), cipher.size()}}, 1);
}

Bytes reply_bytes(const k::Reply &r) { return Bytes(r.bytes.begin(), r.bytes.begin() + r.size); }

void check_public_key_reply() {
    FakeCrypto crypto;
    for (std::size_t i = 0; i < 128; ++i) crypto.mod[i] = static_cast<std::uint8_t>(i + 1);
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    const auto pk = request_pubkey();
    const auto &o = r.handle(pk.data(), pk.size(), 1, 0);
    assert(o.new_handshake && o.reply_count == 1 && !o.session_established);
    const auto bytes = reply_bytes(o.replies[0]);
    assert(k::envelope_valid(bytes.data(), bytes.size()));
    std::array<k::Segment, k::max_segments> segs{};
    const auto n = k::decode(bytes.data(), bytes.size(), segs.data(), segs.size());
    assert(n == 2);
    assert(segs[0].type == 0x07 && segs[0].sub == 0x00 && segs[0].size == 128 && segs[0].payload[0] == 1 && segs[0].payload[127] == 128);
    assert(segs[1].type == 0x07 && segs[1].sub == 0x03 && segs[1].size == 3 && segs[1].payload[0] == 1 && segs[1].payload[1] == 0 &&
           segs[1].payload[2] == 1);  // exponent 65537
}

void check_no_key_no_reply() {
    FakeCrypto crypto;
    crypto.is_ready = false;
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    const auto pk = request_pubkey();
    const auto &o = r.handle(pk.data(), pk.size(), 1, 0);
    assert(o.new_handshake && o.reply_count == 0 && o.pubkey_unanswered == 1);
    const auto key = session_key(ssid);
    const auto &o2 = r.handle(key.data(), key.size(), 1, 0);
    assert(o2.auth_failed && !o2.session_established && o2.reply_count == 1);
    assert(crypto.decrypts == 0);  // no key: nothing to decrypt with
}

void check_session_key() {
    std::uint64_t t = 0;  // the keys are a second apart: the per-peer rate limit lets each through
    FakeCrypto crypto;
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    crypto.plain_len = sizeof ssid - 1 + 32;
    const auto key = session_key(ssid);
    const auto &o = r.handle(key.data(), key.size(), 1, t += 1000);
    assert(o.session_established && o.ssid_match && !o.auth_failed && o.reply_count == 1);
    auto bytes = reply_bytes(o.replies[0]);
    std::array<k::Segment, k::max_segments> segs{};
    assert(k::decode(bytes.data(), bytes.size(), segs.data(), segs.size()) == 1);
    assert(segs[0].type == 0x07 && segs[0].sub == 0x01 && segs[0].size == 1 && segs[0].payload[0] == 1);  // auth OK
    // A different Wi-Fi name still authenticates (the phone checks only the answer), and is reported.
    const auto other = session_key("RE_XXXX_000002");
    crypto.plain_len = std::strlen("RE_XXXX_000002") + 32;
    const auto &o2 = r.handle(other.data(), other.size(), 1, t += 1000);
    assert(o2.session_established && !o2.ssid_match);
    // Too short a plaintext, or a failed decryption: auth fail (0).
    crypto.plain_len = 32;
    const auto &o3 = r.handle(key.data(), key.size(), 1, t += 1000);
    assert(o3.auth_failed && !o3.session_established);
    bytes = reply_bytes(o3.replies[0]);
    assert(k::decode(bytes.data(), bytes.size(), segs.data(), segs.size()) == 1 && segs[0].payload[0] == 0);
    crypto.decrypt_ok = false;
    crypto.plain_len = 46;
    assert(r.handle(key.data(), key.size(), 1, t += 1000).auth_failed);
}

void check_heartbeat_acks_count() {
    FakeCrypto crypto;
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    const auto hb = mfd::nav::sim::build_heartbeat(80, 3);
    for (std::uint8_t i = 0; i < 3; ++i) {
        const auto &o = r.handle(hb.data(), hb.size(), 1, 0);
        assert(o.heartbeats == 1 && o.reply_count == 1 && o.replies[0].size == 17);
        assert(o.replies[0].bytes[16] == i && o.replies[0].bytes[1] == 0x11);  // the counter counts up
        assert(!o.new_handshake && !o.session_established);
    }
}

void check_other_records_get_no_reply() {
    FakeCrypto crypto;
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    mfd::nav::sim::Tick t;
    const auto tick = mfd::nav::sim::build_tick(t);
    assert(r.handle(tick.data(), tick.size(), 1, 0).reply_count == 0);
    const auto clock = mfd::nav::sim::build_clock(10, 20, 30);
    assert(r.handle(clock.data(), clock.size(), 1, 0).reply_count == 0);
    const auto bare = mfd::nav::sim::build_bare();
    assert(r.handle(bare.data(), bare.size(), 1, 0).reply_count == 0);
    const Bytes junk = {1, 2, 3};
    assert(r.handle(junk.data(), junk.size(), 1, 0).reply_count == 0);
    // A call/music/joystick-looking record (type 05/21, 09/xx) is ignored.
    const Bytes p = {0x01};
    const auto call = mfd::nav::sim::pack({{0x05, 0x21, p.data(), p.size()}, {0x09, 0x01, p.data(), p.size()}}, 0);
    const auto &o = r.handle(call.data(), call.size(), 1, 0);
    assert(o.reply_count == 0 && !o.new_handshake);
}

void check_burst_in_one_packet() {
    // A packet may carry a heartbeat and a public-key request together: both are answered, in order.
    FakeCrypto crypto;
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    const Bytes b = {0xA2}, none;
    const auto both = mfd::nav::sim::pack({{0x06, 0x04, b.data(), b.size()}, {0x08, 0x04, none.data(), 0}}, 0);
    const auto &o = r.handle(both.data(), both.size(), 1, 0);
    assert(o.heartbeats == 1 && o.new_handshake && o.reply_count == 2);
    assert(o.replies[0].size == 17);
}

void check_session_key_rate_limit_per_peer() {
    FakeCrypto crypto;
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    crypto.plain_len = sizeof ssid - 1 + 32;
    const auto key = session_key(ssid);
    const std::uint32_t phone = 0xC0A80164, stranger = 0xC0A80165;
    // The first key of a peer is decrypted; a second within a second is dropped without a decryption or a reply.
    assert(r.handle(key.data(), key.size(), phone, 1000).session_established);
    assert(crypto.decrypts == 1);
    const auto &limited = r.handle(key.data(), key.size(), phone, 1500);
    assert(limited.key_rate_limited == 1 && limited.reply_count == 0 && !limited.session_established && crypto.decrypts == 1);
    // Another peer has its own allowance, so a stranger's flood cannot starve the phone.
    for (int i = 0; i < 50; ++i) r.handle(key.data(), key.size(), stranger, 1600 + i);
    assert(crypto.decrypts == 2);
    assert(r.handle(key.data(), key.size(), phone, 2000).session_established && crypto.decrypts == 3);  // a second after its first
    // Many peers: the oldest slot is reused and nothing breaks.
    for (std::uint32_t p = 10; p < 30; ++p) assert(r.handle(key.data(), key.size(), p, 5000 + p).session_established);
    // Packets that are not session keys are never limited.
    const auto hb = mfd::nav::sim::build_heartbeat(80, 1);
    for (int i = 0; i < 5; ++i) assert(r.handle(hb.data(), hb.size(), phone, 2010).heartbeats == 1);
}

void check_outcome_is_reset_between_packets() {
    FakeCrypto crypto;
    k::Responder r(ssid, sizeof ssid - 1, crypto);
    const auto pk = request_pubkey();
    assert(r.handle(pk.data(), pk.size(), 1, 0).new_handshake);
    const auto bare = mfd::nav::sim::build_bare();
    const auto &o = r.handle(bare.data(), bare.size(), 1, 0);
    assert(!o.new_handshake && o.reply_count == 0 && o.heartbeats == 0);
}
}  // namespace

int main() {
    check_public_key_reply();
    check_no_key_no_reply();
    check_session_key();
    check_heartbeat_acks_count();
    check_other_records_get_no_reply();
    check_burst_in_one_packet();
    check_session_key_rate_limit_per_peer();
    check_outcome_is_reset_between_packets();
    std::cout << "k1g_session tests passed\n";
}
