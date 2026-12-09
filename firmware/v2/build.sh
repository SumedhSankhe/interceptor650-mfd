#!/usr/bin/env bash
# Build the v2 nav bench image in the same pinned IDF container v1 uses. Local branch v2/wifi-nav only.
#   firmware/v2/build.sh            builds into firmware/v2/build
# Flashing is separate and never done here (no device is passed into the container).
set -euo pipefail
repo_mount=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -W 2>/dev/null || pwd)
image=${MFD_IMAGE:-mfd-idf:dev}
MSYS_NO_PATHCONV=1 docker run --rm --init --cpus="${MFD_BUILD_CPUS:-4}" --memory=6g \
  -v "$repo_mount:/repo" -w /repo/firmware/v2 "$image" \
  bash -c 'idf.py -B build -DSDKCONFIG=build/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults" build'
