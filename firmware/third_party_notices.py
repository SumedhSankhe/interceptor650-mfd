#!/usr/bin/env python3
"""Write THIRD_PARTY_NOTICES.txt for one firmware/waveshare build (#57).

firmware/build.sh runs this inside the build container after `idf.py build`, for the images that may be
distributed (kind `ordinary`). It reads what the linker actually put into the app and the bootloader (the
two `.map` files), finds each linked object's source through `compile_commands.json`, and assigns every
one to a known package. Prebuilt libraries without sources (Espressif radio and PHY blobs, the toolchain's
C library) are assigned by archive name. Anything it cannot assign is an error, so a new dependency cannot
ship without a reviewed notice.

The notices hold, for each third-party package, its licence text and NOTICE file as shipped in the pinned
tree, and, for each linked source file whose header names a copyright holder other than Espressif, that
header verbatim (with the SPDX licence text where the header gives only an identifier). Code inlined from
third-party headers is covered only through its package. Standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_manifest  # noqa: E402  (parse_app_image, PROJECT_NAME)

OUTPUT_NAME = "THIRD_PARTY_NOTICES.txt"


@dataclass
class Package:
    """A unit of third-party (or own) code with its licence files.

    roots are path prefixes with {idf}, {vendor}, {project} and {build} placeholders; archives are
    archive file names for prebuilt libraries; fonts are the font files (base names) that LVGL bitmap fonts in
    this project were converted from, as their `Opts: --font ...` header records; logos are the artwork files (base
    names) that a generated source embeds, as its `Logo: ...` header lines record. own=True marks this
    project's code, which is not listed.
    """

    key: str
    name: str
    licence: str
    roots: tuple[str, ...] = ()
    archives: tuple[str, ...] = ()
    fonts: tuple[str, ...] = ()
    logos: tuple[str, ...] = ()
    licence_files: tuple[str, ...] = ()
    version: str | None = None
    note: str = ""
    own: bool = False


# Order matters: the most specific root first. Every linked source file must fall under one root.
PACKAGES: tuple[Package, ...] = (
    # Font packages are matched by the font a converted file names, not by its file name (see font_package):
    # a bitmap font in the project from any other font fails the build until it has a reviewed package.
    Package("fonts", "Liberation Fonts (Liberation Sans Bold, converted to LVGL bitmap fonts)", "OFL-1.1",
            fonts=("LiberationSans-Bold.ttf",),
            licence_files=("{project}/firmware/waveshare/main/font-notices.txt",)),
    Package("orbitron", "Orbitron (Orbitron Black, converted to LVGL bitmap fonts)", "OFL-1.1",
            fonts=("Orbitron-Black.ttf",),
            licence_files=("{project}/firmware/waveshare/main/font-notices.txt",)),
    # Official app logos embedded in gen3_icons.c (tools/icons/gen3_icons.py writes one `Logo:` header line per file). Not
    # licensed under Apache-2.0 and not a licence this project can grant: each file has a NOTICE entry.
    Package("logos", "Official app logos embedded in the gen3 icons (third-party artwork and trademarks)",
            "not covered by this project's licence (see NOTICE in the source repository)",
            logos=("Digital_Glyph_Green_RGB_2026.svg", "Flaticon_iMessage_128.png", "Flaticon_Teams_128.png"),
            note="The WhatsApp logo, used unmodified except proportional scaling, and the iMessage and Microsoft Teams "
                 "icons from Flaticon (free licence, attribution required; see NOTICE), scaled only. WhatsApp, iMessage and "
                 "Microsoft Teams are trademarks of their owners. Outside the Apache-2.0 licence."),
    Package("project", "Interceptor 650 MFD", "Apache-2.0", own=True,
            roots=("{project}/firmware/waveshare/main/", "{project}/firmware/include/", "{project}/firmware/src/",
                   "{project}/simulator/", "{build}/")),
    Package("sh8601", "esp_lcd_sh8601 (Espressif component registry)", "Apache-2.0",
            roots=("{project}/firmware/waveshare/managed_components/espressif__esp_lcd_sh8601/",),
            licence_files=("{project}/firmware/waveshare/managed_components/espressif__esp_lcd_sh8601/license.txt",)),
    # H.264 decoder for the TripperDash++ map video (MFD_MAPNAV, #210). Reviewed from esp_h264 1.5.1 as fetched by the
    # component manager: its LICENSE is the standard Apache License 2.0 text, its sources carry Espressif Apache-2.0
    # headers, and the decoder is the prebuilt libtinyh264.a (sw/libs/<target>/), whose shipped headers
    # (sw/libs/tinyh264_inc/) read "Copyright (C) 2009 The Android Open Source Project", "Modified for use by h264bsd
    # standalone library", "Modified by Espressif for use by esp_h264 component", Apache License 2.0. The component ships no
    # separate tinyH264 licence file, so the Apache text is the component's LICENSE. libopenh264.a (the software encoder,
    # Cisco Systems 2013, BSD-2-Clause per sw/libs/openh264_inc) is deliberately not listed: nothing here uses the encoder,
    # and if it is ever linked this check fails until it is reviewed.
    Package("esp-h264", "esp_h264 (Espressif component registry)", "Apache-2.0",
            roots=("{project}/firmware/waveshare/managed_components/espressif__esp_h264/",),
            licence_files=("{project}/firmware/waveshare/managed_components/espressif__esp_h264/LICENSE",)),
    Package("tinyh264", "tinyH264 H.264 decoder, prebuilt in esp_h264 (derived from the Android h264bsd decoder)",
            "Apache-2.0", archives=("libtinyh264.a",),
            licence_files=("{project}/firmware/waveshare/managed_components/espressif__esp_h264/LICENSE",),
            note="Copyright (C) 2009 The Android Open Source Project; modified for use by the h264bsd standalone library "
                 "and by Espressif for esp_h264 (headers shipped with the component)."),
    Package("lvgl", "LVGL", "MIT",
            roots=("{vendor}/examples/esp-idf/07_LVGL_Test/components/lvgl/",),
            licence_files=("{vendor}/examples/esp-idf/07_LVGL_Test/components/lvgl/LICENCE.txt",)),
    Package("waveshare", "Waveshare ESP32-S3-Touch-AMOLED-1.43 board components", "Apache-2.0",
            roots=("{vendor}/",), licence_files=("{vendor}/LICENSE",)),
    Package("tinycrypt", "TinyCrypt (with micro-ecc)", "BSD-3-Clause AND BSD-2-Clause",
            roots=("{idf}/components/bt/common/tinycrypt/",),
            licence_files=("{idf}/components/bt/common/tinycrypt/LICENSE",)),
    Package("nimble", "Apache Mynewt NimBLE", "Apache-2.0",
            roots=("{idf}/components/bt/host/nimble/nimble/",),
            licence_files=("{idf}/components/bt/host/nimble/nimble/LICENSE",
                           "{idf}/components/bt/host/nimble/nimble/NOTICE")),
    Package("freertos", "FreeRTOS Kernel", "MIT",
            roots=("{idf}/components/freertos/FreeRTOS-Kernel/",),
            licence_files=("{idf}/components/freertos/FreeRTOS-Kernel/LICENSE.md",)),
    Package("mbedtls", "Mbed TLS", "Apache-2.0",
            roots=("{idf}/components/mbedtls/mbedtls/",),
            licence_files=("{idf}/components/mbedtls/mbedtls/LICENSE",)),
    Package("bt-controller", "Espressif Bluetooth controller library (prebuilt)", "Apache-2.0",
            archives=("libbtdm_app.a",),
            licence_files=("{idf}/components/bt/controller/lib_esp32c3_family/LICENSE",)),
    Package("phy", "Espressif PHY libraries (prebuilt)", "Apache-2.0",
            archives=("libphy.a", "libbtbb.a"), licence_files=("{idf}/components/esp_phy/lib/LICENSE",)),
    Package("wifi", "Espressif Wi-Fi libraries (prebuilt)", "Apache-2.0",
            archives=("libpp.a", "libnet80211.a", "libcore.a", "libmesh.a", "libespnow.a"),
            licence_files=("{idf}/components/esp_wifi/lib/LICENSE",),
            note="Linked since the Wi-Fi maintenance mode (#116); the access point only runs in that boot."),
    Package("coex", "Espressif coexistence library (prebuilt)", "Apache-2.0",
            archives=("libcoexist.a",), licence_files=("{idf}/components/esp_coex/lib/LICENSE",)),
    Package("xtensa-hal", "Xtensa libhal (prebuilt)", "MIT", archives=("libxt_hal.a",),
            licence_files=("{idf}/docs/en/COPYRIGHT.rst#Xtensa libhal MIT License",)),
    Package("newlib", "Newlib C library (toolchain libc and libm)", "BSD-style (see COPYING.NEWLIB)",
            archives=("libc.a", "libm.a"), licence_files=("{idf}/components/newlib/COPYING.NEWLIB",)),
    Package("gcc-runtime", "GCC runtime libraries (libgcc, libstdc++)",
            "GPL-3.0-or-later WITH GCC-exception-3.1", archives=("libgcc.a", "libstdc++.a"),
            note="Linked under the GCC Runtime Library Exception 3.1, which places no notice requirement on "
                 "the compiled program; listed for completeness."),
    Package("esp-idf", "ESP-IDF", "Apache-2.0", roots=("{idf}/",), licence_files=("{idf}/LICENSE",),
            note="Files under other licences are listed under Source file notices."),
)

# Standard texts for headers that carry only an SPDX identifier. The copyright lines are in the header.
SPDX_TEXTS = {
    "MIT": """Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
