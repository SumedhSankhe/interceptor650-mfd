#pragma once
// RTP H.264 depacketiser for the map video the phone streams to UDP port 5000 (RFC 6184 packetisation, payload type 96):
// RTP packets in, one access unit (the NAL units of one picture, each behind a 4-byte start code) out when the marker
// packet arrives. Portable: no ESP-IDF include, no allocation (the caller supplies the assembly buffer).
//
// What the phone sends (docs/research/v1-v2-integration/6-app-source.md): Baseline, no B-frames, 4 pictures a second, a
// keyframe every second with the SPS and PPS as separate packets before every IDR, FU-A fragmentation, at most 1,200
// bytes a packet, the marker bit on the last packet of a picture. Single NAL unit packets, STAP-A and FU-A are
// handled; the interleaved types (STAP-B, MTAP, FU-B) are counted and ignored.
//
// Loss rules. A gap in the RTP sequence numbers damages the picture being assembled; a picture whose marker never
// arrives is dropped when the next timestamp starts; either way the depacketiser then waits for a complete picture that
// holds an IDR slice before it hands anything out again (the decoder needs the reference). The board cannot ask the phone
// for a keyframe (there is no RTCP and no request path), so the wait is at most the phone's keyframe period.
// Picture content is never logged or stored by this class; it keeps counters only.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mfd::rtp {

struct DepacketiserStats {
    std::uint32_t packets = 0;       // well-formed RTP packets accepted
    std::uint32_t bytes = 0;         // their sizes
    std::uint32_t malformed = 0;     // packets refused (version, truncated, empty payload)
    std::uint32_t unsupported = 0;   // payload types handled by neither rule (STAP-B, MTAP, FU-B, 0, 30, 31)
    std::uint32_t lost = 0;          // RTP packets missing in the sequence numbers
    std::uint32_t frames = 0;        // pictures handed out
    std::uint32_t idr_frames = 0;    // of those, pictures holding an IDR slice
    std::uint32_t dropped = 0;       // pictures lost: damaged, incomplete, too large
    std::uint32_t waiting = 0;       // complete pictures discarded while waiting for an IDR picture
    std::uint32_t max_frame_bytes = 0;  // largest picture assembled
};

class H264Depacketiser {
public:
    H264Depacketiser(std::uint8_t *buffer, std::size_t capacity) : buf_(buffer), cap_(capacity) {}

    enum class Event : std::uint8_t { None, FrameReady };

    // One RTP packet (the whole UDP payload). FrameReady: frame() / frame_size() hold the picture's NAL units until the
    // next call to push() or release(), whichever comes first.
    Event push(const std::uint8_t *p, std::size_t size) {
        if (ready_) release();
        if (!buf_ || size < 13 || (p[0] >> 6) != 2) {
            ++stats_.malformed;
            return Event::None;
        }
        const bool marker = p[1] & 0x80;
        const std::uint16_t seq = static_cast<std::uint16_t>((p[2] << 8) | p[3]);
        const std::uint32_t ts = (std::uint32_t{p[4]} << 24) | (std::uint32_t{p[5]} << 16) | (std::uint32_t{p[6]} << 8) | p[7];
        std::size_t off = 12 + 4 * static_cast<std::size_t>(p[0] & 0x0F);  // fixed header, then the CSRC list
        if (p[0] & 0x10) {                                                   // header extension
            if (size < off + 4) {
                ++stats_.malformed;
                return Event::None;
            }
            off += 4 + 4 * static_cast<std::size_t>((p[off + 2] << 8) | p[off + 3]);
        }
        std::size_t end = size;
        if (p[0] & 0x20) {  // padding
            if (p[size - 1] == 0 || p[size - 1] > size) {
                ++stats_.malformed;
                return Event::None;
            }
            end -= p[size - 1];
        }
        if (off >= end) {
            ++stats_.malformed;
            return Event::None;
        }
        ++stats_.packets;
        stats_.bytes += static_cast<std::uint32_t>(size);

        if (have_seq_ && seq != static_cast<std::uint16_t>(last_seq_ + 1)) {
            stats_.lost += static_cast<std::uint16_t>(seq - last_seq_ - 1);
            if (open_) damaged_ = true;
            fu_open_ = false;
            need_idr_ = true;
        }
        have_seq_ = true;
        last_seq_ = seq;

        if (open_ && ts != au_ts_) {  // the next picture started before this one's last packet arrived
            drop_open();
        }
        if (!open_) {
            open_ = true;
            damaged_ = false;
            has_idr_ = false;
            fu_open_ = false;
            len_ = 0;
            au_ts_ = ts;
        }

        const std::uint8_t *pl = p + off;
        const std::size_t n = end - off;
        const std::uint8_t type = pl[0] & 0x1F;
        if (type >= 1 && type <= 23) {
            add_nal(pl, n);
        } else if (type == 24) {  // STAP-A: several NAL units, each behind a 2-byte length
            std::size_t i = 1;
            while (i + 2 <= n) {
                const std::size_t len = (std::size_t{pl[i]} << 8) | pl[i + 1];
                i += 2;
                if (len == 0 || i + len > n) {
                    damaged_ = true;
                    break;
                }
                add_nal(pl + i, len);
                i += len;
            }
        } else if (type == 28 && n >= 2) {  // FU-A: one NAL unit split over packets
            const std::uint8_t fu = pl[1];
            if (fu & 0x80) {  // start: the NAL header is rebuilt from the FU indicator and the FU header
                const std::uint8_t header = static_cast<std::uint8_t>((pl[0] & 0xE0) | (fu & 0x1F));
                fu_open_ = start_nal(header);
            } else if (!fu_open_) {  // a middle or last fragment with no start: the start was lost
                damaged_ = true;
            }
            if (fu_open_) append(pl + 2, n - 2);
            if (fu & 0x40) fu_open_ = false;  // end
        } else {
            ++stats_.unsupported;
            damaged_ = true;  // a unit this class cannot place makes the picture unusable
        }
        if (!marker) return Event::None;
        return finish();
    }

