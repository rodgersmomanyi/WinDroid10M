# WinDroid10M — Project Guide

WinDroid10M is a GPLv3 fork of `WindySha/WinDroid` retaining genuine **Windows 10 Mobile ARM64 (build 10.0.15254)** while making it dramatically more usable on modern Android devices:

1. **In-window Chromium WebApp Engine & W10M Coherence Mode (`tech.rtmhd.windroid10m.web`)**: Live multi-instance pool (up to 6 WebViews) using the phone's up-to-date system Chromium WebView (Chromium 159 on Pixel 7 Pro), AdBlocker, deep-link trap neutralizer, fullscreen landscape video, file upload, WebRTC camera/mic, downloads to `C:\Data\Users\Public\Downloads`, and authentic W10M Dark/Light + Accent chrome. In **Coherence Mode** (on by default), WebApps & Chromium frame cleanly between the real W10M top status bar and bottom `← ⊞ 🔍` nav bar with a W10M Edge-style bottom omnibox and `webapp.exe` lifecycle sync.
2. **Native ARM64 W10M Start-Screen UWP Bridge Apps (`apps/webapp/`)**: Freestanding C++20 ARM64 UWP bridge (`webapp.exe`) compiled in CI via NDK `clang++` + `lld-link` against clean `.def` files and `apps/common/winmd.py` (`winrt.gen.h`). Generates 13 native W10M UWP Start-screen tiles (`Chromium`, `YouTube`, `TikTok`, `Instagram`, `WhatsApp`, `X`, `Spotify`, `Telegram`, `Reddit`, `Facebook`, `Maps+`, `App Store+`, `Live Store`) plus `webapp_template.exe` for pinning custom websites dynamically (`WebAppTilePinner.kt`).
3. **Extended Kernel ↔ Android Bridge (`kernel/src/nt/android.cpp`, `kernel/src/win32k/host.cpp`, `Link.kt`, `Session.kt`)**: Adds `webapp`, `webapp_hide`, `webapp_back`, `webapp_bounds` (`0..400` permille), `store`, and `clip` verbs on `\\.\PNTANDROID` IOCTL `0x222000` and `bridge CLIP` for two-way Android ↔ Windows 10 Mobile clipboard sync.
4. **Quick Dock, App Store+ & 1-Tap Native Provisioning (`QuickDockSheet.kt`, `StoreHubActivity.kt`, `NativeAppProvisioner.kt`)**: Floating Metro drawer + full searchable WebApp catalog (21+ apps), Custom PWA tile pinner, W10M `.appx`/`.xap`/`.msix` sideload hub, and on-device 1-tap provisioning for **Gecko 155** (`Computershik73/gecko-w10m`) and **Live Store** (`https://store.live.net.co/app/580`, fresh signed CDN URL — never bundled in APK).

## Conventions
- Android `namespace` remains `run.w10m.app` so upstream Rust JNI symbols (`Java_run_w10m_app_*`) remain intact.
- Android `applicationId` is `tech.rtmhd.windroid10m` (coexists cleanly alongside upstream `run.w10m.app`).
- `imageRepo = "WindySha/WinDroid"`, `imageTag = "v0.7.6"`, `imageAsset = "windows.w10p"` (upstream hosts `windows.w10p` on `v0.7.6`).
- Persistent APK signing via GitHub secrets `ANDROID_KEYSTORE` and `ANDROID_KEYSTORE_PASSWORD` (alias `windroid10m`, `--min-sdk-version 31`) so future CI APKs update in-place without wiping Windows 10 Mobile. Local backup lives outside the repo.
- Pure Android SDK 36 UI only (no `androidx` dependencies, no `@JavascriptInterface` for R8 safety).
- Do NOT commit compiled `.exe` binaries, keystores, passwords, or third-party app binaries (`LiveStore-Ammonium*.appxbundle`, `Gecko*.appx`) into git.
- All `.sh` and `.yml` files must use Unix LF line endings.
