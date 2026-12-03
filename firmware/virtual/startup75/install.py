"""Install hooks in a disposable project copy only. Run from firmware/waveshare."""
import sys
from pathlib import Path
from shutil import copyfile

experiment, original = map(Path, sys.argv[1:3])
baseline = sys.argv[3] == "baseline"
for name in ["panel.c", "CMakeLists.txt"]:
    copyfile(original/"main"/name, Path("main")/name)
copyfile(experiment/("baseline.inc" if baseline else "lookahead.inc"), "main/startup.inc")
copyfile(experiment/"load.cpp","main/startup_load.cpp")
p = Path("main/panel.c")
s = p.read_text()
for needle, replace in [
    ("void app_main(void)", '#include "startup.inc"\nvoid app_main(void)'),
    ("        dashboard_start();", "        boot_test();\n        dashboard_start();"),
    ("        dashboard_ready = true;", "        dashboard_ready = true;\n        finish_refresh(); bench_report();"),
]:
    assert s.count(needle) == 1
    s = s.replace(needle, replace)
if not baseline:
    s = s.replace("        boot_test();", "        boot_test();\n        if(experiment.verify == 3) { boot_test(); boot_test(); }")
p.write_text(s)
with Path("main/CMakeLists.txt").open("a") as f:
    f.write('\ntarget_add_binary_data(${COMPONENT_LIB} "approved.bin" BINARY)\n')
    if not baseline:
        f.write('target_sources(${COMPONENT_LIB} PRIVATE startup_load.cpp)\n')
