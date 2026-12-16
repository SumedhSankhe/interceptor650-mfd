// C view of the gen3 face's mode and page for the MFD_HEAP_REFRESH_LOG refresh log line (gen3_face.cpp). LVGL task only.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
unsigned mfd_gen3_mode(void);  // mfd::gen3::Mode: 0 Telemetry, 1 SpeedRpm, 2 Radar, 3 Hybrid, 4 Navigation, 5 Codes, 6 MapNav (Nav++)
unsigned mfd_gen3_page(void);  // mfd::gen3::Page: 0 Health, 1 Riding, 2 Tuning (meaningful in Telemetry)
#ifdef __cplusplus
}
#endif
