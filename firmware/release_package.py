#!/usr/bin/env python3
"""Package one built firmware image as a release (#57).

The tag-triggered release workflow runs this after `firmware/build.sh live`; it also runs locally on any
build. It checks that the build is the tagged, clean, distributable one, copies what a release carries
into one flat directory, writes SHA256SUMS, a zip and the release notes. It never flashes anything.

    python3 firmware/release_package.py --build-dir firmware/waveshare/builds/live --tag v0.1.0 \
        --output dist

With --dry-run, --tag is the build's own version (`firmware/build.sh --version`, such as
v0.1.0-3-g0123456789ab) instead of a release tag: every other check still applies, and the notes say it
is not a release. The release workflow's manual run uses this to test itself without a tag.

Standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import sys
import zipfile
from pathlib import Path

TAG = re.compile(r"^v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$")
# A MAC or Bluetooth device address written out as text ("AA:BB:CC:DD:EE:FF"). Device addresses and bonds
# live in NVS at run time; one compiled into the image would be a private identifier in a public file.
ADDRESS_TEXT = re.compile(rb"(?<![0-9A-Fa-f:-])(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:-])")
REPOSITORY = "https://github.com/SumedhSankhe/interceptor650-mfd"
APP_NAME = "interceptor650_mfd.bin"


class ReleaseError(Exception):
    pass


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def check_manifest(manifest: dict, tag: str, variant: str, dry_run: bool = False) -> None:
    """The build must be the clean, tagged, distributable image (any version for a dry run)."""
    problems = []
    if not dry_run and not TAG.match(tag):
        problems.append(f"tag {tag!r} is not vMAJOR.MINOR.PATCH")
    if manifest.get("variant") != variant:
        problems.append(f"manifest variant is {manifest.get('variant')!r}, not {variant!r}")
    if manifest.get("kind") != "ordinary":
        problems.append(f"kind {manifest.get('kind')!r} is not distributable (ordinary only)")
    source = manifest.get("source", {})
    if source.get("dirty") is not False:
        problems.append("the checkout was dirty")
    if source.get("version") != tag:
        problems.append(f"source.version {source.get('version')!r} is not the tag {tag!r}")
    if manifest.get("app_desc", {}).get("version") != tag:
        problems.append(f"the image holds version {manifest.get('app_desc', {}).get('version')!r}, not {tag!r}")
    if not manifest.get("outputs", {}).get("third_party_notices"):
        problems.append("no THIRD_PARTY_NOTICES.txt was built")
    if problems:
        raise ReleaseError("not releasable: " + "; ".join(problems))


def parse_flash_args(text: str) -> tuple[list[str], list[tuple[str, str]]]:
    """ESP-IDF's flash_args: one line of options, then "offset path" lines."""
    lines = [line.strip() for line in text.splitlines() if line.strip()]
    if not lines or not lines[0].startswith("--"):
        raise ReleaseError("flash_args has no options line")
    regions = []
    for line in lines[1:]:
        offset, _, path = line.partition(" ")
        if not re.fullmatch(r"0x[0-9a-fA-F]+", offset) or not path:
            raise ReleaseError(f"flash_args line {line!r} is not 'offset path'")
        regions.append((offset, path.strip()))
    return lines[0].split(), sorted(regions, key=lambda region: int(region[0], 16))


def esptool5_options(options: list[str]) -> list[str]:
    """ESP-IDF writes esptool 4 spellings (--flash_mode); esptool 5, which the bench uses, spells --flash-mode."""
    return [option.replace("_", "-") if option.startswith("--") else option for option in options]


def address_literals(image: bytes) -> list[tuple[int, str]]:
    return [(match.start(), match.group().decode("ascii")) for match in ADDRESS_TEXT.finditer(image)]


DRY_RUN_BANNER = ("**DRY RUN: not a release.** Built by a manual run of the Release workflow to test it; "
                  "no tag or GitHub release was created. Do not distribute these files.\n\n")


