#pragma once
#include "mfd/application.hpp"

void render_dashboard(const mfd::ApplicationSnapshot &snapshot, unsigned design);
// Endurance diagnostics: overlaps and circular clipping of the clock-related elements.
unsigned dashboard_layout_conflicts();
