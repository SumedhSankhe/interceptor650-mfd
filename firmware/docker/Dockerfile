# Firmware build image for firmware/waveshare (#48). Build it through firmware/build.sh, which tags it
# by the content of this directory; see firmware/docker/README.md.
#
# The toolchain comes from the upstream ESP-IDF v5.5.6 image, pinned by content, never by tag.
FROM espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84

# Waveshare ESP32-S3-Touch-AMOLED-1.43 board source (Apache-2.0 at this commit; LVGL inside is MIT).
# It is fetched at image build time and never copied into this repository. Only the component
# subtree the project uses is kept, at the fixed /vendor path that dependencies.lock records. The
# content anchors are Git object hashes: the commit and the Git tree hash of that subtree.
ARG WAVESHARE_REPO=https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.43.git
ARG WAVESHARE_COMMIT=39154b69667ae35597c326768c9811de727f7e3f
ARG WAVESHARE_SUBTREE=examples/esp-idf/07_LVGL_Test/components
ARG WAVESHARE_SUBTREE_GIT_TREE=1fa544094acfb1bfb78f25b993c5f98305a43db0

RUN set -eu; \
    work=$(mktemp -d); \
    git -C "$work" init -q; \
    git -C "$work" remote add origin "$WAVESHARE_REPO"; \
    for attempt in 1 2 3; do \
        git -C "$work" -c protocol.version=2 fetch -q --depth 1 origin "$WAVESHARE_COMMIT" && break; \
        [ "$attempt" -lt 3 ] && sleep 10; \
    done; \
    git -C "$work" -c advice.detachedHead=false checkout -q FETCH_HEAD; \
    test "$(git -C "$work" rev-parse HEAD)" = "$WAVESHARE_COMMIT"; \
    test "$(git -C "$work" rev-parse "HEAD:$WAVESHARE_SUBTREE")" = "$WAVESHARE_SUBTREE_GIT_TREE"; \
    mkdir -p "/vendor/$(dirname "$WAVESHARE_SUBTREE")"; \
    cp -a "$work/$WAVESHARE_SUBTREE" "/vendor/$WAVESHARE_SUBTREE"; \
    cp "$work/LICENSE" /vendor/LICENSE; \
    printf '%s\n' "repository=$WAVESHARE_REPO" "commit=$WAVESHARE_COMMIT" \
        "subtree=$WAVESHARE_SUBTREE" "subtree_git_tree=$WAVESHARE_SUBTREE_GIT_TREE" > /vendor/VENDOR; \
    rm -rf "$work"; \
    chmod -R a-w /vendor

# Bench tools (esptool 5.7.0, bleak 3.1.0, pyserial 3.5 and their dependencies), hash-pinned, in their
# own virtual environment. The ESP-IDF Python environment, whose esptool 4.12.0 writes the app images,
# is left untouched. nvs_partition_gen comes from ESP-IDF itself:
# $IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py.
COPY bench-build-requirements.txt bench-requirements.txt /opt/mfd-bench/
RUN set -eu; \
    /usr/bin/python3 -m venv /opt/mfd-bench; \
    pip="/opt/mfd-bench/bin/python -m pip install --no-cache-dir --disable-pip-version-check --require-hashes --no-deps"; \
    $pip --only-binary=:all: -r /opt/mfd-bench/bench-build-requirements.txt; \
    $pip --no-build-isolation -r /opt/mfd-bench/bench-requirements.txt; \
    /opt/mfd-bench/bin/python -m pip check; \
    /opt/mfd-bench/bin/python -m esptool version

ENV WAVESHARE_VENDOR=/vendor \
    MFD_BENCH_PYTHON=/opt/mfd-bench/bin/python

LABEL org.opencontainers.image.title="interceptor650-mfd firmware build" \
      org.opencontainers.image.base.name="docker.io/espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84" \
      io.interceptor650-mfd.waveshare.commit="39154b69667ae35597c326768c9811de727f7e3f"
