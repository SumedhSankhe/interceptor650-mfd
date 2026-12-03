"""Run in a network-isolated Linux container with esp-emu 1.3.0 and /out artifacts."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("image")
parser.add_argument("cases", nargs="+", help="depth,core,verify,load; baseline uses mode as depth")
parser.add_argument("--output", type=Path, default=Path("/out"))
parser.add_argument("--emulator", default="/emu/esp-emu")
parser.add_argument("--skip-bootloader", action="store_true", help="ELF association diagnostic only")
parser.add_argument("--seconds", type=int, default=24)
args = parser.parse_args()
root = args.output.resolve()
logs = root / "runs75"
logs.mkdir(exist_ok=True)
for case in args.cases:
    settings = bytes(map(int, case.split(",")))
    assert len(settings)==4
    stem = args.image + "-" + case.replace(",", "-")
    if args.skip_bootloader: stem += "-direct"
    attempt = 1
    while (log := logs / f"{stem}-{attempt}.log").exists():
        attempt += 1
    with tempfile.TemporaryDirectory() as tmp:
        flash = Path(tmp)/"flash.bin"
        shutil.copyfile(root/(args.image+".bin"),flash)
        with flash.open("r+b") as f:
            f.seek(0xf00000)
            f.write(settings)
        cmd=[args.emulator,"--chip","esp32s3","--firmware",str(flash),"--elf",
             str(root/(args.image+".elf")),"--psram-size","8M","--timeout",f"{args.seconds}s","--log-color","never"]
        if args.skip_bootloader: cmd.append("--skip-bootloader")
        with subprocess.Popen(cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,errors="replace") as proc, log.open("w") as f:
            for line in proc.stdout:
                f.write(line)
                if line.startswith(("RESULT","LOAD")):
                    print(stem,line.strip(),flush=True)
                if "BENCH_DONE" in line:
                    proc.terminate()
                    break
    if "BENCH_DONE" not in log.read_text(errors="replace"):
        print("INCOMPLETE",log.name,flush=True)
