"""Tests for third_party_notices.py (#57): run with
python3 -m unittest discover -s firmware -p 'test_*.py'"""

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import third_party_notices as tpn  # noqa: E402

ESPRESSIF = "/*\n * SPDX-FileCopyrightText: 2020 Espressif Systems (Shanghai) CO LTD\n *\n" \
            " * SPDX-License-Identifier: Apache-2.0\n */\n#include <stdio.h>\nint a(void) { return 0; }\n"
THIRD_MIT = "/*\n * SPDX-FileCopyrightText: 2015 Cadence Design Systems, Inc.\n *\n" \
            " * SPDX-License-Identifier: MIT\n */\nint b(void) { return 1; }\n"
DUAL = "/*\n *  Copyright The Mbed TLS Contributors\n *  SPDX-License-Identifier: Apache-2.0 OR GPL-2.0-or-later\n" \
       " */\nint c(void) { return 2; }\n"
ASF = "/*\n * Licensed to the Apache Software Foundation (ASF).\n */\nint n(void) { return 3; }\n"


def map_text(placed, discarded=()):
    lines = ["Archive member included to satisfy reference by file (symbol)", ""]
    lines += ["Discarded input sections", ""]
    lines += [f" .text.x  0x0  0x4 {item}" for item in discarded]
    lines += ["", "Linker script and memory map", ""]
    lines += [f" .text    0x40000000  0x10 {item}" for item in placed]
    return "\n".join(lines) + "\n"


class Tree:
    """A fake pinned tree: ESP-IDF, the vendor tree, the project and a build directory."""

    def __init__(self, root: Path):
        self.idf, self.vendor, self.project = root / "idf", root / "vendor", root / "repo"
        self.build = self.project / "firmware/waveshare/builds/live"
        self.write(self.idf / "LICENSE", "Apache License\nVersion 2.0\n")
        self.write(self.idf / "components/newlib/COPYING.NEWLIB", "newlib notices\n")
        self.write(self.idf / "components/esp_system/a.c", ESPRESSIF)
        self.write(self.idf / "components/xtensa/b.c", THIRD_MIT)
        self.write(self.idf / "components/mbedtls/mbedtls/LICENSE", "Mbed TLS Apache License\n")
        self.write(self.idf / "components/mbedtls/mbedtls/library/c.c", DUAL)
        self.write(self.idf / "components/bt/host/nimble/nimble/LICENSE", "NimBLE Apache License\n")
        self.write(self.idf / "components/bt/host/nimble/nimble/NOTICE", "Apache Mynewt NimBLE\n")
        self.write(self.idf / "components/bt/host/nimble/nimble/host/n.c", ASF)
        self.write(self.idf / "components/heap/unused.c", THIRD_MIT)
        self.write(self.vendor / "LICENSE", "Waveshare Apache License\n")
        self.write(self.vendor / "VENDOR", "commit=abc123\n")
        self.write(self.project / "firmware/waveshare/main/app.c", "int main_app(void) { return 0; }\n")
        self.objects = {
            "esp-idf/esp_system": ["a.c"], "esp-idf/xtensa": ["b.c"], "esp-idf/mbedtls/mbedtls/library": ["c.c"],
            "esp-idf/bt": ["n.c"], "esp-idf/heap": ["unused.c"], "esp-idf/main": ["app.c"],
        }
        self.sources = {
            "a.c": self.idf / "components/esp_system/a.c", "b.c": self.idf / "components/xtensa/b.c",
            "c.c": self.idf / "components/mbedtls/mbedtls/library/c.c",
            "n.c": self.idf / "components/bt/host/nimble/nimble/host/n.c",
            "unused.c": self.idf / "components/heap/unused.c",
            "app.c": self.project / "firmware/waveshare/main/app.c",
        }

    @staticmethod
    def write(path: Path, text: str):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def commands(self):
        return [{"directory": str(self.build), "file": self.sources[name].as_posix(),
                 "output": f"{archive_dir}/CMakeFiles/__idf.dir/{name}.obj", "command": "cc"}
                for archive_dir, names in self.objects.items() for name in names]

    def build_with(self, placed, discarded=(), boot_placed=()):
        self.write(self.build / "interceptor650_mfd.map", map_text(placed, discarded))
        self.write(self.build / "compile_commands.json", json.dumps(self.commands()))
        self.write(self.build / "bootloader/bootloader.map", map_text(boot_placed))
        self.write(self.build / "bootloader/compile_commands.json", "[]")

    def generate(self):
        return tpn.generate(self.build, self.project, self.idf, self.vendor, "live")


class MapAndIndexTest(unittest.TestCase):
    def test_only_the_memory_map_counts(self):
        text = map_text(["esp-idf/a/liba.a(x.c.obj)"], discarded=["esp-idf/a/liba.a(gone.c.obj)"])
        self.assertEqual(tpn.linked_members(text), {"esp-idf/a/liba.a": {"x.c.obj"}})

    def test_not_a_map_file(self):
        with self.assertRaises(ValueError):
            tpn.linked_members("no map here")

    def test_object_index_by_archive_directory(self):
        index = tpn.object_index([
            {"file": "/s/one/util.c", "output": "esp-idf/a/CMakeFiles/__idf_a.dir/one/util.c.obj"},
            {"file": "/s/two/util.c", "output": "esp-idf/a/CMakeFiles/__idf_a.dir/two/util.c.obj"},
            {"file": "/s/elf.c", "output": "elf.c.obj"},
        ])
        self.assertEqual(index[("esp-idf/a", "util.c.obj")], ["/s/one/util.c", "/s/two/util.c"])
        self.assertNotIn(("", "elf.c.obj"), index)


