#!/usr/bin/env bash
# Signs an APK with the project's key: sign_apk.sh IN.apk OUT.apk
#
#   WINDROID_KEYSTORE       the key (PKCS #12), alias "windroid"; default ~/.windroid-signing/windroid.jks
#   WINDROID_KEYSTORE_PASS  a file with its password; default: "password" beside the key
#   WINDROID_LINEAGE        the proof that this key follows the one used until 0.7.2; default: signing-lineage.bin beside this script
#
# Android takes an update only from the key of the version before. The proof lets it take one from the first key to this
# one, so an old installation keeps its Windows; it holds no secret. Whoever loses the key cannot update the app any more.
# Only signature scheme 3 can carry the proof. Android 9 and later have it: Android 8.1 does not install what is signed here.
set -euo pipefail
[[ $# = 2 && -f "$1" ]] || { sed -n '2,6s/^# \{0,1\}//p' "$0" >&2; exit 2; }
KEY="${WINDROID_KEYSTORE:-$HOME/.windroid-signing/windroid.jks}" DIR="$(dirname "${WINDROID_KEYSTORE:-$HOME/.windroid-signing/windroid.jks}")"
PASS="${WINDROID_KEYSTORE_PASS:-$DIR/password}" LINEAGE="${WINDROID_LINEAGE:-$(cd "$(dirname "$0")" && pwd)/signing-lineage.bin}"
[[ -f "$KEY" && -f "$PASS" ]] || { echo "no key: $KEY" >&2; exit 1; }
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
BT="$(ls -d "$SDK"/build-tools/* | sort -V | tail -1)"
follows=(); [[ ! -f "$LINEAGE" ]] || follows=(--lineage "$LINEAGE")
"$BT/apksigner" sign --ks "$KEY" --ks-key-alias windroid --ks-pass "file:$PASS" ${follows[@]+"${follows[@]}"} \
  --min-sdk-version 31 --rotation-min-sdk-version 28 --v1-signing-enabled false --v2-signing-enabled false --out "$2" "$1"
rm -f "$2.idsig"
"$BT/apksigner" verify --min-sdk-version 31 --print-certs "$2" | sed -n 's/^Signer #1 certificate SHA-256 digest: /[sign] /p'
