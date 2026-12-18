# Firmware builds and manifests

Every `firmware/waveshare` image is built through one entry point, in one pinned container, and each build
writes a manifest (#48). The verification results are in the
[reproducible-build record](../../docs/verification/build/reproducible-builds.md).

## Build

From the repository root, in Git Bash on Windows or a shell on Linux, with Docker running:

~~~sh
firmware/build.sh --list            # the variant table, retired and local-only variants marked
firmware/build.sh dashboard         # one variant
firmware/build.sh dashboard obd     # several, in order
firmware/build.sh all               # the images that run on the bike (what CI builds)
~~~

**Retired variants (owner decision, 2026-12-02).** `rtc`, `wifi`, `ble-central`, `ble-peripheral`, `ble-dual`, `cts`, `cts-persist`, `vgate`, `vgate-cts` and `coex` are finished qualification benches whose results are in the verification records. They remain in the table and still build when named, so a record's image can be rebuilt, but `all` and CI skip them. Nothing checks that they still compile, and `build.sh` prints a note when one is named. Retiring them cut a CI firmware run from 15 builds (23–37 min in CI on 2026-12-02) to 5; since the later decision that CI builds only bike images, `all` and CI build `live` alone (`CI_IMAGES` in `build.sh`).

Every named variant is attempted; the command fails at the end if any did. Each variant builds from a clean `firmware/waveshare/builds/<variant>/` (ignored by git), with its own
`sdkconfig` there, and writes `builds/<variant>/mfd-build-manifest.json`. Flash as before, from that
directory (`write-flash "@flash_args"`, or the app alone at 0x10000 for bench images). `build.sh` never
touches a serial port: no device is passed into the container.

The first run builds the project image `interceptor650-mfd-idf:ctx-<hash>` from this directory; the tag
follows the content of `Dockerfile`, `.dockerignore` and the two requirement files, so editing them builds a
new image. That needs network access to Docker Hub (the base image, if not present), GitHub and PyPI.
Builds also download the two registry components in `dependencies.lock` (hash-checked by the ESP-IDF
component manager). Environment: `MFD_BUILD_CPUS` (container CPUs, default 4), `MFD_CCACHE_DIR` (optional
persistent compiler cache), `MFD_IMAGE` (use another local image; the manifest records it as an override, with
that image's declared base) and `MFD_SOURCE_HEAD` (a pull-request head commit; CI sets it because its `HEAD`
is GitHub's merge commit).

Builds share `firmware/waveshare/managed_components`, so do not run two `build.sh` processes on one
checkout at the same time.

## The container

[`Dockerfile`](Dockerfile):

- **Toolchain.** `FROM espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84`
  (ESP-IDF v5.5.6, GCC esp-14.2.0_20260121, CMake 3.30.2): the image earlier records cite as
  `espressif/idf:v5.5.6` or `bf72fe7a15c2`. The digest, not the tag, is the pin. Cite the full digest in new records.
- **Waveshare board source.** Fetched at image build time from
  `waveshareteam/ESP32-S3-Touch-AMOLED-1.43` at commit `39154b69667ae35597c326768c9811de727f7e3f`. The build
  checks the commit and the Git tree hash of `examples/esp-idf/07_LVGL_Test/components`
  (`1fa544094acfb1bfb78f25b993c5f98305a43db0`) and keeps only that subtree, at
  `/vendor/examples/esp-idf/07_LVGL_Test/components`. `dependencies.lock` records that path for LVGL, so it
  must stay `/vendor`. `WAVESHARE_VENDOR_HOST` and a local checkout are no longer needed.
- **Licence.** The vendor repository is Apache-2.0 at that commit (root `LICENSE`, copied to `/vendor/LICENSE`);
  the LVGL copy inside is MIT. This repository is Apache-2.0 (since 2026-12-03); the tree is still fetched, not committed, and
  the image is not published. Publishing an image or vendoring the tree is a separate owner decision.
- **Bench tools.** esptool 5.7.0, bleak 3.1.0 and pyserial 3.5 with their dependencies, every file
  hash-pinned ([`bench-requirements.txt`](bench-requirements.txt)), in `/opt/mfd-bench`
  (`$MFD_BENCH_PYTHON`). esptool 5.7.0 is published only as source, so it is built against a hash-pinned
  setuptools ([`bench-build-requirements.txt`](bench-build-requirements.txt)) without build isolation. The
  ESP-IDF Python environment, whose esptool 4.12.0 writes the app images, is not changed. The hashes are for
  CPython 3.12 on Linux x86_64. bleak in a container has no Bluetooth adapter; the BLE bench tools still run on
  the Windows host. `nvs_partition_gen` is ESP-IDF's own
  (`$IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py`, package
  `esp_idf_nvs_partition_gen` 0.1.9), pinned by the base digest.

The project image itself is not byte-reproducible (pip and file timestamps), so manifests identify it by
local image ID and by the SHA-256 of its build context; its content is fixed by the base digest, the vendor
commit and the requirement hashes. The image ID's form depends on Docker's image store (with the containerd
store, as on the Windows bench, it is a manifest digest; with the classic store, as on GitHub's runners, a
config digest), so compare image IDs only between manifests from the same host.

## Variants

`build.sh` holds the one table of variants: name, kind, CMake options and the ordered `SDKCONFIG_DEFAULTS`
layers. `firmware/build.sh --list` prints it. The options are those of the [target README](../waveshare/README.md)
and the [emulator README](../virtual/README.md), and satisfy the guards in
[`main/CMakeLists.txt`](../waveshare/main/CMakeLists.txt). Study images (`tools/draw_buffers/matrix.py`,
`firmware/virtual/psram_study.sh`) and emulator-only radio images keep their own scripts.

## Manifest

`mfd-build-manifest.json` (schema `interceptor650-mfd/firmware-build-manifest/v1`):

| Field | Content |
|---|---|
| `variant`, `kind`, `description` | the table row |
| `source.commit`, `source.dirty`, `source.version` | `git rev-parse HEAD`, whether `git status --porcelain` was non-empty on the host, and the app version derived from the release tags ([App version](#app-version)) |
| `container` | base digest, project image tag and ID, `image_source` (`firmware/docker` or `override`), context SHA-256 |
| `vendor` | repository, commit, subtree and its Git tree hash, from `/vendor/VENDOR` |
| `toolchain` | ESP-IDF version, compiler and CMake version lines, ccache use |
| `configuration` | CMake options; each `SDKCONFIG_DEFAULTS` layer with the SHA-256 of its text with CRLF folded to LF (the committed content, also on Windows checkouts); the generated `sdkconfig` SHA-256; the `dependencies.lock` SHA-256 (LF); selected reproducibility and radio options |
| `outputs` | size and SHA-256 of the app `.bin`, the `.elf`, the bootloader, the partition table, `flash_args` and, for ordinary images, `THIRD_PARTY_NOTICES.txt` (otherwise null) |
| `app_desc` | the app descriptor: version, project, compile time and date, ESP-IDF version, embedded ELF SHA-256, and `sha256_excluding_build_time` |

`sha256_excluding_build_time` is the SHA-256 of the app image with the compile time and date, the embedded ELF
SHA-256, the checksum byte and the appended image digest set to zero. Builds of the same source, configuration
and app version have the same value however far apart they ran; any other change alters it (see the version
caveat below). The full app and ELF SHA-256 still identify a specific binary, as frozen bench images are
identified today.

`python3 firmware/build_manifest.py summary <manifest>...` prints a Markdown table of manifests (CI writes it
to the job summary and uploads the manifests as the `firmware-build-manifests` artifact for 14 days; no
binaries are uploaded).

## Third-party notices

Ordinary images (`live`, `dashboard`) also get `builds/<variant>/THIRD_PARTY_NOTICES.txt`, written by
[`third_party_notices.py`](../third_party_notices.py) inside the container before the manifest (#57). It is
what a distributed image must carry besides the repository's own `LICENSE` and `NOTICE`.

- **Only linked code.** It reads the app's and the bootloader's linker maps and counts an archive member only
  if the memory map places it, then finds each member's source through `compile_commands.json`.
- **Every linked source belongs to a reviewed package.** The package table in the script assigns sources by
  path (ESP-IDF, NimBLE, TinyCrypt, FreeRTOS, Mbed TLS, LVGL, the Waveshare components, `esp_lcd_sh8601`, this
  project) and prebuilt libraries by archive name (Espressif Bluetooth controller, PHY and coexistence blobs,
  Xtensa libhal, newlib's `libc`/`libm`, the GCC runtime). LVGL bitmap fonts in the project are assigned by the
  font their `Opts: --font ...` header names (Liberation Sans Bold, Orbitron Black), whatever the file is
  called. Anything else, including a font converted from a font no package lists, fails the build, so a new
  dependency needs a reviewed entry before an ordinary image builds.
- **What it holds.** Each package's licence text and NOTICE file from the pinned tree (identical texts once),
  and, for every linked source whose leading comment names a copyright holder other than Espressif, that
  comment verbatim, with the standard text added where the comment gives only an SPDX identifier (MIT,
  BSD-2-Clause, BSD-3-Clause). Where a file offers a choice, as Mbed TLS's `Apache-2.0 OR GPL-2.0-or-later`,
  Apache-2.0 is elected.
- **Limits.** Code inlined from third-party headers is covered through its package only. The chip's mask ROM
  is not part of the image. This is a mechanical collection of the notices in the pinned tree, not legal
  advice.

CI uploads the notices with the manifests.

## Reproducibility status

Rebuilds are **not** byte-identical:

- ESP-IDF's default `CONFIG_APP_COMPILE_TIME_DATE=y` embeds the compile time and date in the app descriptor,
  which also changes the ELF hash. `CONFIG_BOOTLOADER_COMPILE_TIME_DATE=y` does the same to `bootloader.bin`,
  which the manifest hashes but does not mask.
The owner decided on 2026-12-02 to keep the timestamps: `CONFIG_APP_REPRODUCIBLE_BUILD` stays off, although
two clean builds with it were byte-identical. Compare rebuilds by `sha256_excluding_build_time`. The
[record](../../docs/verification/build/reproducible-builds.md) has the measurements.

## App version

Since 2026-12-03 (#57; owner decision: releases are pre-releases, starting at `v0.1.0`), `build.sh` sets the
app version (`PROJECT_VER`, shown in the boot log and the app descriptor) from the release tags, computed on
the host, where Git can read every kind of checkout:

| Checkout | Version |
|---|---|
| clean, at tag `v0.1.0` | `v0.1.0` |
| clean, 3 commits after it | `v0.1.0-3-g<12-hex commit>` |
| no `vX.Y.Z` tag in its history (a checkout without tags, such as CI pull-request builds, whose shallow checkout has none) | `v0.0.0-g<12-hex commit>` |
| any of these with `git status --porcelain` non-empty | the same with `-dirty` |

Only tags of the form `vX.Y.Z` count; tags with a suffix (`v0.2.0-rc1`) are ignored. A version longer than
the descriptor's 31 characters fails the build. `firmware/build.sh --version` prints the version a build
would get. The manifest records it as `source.version`, and the build fails if the image holds another one;
the emulator image keeps its `emulator-only-do-not-flash` marker.

Before this, the version came from `git describe` inside the container and read `1` wherever Git could not
read the checkout there (a Git worktree, a tree without `.git`, or a checkout owned by another user). The
version is part of `sha256_excluding_build_time`, so that hash changed once for every image with this
change; compare only builds made after it.

## Tests

~~~sh
python3 -m unittest discover -s firmware -p 'test_*.py'
~~~
