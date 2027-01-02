#!/usr/bin/env bash
# build.sh OUT.dll: our AgHostSvcs.dll for apps of Windows Phone 8 (main.cpp), for ARM32 programs. As driver/camera/build.sh. What
# Windows' own file exports and this one does not do itself is a forward to that, by its whole path and with the same ordinals.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; W="${W:-$(cd "$HERE/../../.." && pwd)}"; ROOT="${ROOT:-$W/work/rootfs/core/c}"
LLVM="${LLVM:-/opt/homebrew/opt/llvm@22/bin}" LLD="${LLD:-/opt/homebrew/opt/lld@22/bin}"
O="$(mktemp -d)"; trap 'rm -rf "$O"' EXIT
python3 -I "$HERE/../../tools/pe.py" "$ROOT/Windows/SysArm32/kernelbase.dll" > "$O/kernelbase.def"
"$LLVM/llvm-dlltool" -m arm -d "$O/kernelbase.def" -l "$O/kernelbase.lib"
python3 -I "$HERE/exports.py" "$ROOT/Windows/SysArm32/AgHostSvcs.dll" > "$O/AgHostSvcs.def"
zig c++ -target thumb-windows-gnu -O2 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-stack-protector -Wall -c -o "$O/main.obj" "$HERE/main.cpp"
"$LLD/lld-link" /nologo /machine:arm /dll /entry:DllMain /nodefaultlib /opt:ref /Brepro "/def:$O/AgHostSvcs.def" "/out:$1" "$O/main.obj" "$O/kernelbase.lib"
rm -f "${1%.dll}.lib"
