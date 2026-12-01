// Draw-buffer physical qualification diagnostics (#34); see resource_monitor.c.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void resource_monitor_start(void);
void resource_monitor_nvs_kick(void);  // MFD_NVS_STRESS: request one NVS write now

#ifdef __cplusplus
}
#endif
