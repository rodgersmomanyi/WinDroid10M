# Building

The Android app and the kernel build on macOS and Linux from this repository alone. The programs that run inside Windows and the pack
of the Windows files need the packages of Windows 10 Mobile as well: [The Windows image](windows-image.md).

## What is needed

| | |
| --- | --- |
| Android SDK | platform 36, build-tools 36, NDK 28.2.13676358 |
| JDK | 21 |
| CMake, Ninja | CMake 3.20 or later |
| Rust | 1.85 or later, with `rustup target add aarch64-linux-android` |

```
sdkmanager "platforms;android-36" "build-tools;36.0.0" "ndk;28.2.13676358"
export ANDROID_HOME=…                                  # the SDK
export ANDROID_NDK_HOME=$ANDROID_HOME/ndk/28.2.13676358
```

## The app

```
kernel/scripts/build.sh                 # the kernel, into work/build/kernel; a few minutes the first time
cd app
./gradlew assembleRelease               # app/build/outputs/apk/release/WinDroid-release.apk
adb install -r build/outputs/apk/release/WinDroid-release.apk
```

Gradle builds the Rust parts by itself. Without a pack at `work/pack/core.w10p` the APK has no Windows in it, and says so while it is
being built; the app then asks for a pack on the phone. With one, the pack becomes part of the APK. Such an APK contains Microsoft's
files: it is for your own phone and must not be passed on.

| Property (`-P…`) | Meaning |
| --- | --- |
| `w10m.pack=FILE` | the pack to put in; empty for none |
| `w10m.kernel=DIR` | the folder with `pocketnt` and `pntgpu`, default `work/build/kernel` |
| `w10m.suffix=.dev` | another application id, to have two installed side by side |
| `w10m.build=DIR` | another folder for the output |

## Tests

```
for c in crates/*/; do cargo test --locked --manifest-path "$c/Cargo.toml"; done     # no device
kernel/tests/run.sh                                                                  # an Android device and a drive of Windows
```

`kernel/tests/run.sh` runs small Windows programs on the kernel and compares what they print with `kernel/tests/expected`. Its head and
that of `kernel/scripts/vm.sh` say how the device is prepared.

## Signing

Android takes an update only if it is signed with the key of the version before, so there is one key for the project.

- Gradle signs with the debug key of your computer. That is fine for your own phone, but such a build cannot replace a released one,
  or the other way round, without uninstalling, which deletes Windows with all its files.
- `scripts/sign_apk.sh IN.apk OUT.apk` signs with the project's key. The keystore and its password are not in the repository; the
  script says where it looks for them.
- `scripts/signing-lineage.bin` is Android's proof of rotation from the key used until 0.7.2 to the present one. It lets old
  installations take new versions, and contains certificates only, no private key.
- Releases have signature scheme 3 only, because the proof needs it. Android 9 is the first that knows it: Android 8.1 takes a build with Gradle's
  debug key, but no release. Scheme 2 beside it would need the key used until 0.7.2 for every release. An APK signed in the script's way with two
  test keys went onto Android 9, 10, 11, 12 and 16, anew and over one with the older key; Android 8.1 refused it
  (`INSTALL_PARSE_FAILED_NO_CERTIFICATES`) [measured].
- If you publish a changed version, use another application id, name and icon.

## GitHub Actions

| Workflow | When | What |
| --- | --- | --- |
| [`apk.yml`](../.github/workflows/apk.yml) | push to `main`, tags `v*`, pull requests, by hand | builds kernel and app **without Windows files**, checks that there are none in the APK, signs it, and keeps it with its SHA-256 as the run's artifact; a tag also makes a release |
| [`test.yml`](../.github/workflows/test.yml) | every push and pull request | unit tests of the crates, syntax of the scripts, and that neither Microsoft's files nor keys are in the tree |

Two repository secrets hold the key. Without them, as in a fork, a key made for that run signs the APK, and a tag makes no release.

```
base64 < windroid.jks | gh secret set ANDROID_KEYSTORE
gh secret set ANDROID_KEYSTORE_PASSWORD < password
```

To release a version: raise `versionCode` and `versionName` in `app/build.gradle.kts`, write it into [CHANGELOG.md](../CHANGELOG.md),
then `git tag v0.7.3 && git push origin v0.7.3`. Begin each entry with a few words in bold and a colon: the app's update dialog shows
only those, of the first five entries (`scripts/release_notes.sh v0.7.3 --plain`). If `crates/w10m-image` has changed but the published
image is still right, say so in `IMAGE_CHECKED_AT` of `scripts/detect_image_update.sh`, or the app will look for an image that is not there.
