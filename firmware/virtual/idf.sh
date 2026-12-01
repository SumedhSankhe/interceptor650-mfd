#!/usr/bin/env bash
# Run idf.py inside the pinned espressif/idf:v5.5.6 image with bounded resources.
# Usage: firmware/virtual/idf.sh <project-dir-relative-to-repo> <idf.py args...>
# Environment: WAVESHARE_VENDOR_HOST = host path of the pinned Waveshare checkout
#              (39154b69667ae35597c326768c9811de727f7e3f), mounted read-only at /vendor.
#              MFD_VIRTUAL_CPUS (default 4) caps container CPUs so concurrent bench work
#              on the host is not starved. No devices are passed into the container.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
project=$1; shift
cpus=${MFD_VIRTUAL_CPUS:-4}
# MFD_CCACHE_DIR (optional): host directory for a persistent compiler cache shared by builds.
cache_args=()
if [[ -n "${MFD_CCACHE_DIR:-}" ]]; then
  cache_args=(-v "${MFD_CCACHE_DIR}:/ccache" -e CCACHE_DIR=/ccache -e CCACHE_BASEDIR=/repo -e CCACHE_NOHASHDIR=1)
fi
vendor_args=()
if [[ -n "${WAVESHARE_VENDOR_HOST:-}" ]]; then
  vendor_args=(-v "${WAVESHARE_VENDOR_HOST}:/vendor:ro" -e WAVESHARE_VENDOR=/vendor)
fi
MSYS_NO_PATHCONV=1 exec docker run --rm --cpus="$cpus" --memory=6g \
  -v "$repo:/repo" ${vendor_args[@]+"${vendor_args[@]}"} ${cache_args[@]+"${cache_args[@]}"} -w "/repo/$project" \
  espressif/idf:v5.5.6 nice -n 10 idf.py "$@"
