#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Slides the last animation frame off in strips and leaves the dashboard on the panel. Both are turned, 466 x 466. False: no memory, nothing drawn.
bool startup_turned_ribbon(const uint16_t *cover, const uint16_t *under);
#ifdef __cplusplus
}
#endif
