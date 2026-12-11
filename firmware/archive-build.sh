#!/usr/bin/env bash
# Copy a finished build into an archive folder so the ELF of every image you flash is kept, because a
# core dump is decoded only against the ELF of the exact build that crashed (tools/coredump/decode.py).
#
#   firmware/archive-build.sh <variant> [dest]
#
# Copies interceptor650_mfd.elf, interceptor650_mfd.bin and mfd-build-manifest.json from
# firmware/waveshare/builds/<variant>/ to <dest>/<variant>-<version>-<first 8 hex of the ELF SHA-256>/,
# checks the copies against the SHA-256 values in the manifest and prints the folder.
#   dest              defaults to $MFD_ARCHIVE_DIR; one of the two is required
#   MFD_BUILDS_DIR    read builds/<variant>/ from here instead of firmware/waveshare/builds (tests)
# Refuses a destination inside the git checkout (ELFs are about 20 MB and are never committed), and
# refuses to overwrite an existing archive folder unless its three files are identical. See
# docs/coredump-tools.md.
set -euo pipefail

usage() { sed -n '2,/^set -euo/p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; }
die() { echo "archive-build.sh: $*" >&2; exit 1; }

case "${1:-}" in
  ""|-h|--help) usage; exit 2 ;;
esac
variant=$1
dest=${2:-${MFD_ARCHIVE_DIR:-}}
[[ -n "$dest" ]] || die "no destination: pass a folder or set MFD_ARCHIVE_DIR"
[[ "$variant" =~ ^[A-Za-z0-9_-]+$ ]] || die "invalid variant name '$variant'"

repo=$(cd "$(dirname "$0")/.." && pwd)
build_dir=${MFD_BUILDS_DIR:-$repo/firmware/waveshare/builds}/$variant
manifest=$build_dir/mfd-build-manifest.json
elf=$build_dir/interceptor650_mfd.elf
app=$build_dir/interceptor650_mfd.bin
[[ -f "$manifest" ]] || die "no manifest $manifest (build the variant first: firmware/build.sh $variant)"
[[ -f "$elf" ]] || die "missing $elf"
[[ -f "$app" ]] || die "missing $app"

py=
for c in python3 python; do
  if "$c" -c 'pass' >/dev/null 2>&1; then py=$c; break; fi
done
[[ -n "$py" ]] || die "python is required to read the manifest"

# The destination must not be inside the git checkout this script belongs to (or any checkout).
toplevel=$(git -C "$repo" rev-parse --show-toplevel)
resolved=$("$py" -I - "$dest" "$toplevel" <<'PY'
import os, subprocess, sys
dest, top = (os.path.realpath(p) for p in sys.argv[1:3])
def inside(path, root):
    path, root = os.path.normcase(path), os.path.normcase(root)
    return path == root or path.startswith(root.rstrip(os.sep) + os.sep)
probe = dest
while not os.path.isdir(probe):
    probe = os.path.dirname(probe)
bad = inside(dest, top)
if not bad:
    r = subprocess.run(["git", "-C", probe, "rev-parse", "--show-toplevel"], capture_output=True, text=True)
    bad = r.returncode == 0 and bool(r.stdout.strip())
if bad:
    sys.exit(3)
print(dest)
PY
) || die "destination '$dest' is inside a git checkout; ELFs must not be committed. Use a folder outside the repository."
dest=$resolved

# version, commit, dirty, ELF and app SHA-256 from the manifest (tab separated; the version is made path-safe)
IFS=$'\t' read -r version commit dirty elf_sha app_sha < <("$py" -I - "$manifest" <<'PY' | tr -d '\r'
import json, re, sys
m = json.load(open(sys.argv[1], encoding="utf-8"))
src, out = m.get("source", {}), m.get("outputs", {})
version = src.get("version") or m.get("app_desc", {}).get("version") or "unknown"
fields = [re.sub(r"[^A-Za-z0-9._-]", "_", version), str(src.get("commit") or "unknown"),
          "dirty" if src.get("dirty") else "clean",
          out.get("elf", {}).get("sha256", ""), out.get("app", {}).get("sha256", "")]
print("\t".join(fields))
PY
) || die "cannot read $manifest"
[[ "$elf_sha" =~ ^[0-9a-f]{64}$ && "$app_sha" =~ ^[0-9a-f]{64}$ ]] || die "manifest has no valid ELF/app SHA-256"

hash_of() { sha256sum < "$1" | cut -d' ' -f1; }
[[ "$(hash_of "$elf")" == "$elf_sha" ]] || die "$elf does not match the manifest SHA-256 ($elf_sha); rebuilt since the manifest was written?"
[[ "$(hash_of "$app")" == "$app_sha" ]] || die "$app does not match the manifest SHA-256 ($app_sha); rebuilt since the manifest was written?"

target=$dest/$variant-$version-${elf_sha:0:8}
if [[ -e "$target" ]]; then
  same=1
  for f in interceptor650_mfd.elf interceptor650_mfd.bin mfd-build-manifest.json; do
    [[ -f "$target/$f" ]] && cmp -s "$build_dir/$f" "$target/$f" || same=0
  done
  [[ $same == 1 ]] || die "$target already exists with different contents; not overwriting"
  echo "archive-build.sh: already archived, identical" >&2
  printf '%s\n' "$target"
  exit 0
fi

mkdir -p "$dest"
tmp=$(mktemp -d "$dest/.archive-build.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cp "$elf" "$tmp/interceptor650_mfd.elf"
cp "$app" "$tmp/interceptor650_mfd.bin"
cp "$manifest" "$tmp/mfd-build-manifest.json"
[[ "$(hash_of "$tmp/interceptor650_mfd.elf")" == "$elf_sha" ]] || die "copy of the ELF failed verification"
[[ "$(hash_of "$tmp/interceptor650_mfd.bin")" == "$app_sha" ]] || die "copy of the app image failed verification"
cmp -s "$manifest" "$tmp/mfd-build-manifest.json" || die "copy of the manifest failed verification"
mv "$tmp" "$target"
trap - EXIT
echo "archive-build.sh: $variant $version commit=${commit:0:12} $dirty elf=${elf_sha:0:16} app=${app_sha:0:16}" >&2
printf '%s\n' "$target"