def release_notes(tag: str, manifest: dict, regions: list[tuple[str, str]],
                  sums: dict[str, str], zip_name: str, dry_run: bool = False) -> str:
    source, app_desc = manifest["source"], manifest["app_desc"]
    table = "\n".join(f"| `{offset}` | `{Path(path).name}` | `{sums[Path(path).name]}` |" for offset, path in regions)
    app_offset = next(offset for offset, path in regions if Path(path).name == APP_NAME)
    banner = DRY_RUN_BANNER if dry_run else ""
    return banner + f"""**Pre-release.** Experimental prototype, not road-qualified and not an OEM product. It does not replace the motorcycle's instruments. Diagnostic communication is read-only.

`{manifest['variant']}` image, version `{tag}`, built from commit [`{source['commit'][:12]}`]({REPOSITORY}/commit/{source['commit']}) by the release workflow in the pinned build container (`{manifest['container'].get('base_image')}`), ESP-IDF {app_desc['idf_version']}.

## Flash regions

| Offset | File | SHA-256 |
|---|---|---|
{table}

Everything is in `{zip_name}`; `SHA256SUMS` covers every file.

## Flashing

With [esptool](https://github.com/espressif/esptool) 5 (the bench uses 5.7.0), from the unzipped directory, with the board on USB:

Full image (bootloader, partition table and app):

```
esptool --chip esp32s3 --port <PORT> write-flash "@flash_args"
```

App only, when the bootloader and partition table are unchanged:

```
esptool --chip esp32s3 --port <PORT> write-flash {app_offset} {APP_NAME}
```

`write-flash` writes only the listed regions, so the NVS partition, which holds the phone bond and the board's Bluetooth identity, is kept. Do not run `erase-flash` unless you intend to pair again.

## Identification

- App descriptor version: `{app_desc['version']}`, shown in the boot log.
- App image SHA-256 excluding build time: `{app_desc['sha256_excluding_build_time']}` (see `mfd-build-manifest.json`).
- `interceptor650_mfd.elf` decodes panic backtraces (`xtensa-esp32s3-elf-addr2line -e interceptor650_mfd.elf <addresses>`).

## Licences

The project is Apache-2.0 (`LICENSE`, `NOTICE`). The image also contains third-party software; its licences and notices are in `THIRD_PARTY_NOTICES.txt`.
"""


def package(build_dir: Path, project_root: Path, tag: str, output: Path, variant: str = "live",
            dry_run: bool = False) -> Path:
    manifest = json.loads((build_dir / "mfd-build-manifest.json").read_text(encoding="utf-8"))
    check_manifest(manifest, tag, variant, dry_run)
    options, regions = parse_flash_args((build_dir / "flash_args").read_text(encoding="utf-8"))
    if APP_NAME not in {Path(path).name for _, path in regions}:
        raise ReleaseError(f"flash_args does not write {APP_NAME}")
    app = build_dir / APP_NAME
    if sha256_file(app) != manifest["outputs"]["app"]["sha256"]:
        raise ReleaseError(f"{APP_NAME} is not the image the manifest describes")
    found = address_literals(app.read_bytes())
    if found:
        listed = ", ".join(f"{text} at 0x{offset:x}" for offset, text in found)
        raise ReleaseError(f"the app image contains device-address text: {listed}")

    name = f"interceptor650-mfd-{variant}-{tag}"
    directory = output / name
    if directory.exists():
        shutil.rmtree(directory)
    directory.mkdir(parents=True)
    files = [build_dir / path for _, path in regions] + [
        build_dir / "interceptor650_mfd.elf", build_dir / "mfd-build-manifest.json",
        build_dir / "THIRD_PARTY_NOTICES.txt", project_root / "LICENSE", project_root / "NOTICE"]
    names = [path.name for path in files]
    if len(set(names)) != len(names):
        raise ReleaseError(f"two release files share a name: {names}")
    for path in files:
        shutil.copyfile(path, directory / path.name)
    flat_args = " ".join(esptool5_options(options)) + "\n" + "".join(
        f"{offset} {Path(path).name}\n" for offset, path in regions)
    (directory / "flash_args").write_text(flat_args, encoding="utf-8", newline="\n")

    sums = {path.name: sha256_file(path) for path in sorted(directory.iterdir())}
    (directory / "SHA256SUMS").write_text("".join(f"{digest}  {file}\n" for file, digest in sums.items()),
                                          encoding="utf-8", newline="\n")
    zip_path = output / f"{name}.zip"
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(directory.iterdir()):
            archive.write(path, f"{name}/{path.name}")
    (output / "release-notes.md").write_text(
        release_notes(tag, manifest, regions, sums, zip_path.name, dry_run), encoding="utf-8", newline="\n")
    return zip_path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--project-root", default=Path(__file__).resolve().parent.parent, type=Path)
    parser.add_argument("--variant", default="live")
    parser.add_argument("--dry-run", action="store_true",
                        help="accept the build's own version instead of a release tag; mark the notes as not a release")
    args = parser.parse_args(argv)
    try:
        zip_path = package(args.build_dir, args.project_root, args.tag, args.output, args.variant, args.dry_run)
    except (ReleaseError, OSError, KeyError, ValueError) as error:
        print(f"release_package.py: {error}", file=sys.stderr)
        return 1
    print(f"release_package.py: {zip_path}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
