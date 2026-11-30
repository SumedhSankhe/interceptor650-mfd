#include "runtime_fixture.hpp"

int main(int argc, char **argv) {
    // Four optional trailing values inject a simulated RTC reading: UTC seconds or "none",
    // quality (0 unknown, 1 unverified, 2 trusted), hour format (0 24-hour, 1 12-hour) and zone index.
    if (argc != 14 && argc != 18) return 2;
    std::array<std::uint32_t, 10> input{};
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (!simulator::parse_number(argv[4 + i], input[i])) return 2;
    }
    if (input[0] > 2 || input[1] > 1 || input[2] > 1) return 2;
    const mfd::Settings preferences{static_cast<mfd::TemperatureUnit>(input[1]),
        static_cast<mfd::DistanceUnit>(input[2]), static_cast<mfd::DisplayMode>(input[0])};
    simulator::RuntimeFixture fixture(preferences);
    const std::string_view ride = argv[2];
    const std::string_view replay = argv[3];
    if (replay == "timeline") {
        if (!fixture.timeline(input[9])) return 2;
    } else if (replay == "fixtures") {
        if (!fixture.replay(ride) || !fixture.apply_fixtures(argv[1],
            {input[3], input[4], input[5], input[6], input[7], input[8]}, ride == "phone-independent")) return 2;
    } else {
        return 2;
    }
    if (argc == 18) {
        std::array<std::uint32_t, 3> clock{};
        for (std::size_t i = 0; i < clock.size(); ++i) {
            if (!simulator::parse_number(argv[15 + i], clock[i])) return 2;
        }
        if (clock[0] > 2 || clock[1] > 1 || clock[2] >= simulator::clock_zones.size()) return 2;
        mfd::Timestamp time{};
        const std::string_view utc = argv[14];
        if (utc != "none") {
            std::uint32_t seconds = 0;
            if (!simulator::parse_number(utc, seconds)) return 2;
            time = {std::int64_t{seconds} * 1000, static_cast<mfd::ClockQuality>(clock[0])};
        }
        if (!fixture.set_clock(time, {static_cast<mfd::HourFormat>(clock[1]), simulator::clock_zones[clock[2]]})) return 2;
    }
    simulator::write_snapshot(fixture.snapshot());
}
