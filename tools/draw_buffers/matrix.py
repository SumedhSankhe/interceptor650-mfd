"""Image matrix for the draw-buffer physical qualification (docs/verification/display/draw-buffers.md).

One definition of every image's build options, shared by the build step (run inside the pinned
espressif/idf:v5.5.6 container from firmware/waveshare) and the host bench driver.

    python ../../tools/draw_buffers/matrix.py build NAME [NAME ...]   # inside the container
    python tools/draw_buffers/matrix.py list
"""
import subprocess
import sys

# Draw-buffer configurations: options, comparison baseline and expected internal recovery (bytes)
# from the study's candidates table (docs/research/psram-display-buffers.md).
CONFIGS = {
    "A58x2": (["-DMFD_REDUCED_DRAW_BUFFERS=ON", "-DMFD_DOUBLE_DRAW_BUFFER=ON"], None, 0),
    "B116x2": ([], None, 0),
    "F58x1": (["-DMFD_REDUCED_DRAW_BUFFERS=ON", "-DMFD_SINGLE_DRAW_BUFFER=ON"], "A58x2", 54_276),
    "F116x1": (["-DMFD_SINGLE_DRAW_BUFFER=ON"], "B116x2", 108_548),
    "C58x2d": (["-DMFD_REDUCED_DRAW_BUFFERS=ON", "-DMFD_DOUBLE_DRAW_BUFFER=ON", "-DMFD_DRAW_BUFFERS=psram", "-DMFD_PSRAM_TX=direct"], "A58x2", 108_552),
    "FP58x1d": (["-DMFD_REDUCED_DRAW_BUFFERS=ON", "-DMFD_SINGLE_DRAW_BUFFER=ON", "-DMFD_DRAW_BUFFERS=psram",
                 "-DMFD_PSRAM_TX=direct"], "A58x2", 108_552),
    "D116x2d": (["-DMFD_DRAW_BUFFERS=psram", "-DMFD_PSRAM_TX=direct"], "B116x2", 217_096),
    "FP116x1d": (["-DMFD_SINGLE_DRAW_BUFFER=ON", "-DMFD_DRAW_BUFFERS=psram", "-DMFD_PSRAM_TX=direct"], "B116x2", 217_096),
    # Fallback, built and run only if a direct candidate fails (Phase 4).
    "E58x2b": (["-DMFD_REDUCED_DRAW_BUFFERS=ON", "-DMFD_DOUBLE_DRAW_BUFFER=ON", "-DMFD_DRAW_BUFFERS=psram", "-DMFD_PSRAM_TX=bounce"], "A58x2", 98_308),
    "E116x2b": (["-DMFD_DRAW_BUFFERS=psram", "-DMFD_PSRAM_TX=bounce"], "B116x2", 189_956),
}

# Run kinds. O: ordinary dashboard (baselines only). T: timing, with the partial-update workload.
# X: instrumentation, with the flush trace (which includes the workload) and NVS writes.
KINDS = {
    "O": (["-DMFD_RESOURCE_MONITOR=ON"], ["sdkconfig.resource-monitor.defaults"]),
    "T": (["-DMFD_PARTIAL_STRESS=ON", "-DMFD_RESOURCE_MONITOR=ON"], ["sdkconfig.resource-monitor.defaults"]),
    "X": (["-DMFD_FLUSH_TRACE=ON", "-DMFD_RESOURCE_MONITOR=ON", "-DMFD_NVS_STRESS=ON"],
          ["sdkconfig.flush-trace.defaults", "sdkconfig.resource-monitor.defaults"]),
    # K: CPU monitor calibration (timing image plus a known 50 % load on core 1), A58x2 only.
    "K": (["-DMFD_PARTIAL_STRESS=ON", "-DMFD_RESOURCE_MONITOR=ON", "-DMFD_CPU_CALIBRATE=ON"],
          ["sdkconfig.resource-monitor.defaults"]),
}

# Radio images (Phase 5): the existing bench images unchanged except for the 58-row buffer options.
RADIO = {
    "dual": (["-DMFD_BLE_BENCH=dual"], ["sdkconfig.ble.defaults", "sdkconfig.ble-dual.defaults"]),
    "central": (["-DMFD_BLE_BENCH=central"], ["sdkconfig.ble.defaults", "sdkconfig.ble-central.defaults"]),
    "peripheral": (["-DMFD_BLE_BENCH=peripheral"], ["sdkconfig.ble.defaults", "sdkconfig.ble-peripheral.defaults"]),
    "wifi": (["-DMFD_WIFI_BENCH=ON"], ["sdkconfig.wifi.defaults"]),
}
RADIO_CONFIGS = ("A58x2", "F58x1", "C58x2d", "FP58x1d", "E58x2b")


def image(name):
    """NAME is CONFIG-KIND (for example F58x1-T) or RADIO-CONFIG (for example dual-F58x1)."""
    left, right = name.split("-", 1)
    if left in RADIO:
        if right not in RADIO_CONFIGS:
            raise KeyError(name)
        options, defaults = RADIO[left]
        buffers = CONFIGS[right][0]
        if left == "wifi":
            # The Wi-Fi diagnostic forces 58 rows in panel.c and rejects nothing else.
            buffers = [o for o in buffers if o != "-DMFD_REDUCED_DRAW_BUFFERS=ON"]
        return ["-DMFD_ENDURANCE=ON", *buffers, *options], ["sdkconfig.defaults", *defaults]
    options, defaults = KINDS[right]
    return ["-DMFD_ENDURANCE=ON", *CONFIGS[left][0], *options], ["sdkconfig.defaults", *defaults]


def build(name):
    options, defaults = image(name)
    directory = "build-dbq/" + name
    command = ["idf.py", "-B", directory, "-DSDKCONFIG=%s/sdkconfig" % directory, *options,
               "-DSDKCONFIG_DEFAULTS=%s" % ";".join(defaults), "build"]
    print("#", " ".join(command), flush=True)
    return subprocess.call(command)


if __name__ == "__main__":
    if sys.argv[1:2] == ["list"]:
        for config in CONFIGS:
            for kind in ("O", "T", "X") if CONFIGS[config][1] is None else ("T", "X"):
                print("%s-%s" % (config, kind), " ".join(image("%s-%s" % (config, kind))[0]))
        for radio in RADIO:
            for config in RADIO_CONFIGS:
                print("%s-%s" % (radio, config), " ".join(image("%s-%s" % (radio, config))[0]))
    elif sys.argv[1:2] == ["build"]:
        failed = [n for n in sys.argv[2:] if build(n) != 0]
        print("failed:", " ".join(failed) or "none")
        sys.exit(1 if failed else 0)
    else:
        sys.exit(__doc__)
