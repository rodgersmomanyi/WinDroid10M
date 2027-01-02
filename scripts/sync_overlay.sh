#!/usr/bin/env bash
# Syncs small Windows drivers, ARM32 forwarders, built-in W10M apps, and small Windows patch DLLs
# from work/build/ into app/overlay/, so they are bundled directly inside the APK and synced to the
# Windows drive on boot without requiring users to re-download the ~670 MB windows.w10p image.
set -euo pipefail

W="$(cd "$(dirname "$0")/.." && pwd)"
cd "$W"

OUT="$W/app/overlay"
MAX_TOTAL_MB=15

rm -rf "$OUT"
mkdir -p "$OUT/Windows/System32" "$OUT/Windows/SysArm32/forwarders" "$OUT/Programs/W10M"

copied=0
copy_file() {
  local src="$1" dst="$2"
  if [[ ! -f "$src" ]]; then
    echo "[overlay] WARNING: missing $src (skipped)" >&2
    return 0
  fi
  mkdir -p "$(dirname "$dst")"
  cp -f "$src" "$dst"
  copied=$((copied + 1))
}

# Project-built Windows drivers
copy_file "work/build/driver/pntd3d.dll"             "$OUT/Windows/System32/pntd3d.dll"
copy_file "work/build/driver/arm/pntd3d.dll"         "$OUT/Windows/SysArm32/pntd3d.dll"
copy_file "work/build/kernel-snd/pntspeaker.dll"     "$OUT/Windows/System32/pntspeaker.dll"
copy_file "work/build/driver/microphone/pntmic.dll"  "$OUT/Windows/System32/pntmic.dll"
copy_file "work/build/driver/aac/pntaac.dll"         "$OUT/Windows/System32/pntaac.dll"
copy_file "work/build/driver/aac/arm/pntaac.dll"     "$OUT/Windows/SysArm32/pntaac.dll"
copy_file "work/build/driver/camera/pntcamera.dll"   "$OUT/Windows/System32/pntcamera.dll"
copy_file "work/build/driver/camera/arm/pntcamera.dll" "$OUT/Windows/SysArm32/pntcamera.dll"
copy_file "work/build/driver/video/pntvideo.dll"     "$OUT/Windows/System32/pntvideo.dll"
copy_file "work/build/driver/video/arm/pntvideo.dll" "$OUT/Windows/SysArm32/pntvideo.dll"
copy_file "work/build/driver/wifi-join/pntwifi.dll"  "$OUT/Windows/System32/pntwifi.dll"

# Project-built ARM32 forwarder DLLs
if [[ -d "work/build/driver/forwarders" ]]; then
  for dll in work/build/driver/forwarders/*.dll; do
    [[ -f "$dll" ]] || continue
    copy_file "$dll" "$OUT/Windows/SysArm32/forwarders/$(basename "$dll")"
  done
fi

# Small Windows patch DLLs (e.g. VideoSinkOTA.dll for Windows Camera on existing images)
if [[ -d "work/build/add/Windows" ]]; then
  while IFS= read -r -d '' f; do
    rel="${f#work/build/add/}"
    copy_file "$f" "$OUT/$rel"
  done < <(find work/build/add/Windows -type f -print0)
fi

# Project-built W10MApps service & 6 built-in apps
copy_file "work/build/w10m-apps/setup.exe" "$OUT/Programs/W10M/setup.exe"
# Goes into the folders of Windows Phone 8 apps (Xap.kt reads it from the APK)
copy_file "work/build/driver/phone8/AgHostSvcs.dll"  "$OUT/Programs/W10M/Phone8/AgHostSvcs.dll"
for app_dir in work/build/w10m-apps/W10M.*; do
  [[ -d "$app_dir" ]] || continue
  while IFS= read -r -d '' f; do
    rel="${f#work/build/w10m-apps/}"
    copy_file "$f" "$OUT/Programs/W10M/$rel"
  done < <(find "$app_dir" -type f -print0)
done

total_bytes="$(find "$OUT" -type f -exec stat -f '%z' {} + 2>/dev/null | awk '{s+=$1} END {print s+0}' || \
  find "$OUT" -type f -exec stat -c '%s' {} + | awk '{s+=$1} END {print s+0}')"
total_kb=$(( (total_bytes + 1023) / 1024 ))
echo "[overlay] synced $copied files (${total_kb} KB) into app/overlay/"

if (( total_bytes > MAX_TOTAL_MB * 1024 * 1024 )); then
  echo "[overlay] WARNING: app/overlay/ exceeds ${MAX_TOTAL_MB} MB (${total_kb} KB)" >&2
fi
