#pragma once
// v2 video path: RTP H.264 packets in (udp 5000), decoded pictures out to the display. The picture content (the map
// shows the rider's route) is never logged or stored; only counts and timings are.
#include <cstddef>
#include <cstdint>

void video_start();  // creates the decoder task; call once, after display_init()

// Feed one RTP packet. Called from the receive task; it never blocks on the decoder.
void video_push_rtp(const std::uint8_t *packet, std::size_t size);
