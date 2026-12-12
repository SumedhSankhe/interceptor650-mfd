/* LVGL 8.3 settings for the off-board gen3 render (tools/render/render.sh). Host only: 16-bit colour without the
 * panel's byte swap, malloc for LVGL memory. Everything else is LVGL's default. */
#ifndef LV_CONF_H
#define LV_CONF_H
#define LV_COLOR_DEPTH 16
#define LV_COLOR_16_SWAP 0
#define LV_MEM_CUSTOM 1
#define LV_MEMCPY_MEMSET_STD 1
#define LV_TICK_CUSTOM 0
#define LV_USE_LOG 0
#define LV_USE_PERF_MONITOR 0
/* The stock fonts the phone alerts draw sender names in (the board enables them in sdkconfig.defaults). */
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_32 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_22 1
#define LV_USE_QRCODE 1
#endif
