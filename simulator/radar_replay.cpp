// Replays a decoded raw IMU log through the radar chain (mfd/radar_state.hpp) on the host: robustness only.
//   python3 tools/imu/decode_imu_log.py LOGnnnnn.IMU --csv log.csv
//   g++ -std=c++17 -O2 -Ifirmware/include simulator/radar_replay.cpp -o radar_replay && ./radar_replay log.csv
// The columns used are the raw counts ax..gz of decode_imu_log.py's CSV at the board's default ranges (+-8 g, +-1024 dps). Samples
// are timed at the measured 110.8 sets/s (ADR-019, owner 2026-12-07), not from the header. Every log recorded so far was taken with
// the board in a jacket pocket, not mounted, so what comes out says nothing about lean on a bike: it shows only that the code
// stays finite, how often the filter is still, and what the dot and peaks do on real sensor noise and handling.
// Logs hold routes and device data: keep them, and this program's output for them, out of the repository.
#include "mfd/radar_state.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: radar_replay log.csv [rotation_deg] [engine: on|off]\n");
        return 2;
    }
    std::ifstream in(argv[1]);
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 2;
    }
    const int rotation = argc > 2 ? std::atoi(argv[2]) : mfd::display_rotation::rotation_deg;
    const bool engine = argc > 3 && std::string(argv[3]) == "on";
    std::string line;
    std::getline(in, line);
    std::vector<std::string> names;
    {
        std::stringstream ss(line);
        for (std::string c; std::getline(ss, c, ',');) names.push_back(c);
    }
    int col[6] = {-1, -1, -1, -1, -1, -1};
    const char *want[6] = {"ax", "ay", "az", "gx", "gy", "gz"};
    for (int k = 0; k < 6; ++k)
        for (std::size_t i = 0; i < names.size(); ++i)
            if (names[i] == want[k]) col[k] = int(i);
    for (int k = 0; k < 6; ++k)
        if (col[k] < 0) {
            std::fprintf(stderr, "column %s missing\n", want[k]);
            return 2;
        }
    mfd::radar::Radar radar(mfd::radar::Config{}, rotation);
    std::int64_t t_us = 1000000;
    unsigned long n = 0, bad = 0;
    double lean_min = 0, lean_max = 0, long_min = 0, long_max = 0;
    double minute_lean = 0;
    std::vector<double> per_minute;
    while (std::getline(in, line)) {
        std::vector<long> v;
        {
            std::stringstream ss(line);
            std::string c;
            for (std::size_t i = 0; std::getline(ss, c, ','); ++i)
                for (int k = 0; k < 6; ++k)
                    if (int(i) == col[k]) v.push_back(std::atol(c.c_str()));
        }
        if (v.size() != 6) continue;
        mfd::imu::Sample s;
        for (int k = 0; k < 3; ++k) {
            s.raw.acc[k] = std::int16_t(v[k]);
            s.raw.gyr[k] = std::int16_t(v[3 + k]);
        }
        s.acquired_us = t_us;
        s.sequence = std::uint32_t(++n);
        t_us += 9025;
        if (engine) radar.set_engine(true, std::uint64_t(t_us / 1000));
        radar.on_sample(s);
        const auto view = radar.view(std::uint64_t(t_us / 1000));
        if (!view.dot_valid) continue;
        if (!std::isfinite(view.lean_deg) || !std::isfinite(view.long_g)) {
            ++bad;
            continue;
        }
        lean_min = std::fmin(lean_min, view.lean_deg), lean_max = std::fmax(lean_max, view.lean_deg);
        long_min = std::fmin(long_min, view.long_g), long_max = std::fmax(long_max, view.long_g);
        minute_lean = std::fmax(minute_lean, std::fabs(view.lean_deg));
        if (n % 6650 == 0) {  // about a minute
            per_minute.push_back(minute_lean);
            minute_lean = 0;
        }
    }
    const auto &k = radar.peaks();
    std::printf("samples %lu (%.1f s at 110.8 Hz)  non-finite outputs %lu\n", n, double(n) / 110.8, bad);
    std::printf("lean %.1f .. %.1f deg  long %.3f .. %.3f g\n", lean_min, lean_max, long_min, long_max);
    std::printf("peaks: accel %.3f g  brake %.3f g  left %.1f deg  right %.1f deg  (ride %s)\n", double(k.accel_g), double(k.brake_g),
                double(k.lean_left_deg), double(k.lean_right_deg), radar.ride().ride_active() ? "active" : "not started");
    std::printf("largest |lean| per minute:");
    for (double m : per_minute) std::printf(" %.1f", m);
    std::printf("\n");
    return bad ? 1 : 0;
}
