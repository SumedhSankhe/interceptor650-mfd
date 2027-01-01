#pragma once
// The fill-up hold and entry on the panel (docs/research/fill-up-counter.md): a 3 s hold in the centre of the Telemetry
// fuel-trim page opens a nudge wheel over the face for the bike's trip distance, then one for the fuel added. All the rules are in mfd/fillup_entry.hpp. LVGL task only.
#include "mfd/record_format.hpp"
#include "lvgl.h"
#include <cstdint>

struct FillupPanelHooks {
    std::uint64_t (*now_ms)();  // the monotonic clock the face is rendered with
    mfd::Timestamp (*clock)();  // wall time for the record
    void (*redraw)();           // render the face again (after a fill-up)
};

// Take touches from `screen`. Call once.
void fillup_panel_attach(lv_obj_t *screen, const FillupPanelHooks &hooks);

// Open the distance wheel at `tenths` of mfd::fillup::entry_unit. The hold does this; the off-board render calls it directly.
void fillup_panel_open(std::uint16_t tenths);

// What Next does: on to the fuel wheel. The off-board render calls it directly.
void fillup_panel_next();
