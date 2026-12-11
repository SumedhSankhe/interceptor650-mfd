# Core dump tools

Two tools keep a crash decodable. A core dump is decoded against the ELF of the exact build that crashed; a different ELF gives wrong frames and no error. The first tool keeps the ELF, the second decodes and checks it. Both are read-only. Background on the dump itself: [log-download.md](log-download.md), section "Reading a crash dump".

## 1. Archive every build you flash

```sh
export MFD_ARCHIVE_DIR=~/mfd-archive        # or pass the folder as the second argument
firmware/build.sh live
firmware/archive-build.sh live
```

`firmware/archive-build.sh <variant> [dest]` copies `interceptor650_mfd.elf`, `interceptor650_mfd.bin` and `mfd-build-manifest.json` from `firmware/waveshare/builds/<variant>/` to one folder and prints it:

```text
<dest>/<variant>-<version>-<first 8 hex of the ELF SHA-256>/
    interceptor650_mfd.elf
    interceptor650_mfd.bin
    mfd-build-manifest.json
```

For example `live-v0.1.1-5-ga254ca1da23c-2c219ee8/`. It checks the ELF and the app image against the SHA-256 values in the manifest before and after copying.

- The destination must be outside the git checkout (an ELF is about 20 MB and is never committed); the script refuses one inside it.
- An existing archive folder is not overwritten unless its three files are identical (then it reports that and succeeds).
- With no `dest` and no `MFD_ARCHIVE_DIR` it stops with a message.

`firmware/build.sh` is unchanged; run the script after the build.

## 2. Decode a dump

```sh
python -m esptool --chip esp32s3 -p <port> read-flash 0x620000 0x40000 coredump.bin
python tools/coredump/decode.py coredump.bin --archive "$MFD_ARCHIVE_DIR"
```

The input is either a raw read of the whole `coredump` partition (0x620000, 0x40000 B, trailing 0xFF) or an exact-size `CDnnnnn.BIN` copy. Keep dumps outside the repository: they hold task stacks.

What it does:

1. An all-0xFF file prints `no dump` and exits 0.
2. It trims the file to the length in the first four bytes (little endian) and rejects a length of 0, a length larger than the file, or one larger than 256 KiB, with one error line.
3. The dump is an ELF core file. Its `ESP_CORE_DUMP_INFO` note holds the first 9 hex characters of the SHA-256 of the application ELF. With `--archive DIR` the tool hashes `DIR/*/interceptor650_mfd.elf` and picks the one that starts with them; with `--elf PATH` it checks that file. It does not decode against an ELF that does not match.
4. It runs `esp-coredump info_corefile -t raw` in the pinned container (`espressif/idf:v5.5.6`, needs Docker), or an installed `esp-coredump` with `--local`. The container's "Activating ESP-IDF" text goes to stderr and is not shown unless the decode fails.
5. It saves the full text next to the dump as `<dump name>.decode.txt` (or in `--out DIR`) and prints the exception cause, the crashed task, the PC with function and file:line, and the register values.

Output (shortened; the values are from one decode):

```text
dump: 31492 bytes (file 262144 bytes)
app ELF SHA-256 recorded in the dump: 2c219ee81
ELF: .../interceptor650_mfd.elf (SHA-256 2c219ee819fa9adb..., matches)
full decode: .../coredump.decode.txt
exception: InterruptWDTTimoutCPU0 (0x45)
crashed task: btController
PC: 0x40384da4 i2c_isr_handler_default+20 (/opt/esp/idf/components/driver/i2c/i2c.c:571)
registers: exccause=0x45 ... pc=0x40384da4 ps=0x50624 ... a0=0x403823e0 ...
```

With the wrong ELF it stops and exits 1:

```text
decode.py: ELF MISMATCH: the dump was written by an ELF with SHA-256 starting 2c219ee81, but <path> has SHA-256 4627e34d.... Refusing to decode: a wrong ELF gives wrong frames. Find the ELF of the build that crashed (--archive DIR).
```

If `--archive` finds nothing, the build that crashed was not archived; the error says so.

## Dumps saved on the card

A summary of the dump and a copy of it on the SD card (`CDnnnnn.BIN`) are being added on another branch. The decode tool accepts those files as they are; they are the exact dump size, so no trimming is needed.

## Tests

```sh
python -I -m unittest discover -s tools/coredump -p "test_*.py"
python -I -m unittest discover -s firmware -p "test_archive_build.py"
```

The decode tests use synthetic bytes and a canned decode text; they need neither Docker nor a real ELF. The archive tests build a fake `builds/<variant>/` tree and need bash.