class HeaderTest(unittest.TestCase):
    def test_leading_comments_stop_at_code(self):
        header = tpn.leading_comments("// one\n/* two\n   three */\n\n#include <x.h>\n/* later */\n")
        self.assertEqual(header, "// one\n/* two\n   three */")

    def test_assembler_hash_comments_but_not_directives(self):
        self.assertEqual(tpn.leading_comments("# note\n#include <a.h>\n"), "# note")

    def test_third_party_header(self):
        self.assertFalse(tpn.third_party_header(tpn.leading_comments(ESPRESSIF)))
        self.assertTrue(tpn.third_party_header(tpn.leading_comments(THIRD_MIT)))
        self.assertTrue(tpn.third_party_header("// Copyright (c) 2016, Linaro Limited\n"
                                               "// Adaptations Copyright (c) 2020 Espressif Systems"))

    def test_spdx_choice_elects_apache(self):
        self.assertEqual(tpn.spdx_ids(DUAL), ["Apache-2.0"])
        self.assertEqual(tpn.spdx_ids("SPDX-License-Identifier: MIT AND BSD-3-Clause"), ["BSD-3-Clause", "MIT"])
        self.assertEqual(tpn.spdx_ids("SPDX-License-Identifier: GPL-2.0-only OR MIT"), ["MIT"])

    def test_bsd3_text_adds_the_third_clause(self):
        self.assertIn("3. Neither the name", tpn.SPDX_TEXTS["BSD-3-Clause"])
        self.assertNotIn("3. Neither the name", tpn.SPDX_TEXTS["BSD-2-Clause"])