associated documentation files (the "Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial
portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO
EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
THE USE OR OTHER DEALINGS IN THE SOFTWARE.""",
    "BSD-2-Clause": """Redistribution and use in source and binary forms, with or without modification, are permitted
provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the
   following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and
   the following disclaimer in the documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED
WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.""",
}
SPDX_TEXTS["BSD-3-Clause"] = SPDX_TEXTS["BSD-2-Clause"].replace(
    "the following disclaimer in the documentation and/or other materials provided with the distribution.\n",
    "the following disclaimer in the documentation and/or other materials provided with the distribution.\n\n"
    "3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or\n"
    "   promote products derived from this software without specific prior written permission.\n")

LICENCE_WORDS = re.compile(r"Permission is hereby granted|Redistribution and use|Licensed under|"
                           r"Permission to use|Redistributions of source code", re.I)
COPYRIGHT_LINE = re.compile(r"copyright|SPDX-FileCopyrightText|\(c\)", re.I)
PREPROCESSOR = re.compile(r"#\s*(?:include|define|undef|if|ifdef|ifndef|elif|else|endif|pragma|error|"
                          r"warning|line)\b")
MAP_MEMBER = re.compile(r"(\S+?\.a)\(([^)\s]+)\)")


def linked_members(map_text: str) -> dict[str, set[str]]:
    """Archive path -> member objects that contribute input sections to the linked image.

    Only the memory map counts: members listed there were placed; "Discarded input sections" come before it.
    """
    start = map_text.find("Linker script and memory map")
    if start < 0:
        raise ValueError("not a GNU ld map file: no 'Linker script and memory map' section")
    members: dict[str, set[str]] = {}
    for match in MAP_MEMBER.finditer(map_text[start:]):
        members.setdefault(match.group(1), set()).add(match.group(2))
    return members


def object_index(compile_commands: list[dict]) -> dict[tuple[str, str], list[str]]:
    """(archive directory relative to the build, object file name) -> source files.

    CMake writes objects as <component dir>/CMakeFiles/<target>.dir/<path>/<name>.obj, and the component's
    archive sits in <component dir>. Two sources with one object name in one archive both count.
    """
    index: dict[tuple[str, str], list[str]] = {}
    for entry in compile_commands:
        output = entry.get("output", "")
        if "/CMakeFiles/" not in output:
            continue
        archive_dir = output.split("/CMakeFiles/", 1)[0]
        index.setdefault((archive_dir, os.path.basename(output)), []).append(entry["file"])
    return index


def leading_comments(text: str, max_lines: int = 200) -> str:
    """The comment blocks before the first line of code (C, C++ and assembler comment styles)."""
    out: list[str] = []
    in_block = False
    for line in text.splitlines()[:max_lines]:
        stripped = line.strip()
        if in_block:
            out.append(line.rstrip())
            if "*/" in stripped:
                in_block = False
            continue
        if not stripped:
            out.append("")
        elif stripped.startswith("/*"):
            out.append(line.rstrip())
            in_block = "*/" not in stripped[2:]
        elif stripped.startswith("//") or (stripped.startswith("#") and not PREPROCESSOR.match(stripped)):
            out.append(line.rstrip())
        else:
            break
    return "\n".join(out).strip("\n")


def third_party_header(header: str) -> bool:
    """True when a header names a copyright holder other than Espressif."""
    return any(COPYRIGHT_LINE.search(line) and "espressif" not in line.lower() for line in header.splitlines())


def spdx_ids(header: str) -> list[str]:
    """The licences that apply, from SPDX expressions. For a choice (OR), Apache-2.0 is elected if offered,
    as for Mbed TLS's "Apache-2.0 OR GPL-2.0-or-later"; otherwise the first option with a known text."""
    chosen: set[str] = set()
    for expression in re.findall(r"SPDX-License-Identifier:\s*([^\n*]+)", header):
        for term in re.split(r"\s+AND\s+", expression.strip().strip("()")):
            options = [option.strip().strip("()") for option in re.split(r"\s+OR\s+", term)]
            if "Apache-2.0" in options:
                chosen.add("Apache-2.0")
            else:
                chosen.add(next((option for option in options if option in SPDX_TEXTS), options[0]))
    return sorted(chosen)


def expand(template: str, roots: dict[str, str]) -> str:
    return template.format(**roots)


def package_for_source(path: str, roots: dict[str, str]) -> Package | None:
    for package in PACKAGES:
        if any(path.startswith(expand(root, roots)) for root in package.roots):
            return package
    return None


FONT_OPTS = re.compile(r"^\s*\*\s*Opts:.*?--font\s+(\S+)", re.M)
LOGO_MARK = re.compile(r"^\s*\*\s*Logo:\s*(\S+)", re.M)


def font_package(source: Path) -> Package | None:
    """For a project source that lv_font_conv generated, the package of the font it was converted from.

    None for any other source. A converted font from a font no package lists is an error, whatever the
    file is called: it would otherwise pass as this project's own Apache-2.0 code.
    """
    try:
        head = source.read_text(encoding="utf-8", errors="replace")[:2000]
    except OSError:
        return None
    for name in LOGO_MARK.findall(head):
        for package in PACKAGES:
            if name in package.logos:
                return package
        raise ValueError(f"{source} embeds the logo {name}, which no reviewed package covers")
    match = FONT_OPTS.search(head)
    if not match:
        return None
    font = os.path.basename(match.group(1))
    for package in PACKAGES:
        if font in package.fonts:
            return package
    raise ValueError(f"{source} is a bitmap font converted from {font}, which no reviewed package covers")


def package_for_archive(archive: str) -> Package | None:
    name = os.path.basename(archive)
    for package in PACKAGES:
        if name in package.archives:
            return package
    return None


def read_licence_file(spec: str, roots: dict[str, str]) -> str:
    """A licence file, or one '#Heading' section of an reStructuredText file."""
    path, _, section = expand(spec, roots).partition("#")
    text = Path(path).read_text(encoding="utf-8", errors="replace")
    if not section:
        return text.strip("\n")
    lines = text.splitlines()
    try:
        start = lines.index(section)
    except ValueError as error:
        raise ValueError(f"{path} has no section {section!r}") from error
    body: list[str] = []
    for index in range(start + 2, len(lines)):  # skip the heading and its underline
        if index + 1 < len(lines) and lines[index + 1] and set(lines[index + 1]) <= set("=-~*") \
                and len(lines[index + 1]) >= len(lines[index]) > 0:
            break
        body.append(lines[index])
    return "\n".join(body).strip("\n")


def read_first(path: Path, pattern: str) -> str | None:
    try:
        match = re.search(pattern, path.read_text(encoding="utf-8", errors="replace"), re.M)
    except OSError:
        return None
    return match.group(1) if match else None


def package_versions(roots: dict[str, str], app_desc: dict | None, toolchain_hint: str | None) -> dict[str, str]:
    """Best-effort versions from the pinned tree; a package without a readable version is left out."""
    idf, vendor, project = Path(roots["idf"]), Path(roots["vendor"]), Path(roots["project"])
    found = {
        "esp-idf": app_desc["idf_version"] if app_desc else None,
        "lvgl": read_first(vendor / "examples/esp-idf/07_LVGL_Test/components/lvgl/library.json",
                           r'"version":\s*"([^"]+)"'),
        "tinycrypt": read_first(idf / "components/bt/common/tinycrypt/VERSION", r"^(\S+)"),
        "freertos": read_first(idf / "components/freertos/FreeRTOS-Kernel/include/freertos/task.h",
                               r'tskKERNEL_VERSION_NUMBER\s+"([^"]+)"'),
        "mbedtls": read_first(idf / "components/mbedtls/mbedtls/include/mbedtls/build_info.h",
                              r'MBEDTLS_VERSION_STRING\s+"([^"]+)"'),
        "sh8601": read_first(project / "firmware/waveshare/managed_components/espressif__esp_lcd_sh8601/"
                                       "idf_component.yml", r"^version:\s*['\"]?([^'\"\s]+)"),
        "esp-h264": read_first(project / "firmware/waveshare/managed_components/espressif__esp_h264/"
                                         "idf_component.yml", r"^version:\s*['\"]?([^'\"\s]+)"),
        "waveshare": read_first(vendor / "VENDOR", r"^commit=(\S+)"),
        "gcc-runtime": toolchain_hint,
        "newlib": toolchain_hint,
    }
    return {key: value for key, value in found.items() if value}


@dataclass
class Collected:
    objects: dict[str, int] = field(default_factory=dict)            # package key -> linked objects
    headers: dict[str, set[str]] = field(default_factory=dict)        # header text -> source files
    unassigned: list[str] = field(default_factory=list)


def collect(images: list[tuple[str, list[dict]]], roots: dict[str, str]) -> tuple[Collected, str | None]:
    """images: (map file text, compile_commands entries) for the app and the bootloader."""
    result = Collected()
    toolchain_hint = None
    for map_text, commands in images:
        index = object_index(commands)
        build_root = expand("{build}/", roots)
        for archive, members in linked_members(map_text).items():
            prebuilt = package_for_archive(archive)
            if prebuilt:
                result.objects[prebuilt.key] = result.objects.get(prebuilt.key, 0) + len(members)
                match = re.search(r"/(esp-[0-9.]+_[0-9]+)/", archive)
                toolchain_hint = toolchain_hint or (f"toolchain {match.group(1)}" if match else None)
                continue
            archive_dir = os.path.dirname(archive)
            if archive_dir.startswith(build_root):
                archive_dir = archive_dir[len(build_root):]
            for member in sorted(members):
                sources = index.get((archive_dir, member))
                if not sources:
                    result.unassigned.append(f"{archive}({member}): no source in compile_commands.json")
                    continue
                for source in sources:
                    package = package_for_source(source, roots)
                    if package is None:
                        result.unassigned.append(f"{archive}({member}): {source} is under no known package")
                        continue
                    if package.own:
                        try:
                            package = font_package(Path(source)) or package
                        except ValueError as error:
                            result.unassigned.append(f"{archive}({member}): {error}")
                            continue
                    result.objects[package.key] = result.objects.get(package.key, 0) + 1
                    if package.own:
                        continue
                    try:
                        header = leading_comments(Path(source).read_text(encoding="utf-8", errors="replace"))
                    except OSError as error:
                        result.unassigned.append(f"{source}: unreadable ({error})")
                        continue
                    if third_party_header(header):
                        result.headers.setdefault(header, set()).add(source)
    return result, toolchain_hint


def render(collected: Collected, roots: dict[str, str], versions: dict[str, str], variant: str) -> str:
    used = [package for package in PACKAGES if package.key in collected.objects and not package.own]
    texts: dict[str, str] = {}       # digest -> licence text
    labels: dict[str, str] = {}      # digest -> "Text N"
    package_texts: dict[str, list[tuple[str, str]]] = {}
    for package in used:
        entries = []
        for spec in package.licence_files:
            text = read_licence_file(spec, roots)
            digest = hashlib.sha256(text.encode("utf-8")).hexdigest()
            if digest not in texts:
                texts[digest] = text
                labels[digest] = f"Text {len(labels) + 1}"
            entries.append((os.path.basename(spec.split("#")[0]) + ("#" + spec.split("#")[1] if "#" in spec else ""),
                            labels[digest]))
        package_texts[package.key] = entries

    rule = "=" * 100
    out = [
        "THIRD-PARTY NOTICES",
        f"Firmware image: interceptor650-mfd `{variant}` (application and bootloader)",
        "",
        "Interceptor 650 MFD is Copyright 2026 Sumedh Sankhe and licensed under the Apache License 2.0; see",
        "LICENSE and NOTICE in the source repository: https://github.com/SumedhSankhe/interceptor650-mfd",
        "",
        "This image also contains the third-party software below. The list was generated from the linker",
        "map of this build: only code that was linked into the image is listed.",
        "",
        rule,
        "PACKAGES",
        rule,
    ]
    for package in used:
        version = f" ({versions[package.key]})" if package.key in versions else ""
        out.append(f"* {package.name}{version}")
        out.append(f"  Licence: {package.licence}; linked objects: {collected.objects[package.key]}")
        for name, label in package_texts[package.key]:
            out.append(f"  {name}: {label} below")
        if package.note:
            out.append(f"  {package.note}")
    out += ["", rule, "SOURCE FILE NOTICES",
            "Linked source files whose headers name a copyright holder other than Espressif.", rule]
    for header in sorted(collected.headers, key=lambda h: sorted(collected.headers[h])[0]):
        files = sorted(collected.headers[header])
        out.append("")
        out.append("Files: " + ", ".join(shorten(path, roots) for path in files))
        out.append("")
        out.append(header)
        if not LICENCE_WORDS.search(header):
            for spdx in spdx_ids(header):
                if spdx in SPDX_TEXTS:
                    out += ["", f"{spdx}:", SPDX_TEXTS[spdx]]
                elif spdx != "Apache-2.0":
                    raise ValueError(f"no licence text for SPDX {spdx} in {files[0]}")
    out += ["", rule, "LICENCE TEXTS", rule]
    for digest, text in texts.items():
        out += ["", "-" * 100, labels[digest], "-" * 100, "", text]
    return "\n".join(out).rstrip("\n") + "\n"


def shorten(path: str, roots: dict[str, str]) -> str:
    for key, label in (("idf", "esp-idf"), ("vendor", "waveshare"), ("project", "project")):
        prefix = roots[key].rstrip("/") + "/"
        if path.startswith(prefix):
            return f"{label}/{path[len(prefix):]}"
    return path


def generate(build_dir: Path, project_root: Path, idf_path: Path, vendor_root: Path, variant: str) -> str:
    # No trailing slashes: the package roots add them ("{idf}/components/...").
    roots = {"idf": idf_path.as_posix().rstrip("/"), "vendor": vendor_root.as_posix().rstrip("/"),
             "project": project_root.as_posix().rstrip("/"), "build": build_dir.as_posix().rstrip("/")}
    images = []
    for map_path, commands_path in (
            (build_dir / f"{build_manifest.PROJECT_NAME}.map", build_dir / "compile_commands.json"),
            (build_dir / "bootloader" / "bootloader.map", build_dir / "bootloader" / "compile_commands.json")):
        commands = json.loads(commands_path.read_text(encoding="utf-8"))
        images.append((map_path.read_text(encoding="utf-8", errors="replace"), commands))
    # The bootloader's objects are relative to its own build directory.
    collected, toolchain_hint = collect(images[:1], roots)
    boot_roots = dict(roots, build=(build_dir / "bootloader").as_posix().rstrip("/"))
    boot, boot_hint = collect(images[1:], boot_roots)
    for key, count in boot.objects.items():
        collected.objects[key] = collected.objects.get(key, 0) + count
    for header, files in boot.headers.items():
        collected.headers.setdefault(header, set()).update(files)
    collected.unassigned += boot.unassigned
    if collected.unassigned:
        raise ValueError("linked code with no reviewed package:\n  " + "\n  ".join(collected.unassigned))
    app = build_dir / f"{build_manifest.PROJECT_NAME}.bin"
    app_desc = build_manifest.parse_app_image(app.read_bytes()) if app.is_file() else None
    versions = package_versions(roots, app_desc, toolchain_hint or boot_hint)
    return render(collected, roots, versions, variant)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--variant", required=True)
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--project-root", default=Path("/repo"), type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    build_dir = args.build_dir.resolve()
    text = generate(build_dir, args.project_root, Path(os.environ.get("IDF_PATH", "/opt/esp/idf")),
                    Path(os.environ.get("WAVESHARE_VENDOR", "/vendor")), args.variant)
    output = args.output or build_dir / OUTPUT_NAME
    output.write_text(text, encoding="utf-8")
    print(f"{args.variant}: {output.name} {len(text.encode('utf-8'))} B", file=sys.stderr)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        print(f"third_party_notices.py: {error}", file=sys.stderr)
        sys.exit(1)
