#pragma once
#include "mfd/application.hpp"

// `header` replaces the design's mock label (bench images that show live data).
void render_dashboard(const mfd::ApplicationSnapshot &snapshot, unsigned design, const char *header = nullptr);
// Endurance diagnostics: overlaps and circular clipping of the clock-related elements.
unsigned dashboard_layout_conflicts();
