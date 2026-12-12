// Display rotation, board side (PROTOTYPE; see display_rotation_flush.h).
#include "display_rotation_flush.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#define MFD_ROTATE_ATTR IRAM_ATTR // the rotation loop runs from internal RAM (about 2 KB; see docs/verification-display-rotation.md)
#include "mfd/display_rotation.hpp"
#include <cstring>

namespace dr = mfd::display_rotation;

static uint16_t *logical_frame;
static dr::Rect dirty;
static bool have_dirty;

extern "C" bool mfd_rot_init(void)
{
    logical_frame = static_cast<uint16_t *>(heap_caps_calloc(dr::panel_size * dr::panel_size, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return logical_frame != nullptr;
}

extern "C" void mfd_rot_store(int x1, int y1, int x2, int y2, const uint16_t *pixels)
{
    const dr::Rect a{x1, y1, x2, y2};
    dr::store_area(logical_frame, pixels, a);
    if (!have_dirty) {
        dirty = a;
        have_dirty = true;
        return;
    }
    if (a.x1 < dirty.x1) dirty.x1 = a.x1;
    if (a.y1 < dirty.y1) dirty.y1 = a.y1;
    if (a.x2 > dirty.x2) dirty.x2 = a.x2;
    if (a.y2 > dirty.y2) dirty.y2 = a.y2;
}

// The filter's reach is one source pixel; the nearest-pixel rounding of a corner adds one more.
#ifdef MFD_DISPLAY_ROTATION_NEAREST
#define MFD_ROT_FILTER dr::Filter::Nearest
#else
#define MFD_ROT_FILTER dr::Filter::Bilinear
#endif

extern "C" bool mfd_rot_take_box(int *x1, int *y1, int *x2, int *y2)
{
    if (!have_dirty) return false;
    const dr::Rect b = dr::physical_bounds(dirty, 2);
    have_dirty = false;
    *x1 = b.x1;
    *y1 = b.y1;
    *x2 = b.x2;
    *y2 = b.y2;
    return true;
}

extern "C" void IRAM_ATTR mfd_rot_render(int x1, int y1, int x2, int y2, uint16_t *out)
{
    dr::rotate_area<true, MFD_ROT_FILTER>(logical_frame, out, dr::Rect{x1, y1, x2, y2});
}

extern "C" bool mfd_rot_touch(int tx, int ty, int *lx, int *ly)
{
    const dr::Touch t = dr::touch_to_logical(tx, ty);
    *lx = t.p.x;
    *ly = t.p.y;
    return t.valid;
}
