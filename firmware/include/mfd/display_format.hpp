#pragma once
#include "mfd/settings.hpp"
#include "mfd/telemetry.hpp"
#include <cmath>
#include <cstdio>

namespace mfd {
inline bool displayable(const Reading &r) {
    return r.value && (r.quality == Quality::Valid || r.quality == Quality::Simulated);
}

inline std::string display_value(const Reading &r, bool voltage, TemperatureUnit temperature) {
    if (!displayable(r)) return "—";
    const double value = !voltage && temperature == TemperatureUnit::Fahrenheit ?
        fahrenheit(*r.value) : *r.value;
    char text[48];
    std::snprintf(text, sizeof(text), voltage ? "%.1f" : "%.0f", value);
    return text;
}

inline std::string display_distance(std::uint32_t meters, DistanceUnit unit) {
    char text[48];
    if (unit == DistanceUnit::Imperial) {
        const double feet = meters / 0.3048;
        if (feet < 5280) {
            const double rounded = feet < 10 ? std::nearbyint(feet) : 10 * std::nearbyint(feet / 10);
            std::snprintf(text, sizeof(text), "%.0f ft", rounded);
        } else {
            const double miles = feet / 5280;
            std::snprintf(text, sizeof(text), miles < 100 ? "%.1f mi" : "%.0f mi", miles);
        }
    } else if (meters < 1000) {
        std::snprintf(text, sizeof(text), "%u m", unsigned(meters));
    } else {
        std::snprintf(text, sizeof(text), meters < 100000 ? "%.1f km" : "%.0f km", meters / 1000.0);
    }
    return text;
}
}
