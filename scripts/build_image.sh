#!/usr/bin/env bash
# Makes the pack of the Windows files, work/pack/core.w10p, from the packages of Windows 10 Mobile (docs/windows-image.md):
#
#   build_image.sh [PROFILE]     PROFILE: core (default) or full, see crates/w10m-image/profiles
#
# In: work/cabs/<package>/, one unpacked cab each, and FEATURES, the directory with the *FM.xml. Nothing is downloaded.
# The steps: the packages' files in one tree, for the import libraries; this project's programs for Windows, linked against
# them; the accounts, once, on an Android device; the drive, with its registry; the pack.
# Needs Rust, zig 0.17.1, LLVM and lld 22 (LLVM, LLD: their bin folders) and python3. The profiles name the checksums of the programs
# that were tested: another version of a compiler makes other files, and the build then says which one differs.
set -euo pipefail
W="$(cd "$(dirname "$0")/.." && pwd)"; cd "$W"
profile="${1:-core}" CABS="${CABS:-work/cabs}"
FEATURES="${FEATURES:-work/features}"
export LLVM="${LLVM:-/opt/homebrew/opt/llvm@22/bin}" LLD="${LLD:-/opt/homebrew/opt/lld@22/bin}"
[[ -d "$CABS" && -d "$FEATURES" ]] || { echo "the unpacked packages are missing: $CABS, $FEATURES (docs/windows-image.md)" >&2; exit 1; }

echo "[image] the packages' files in one tree"
tree=work/build/dlls
if [[ ! -f "$tree/complete" ]]; then
  rm -rf "$tree"; mkdir -p "$tree/Windows"
  # Links or clones: read only, and no second copy of 2 GB
  copy=(cp -lR); [[ "$(uname)" != Darwin ]] || copy=(cp -cR)
  for package in "$CABS"/*[Mm]ain[Oo][Ss]*/ "$CABS"/Microsoft.*/; do
    for dir in "$package"*/[Ww]indows/; do
      [[ ! -d "$dir" ]] || "${copy[@]}" "$dir." "$tree/Windows/" 2> /dev/null || true # a file that is there already stays
    done
  done
  touch "$tree/complete"
fi
export ROOT="$W/$tree"

echo "[image] this project's programs for Windows"
mkdir -p work/build/driver/arm work/build/driver/camera/arm work/build/driver/video/arm work/build/driver/forwarders work/build/driver/microphone work/build/driver/aac/arm work/build/kernel-snd
kernel/driver/umd/build.sh work/build/driver/pntd3d.dll & a=$!
kernel/driver/speaker/build.sh work/build/kernel-snd/pntspeaker.dll & b=$!
kernel/driver/camera/build.sh work/build/driver/camera/pntcamera.dll & c=$!
kernel/driver/forwarders/build.sh work/build/driver/forwarders & d=$!
kernel/driver/camera/build.sh work/build/driver/camera/arm/pntcamera.dll arm & e=$!
kernel/driver/umd/build.sh work/build/driver/arm/pntd3d.dll arm & f=$!
kernel/driver/microphone/build.sh work/build/driver/microphone/pntmic.dll & g=$!
kernel/driver/video/build.sh work/build/driver/video/pntvideo.dll & h=$!
kernel/driver/video/build.sh work/build/driver/video/arm/pntvideo.dll arm & i=$!
kernel/driver/aac/build.sh work/build/driver/aac/pntaac.dll & j=$!
kernel/driver/aac/build.sh work/build/driver/aac/arm/pntaac.dll arm & k=$!
wait $a; wait $b; wait $c; wait $d; wait $e; wait $f; wait $g; wait $h; wait $i; wait $j; wait $k
python3 apps/build.py
python3 apps/image.py --browser

cargo build --release --locked --manifest-path crates/w10m-image/Cargo.toml
cargo build --release --locked --manifest-path crates/w10m-pack/Cargo.toml
image=crates/w10m-image/target/release/w10m-image

if [[ ! -f crates/w10m-image/accounts.tsv ]]; then
  cat >&2 <<'M'
[image] crates/w10m-image/accounts.tsv is missing: the accounts of Windows, which Windows' own DLLs make, once, on an Android
        device with the kernel and a drive without accounts:
          w10m-image build --profile … --without-accounts --out work/rootfs/bare
          kernel, and work/rootfs/bare/c as c, into a folder of the device; then crates/w10m-image/guest/provision.sh FOLDER
M
  exit 1
fi

echo "[image] the drive"
out="work/rootfs/$profile"
"$image" build --cabs "$CABS" --features "$FEATURES" --profile "crates/w10m-image/profiles/$profile.toml" --out "$out" --replace
"$image" verify "$out/c"

echo "[image] the pack"
mkdir -p work/pack
crates/w10m-pack/target/release/w10m-pack pack "$out" "work/pack/$profile.w10p" --codec "${CODEC:-lzma}" \
  --skip report.json,attributes.tsv,absent.tsv,security.tsv --attributes "$out/attributes.tsv"
ls -l "work/pack/$profile.w10p"
