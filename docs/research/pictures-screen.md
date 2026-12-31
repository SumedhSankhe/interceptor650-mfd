# Pictures screen

A slideshow of the owner's pictures from the SD card with the Dust transition (owner, 2026-12-30). Option `MFD_PICTURES`, default off;
bench variant `live-pictures`.

- **Where:** the sideways page after Radar: swipe left from Speed/RPM twice. It exists only while `/PICS` on the card holds a usable picture.
  It shows whether or not the motorcycle is moving; phone alerts still take over the screen.
- **Files:** `/PICS/<name>.565`, 466 x 466 RGB565, high byte first, no header, 434,312 bytes, up to 64, shown in name order.
  `tools/pictures/pictures.py` converts photos and sends them over USB. Pictures are personal and never belong in this repository.
- **Maintenance page:** opens on the ride logs (`/LOGS`); pictures appear only after "Add or remove pictures". The browser crops, scales and
  converts each photo, so the board stores finished files and decodes nothing. An upload goes to a temporary file, is read back and checked against the
  sender's CRC-32, and is then named; the restart, rollback and update buttons are disabled meanwhile. The browser must be able to open the
  photo: camera raw files go through the PC script.
- **Placeholders:** 8 s a picture, 1.2 s a transition.

## Drawing

Measured on the development board, 2026-12-30, 40 x 40 grains, photographs:

| Version | Frames in 1.2 s | Longest gap between frames | Per frame |
| --- | --- | --- | --- |
| Composed upright, drawn by LVGL and rotated each frame | 41 to 42, most of them before much moved | 148 to 154 ms | up to 56 ms compose, 96 ms draw |
| Pictures turned once in the background, frames composed straight into the panel's strips on both cores | 45 to 46 | 30 to 58 ms | 2 ms place, 23 to 24 ms compose and send |

The second is what is built. It uses about 2.3 MB of PSRAM, allocated the first time Radar or Pictures shows. A picture takes about
0.35 s to read and 0.12 s to prepare, in a low-priority task while the one before it is showing.

## Upload over Wi-Fi

Development board, 2026-12-30, from a PC on the board's access point: 1.2 s a picture to receive, write and check; 1.3 s in the page for a
4000 x 3000 JPEG, cropping included. A wrong CRC, a wrong size, an existing name, a missing action header and a connection cut after 150,000
bytes were each refused or discarded, and the pictures already there were unchanged. The log list went from 11.1 s to 0.06 s for about
630 files (`sd_maint_list`: sizes from the folder entries instead of a `stat` per file). The owner then uploaded from a phone the same day and reported that it works.
