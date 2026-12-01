# esp-emu ELF association experiments (Phase 2)

Recorded 2026-11-30 (Pacific time; 2026-12-01 UTC). Every run used esp-emu 1.3.0 in
`espressif/idf:v5.5.6` with `--network=none`, 2 CPUs (4 for `cpu4`), 3 GiB and no host devices. Each
directory holds `console.txt` (emulator and firmware output) and `peer.txt` (esp-emu's `bumble_test.py`
v1.3.0 central against Bumble 0.0.236). `runner.sh` is the scratch runner. `builds.txt` lists each image's
PSRAM options and ELF SHA-256 prefix.

All images are the `firmware/virtual/qemu_probe` BLE variant (`-DPROBE_RADIO=ble`), built from the same
sources. They differ only in the two options below, which were edited in the build directory's `sdkconfig`.

| Run | `SPIRAM_FETCH_INSTRUCTIONS` | `SPIRAM_RODATA` | Other difference | ELF associated | Interception | Bumble session |
|---|---|---|---|---|---|---|
| mount1 | y | y | — | no | no | FAIL (no device found) |
| tmp1 | y | y | ELF copied to container `/tmp` | no | no | not reached in 45 s |
| batch1k | y | y | `--batch-size 1000` | no | no | not reached in 40 s |
| cpu4 | y | y | 4 CPUs | no | no | not reached in 40 s |
| xip2, xip3 | y | y | — | no | no | FAIL (no device found) |
| norodata1, norodata2 | y | n | — | no | no | FAIL (no device found) |
| noxip1, noxip2, noxip3 | n | n | — | yes | 7 functions | PASS |
| nofetch1, nofetch2 | n | y | — | yes | 7 functions | PASS |
| skipbl1 | y | y | `--skip-bootloader` | — | — | INVALID: the peer was not listening yet (HCI connection refused); the runner was fixed afterwards |

"Bumble session PASS" means the probe logged advertising, host sync, connection, a GATT read and the
peer session, and the peer logged discovery, write, subscribe and disconnect.

Conclusion: in this image family the result follows `CONFIG_SPIRAM_FETCH_INSTRUCTIONS` alone. It held
for all 8 valid runs with the option on (none associated) and all 5 with it off (all associated). Copying the ELF off the Windows bind
mount, the batch size and the CPU count made no difference. The esp-emu help text says association
happens "at app start" by matching the descriptor's ELF SHA-256. No mismatch warning appears in any
failing log, so the comparison either never ran or returned silently.

Other images with the option on did associate: the unmodified dashboard of PR #36 and 7 of 11 draw-buffer
study images of PR #40. Images with the same instruction-segment size always gave the same result, so
the outcome looks deterministic per image rather than random. The mechanism inside esp-emu (closed
source) was not established. Treat it as an emulator defect that this option triggers.
