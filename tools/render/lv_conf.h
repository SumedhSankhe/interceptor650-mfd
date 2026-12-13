/* LVGL 8.3 settings for the off-board gen3 render (tools/render/render.sh). Host only: 16-bit colour without the
 * panel's byte swap, malloc for LVGL memory. Everything else follows the board's trimmed set (firmware/waveshare/
 * sdkconfig.defaults): no stock font, no theme, only the widgets the firmware creates, compressed fonts on. */
#ifndef LV_CONF_H
#define LV_CONF_H
#define LV_COLOR_DEPTH 16
#define LV_COLOR_16_SWAP 0
#define LV_MEM_CUSTOM 1
#define LV_MEMCPY_MEMSET_STD 1
#define LV_TICK_CUSTOM 0
#define LV_USE_LOG 0
#define LV_USE_PERF_MONITOR 0
/* No stock Montserrat: the default font is the printable-ASCII Liberation font (gen3_l16), as on the board. */
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(gen3_l16)
#define LV_FONT_DEFAULT &gen3_l16
#define LV_USE_FONT_COMPRESSED 1
/* No theme, no layouts, and no widget but obj, label, img, line, arc and the QR code (a canvas). */
#define LV_USE_THEME_DEFAULT 0
#define LV_USE_THEME_BASIC 0
#define LV_USE_THEME_MONO 0
#define LV_USE_FLEX 0
#define LV_USE_GRID 0
#define LV_USE_BAR 0
#define LV_USE_BTN 0
#define LV_USE_BTNMATRIX 0
#define LV_USE_CHECKBOX 0
#define LV_USE_DROPDOWN 0
#define LV_USE_ROLLER 0
#define LV_USE_SLIDER 0
#define LV_USE_SWITCH 0
#define LV_USE_TEXTAREA 0
#define LV_USE_TABLE 0
#define LV_USE_ANIMIMG 0
#define LV_USE_CALENDAR 0
#define LV_USE_CHART 0
#define LV_USE_COLORWHEEL 0
#define LV_USE_IMGBTN 0
#define LV_USE_KEYBOARD 0
#define LV_USE_LED 0
#define LV_USE_LIST 0
#define LV_USE_MENU 0
#define LV_USE_METER 0
#define LV_USE_MSGBOX 0
#define LV_USE_SPAN 0
#define LV_USE_SPINBOX 0
#define LV_USE_SPINNER 0
#define LV_USE_TABVIEW 0
#define LV_USE_TILEVIEW 0
#define LV_USE_WIN 0
#define LV_USE_QRCODE 1
#endif
