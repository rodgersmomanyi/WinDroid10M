#!/usr/bin/env bash
# build.sh OUT.dll [arm]: pntaac.dll, open-source AAC Audio ReMuxer + Decoder MFT (main.cpp + FAAD2).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; W="${W:-$(cd "$HERE/../../.." && pwd)}"; ROOT="${ROOT:-$W/work/rootfs/core/c}"
LLVM="${LLVM:-/opt/homebrew/opt/llvm@22/bin}" LLD="${LLD:-/opt/homebrew/opt/lld@22/bin}"
ARM="${2:-}"
if [[ "$ARM" == "arm" ]]; then
    TARGET="thumb-windows-gnu"; MACHINE="arm"; SYSDIR="SysArm32"
else
    TARGET="aarch64-windows-gnu"; MACHINE="arm64"; SYSDIR="System32"
fi
O="$(mktemp -d)"; trap 'rm -rf "$O"' EXIT
libs=(); objects=()
for d in kernelbase ntdll; do
    python3 -I "$HERE/../../tools/pe.py" "$ROOT/Windows/$SYSDIR/$d.dll" > "$O/$d.def"
    "$LLVM/llvm-dlltool" -m "$MACHINE" -d "$O/$d.def" -l "$O/$d.lib"; libs+=("$O/$d.lib")
done
FAAD="$HERE/third_party/faad2"
for f in "$FAAD"/libfaad/*.c; do
    base="$(basename "$f" .c)"
    [[ "$base" != "drm_dec" ]] || continue
    zig cc -target "$TARGET" -O2 -DHAVE_CONFIG_H "-I$FAAD" "-I$FAAD/include" "-I$FAAD/libfaad" -fno-stack-protector -w -c -o "$O/faad_$base.obj" "$f"
    objects+=("$O/faad_$base.obj")
done
files=(main); [[ "$ARM" != "arm" ]] || files=(main arm)
for f in "${files[@]}"; do
    zig c++ -target "$TARGET" -O2 -std=c++20 "-I$FAAD/include" -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-stack-protector -fcheck-new -Wall -Wno-unknown-pragmas -c -o "$O/$f.obj" "$HERE/$f.cpp"
    objects+=("$O/$f.obj")
done
"$LLD/lld-link" /nologo "/machine:$MACHINE" /dll /entry:DllMain /nodefaultlib /opt:ref /Brepro /export:DllGetClassObject,PRIVATE /export:DllCanUnloadNow,PRIVATE "/out:$1" "${objects[@]}" "${libs[@]}"
rm -f "${1%.dll}.lib"
