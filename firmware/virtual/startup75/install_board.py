"""Install the startup-animation experiment into a disposable copy of the live image. Run from firmware/waveshare.

Board differences from install.py (the emulator harness):
- The player runs after dashboard_start(), with the LVGL lock held, so the OBD stores exist before the radio starts.
  Its image is created last and covers the face; deleting it reveals the dashboard.
- load=1 starts the live image's real radio stack (cts_bench_start: NimBLE controller and host, phone-time
  advertising, the Vgate link and the OBD supervisor) when playback starts, instead of the synthetic load.cpp.
  load=0 keeps the live order: the radio starts after the dashboard's first refresh.
- Run settings are read from flash offset 0x700000 (outside every partition, inside the 8 MiB the factory
  bootloader header declares). Erased or invalid settings fall back to depth 2, core 1, paced, no load.
"""
import sys
from pathlib import Path
from shutil import copyfile

experiment, original = map(Path, sys.argv[1:3])
baseline = sys.argv[3] == "baseline"
# Optional fourth argument: board_perf.inc adds CPU and memory marks and 30 one-second samples.
perf = len(sys.argv) > 4 and sys.argv[4] == "perf"


def replace_once(text, needle, replacement):
    assert text.count(needle) == 1, needle
    return text.replace(needle, replacement)


for name in ["panel.c", "CMakeLists.txt"]:
    copyfile(original / "main" / name, Path("main") / name)

player = (experiment / ("baseline.inc" if baseline else "lookahead.inc")).read_text()
player = replace_once(player, "0xf00000", "0x700000")
if baseline:
    player = replace_once(player, "    entry=esp_timer_get_time();",
                          "    if(mode!=1 && mode!=3) mode=1;\n    entry=esp_timer_get_time();")
else:
    player = replace_once(player, "extern void start_init_load(void);",
                          "extern void cts_bench_start(void);\n"
                          "static void start_init_load(void) { startup_radio_started = true; cts_bench_start(); }")
    player = replace_once(player, "extern void report_init_load(void);", "static void report_init_load(void) {}")
    player = replace_once(
        player, "    assert(experiment.depth > 0 && experiment.depth <= 32 && experiment.core <= 1);",
        "    if (experiment.depth == 0 || experiment.depth > 32 || experiment.core > 1 || experiment.verify > 3 ||\n"
        "        experiment.load > 1) experiment = (Settings){2, 1, 0, 0};")
    # Pacing on the board (owner observation, 2026-12-02: the ending is rushed and the wordmark does not finish).
    # The refresh falls up to 0.46 s behind mid-sequence, and the emulator harness then plays the remaining frames
    # as fast as it can to end at 2.5 s: the wordmark's 475 ms fade played in about 165 ms and the image was removed
    # with the last frame. Here a late frame moves the rest of the schedule back instead (no catch-up), and the
    # final frame is held for 0.5 s in total (the sequence's own 0.15 s plus HOLD_EXTRA_US).
    player = replace_once(player, "static int64_t entry, epoch, end, handoff_start;",
                          "static int64_t entry, epoch, end, handoff_start, slip;\nenum { HOLD_EXTRA_US = 350000 };")
    player = replace_once(player, "    misses = empty = late_supply",
                          "    slip = 0;\n    misses = empty = late_supply")
    player = replace_once(player, "        int64_t release = epoch + (int64_t)i * 1000000 / RATE;",
                          "        int64_t release = epoch + slip + (int64_t)i * 1000000 / RATE;")
    player = replace_once(
        player, "        completed[i] = esp_timer_get_time() - epoch;",
        "        completed[i] = esp_timer_get_time() - epoch;\n"
        "        if (!experiment.verify && epoch + completed[i] > release + 1000000 / RATE)\n"
        "            slip += epoch + completed[i] - (release + 1000000 / RATE);")
    player = replace_once(player, "    if (!experiment.verify) wait_until(epoch + 2500000);",
                          "    if (!experiment.verify) wait_until(epoch + slip + 2500000 + HOLD_EXTRA_US);")
    player = replace_once(player, '    printf("BENCH_DONE\\n"); fflush(stdout);',
                          '    printf("SLIP us=%lld hold_extra_us=%d\\n", slip, (int)HOLD_EXTRA_US);\n'
                          '    printf("BENCH_DONE\\n"); fflush(stdout);')
Path("main/startup.inc").write_text(player)

p = Path("main/panel.c")
s = p.read_text()
s = replace_once(s, "void app_main(void)",
                 'static bool startup_radio_started;\n#include "startup.inc"\nvoid app_main(void)')
repeat = "" if baseline else "        if (experiment.verify == 3) { boot_test(); boot_test(); }\n"
if perf:
    # CPU and memory marks around the player; a first settings byte of 0 is the control, which plays nothing.
    copyfile(experiment / "board_perf.inc", "main/startup_perf.inc")
    s = replace_once(s, '#include "startup.inc"', '#include "startup_perf.inc"\n#include "startup.inc"')
    hook = ('        perf_mark("pre");\n        const bool control = perf_skip();\n'
            "        if (!control) {\n        boot_test();\n" + repeat + "        }\n"
            '        perf_mark("post");\n        finish_refresh();\n        perf_mark("dash");\n'
            '        if (control) printf("BENCH_DONE\\n"); else bench_report();\n        perf_report_and_run();')
else:
    hook = "        boot_test();\n" + repeat + "        finish_refresh(); bench_report();"
s = replace_once(s, "        dashboard_ready = true;", "        dashboard_ready = true;\n" + hook)
# panel.c itself starts from a black screen and switches the panel on after the first frame (#75).
s = replace_once(s, "#ifdef MFD_CTS_BENCH\n    cts_bench_start();",
                 "#ifdef MFD_CTS_BENCH\n    if (!startup_radio_started) cts_bench_start();")
p.write_text(s)
with Path("main/CMakeLists.txt").open("a") as f:
    f.write('\ntarget_add_binary_data(${COMPONENT_LIB} "approved.bin" BINARY)\n')
