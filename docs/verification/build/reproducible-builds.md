# Reproducible firmware builds (#48)

Recorded 2026-12-02 UTC for issue #48 (Epic H, #57), PR #61. Build verification only: nothing was flashed, and
no board, serial port or radio was used. How to build and what a manifest holds are in
[firmware builds and manifests](../../../firmware/docker/README.md).

## What changed

- `firmware/docker/Dockerfile` builds `FROM espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84`.
  It fetches the Waveshare tree at commit `39154b69667ae35597c326768c9811de727f7e3f`, checks the commit and the
  subtree's Git tree hash (`1fa544094acfb1bfb78f25b993c5f98305a43db0`), and keeps only
  `examples/esp-idf/07_LVGL_Test/components` at `/vendor`. It also installs the bench tools, hash-pinned, in
  their own virtual environment.
- `firmware/build.sh <variant>|all` holds one table of 14 variants and builds each from a clean directory in that
  image. Each build writes `mfd-build-manifest.json`. CI (`embedded.yml`) now runs `firmware/build.sh all`.
- `firmware/virtual/idf.sh` and the emulator runner scripts use the digest instead of the `v5.5.6` tag.
- No firmware source, sdkconfig layer, CMake option or partition table changed.

## Vendor licence

The Waveshare repository has a root Apache-2.0 `LICENSE` at the pinned commit. The LVGL copy inside carries
MIT. `read_lcd_id_bsp` and `touch_bsp` have no file headers and fall under the root licence. The tree is
fetched at image build time and is not committed. This repository has no licence, and the issue made
redistribution a question. The licence text is copied into the image as `/vendor/LICENSE`. The image is not
published. Publishing an image, or vendoring the tree, remains an owner decision. This is a reading of the
licence files, not legal advice.

## Environment

| Item | Local | CI |
|---|---|---|
| Host | Windows 11 bench PC, Git Bash, Docker Desktop 29.1.3 (containerd image store) | GitHub `ubuntu-24.04`, Docker 28.0.4, buildx 0.39.1, 85 GB free on `/` |
| Checkout | Git worktree, `core.autocrlf=true` (CRLF sources) | `actions/checkout`, LF sources |
| Container | `interceptor650-mfd-idf:ctx-6d76797a0995cc4d` (image ID `sha256:623e8364…`) | `ctx-8ca6cec884301fb2` (same content; the tag differs, see Findings) |
| Toolchain (both) | ESP-IDF v5.5.6, `xtensa-esp-elf-gcc (crosstool-NG esp-14.2.0_20260121) 14.2.0`, CMake 3.30.2 | same |

## Commands