    // The picture last reported by FrameReady.
    const std::uint8_t *frame() const { return ready_ ? buf_ : nullptr; }
    std::size_t frame_size() const { return ready_ ? len_ : 0; }
    bool frame_has_idr() const { return ready_ && has_idr_; }
    void release() {
        ready_ = false;
        open_ = false;
        len_ = 0;
    }

    // The consumer could not take a picture, or decoding was switched off: drop what is being assembled and wait for an IDR
    // picture before handing out anything again.
    void resync() {
        if (open_ || ready_) ++stats_.dropped;
        open_ = false;
        ready_ = false;
        len_ = 0;
        fu_open_ = false;
        need_idr_ = true;
    }
    // A new stream (the packet sequence restarts): forget the last sequence number as well.
    void reset() {
        resync();
        have_seq_ = false;
    }
    bool waiting_for_idr() const { return need_idr_; }
    const DepacketiserStats &stats() const { return stats_; }

private:
    bool append(const std::uint8_t *d, std::size_t n) {
        if (len_ + n > cap_) {
            damaged_ = true;
            return false;
        }
        std::memcpy(buf_ + len_, d, n);
        len_ += n;
        return true;
    }
    bool start_nal(std::uint8_t header) {
        static const std::uint8_t sc[4] = {0, 0, 0, 1};
        if (!append(sc, 4) || !append(&header, 1)) return false;
        if ((header & 0x1F) == 5) has_idr_ = true;
        return true;
    }
    void add_nal(const std::uint8_t *nal, std::size_t n) {
        if (start_nal(nal[0])) append(nal + 1, n - 1);
    }
    void drop_open() {
        open_ = false;
        len_ = 0;
        fu_open_ = false;
        need_idr_ = true;
        ++stats_.dropped;
    }
    Event finish() {
        if (damaged_ || len_ == 0) {
            drop_open();
            return Event::None;
        }
        if (len_ > stats_.max_frame_bytes) stats_.max_frame_bytes = static_cast<std::uint32_t>(len_);
        if (need_idr_ && !has_idr_) {
            ++stats_.waiting;
            open_ = false;
            len_ = 0;
            return Event::None;
        }
        need_idr_ = false;
        ++stats_.frames;
        if (has_idr_) ++stats_.idr_frames;
        open_ = false;
        ready_ = true;
        return Event::FrameReady;
    }

    std::uint8_t *buf_;
    std::size_t cap_;
    std::size_t len_ = 0;
    bool open_ = false, ready_ = false, damaged_ = false, has_idr_ = false, fu_open_ = false;
    bool need_idr_ = true;
    bool have_seq_ = false;
    std::uint16_t last_seq_ = 0;
    std::uint32_t au_ts_ = 0;
    DepacketiserStats stats_;
};

}  // namespace mfd::rtp
