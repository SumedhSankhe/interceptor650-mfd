#pragma once
// The board's side of the K1G handshake and the heartbeat replies, as a state machine with no I/O: packets in, reply
// packets out. Portable: the RSA key and its decryption stay in board code behind the Crypto interface (mbedTLS), so
// this class, the packet framing and the session rules are host tested. Read-only toward the phone's navigation data:
// the board answers a public-key request, a session key and a heartbeat, and sends nothing else (no joystick, control
// or navigation record).
//
// Handshake as TripperDash++ performs it (docs/research/v1-v2-integration/6-app-source.md, "Handshake"):
//  1. 08/04 public-key request -> reply 07/00 (the 128-byte RSA modulus) and 07/03 (the exponent), in one packet;
//  2. 08/00 holding the RSA-PKCS#1 v1.5 ciphertext of (Wi-Fi name bytes + 32 AES key bytes) -> reply 07/01 with 1 for
//     auth OK, 0 otherwise. The phone checks only that the modulus length is right and that auth is OK; the AES key is
//     never used afterwards and is never stored, logged or kept here;
//  3. 06/04 heartbeat (about once a second) -> the 17-byte acknowledgement with a counter.
// There is no serial or VIN check: the Wi-Fi name is the only identity.
#include "mfd/k1g.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace mfd::k1g {

inline constexpr std::size_t aes_key_size = 32;
inline constexpr std::size_t modulus_size = 128;

// The RSA side, implemented by the board over mbedTLS (and by a fake in the host test).
class Crypto {
public:
    virtual ~Crypto() = default;
    virtual bool ready() const = 0;                 // a key exists
    virtual const std::uint8_t *modulus() const = 0;  // modulus_size bytes, big endian
    // PKCS#1 v1.5 decryption of the 128-byte session-key ciphertext into out (cap bytes). Returns the plaintext length.
    virtual std::optional<std::size_t> decrypt(const std::uint8_t *cipher, std::size_t size, std::uint8_t *out,
                                               std::size_t cap) = 0;
};

struct Reply {
    std::array<std::uint8_t, 320> bytes{};
    std::size_t size = 0;
};

// What one inbound packet caused.
struct Outcome {
    static constexpr std::size_t max_replies = 4;
    std::array<Reply, max_replies> replies{};
    std::size_t reply_count = 0;
    bool new_handshake = false;        // a public-key request arrived: a session in progress ends
    bool session_established = false;  // the session key decrypted: auth OK was sent
    bool auth_failed = false;          // the session key did not decrypt (or the key is not ready): auth fail was sent
    bool ssid_match = false;           // with session_established: the Wi-Fi name in the plaintext is this access point's
    std::uint32_t heartbeats = 0;      // heartbeat acknowledgements built
    std::uint32_t pubkey_unanswered = 0;  // public-key requests seen while no key was ready (no reply possible)
    std::uint32_t key_rate_limited = 0;   // session-key packets dropped without a decryption (too soon after one from the same peer)

    // Clears the flags and the reply count without touching the reply buffers (about 1.3 KB): a stack temporary would cost that.
    void clear() {
        reply_count = 0;
        new_handshake = session_established = auth_failed = ssid_match = false;
        heartbeats = pubkey_unanswered = key_rate_limited = 0;
    }
};

class Responder {
public:
    Responder(const char *ssid, std::size_t ssid_len, Crypto &crypto) : ssid_(ssid), ssid_len_(ssid_len), crypto_(crypto) {}

    // A session key is decrypted (RSA, a heavy operation) at most once in key_min_interval_ms for each peer. The access point's passphrase is
    // a public constant of the app, so anyone in range can join and send session keys; the phone's own handshake sends one per attempt.
    static constexpr std::uint64_t key_min_interval_ms = 1000;
    static constexpr std::size_t max_peers = 4;