~~~sh
python3 -m unittest discover -s firmware -p 'test_*.py'      # 9 tests, OK
MFD_BUILD_CPUS=12 firmware/build.sh all                      # run A, then again as run B
python3 firmware/build_manifest.py summary firmware/waveshare/builds/*/mfd-build-manifest.json
~~~

The baseline is main's documented flow at `03eb2bd`, run on a `git archive` copy:
`docker run … -v <vendor>:/vendor:ro -e WAVESHARE_VENDOR=/vendor espressif/idf@sha256:bf72fe7a… idf.py -B build-<v>
-DSDKCONFIG=build-<v>/sdkconfig <options> "-DSDKCONFIG_DEFAULTS=<layers>" build`. It used a separate
`git fetch --depth 1` of the vendor commit. It built the dashboard and vgate-cts variants.

## Results

| Check | Result |
|---|---|
| `build.sh all`: every variant builds and writes a manifest | **PASS.** Local run 1 at `4999f86` took 23 min 46 s. Runs A and B at `d25aaea` took 24 min 26 s and 24 min 6 s, with 14/14 each and `dirty: false`. CI run 46844761194 (merge commit `bb61961` of PR head `d25aaea`) passed: 14/14 in 22 min 59 s, the lock unchanged and the tree clean. |
| Two clean rebuilds of one commit (A vs B) | **Same configuration, different bytes.** The generated `sdkconfig` and app size are equal for every variant, and `sha256_excluding_build_time` is equal for every variant. The full app and ELF SHA-256 differ for every variant (compile time). |
| Across commits (run 1 at `4999f86` vs A/B at `d25aaea`; no firmware input changed) | `sha256_excluding_build_time` is equal for all 14. |
| Windows/CRLF local vs Linux/LF CI | `sha256_excluding_build_time`, `sdkconfig` SHA-256 and app size are equal for all 14. Line endings in the sources do not reach the images. |
| `build.sh` vs main's `idf.py` flow (dashboard, vgate-cts) | **Unchanged.** The `sdkconfig` and partition table are byte-identical. The app images differ only in the compile time, the embedded ELF SHA-256, the checksum and the appended digest (byte ranges checked with `cmp -l` for the dashboard). The masked hashes are equal. The bootloader differs only by its own compile time. A different build directory, the vendor tree from the image instead of a host checkout, and the new entry point change nothing else. |
| `dependencies.lock` | Never rewritten. `build.sh` checks it around every build, and CI runs `git diff --exit-code`. |
| Bench tools in the image | esptool 5.7.0, bleak 3.1.0 and pyserial 3.5 were installed with `--require-hashes`; `pip check` passed; `esptool version` printed v5.7.0. The ESP-IDF environment kept esptool 4.12.0 and `esp_idf_nvs_partition_gen` 0.1.9. The tools were not run against a device. |
| actionlint 1.7.7 (`rhysd/actionlint@sha256:887a259a…`) | `embedded.yml` and `host.yml` are clean. `pages.yml` has one existing SC2034 warning, which this change does not touch. |

### Build verification matrix (local run B, commit `d25aaea`)

The full app and ELF hashes identify these particular binaries only. `App excl. build time` is the value a rebuild
reproduces. The version is `1` in every board image because Git cannot read a worktree checkout inside the
container (see Findings). The QEMU image sets its own version string.

| Variant | Kind | App bytes | ELF bytes | App SHA-256 (run B) | App excl. build time (A = B = run 1 = CI) |
|---|---|---:|---:|---|---|
| dashboard | ordinary | 1,119,904 | 14,388,692 | `a814a8732b16…1bf815` | `4b2dda3d2dde0ac12d3cd65e6441d4b03c9b8f00cb44269a2dc503272fcbbcf9` |
| endurance | bench | 1,123,888 | 14,433,240 | `a017bafd3f0a…599821` | `e89f2f7e596e5671e7f8b0de247be818be6204ea95c5b6a98cebb0ad393ad587` |
| endurance-58 | bench | 1,123,824 | 14,433,144 | `9a98456431d6…46d0d7` | `52a9f1e1fea18366d6fdf12c175bb611f0b87998d3b420e84d4ad3c0c9c0afe8` |
| rtc | bench | 1,126,352 | 14,444,196 | `92b8945e6540…c6ebe2` | `302b863b695501dd7a8f8d0c27cae78efe2ca8269501cfb15975127d7f2fdfb6` |
| wifi | bench | 1,671,584 | 19,532,928 | `38df03eda2b5…875178` | `1e2dec1f7e33efb366f5b8a7a50477d8a4631fdeacfeaadcd0556070925c154a` |
| ble-central | bench | 1,435,392 | 17,525,768 | `8a5ed13967c3…642adb` | `200125b23cdd0bc4be1782bfe22c327dd7c6a8081e6a0b077596e73490ecd42a` |
| ble-peripheral | bench | 1,411,760 | 17,236,836 | `9dfba039602c…d85e18` | `7015fb33bcbe9f95b7c116eb44ecaca6dac9cf15dcfc9096b4c072dc3d186623` |
| ble-dual | bench | 1,458,640 | 17,743,384 | `a8f945b1a275…3a6590` | `647b6c698befcdc077389a0826a0deb59f0726a87de319dd86e6e598b3a9c462` |
| cts | bench | 1,433,536 | 17,584,832 | `ac3c71d3379a…87b333` | `ce7e77a8354abf86f7bf21b4e6cf6fae02fd9bba3201dd643fbb71eb4e1f3494` |
| cts-persist | bench | 1,451,120 | 17,679,900 | `72abd8e27f4a…77b4a5` | `e167f280e53a83ec6f65207bb3d04a0bae6edc88393c66156c85bac8983acaaf` |
| vgate | bench | 1,183,440 | 12,331,112 | `ee6e7a651beb…2de23e` | `debd23f9ac45653eba429fd6a45dc6fd06e950d124a2c976308133486796d978` |
| vgate-cts | bench | 1,227,920 | 12,684,196 | `53e2dc510277…06113f` | `e70a82bf1e47e092df2b76b53861d93e65efc3f51bd463d8964773d50d6e1fe6` |
| coex | diagnostic | 1,868,656 | 21,378,560 | `024c477023fe…09fd4d` | `bc50f339c2550d11616a133321f64958ed24c1138c1cf751215067292d5bbabb` |
| qemu-endurance | emulator | 1,086,768 | 14,087,468 | `dad83ffd6673…5cc389` | `c40a09d787acb4c403065686eecd63846ca0ed3a0f1b0e28ca20d721f41723ec` |

The full manifests are in [`evidence/2026-12-02-reproducible-builds/`](../../evidence/2026-12-02-reproducible-builds):
local runs A and B, and the CI run's artifact. They hold full hashes, sizes, layer hashes and configuration.

### Byte-identical rebuilds (investigation only, not enabled)

This was run on a scratch copy outside the repository. An extra layer setting `CONFIG_APP_REPRODUCIBLE_BUILD=y` was
added to the dashboard build. Two clean builds were made in differently named directories, 61 s apart.

| Output | Build 1 | Build 2 |
|---|---|---|
| App | `b99184c2ab23526bf6055689ddb8cc7ff4d08b367901b1ba7675f1b8f26fa0bd` | identical |
| ELF | `9a252ae173876ff71936bb97c5756b6dd63e73bf102118c7496b7836b60fcded` | identical |
| Bootloader | `865de20d1af0eac7f0f9ad76c68f17de303fb109b3fbc2edbf627a4ea0660cfd` | identical |

The app was 1,119,808 B, against 1,119,904 B without the option, so it changes the image. The compile time and
date fields are empty. The two builds ran on one host with one checkout layout. Cross-host byte identity with the
option is untested.

**Owner decision, 2026-12-02: keep the timestamps.** The compile time and date stay embedded, and
`CONFIG_APP_REPRODUCIBLE_BUILD` stays off. Rebuilds are compared by `app_desc.sha256_excluding_build_time`.
Fixing `PROJECT_VER` was not decided.

## Findings

- **Rebuilds are not byte-identical today, and the masked hash is the reproducible identity.**
  `CONFIG_APP_COMPILE_TIME_DATE=y` and `CONFIG_BOOTLOADER_COMPILE_TIME_DATE=y` (ESP-IDF defaults) embed the build
  time. Everything else in the app image reproduced across rebuilds, commits without firmware changes, hosts,
  line endings and build directories.
- **The app version depends on the checkout.** `git describe` runs inside the container. It returned nothing in
  the local worktree, whose `.git` file points at a host path, nor on CI, where the checkout belongs to another
  user, so every board image here reads `1`. A normal clone on a host whose files the container's root may read
  would embed a describe string instead, which changes the masked hash. This predates #48. Fixing `PROJECT_VER`
  changes images, so it is an owner decision, still open.
- **The image context hash differed between hosts** (`ctx-6d76…` local, `ctx-8ca6…` CI) for the same committed
  files. Git Bash's `sha256sum` prints `*name`, which entered the hash. Fixed after these runs: the tag now hashes
  file names and content hashes only. The same computation gives
  `a6b159735be447f372487180054f8809893f64f81d8bf9c5ef5906704dfe19d2` from the Git blobs, Git Bash and Linux.
  Image content was unaffected.
- **Frozen bench images cannot be re-verified.** Earlier records cite ELF and app SHA-256s of private binaries
  that are not in the repository. None of them embeds a reproducible identity. The vgate-cts image built here has
  the same app size (1,227,920 B) as the frozen image (`7dc0c454…`, commit `26c5522`), but its hash cannot be
  compared. Historical records are unchanged.

## Independent review

An independent review of the diff (2026-12-02) found:
- one blocking item: this record was missing;
- four should-fix items: an `MFD_IMAGE` override recorded a false base digest and an empty vendor; Ctrl-C did not
  stop a containerized build; the docs omitted the bootloader time and the version caveat; and the CI check step
  printed nothing on failure and did not record the PR head;
- five nits.

All were addressed in commit `d25aaea`, except as noted. `--init` was added, the vendor record became required,
`MFD_SOURCE_HEAD` was added, and the Dockerfile's no-op `git diff` check was removed. macOS's bash 3 remains
unsupported, and a SHA-256 of the vendor subtree was judged optional. The review verified:
- the variant table against every README and CMake guard;
- the `esp_app_desc_t` offsets against the v5.5.6 headers, and the masking on a real image;
- that no build-directory path enters the `.bin`;
- the hash-only install path for the bench tools.

## Not verified

- Flashing or running any of these images, and physical behaviour: no hardware was used.
- Byte-identical rebuilds with `CONFIG_APP_REPRODUCIBLE_BUILD` across hosts.
- `build.sh` on Linux desktops other than GitHub's runner, and on macOS (bash 3, no `sha256sum`).
- The BLE and serial bench tools inside the container. bleak there has no Bluetooth adapter, and the bench still
  runs them on Windows.
