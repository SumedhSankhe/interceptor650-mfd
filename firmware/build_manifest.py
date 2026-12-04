#!/usr/bin/env python3
"""Write the build manifest for one firmware/waveshare variant (#48).

firmware/build.sh runs this inside the build container after `idf.py build`. The manifest records
what went into the image and what came out, so a verification record can cite it instead of
copying options by hand. Standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

SCHEMA = "interceptor650-mfd/firmware-build-manifest/v1"
PROJECT_NAME = "interceptor650_mfd"

# ESP-IDF application image layout (esp_app_format.h, ESP-IDF v5.5): a 24-byte image header,
# an 8-byte segment header, then esp_app_desc_t at the start of the first (DROM) segment.
IMAGE_HEADER_LEN = 24
SEGMENT_HEADER_LEN = 8
APP_DESC_OFFSET = IMAGE_HEADER_LEN + SEGMENT_HEADER_LEN
APP_DESC_MAGIC = 0xABCD5432
IMAGE_MAGIC = 0xE9
HASH_APPENDED_OFFSET = 23  # esp_image_header_t.hash_appended
# Offsets inside esp_app_desc_t.
DESC_VERSION = (16, 32)
DESC_PROJECT = (48, 32)
DESC_TIME = (80, 16)
DESC_DATE = (96, 16)
DESC_IDF_VER = (112, 32)
DESC_ELF_SHA256 = (144, 32)


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def sha256_text_lf(path: Path) -> str:
    """SHA-256 of a text file with CRLF folded to LF: the repository content on any host.

    Windows checkouts with core.autocrlf=true hold CRLF copies of the same committed files.
    """
    return hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


def _cstr(data: bytes) -> str:
    return data.split(b"\0", 1)[0].decode("ascii", errors="replace")


def parse_app_image(data: bytes) -> dict:
    """Decode esp_app_desc_t from an application image and hash it without build-time fields.

    `sha256_excluding_build_time` hashes the image with the compile time and date, the embedded
    ELF SHA-256 (which changes with them), the image checksum byte and the appended SHA-256
    digest set to zero. Two builds of the same source that differ only in when they were compiled
    have the same value; any other difference changes it.
    """
    if len(data) < APP_DESC_OFFSET + 256 or data[0] != IMAGE_MAGIC:
        raise ValueError("not an ESP-IDF application image")
    (magic,) = struct.unpack_from("<I", data, APP_DESC_OFFSET)
    if magic != APP_DESC_MAGIC:
        raise ValueError("esp_app_desc_t magic not found")

    def field(spec: tuple[int, int]) -> bytes:
        start = APP_DESC_OFFSET + spec[0]
        return data[start:start + spec[1]]

    hash_appended = data[HASH_APPENDED_OFFSET] == 1
    masked = bytearray(data)
    for spec in (DESC_TIME, DESC_DATE, DESC_ELF_SHA256):
        start = APP_DESC_OFFSET + spec[0]
        masked[start:start + spec[1]] = bytes(spec[1])
    tail = 32 if hash_appended else 0
    if len(masked) < tail + 1:
        raise ValueError("image too short")
    if tail:
        masked[-tail:] = bytes(tail)
    masked[-tail - 1] = 0  # checksum byte: last byte before the appended digest
    return {
        "version": _cstr(field(DESC_VERSION)),
        "project_name": _cstr(field(DESC_PROJECT)),
        "compile_time": _cstr(field(DESC_TIME)),
        "compile_date": _cstr(field(DESC_DATE)),
        "idf_version": _cstr(field(DESC_IDF_VER)),
        "elf_sha256_embedded": field(DESC_ELF_SHA256).hex(),
        "hash_appended": hash_appended,
        "sha256_excluding_build_time": hashlib.sha256(bytes(masked)).hexdigest(),
    }


def read_sdkconfig(path: Path, names: list[str]) -> dict:
    values = {name: None for name in names}
    pattern = re.compile(r"^(CONFIG_[A-Z0-9_]+)=(.*)$")
    not_set = re.compile(r"^# (CONFIG_[A-Z0-9_]+) is not set$")
    for line in path.read_text(encoding="utf-8").splitlines():
        match = pattern.match(line)
        if match and match.group(1) in values:
            values[match.group(1)] = match.group(2).strip('"')
            continue
        match = not_set.match(line)
        if match and match.group(1) in values:
            values[match.group(1)] = "n"
    return values


def command_output(args: list[str]) -> str | None:
    try:
        result = subprocess.run(args, check=True, capture_output=True, text=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    lines = (result.stdout or result.stderr).strip().splitlines()
    return lines[0] if lines else None


def output_entry(path: Path, root: Path) -> dict | None:
    if not path.is_file():
        return None
    return {"path": path.relative_to(root).as_posix(), "size": path.stat().st_size,
            "sha256": sha256_file(path)}


def read_vendor(path: Path) -> dict:
    """The vendor record the Dockerfile writes; a missing or incomplete one is an error."""
    if not path.is_file():
        raise FileNotFoundError(f"{path} is missing: not a firmware/docker image")
    vendor = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        key, _, value = line.partition("=")
        if key:
            vendor[key] = value
    missing = {"repository", "commit", "subtree", "subtree_git_tree"} - vendor.keys()
    if missing:
        raise ValueError(f"{path} lacks {sorted(missing)}")
    return vendor


def check_version(expected: str | None, actual: str, kind: str) -> None:
    """The image must hold the version build.sh passed in (#57); emulator images keep their own marker."""
    if expected and kind != "emulator" and actual != expected:
        raise ValueError(f"app descriptor version {actual!r} is not the build version {expected!r}")


def build_manifest(args: argparse.Namespace, env: dict) -> dict:
    project_dir = Path.cwd()
    build_dir = (project_dir / args.build_dir).resolve()
    layers = [layer for layer in args.layers.split(";") if layer]
    app = build_dir / f"{PROJECT_NAME}.bin"
    elf = build_dir / f"{PROJECT_NAME}.elf"
    if not app.is_file() or not elf.is_file():
        raise FileNotFoundError(f"missing {app.name} or {elf.name} in {build_dir}")
    app_desc = parse_app_image(app.read_bytes())
    check_version(env.get("MFD_PROJECT_VER"), app_desc["version"], args.kind)
    sdkconfig = build_dir / "sdkconfig"
    vendor_root = Path(env.get("WAVESHARE_VENDOR", "/vendor"))
    idf_path = Path(env.get("IDF_PATH", "/opt/esp/idf"))
    return {
        "schema": SCHEMA,
        "variant": args.variant,
        "kind": args.kind,
        "description": args.description,
        "source": {
            "commit": env.get("MFD_SOURCE_COMMIT"),
            "dirty": env.get("MFD_SOURCE_DIRTY") == "true",
            "pull_request_head": env.get("MFD_SOURCE_HEAD") or None,
            # The version build.sh derived from the release tags (#57); app_desc.version is what the image holds.
            "version": env.get("MFD_PROJECT_VER") or None,
        },
        "container": {
            "base_image": env.get("MFD_BASE_IMAGE") or None,
            "image": env.get("MFD_IMAGE_REF"),
            "image_id": env.get("MFD_IMAGE_ID"),
            "image_source": env.get("MFD_IMAGE_SOURCE"),
            "context_sha256": env.get("MFD_IMAGE_CONTEXT_SHA256"),
        },
        "vendor": read_vendor(vendor_root / "VENDOR"),
        "toolchain": {
            "idf_version": command_output(["git", "-C", str(idf_path), "describe", "--tags", "--always"])
            or app_desc["idf_version"],
            "compiler": command_output(["xtensa-esp32s3-elf-gcc", "--version"]),
            "cmake": command_output(["cmake", "--version"]),
            "ccache": env.get("MFD_CCACHE") or "container-local",
        },
        "configuration": {
            "cmake_options": args.options.split(),
            "sdkconfig_defaults": [
                {"path": layer, "sha256_lf": sha256_text_lf(project_dir / layer)} for layer in layers
            ],
            "sdkconfig_sha256": sha256_file(sdkconfig),
            "dependencies_lock_sha256_lf": sha256_text_lf(project_dir / "dependencies.lock"),
            "selected": read_sdkconfig(sdkconfig, [
                "CONFIG_APP_REPRODUCIBLE_BUILD",
                "CONFIG_APP_COMPILE_TIME_DATE",
                "CONFIG_APP_EXCLUDE_PROJECT_VER_VAR",
                "CONFIG_COMPILER_HIDE_PATHS_MACROS",
                "CONFIG_BT_ENABLED",
                "CONFIG_BT_NIMBLE_NVS_PERSIST",
            ]),
        },
        "outputs": {
            "app": output_entry(app, project_dir),
            "elf": output_entry(elf, project_dir),
            "bootloader": output_entry(build_dir / "bootloader" / "bootloader.bin", project_dir),
            "partition_table": output_entry(build_dir / "partition_table" / "partition-table.bin", project_dir),
            "flash_args": output_entry(build_dir / "flash_args", project_dir),
            # Written by third_party_notices.py for ordinary images; null for the others.
            "third_party_notices": output_entry(build_dir / "THIRD_PARTY_NOTICES.txt", project_dir),
        },
        "app_desc": app_desc,
        "reproducibility": {
            "compile_time_embedded": bool(app_desc["compile_time"] or app_desc["compile_date"]),
            "note": "While the compile time and date are embedded (CONFIG_APP_COMPILE_TIME_DATE), the app "
                    "and ELF SHA-256 change on every rebuild; compare app_desc.sha256_excluding_build_time "
                    "between builds of the same commit instead.",
        },
    }


def summary_table(manifests: list[dict]) -> str:
    """A Markdown verification matrix: one row per manifest."""
    lines = [
        "| Variant | Kind | Version | Commit | Dirty | App bytes | App SHA-256 | ELF SHA-256 "
        "| App SHA-256 excluding build time |",
        "|---|---|---|---|---|---:|---|---|---|",
    ]
    for item in manifests:
        app, elf = item["outputs"]["app"], item["outputs"]["elf"]
        lines.append("| {} | {} | `{}` | `{}` | {} | {:,} | `{}` | `{}` | `{}` |".format(
            item["variant"], item["kind"], item["app_desc"]["version"], (item["source"]["commit"] or "?")[:12],
            "yes" if item["source"]["dirty"] else "no", app["size"], app["sha256"], elf["sha256"],
            item["app_desc"]["sha256_excluding_build_time"]))
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    if argv[:1] == ["summary"]:
        manifests = [json.loads(Path(path).read_text(encoding="utf-8")) for path in argv[1:]]
        sys.stdout.write(summary_table(manifests))
        return 0
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--variant", required=True)
    parser.add_argument("--kind", required=True)
    parser.add_argument("--description", default="")
    parser.add_argument("--options", default="")
    parser.add_argument("--layers", required=True)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--output", required=True)
    args = parser.parse_args(argv)
    manifest = build_manifest(args, dict(os.environ))
    Path(args.output).write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    app, elf = manifest["outputs"]["app"], manifest["outputs"]["elf"]
    print(f"{args.variant}: app {app['size']} B {app['sha256']}; elf {elf['size']} B {elf['sha256']}",
          file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