    // Handles every segment of one packet in order. `peer` identifies the sender (its IPv4 address) and `now_ms` is the receive time; they
    // matter only for the session-key rate limit (both are required: a caller that left them out would be limited for good after its first
    // key). The limit is keyed by the sender's address, which a stranger could spoof to keep the phone limited: accepted for now. The returned reference is valid until the next call.
    const Outcome &handle(const std::uint8_t *data, std::size_t size, std::uint32_t peer, std::uint64_t now_ms) {
        out_.clear();
        std::array<Segment, max_segments> segments{};
        const std::size_t count = decode(data, size, segments.data(), segments.size());
        for (std::size_t i = 0; i < count; ++i) {
            const Segment &s = segments[i];
            switch (classify(s)) {
            case Kind::request_pubkey: {
                out_.new_handshake = true;
                if (!crypto_.ready()) {
                    ++out_.pubkey_unanswered;
                    break;
                }
                static const std::uint8_t exponent[3] = {0x01, 0x00, 0x01};
                const Segment reply[2] = {modulus_segment(crypto_.modulus(), modulus_size),
                                          exponent_segment(exponent, sizeof exponent)};
                push(reply, 2);
                break;
            }
            case Kind::session_key: {
                if (key_rate_limited_for(peer, now_ms)) {
                    ++out_.key_rate_limited;  // dropped: no decryption, no reply
                    break;
                }
                std::array<std::uint8_t, 160> plain{};
                const auto n = crypto_.ready() ? crypto_.decrypt(s.payload, s.size, plain.data(), plain.size()) : std::nullopt;
                const bool ok = n && *n > aes_key_size;
                if (ok) {
                    const std::size_t name_len = *n - aes_key_size;  // the Wi-Fi name, then the 32-byte AES key
                    out_.ssid_match = name_len == ssid_len_;
                    for (std::size_t k = 0; out_.ssid_match && k < name_len; ++k)
                        if (plain[k] != static_cast<std::uint8_t>(ssid_[k])) out_.ssid_match = false;
                    out_.session_established = true;
                } else {
                    out_.auth_failed = true;
                }
                plain.fill(0);  // the AES key is never kept
                const Segment reply = auth_result_segment(ok);
                push(&reply, 1);
                break;
            }
            case Kind::heartbeat: {
                // One acknowledgement per packet is enough: the phone sends one heartbeat record a second.
                if (out_.reply_count < Outcome::max_replies) {
                    Reply &r = out_.replies[out_.reply_count];
                    r.size = build_heartbeat_ack(heartbeat_counter_++, r.bytes.data(), r.bytes.size());
                    if (r.size) ++out_.reply_count;
                    ++out_.heartbeats;
                }
                break;
            }
            default: break;
            }
        }
        return out_;
    }

private:
    // True when this peer's last session key was less than key_min_interval_ms ago; otherwise records this one.
    bool key_rate_limited_for(std::uint32_t peer, std::uint64_t now_ms) {
        Slot *use = nullptr;
        for (auto &s : slots_) {
            if (s.used && s.peer == peer) {
                if (now_ms >= s.at_ms && now_ms - s.at_ms < key_min_interval_ms) return true;
                use = &s;
                break;
            }
        }
        if (!use) {  // a new peer takes a free slot, or the oldest one
            use = &slots_[0];
            for (auto &s : slots_) {
                if (!s.used) { use = &s; break; }
                if (s.at_ms < use->at_ms) use = &s;
            }
        }
        use->used = true;
        use->peer = peer;
        use->at_ms = now_ms;
        return false;
    }

    struct Slot {
        bool used = false;
        std::uint32_t peer = 0;
        std::uint64_t at_ms = 0;
    };
    Slot slots_[max_peers];

    void push(const Segment *segments, std::size_t n) {
        if (out_.reply_count >= Outcome::max_replies) return;
        Reply &r = out_.replies[out_.reply_count];
        r.size = build_envelope(segments, n, reply_seq_++, r.bytes.data(), r.bytes.size());
        if (r.size) ++out_.reply_count;
    }

    const char *ssid_;
    std::size_t ssid_len_;
    Crypto &crypto_;
    Outcome out_{};
    std::uint8_t reply_seq_ = 0;
    std::uint8_t heartbeat_counter_ = 0;
};

}  // namespace mfd::k1g