class LicenceFileTest(unittest.TestCase):
    def test_rst_section(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "COPYRIGHT.rst"
            path.write_text("Intro\n=====\n\nskip\n\nXtensa libhal MIT License\n=========================\n\n"
                            "Copyright (C) Tensilica\n\nPermission is granted.\n\nNext\n====\n\nother\n",
                            encoding="utf-8")
            text = tpn.read_licence_file("{idf}/COPYRIGHT.rst#Xtensa libhal MIT License", {"idf": tmp})
            self.assertEqual(text, "Copyright (C) Tensilica\n\nPermission is granted.")
            with self.assertRaises(ValueError):
                tpn.read_licence_file("{idf}/COPYRIGHT.rst#Missing", {"idf": tmp})


class GenerateTest(unittest.TestCase):
    def test_notices_for_linked_code_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            tree.build_with(
                placed=["esp-idf/esp_system/libesp_system.a(a.c.obj)", "esp-idf/xtensa/libxtensa.a(b.c.obj)",
                        "esp-idf/mbedtls/mbedtls/library/libmbedcrypto.a(c.c.obj)", "esp-idf/bt/libbt.a(n.c.obj)",
                        "esp-idf/main/libmain.a(app.c.obj)", "/opt/toolchain/esp-14.2.0_20260121/lib/libc.a(printf.o)"],
                discarded=["esp-idf/heap/libheap.a(unused.c.obj)"])
            text = tree.generate()
        self.assertIn("* ESP-IDF", text)
        self.assertIn("* Apache Mynewt NimBLE", text)
        self.assertIn("NOTICE: Text", text)
        self.assertIn("Apache Mynewt NimBLE\n", text.split("LICENCE TEXTS", 1)[1])
        self.assertIn("* Mbed TLS", text)
        self.assertIn("(toolchain esp-14.2.0_20260121)", text)
        self.assertIn("Cadence Design Systems", text)
        self.assertIn("Permission is hereby granted", text)        # MIT text added to the SPDX-only header
        self.assertIn("Copyright The Mbed TLS Contributors", text)
        self.assertNotIn("unused.c", text)                          # discarded, so not listed
        self.assertNotIn("Interceptor 650 MFD (", text)            # own code is not a third-party package
        self.assertNotIn("components/esp_system/a.c", text)        # Espressif-only header: no file notice

    def test_esp_h264_decoder_is_a_reviewed_package(self):
        # The decoder of the map navigation (#210): the component's sources and its prebuilt tinyH264 archive.
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            component = tree.project / "firmware/waveshare/managed_components/espressif__esp_h264"
            tree.write(component / "LICENSE", "H264 component Apache License\n")
            tree.write(component / "idf_component.yml", "version: 1.5.1\n")
            tree.write(component / "interface/src/esp_h264_dec.c", ESPRESSIF)
            tree.objects["esp-idf/espressif__esp_h264"] = ["esp_h264_dec.c"]
            tree.sources["esp_h264_dec.c"] = component / "interface/src/esp_h264_dec.c"
            tree.build_with(placed=["esp-idf/espressif__esp_h264/libespressif__esp_h264.a(esp_h264_dec.c.obj)",
                                    "esp-idf/espressif__esp_h264/sw/libs/esp32s3/libtinyh264.a(h264bsd_decoder.o)"])
            text = tree.generate()
        self.assertIn("* esp_h264 (Espressif component registry) (1.5.1)", text)
        self.assertIn("* tinyH264 H.264 decoder, prebuilt in esp_h264", text)
        self.assertIn("The Android Open Source Project", text)
        self.assertEqual(text.count("H264 component Apache License"), 1)    # one text for both packages
        self.assertNotIn("openh264", text)

    def test_openh264_encoder_is_not_reviewed(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            tree.build_with(placed=["/x/managed_components/espressif__esp_h264/sw/libs/esp32s3/libopenh264.a(enc.o)"])
            with self.assertRaisesRegex(ValueError, "libopenh264.a"):
                tree.generate()

    def test_unknown_archive_or_source_is_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            tree.build_with(placed=["/blobs/libmystery.a(x.o)"])
            with self.assertRaisesRegex(ValueError, "no source in compile_commands"):
                tree.generate()
            outside = Path(tmp) / "elsewhere/z.c"
            tree.write(outside, THIRD_MIT)
            tree.objects["esp-idf/z"] = ["z.c"]
            tree.sources["z.c"] = outside
            tree.build_with(placed=["esp-idf/z/libz.a(z.c.obj)"])
            with self.assertRaisesRegex(ValueError, "under no known package"):
                tree.generate()

    def test_converted_fonts_are_assigned_by_their_source_font(self):
        def font(name, ttf):
            return ("/*****\n * Size: 30 px\n * Bpp: 4\n"
                    f" * Opts: --font {ttf} --size 30 --bpp 4 --format lvgl -o {name}\n *****/\n"
                    "#include \"lvgl.h\"\n")
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            main = tree.project / "firmware/waveshare/main"
            tree.write(main / "digits_30.c", font("digits_30.c", "Orbitron-Black.ttf"))       # any file name
            tree.write(main / "label_19.c", font("label_19.c", "work/LiberationSans-Bold.ttf"))
            tree.objects["esp-idf/main"] += ["digits_30.c", "label_19.c"]
            tree.sources.update({"digits_30.c": main / "digits_30.c", "label_19.c": main / "label_19.c"})
            tree.build_with(placed=["esp-idf/main/libmain.a(app.c.obj)", "esp-idf/main/libmain.a(digits_30.c.obj)",
                                    "esp-idf/main/libmain.a(label_19.c.obj)"])
            tree.write(main / "font-notices.txt", "Liberation and Orbitron notices\n")
            text = tree.generate()
            self.assertIn("* Orbitron (Orbitron Black", text)
            self.assertIn("* Liberation Fonts", text)
            self.assertIn("Licence: OFL-1.1; linked objects: 1", text)

            tree.write(main / "label_19.c", font("label_19.c", "work/BenchSans.ttf"))
            with self.assertRaisesRegex(ValueError, "converted from BenchSans.ttf, which no reviewed package"):
                tree.generate()

    def test_embedded_logos_are_listed_and_unknown_ones_are_an_error(self):
        def icons(name):
            return ("/* Generated by tools/icons/gen3_icons.py: icons. Do not edit.\n"
                    f" * Logo: {name}\n * Third-party artwork, outside the Apache-2.0 licence. */\n#include \"lvgl.h\"\n")
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            main = tree.project / "firmware/waveshare/main"
            tree.write(main / "gen3_icons.c", icons("Digital_Glyph_Green_RGB_2026.svg"))
            tree.objects["esp-idf/main"] += ["gen3_icons.c"]
            tree.sources["gen3_icons.c"] = main / "gen3_icons.c"
            tree.build_with(placed=["esp-idf/main/libmain.a(app.c.obj)", "esp-idf/main/libmain.a(gen3_icons.c.obj)"])
            text = tree.generate()
            self.assertIn("* Official app logos embedded in the gen3 icons", text)
            self.assertIn("not covered by this project", text)
            self.assertIn("WhatsApp is a trademark of its owner", text)

            tree.write(main / "gen3_icons.c", icons("Some_Other_Logo.svg"))
            with self.assertRaisesRegex(ValueError, "embeds the logo Some_Other_Logo.svg, which no reviewed package"):
                tree.generate()

    def test_project_code_is_not_a_font(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            tree.build_with(placed=["esp-idf/main/libmain.a(app.c.obj)"])
            text = tree.generate()
            self.assertNotIn("Liberation", text)
            self.assertNotIn("Orbitron", text)

    def test_spdx_without_known_text_is_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree = Tree(Path(tmp))
            tree.write(tree.sources["b.c"], THIRD_MIT.replace("MIT", "Zlib"))
            tree.build_with(placed=["esp-idf/xtensa/libxtensa.a(b.c.obj)"])
            with self.assertRaisesRegex(ValueError, "no licence text for SPDX Zlib"):
                tree.generate()


if __name__ == "__main__":
    unittest.main()
