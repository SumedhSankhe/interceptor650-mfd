#pragma once
// The Pictures screen (owner, 2026-12-30; docs/research/pictures-screen.md): a slideshow of the owner's pictures from the SD card,
// the sideways page after Radar, with the Dust transition (mfd/dust.hpp). Built with MFD_PICTURES.
//
// Files: /sdcard/PICS/<up to 8 of A-Z 0-9>.565, each exactly 466 x 466 RGB565 pixels in panel byte order with no header
// (434,312 bytes; tools/pictures/pictures.py makes and sends them). Shown in name order. /PICS is separate from the ride logs'
// /LOGS, and maintenance mode neither lists nor clears it.
//
// Reading the card is a low-priority task's job; the LVGL task only takes finished buffers and never waits for the card.
struct _lv_obj_t;

void pictures_start();             // once, at start-up: waits for the logger to mount the card, then lists /PICS
bool pictures_present();           // at least one usable file is listed
bool pictures_scene_built();       // the four below: LVGL task only
void pictures_scene_build(_lv_obj_t *screen);
void pictures_scene_drop();        // the screen was, or is about to be, cleaned by another mode or an alert
void pictures_tick(bool shown, bool near);  // every 10 ms; `near`: a sideways neighbour shows, so load the first picture ahead
