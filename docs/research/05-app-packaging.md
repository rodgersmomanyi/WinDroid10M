# 05 Compressing the system files, and the Android app around them

**English** · [简体中文](05-app-packaging.zh-CN.md)

Code: `crates/w10m-pack` (packer, unpacking library, command line) and `app/` (the Kotlin app). The input is `work/rootfs/core`
(see `01-image.md`).

Marks: [measured] run on the host or in the virtual machine; [policy] from reading Android 16's SELinux policy, AOSP or official
documentation; [inferred] no direct evidence.
Virtual machine: Android 16, 6 cores, 6 GB, 4 KB pages. **SELinux is not enabled on it, and app processes have no seccomp
filter**, so conclusions about the sandbox cannot be confirmed on it (section 6 explains this point by point).

## 1. Conclusions

| | core |
|---|---|
| Original files | 7549, 2015.1 MB |
| Pack | **430.2 MB (21.35%)** |
| Release APK | **432.3 MB** (412 MiB) |
| First unpacking inside the app (virtual machine, 6 threads) | 325 s, peak memory 1.18 GB |
| Space used after installation | APK 432 MB + files about 2.0 GB |

- Format: a context mixing (CM) coder of our own, with reversible transforms for PE files, deduplication of content, and appx
  packages taken apart. It is another 13.6% smaller than LZMA2 after the same treatment, and 29.8% smaller than `xz -9e`.
- The price is that the first unpacking takes several minutes. With `--codec lzma` instead, the APK is 68 MB larger and unpacking
  takes only seconds. The goal is the smallest size, so CM is the default.
- All 7549 files are the same as the originals byte for byte after unpacking [measured].
- The app did the unpacking in its own data directory, started the kernel, showed the picture, and passed on touches and keys;
  with the current kernel, the original `cmd.exe` of 15254 ran inside the app [measured].

MB = 10^6 bytes.

## 2. Comparison of compression methods

### 2.1 The whole of core

The host is an M4 with other load on it at the same time, so the times allow only a rough comparison.

| Method | Size, MB | Ratio | Compression | Decompression | Memory for decompression |
|---|---|---|---|---|---|
| tar + `zstd -19 --long=27` | 677.0 | 33.2% | 223 s, 3 threads | 2.1 s, 1 thread | 0.14 GB |
| tar + `zstd --ultra -22 --long=27` | 664.6 | 32.6% | 448 s, 2 threads | 2.2 s, 1 thread | 0.14 GB |
| tar + `xz -9e` | 613.2 | 30.0% | 272 s, 3 threads | 23 s, 1 thread | 0.07 GB |
| w10m-pack, LZMA2 | 498.2 | 24.7% | 161 s, 4 threads | 8.9 s, 4 threads | 0.58 GB |
| **w10m-pack, CM** | **430.2** | **21.4%** | 266 s, 4 threads | 357 s, 4 threads | 0.93 GB |

The full profile with CM: 8928 files, 2976.5 MB → **797.5 MB (26.8%)**, 461 s, 4 threads; the APK is about 800 MB. The ratio is
worse because Office and other apps bring a lot of data that is already compressed. This one was only packed; it was not unpacked
and checked.

CM compresses and decompresses at practically the same speed, about 1.5-2 MB/s per thread. Compression uses 1.5 GB of memory (4
threads).

### 2.2 Single experiments (on samples)

| Experiment | Result |
|---|---|
| Exact deduplication | Saves only about 2%; the cab corpus went from 2697 → 2642 MB |
| 56.7 MB of ARM64 code, xz -9e | 14.84 MB; with ARM64 BCJ 14.02; with our own transform 13.60 |
| 40.8 MB of Thumb code, xz -9e | 14.78 MB; with ARM-Thumb BCJ 14.09; with our own transform 13.78 |
| LZMA → CM after the same transforms (the version with 12 contexts) | ARM64 -17%, Thumb -12%, `.pri` -23%, text -6%, fonts -6% |
| ARM64 and ARM32 files of the same name next to each other | 0.3% (CM) to 8% (LZMA) worse than separated by architecture, so they are separated |
| Blocks of 96 MB instead of 48 MB | No gain (difference < 0.1%) |
| CM statistics tables of 128 MB instead of 64 MB | -1.1% |
| 12 contexts instead of 8 | -0.2% to -1.0%, about 15-20% slower, not adopted |
| Recompressing PNG | 8.7 MB in all after deduplication, of which zlib can reproduce only about 9%; not adopted |

### 2.3 Containers that are already compressed

- appx/appxbundle files are signed and must be restored byte for byte. Taken apart they have 1578 MB of content, most of it PE
  files and resources that can be compressed together with those elsewhere.
- Correction data of the preflate kind is not needed: the streams were all produced by old versions of zlib (before 1.2.6, level
  6, a full flush every 64 KB; the signature files are ordinary level 9). `zlib/` is a patched copy that can reproduce them bit
  for bit. In 63 packages all streams with data descriptors match [measured].
- Packing verifies stream by stream, and what cannot be reproduced is stored as it is: 1.95 MB for core, 31.6 MB for full (mainly
  the Office documents of the retail demo).

## 3. Format

```
block 0 | block 1 | ... | index (LZMA) | trailer of 56 bytes: position and size of the index, SHA-256, "W10MPAK1"
```

- **Blocks**: at most 48 MB of original data each, independent of each other, so they can be unpacked in parallel. core has 45
  blocks. A SHA-256 is stored for each block.
- **Contents**: the units after deduplication. A file is either one content, or is put together from "the skeleton of the
  package + its members".
- **Index**: paths (with their case kept), sizes, CRC-32, Windows attributes, one modification time for all. The index of core is
  107 KB.
- **PE transform** (relies only on the file headers, stores no extra data, does not change the size): the BL/ADRP of ARM64 and the
  BL of Thumb are changed to absolute addresses and arranged as big-endian; instruction fields are reordered; `.pdata` and
  `.reloc` are delta coded.
- **CM**: 8 hashed contexts (chosen by the kind of data), two match models, one long and one short, and three mixing networks. It
  uses only addition, subtraction, multiplication, division and fma, and no maths library, so the result is the same on every
  platform. The two code paths, NEON and ordinary code, produce exactly the same pack [measured].
- The same input gives the same pack, whatever the number of threads [measured].

### The installation

1. Everything is written to `<directory>.part`, and the log `.journal` records the blocks and packages that are done; `syncfs`
   comes before every record.
2. If it is interrupted, the next run carries on from there [measured, resumed after a forced stop inside the app].
3. When it is complete, the directory is renamed to its final name, and `.w10m-image` records the identifier of the image. If the
   identifier is the same, it returns at once.
4. When a new version of the app brings another image, only the files that changed are replaced (`--update`); if the first start
   did not complete, the original state is restored (`--repair`); see section 7.

- Number of threads = min(cores, 60% of available memory ÷ about 200 MB per thread).
- The free space is checked before it begins.
- Attributes are written to `user.nt.attributes`, as PocketNT does; `--attributes` takes the `attributes.tsv` written by the image
  tool (paths relative to the root of the C: drive, 306 entries); if the table has a path that is not in the image, it stops with
  an error.
- `security.tsv` is packed together with `c/`, and is at `files/windows/security.tsv` after unpacking.

## 4. The app sandbox: conclusions and their basis

| Question | Conclusion | Basis |
|---|---|---|
| Where the programs that come with the app can be executed from | Only from `nativeLibraryDir`, the file names must be `lib*.so`, and they must be extracted to disk (`useLegacyPackaging = true`) | [policy] `apk_data_file` has `execute_no_trans`, `app_data_file` does not |
| Mapping PE code from the data directory | Allowed | [policy] `untrusted_app_all app_data_file:file { map execute }` |
| Making a modified file page executable again | Forbidden (`execmod`). Pages that have to be changed are replaced by anonymous memory | [policy] targetSdk ≥ 29 does not have this rule, ≤ 28 does |
| Anonymous executable memory, JIT | Allowed | [policy] `appdomain self:process execmem` |
| Memory shared between processes | memfd; can be writable, executable, and passed over a socket | [policy] `appdomain_tmpfs { read write map execute }` |
| System calls | The filter applies to processes that come from the zygote, and child processes inherit it. `seccomp`, `clone3`, `userfaultfd`, `membarrier` are in the common allow list; `mount`, `chroot`, `setuid`, `clock_settime` and others are forbidden and raise SIGSYS | [policy] bionic's SECCOMP tables |
| Number of child processes | **32 in total for the whole system**; those beyond are killed with SIGKILL | [measured] see below |
| Background | A foreground service of type `specialUse`. `dataSync` and `mediaProcessing` are limited to 6 hours | [measured] system parameter 21600000 ms; unpacking goes on after the screen is turned off and after going back to the home screen |
| Devices with 16 KB pages | Cannot be supported. Windows requires a granularity of 4 KB, and the compatibility mode only solves the alignment of ELF files | The first half [policy]; "the compatibility mode does not change the granularity of mmap" is [inferred] |
| Size of the APK | 432 MB is far below the 4 GB limit of ZIP32; the limits of app stores do not matter for one's own use | The limit itself has not been tested |
| Reading the pack inside the APK | `openFd()` gives the path of the APK, the offset and the length, and the unpacker reads it directly, without copying it first | [measured] provided that `noCompress` is set |

### How the two reference projects handle many processes

| | PocketNT | iDroid |
|---|---|---|
| Guest processes | One Linux child process for each Windows process, each with its own copy of the kernel | iOS processes are child processes of the app too, over a hundred of them |
| How they are created | At the start of the session, before installing the filter and creating threads, a zygote is set aside, which forks and then execs | Leads the user to lift the limit of 32; it cannot run without that |
| App components | One foreground service | A foreground service and a separate `:watch` process |
| targetSdk | 36 | 37 |

PocketNT's way is kept here. Putting Windows processes into components declared with `android:process` would get around the count
of child processes, but each would carry its own ART, and the layout of the address space would be out of our control, so it is
not used [inferred].

### The limit on child processes

With `app/probe`, 40 child processes were started inside the app [measured]:

- The system killed 9 at once, leaving 32; **those killed included the session's main process, which is the oldest**, and all of
  Windows ended with it. The app showed the reason.
- Every Windows process is a child process; then there are the session's main process, the zygote, the GPU and sound.
  `01-image.md` records that core has 51 services that start automatically; even with processes merged, it may still come close to
  32.
- How to lift it: the developer option "Disable child process restrictions" (present in the settings of Android 16), or
  `adb shell settings put global settings_enable_monitor_phantom_procs false`. With this set, all 41 survived [measured].
- The app detects whether the limit is still there (the way of reading it is taken from iDroid), and offers a way to the developer
  options on the screens for unpacking and failure.
- The kernel should let services share svchost as far as possible to keep the number down; there is no reliable way to make sure
  that the main process and the zygote are not killed first.

Other observations [measured]: child processes are in the same cgroup as the app, `/apps/uid_X/pid_Y`, and end together with it
when the app is force-stopped; the `oom_score_adj` of the child processes stays at 0, the value at their start.

### targetSdk

The choice is **36**, with minSdk 27.

- 28 would open up `execve` and `execmod`, but PocketNT's approach does not need them, and a low targetSdk brings a warning at
  installation and may be refused by later systems.
- From 36 on, the back key must use `OnBackInvokedCallback`; this has been dealt with.

### Android 8.1 to 11

Until 0.8.1 the app wanted Android 12. Neither the notes nor the history give a reason; nothing older had been tried. What is different there:

| | Versions | What is done |
|---|---|---|
| `membarrier` is not in the list of system calls for apps | 8, 9 [policy] | The kernel interrupts its threads instead (`barrier_in_all`, 02-kernel.md). Every `svc` in the kernel and the unpacker was compared with bionic's lists for 8.0 to 12: nothing else that they call is missing. A call that Android refuses all the same fails with `ENOSYS`, and the log says so once |
| The sandbox's other rules | 8 to 11 [policy] | Nothing to do: programs from `nativeLibraryDir`, code from the data directory and executable memfd are allowed as on 12 |
| Names of computers | `resnsend`, the command that takes a whole DNS query, since 10 | Before it the older commands of the same socket, `getaddrinfo` and `gethostbyaddr`, so only addresses and names are answered (`dns.cpp`). The C library linked into the kernel is no way out: it asked 0.0.0.0 [measured, 8.1 and 9] |
| The limit on child processes | None before 12 | The page about it is not shown |
| The bars and the camera at the edges of the screen | Before 11 | `Bars.kt` has the old way beside the new one. The measures come from the window itself, because its outermost view uses them up [measured, 9] |
| Bars that the app has hidden | Up to 10 the home key takes that back, and on 8.1 the keyboard too [measured, 8.1 and 9] | The window says it again when that happens and when it is back in front |
| `windowLayoutInDisplayCutoutMode` `always` | 9 and 10 end the app for it [read in `PhoneWindow`] | `shortEdges` there (`values-v30`) |
| A stream's usage and content type, the microphone's source | AAudio has them since 9 | They are looked up when the program runs; a library that names them would not load on 8.1 |
| A font of several files | Since 10 | Before it one file of Windows', and Android's own for Chinese |
| The question whether this is to be the home screen | Since 10 | Before it Android's page for that in the settings |
| The name and the kind of the Wi-Fi network | Since 12 from the network itself | Before it `getConnectionInfo()`, and the kind from the list of networks |
| The process with the phone's GPU | Since 13 | As on 12: the software adapter |
| Drawing without a buffer of corners | SwiftShader 4.1, the graphics of the virtual machines up to 11, draws nothing then [measured] | `w10m-screen` has one |
| Signature scheme 3, which the change of the key needs | Since 9 | Releases have no other, so 8.1 refuses them: see building.md |

Android 8.0 is left out because there was nothing to try it on.

What was run [measured, one virtual machine each with 8.1, 9, 10 and 11, Linux 6.12]: the first start up to the wizard's first page; with a drive whose first
run was finished Start, Calculator, Notes+ with Windows' keyboard, Alarms & Clock, a page over HTTPS in Browser+, Android's keys, the app's own pages
with Android's keyboard, being the home screen (on 8.1 only up to Android's page for it), and turning off. These machines have neither SELinux nor Android's filter for system calls. So
the filter's list of each version was put on by a small program through the property `wrap.run.w10m.app`; SELinux' rules were only read. Not run: a phone, a
Linux older than 6.12, the camera, Wi-Fi, and sound on 8.1 and 9, whose audio service is a dummy in these machines. On 10 and 11 a stream ran.
The kernel's own tests ran under the lists of 8.1, 9, 10 and 12. Ten of 120 failed on 10 and 12, and on 12 with the
kernel from before these changes too, most of them for want of files on the test drive. On 8.1 and 9 a few more lacked a tool of the machine's.

### Alignment of PE files

If the kernel is to map files directly, their file alignment must be 4 KB [measured, core]:

| | File alignment 0x1000 | 0x200 |
|---|---|---|
| ARM32 | 1617 files, 570 MB | 47 files, 34 MB |
| ARM64 | 606 files, 111 MB | **1690 files, 853 MB** |

For files with 0x200, PocketNT keeps another copy aligned to pages (`<root>.images`). If all of them are used, this takes about
0.9 GB more.

## 5. The skeleton of the app

| File | Content |
|---|---|
| `Session.kt` | States: unpacking → starting → running / failed |
| `Windows.kt` | The unpacker and the kernel process, logs, cleaning up leftover processes |
| `Link.kt` | PocketNT's session protocol (abstract socket, memfd frames, lines of text) |
| `Screen.kt` | SurfaceView; hands the changed part of a frame to `crates/w10m-screen` to draw; touch |
| `MainActivity.kt` | Windows' screen, the pages around it, back key (sends `VK_BROWSER_BACK`) |
| `Panel.kt`, `Guide.kt` | The pages in place of Windows: progress, off, errors and retry; Android's limit on processes |
| `SettingsActivity.kt`, `Ask.kt` | The app's settings with the logs; its dialogs |
| `Look.kt` | How all of these look: sizes, colours, fonts and controls of Windows 10 Mobile (section 5.1) |
| `SessionService.kt` | Foreground service; the notification says that it is unpacking, restoring or updating, or that Windows is setting itself up (there is no "Turn off" button then) |

There are no third-party Java dependencies. The kernel's file names are still `libpocketnt.so`, `libpntgpu.so`, `libpntsound.so`,
because the kernel looks for its companions by these names.

```
# 1. Pack. All released packs (from 0.6 on) use --codec lzma; without it the codec is cm: 13% smaller, but much slower to unpack on a phone
cargo build --release --manifest-path crates/w10m-pack/Cargo.toml
crates/w10m-pack/target/release/w10m-pack pack work/rootfs/core work/pack/core.w10p --codec lzma --skip report.json,attributes.tsv,absent.tsv,security.tsv --attributes work/rootfs/core/attributes.tsv

# 2. Build (Gradle calls cargo to build the unpacker)
cd app
export ANDROID_HOME=<directory of the SDK>
JAVA_HOME=$(/usr/libexec/java_home -v 21) ./gradlew assembleDebug assembleRelease
#    -Pw10m.pack=<pack>          default work/pack/core.w10p
#    -Pw10m.kernel=<directory>   default work/build/kernel, containing pocketnt and pntgpu
#    -Pw10m.suffix=.dev          another application id, can be installed beside the official one
#    -Pw10m.build=<directory>    another build directory (with --project-cache-dir as well, two people can build at the same time)

# 3. Install; for development, a program to start once the kernel is ready can be named (debug version only)
adb install -r app/build/outputs/apk/debug/WinDroid-debug.apk
adb shell run-as run.w10m.app sh -c 'echo cmd.exe > files/start'
adb shell run-as run.w10m.app cat files/kernel.log
```

Other commands: `w10m-pack unpack | verify | info [--files]`; tests: `cargo test --release`; for a small image use `--sample 32`.

`app/probe/build.sh screen` builds another stand-in: it sends a test picture over the session protocol and records the input it
receives. With it, colours, stride, position, touch coordinates and keys were checked, and all are correct [measured].

**The virtual machine's GPU has a bug**: when a large bitmap or texture is uploaded in a single call on the silidroid VM's GPU
(Android 16), the picture is fetched from several pages too early and appears shifted sideways (at first seen 4096 bytes early,
later 8192 bytes on a hardware canvas, and 12,288 bytes — 3 pages, 192 px right and 2 rows down — on a single full-frame
`glTexImage2D`/`glTexSubImage2D`).
`crates/w10m-screen` now presents through EGL / OpenGL ES 3.0 into the fixed-size 1440×2560 surface (letting the system
compositor scale it to the view without blurring static frames on resize). There are two ways for the picture to get to the GPU;
`GL_RENDERER` decides. On virtual and software GPUs (`renderer_uses_banded_upload`; the VM calls itself "ANGLE (Apple, …") texture
storage is allocated or orphaned with `glTexImage2D(..., NULL)`, pixel data is uploaded in 128-row `glTexSubImage2D` bands for both full-frame and partial updates
(which stays pixel-exact on the VM [measured]), and a `highp` fragment shader performs the BGRA→RGBX channel swizzle on the GPU
with `eglSwapInterval(0)` (DWM paces frames via the display clock).
On the GPU of a phone the CPU writes the picture, with red and blue already swapped (NEON, non-temporal `stnp` stores for whole
frames), straight into one of three `AHardwareBuffer`s that are textures through `EGLImageKHR`, so that the driver makes no copy
of its own. A change of half the picture or more goes as a whole into the next buffer; a smaller one goes into the buffer that was
drawn last, after its native fence has signalled. The fence cannot be left out: without it 89 of 379 frames carried pixels of the
next one (PowerVR, GPU kept busy) [measured]; a driver that gives none gets a `glFinish` instead. If a buffer cannot be had or
locked, the banded upload takes over.
When EGL/GLES cannot be set up, it falls back automatically to the CPU NEON `ANativeWindow_lock` copy path.
If other code shows the same shift in the virtual machine, suspect a large single GPU upload first.

**The cost of each frame** (virtual machine, 1440×2560, native library compiled for release) [measured]:

| Method | Whole frame changes | 400×300 changes |
|---|---|---|
| Earlier: `copyPixels` to a Bitmap, then drawn with a software canvas and a colour matrix | 6.3-8.6 ms | The same as on the left, always the whole frame |
| CPU fallback: `ANativeWindow_lock` with a dirty rectangle, NEON swaps red and blue, only the changed part is copied | 0.7-2.5 ms | 0.06-0.19 ms |
| Now, in the VM: EGL/GLES 3.0, 128-row banded `glTexSubImage2D` upload + `highp` shader BGRA→RGBX swizzle | 5.2-6.0 ms (VM) | 0.45 ms (VM) |

- Waiting for a free buffer in the CPU path takes another 40-50 ms on the test VM because its display is fixed at 20 Hz
  (`dumpsys SurfaceFlinger --latency` reports a period of 50 ms). With `eglSwapInterval(0)`, the GL path does not block on VSync
  and counts submitted frames rather than displayed ones. Changes that come faster than the display are merged into one.
- VM timings reflect virtualised GPU upload overhead and are not representative of a phone. On a Pixel 10 (PowerVR, a test program
  that draws 60 frames a second with this code) a frame costs the whole process, the driver's threads included, this much CPU time
  [measured]: whole frame 16.9 ms with the banded upload, 7.3 ms with the `AHardwareBuffer`s; 400×300 changed 5.2 and 3.0 ms. The
  pixels that come out are the same. On an Adreno 750 the author measured 8.7 and 1.6 ms for a whole frame.
- The price is memory: each buffer has the size of the picture, 14.7 MB at 1440×2560. The second and third are only allocated
  when whole frames follow each other, but then stay: 29.5 MB more than the banded upload [measured]. All go with the surface, so
  also when the app is in the background.
- In the VM drawing from an `AHardwareBuffer` that has changed takes 4 ms, however little it is [measured], so the banded upload is the
  better way there.
- To look at it: `adb shell setprop log.tag.W10M.frames DEBUG`; the log gets a line every 2 seconds.

When the app starts, it always does a complete boot (`--boot`); the program in `files/start` is started in addition to the boot,
for development.

**Booting inside the app** (2026-12-26, virtual machine, SELinux off, the limit on child processes left at its default)
[measured]:

| Item | Result |
|---|---|
| First start | LZMA test pack, 7547 files unpacked in 7.4 seconds (about 6 minutes for a CM pack), then it booted by itself |
| Services | 25 running, no automatic service missing, stable after about 6 seconds |
| The three gates | `WNF_OS_CRITICAL_BOOT_SERVICES_READY`, `WNF_UMGR_SIHOST_READY`, `WNF_DEVM_PROVISIONING_COMPLETE` were all published by the system |
| Number of processes | At most 23 in the samples taken during the first boot (including the app itself); none was killed by the system |
| Failures peculiar to the sandbox | Only one seen: listening on port 135 was refused; no consequence was seen |
| dwm | In the first test it exited with 0x88980003, the same as under adb shell. With the repaired kernel, HWRPanel.dll put back and the screen fixed at 1440×2560, it loaded 131 modules and win32kbase.sys and stopped at "no display" |


### 5.1 The app's own pages look like Windows

Sizes and colours were read off screenshots of Windows' own Settings and dialogs in the virtual machine, in both themes (1 epx = 3
pixels at 1080 pixels of width) [measured]:

| Part | Value |
|---|---|
| Title bar | 48 epx, #171717 / #F2F2F2 (dark / light), icon 24, title 15 semibold |
| List row | 64 epx, icon 32 in the accent colour, title 15, line below it 13 at 60 %; pressed: 20 % of the text colour |
| Button | 32 epx, 20 % of the text colour, no outline; pressed: 40 % and a little smaller |
| Switch | 44 × 20 epx, outline 2, knob 10; on: accent colour with a white knob; "On" or "Off" to the right, the name above |
| Dialog | As wide as the screen, in the middle, #393939 / #E6E6E6, outline of 1 epx in the accent colour, two buttons of the same width |
| Bar at the bottom | 48 epx, #000000 / #CCCCCC |

- **Colours.** Windows keeps them in `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Control Panel\Theme`: `CurrentTheme` (0 light, 1
  dark), `CurrentAccent`, and the colour in `Themes\<theme>\Accents\<n>\Color`. The kernel reads them at the start and whenever a
  value there is set (`nt/colors.cpp`), and the session host tells the app with a line `t <light> <accent>`. The app keeps the last
  answer, because most of its pages are seen while Windows is off. Until the first answer they are dark and blue, the image's own
  default. A change in Windows' Settings arrives in the app at once [measured].
- **Fonts.** Segoe UI and Microsoft YaHei belong to Microsoft and are not in the APK. The app reads them from the installed drive
  (`Windows\Fonts`); as long as there is none, it uses Android's.
- **The icons** are drawings of our own.
- There is no search button beside Back and Start: the key for it, `VK_BROWSER_SEARCH`, does nothing here (`08-input.md`).

## 6. What is not confirmed yet

These must be confirmed on a real phone with SELinux enabled. `app/probe` was written for this: it runs in place of the kernel and
writes the result of each item to the log.

```
app/probe/build.sh && cd app && gradle installDebug -Pw10m.kernel=work/build/probe
```

| Item | Result in the virtual machine | Why it does not count |
|---|---|---|
| Executing from `nativeLibraryDir` | Works | SELinux is off |
| Mapping code from the data directory, anonymous executable memory, double mapping of a memfd | Works | As above |
| `execmod`, executing files in the data directory | **Works; on a real phone it should fail** | As above |
| The system calls that the kernel uses | Work | There is no seccomp filter. `futex_waitv` is not in the common allow list; do not use it |
| The extended attribute `user.nt.attributes` | Works | A real phone may use f2fs |

PocketNT claims to work on real phones without root, using the same set of mechanisms; this is indirect evidence.

Also:

- The unpacking time has not been measured on a real phone. Each thread is limited by memory latency, and with big and small cores
  mixed it may be clearly slower than the virtual machine's 325 s [inferred]. Throttling from heat has not been measured either.
- Multi-touch is sent with `T` lines (for the format see `08-input.md`); it was checked in the virtual machine by injecting two
  fingers as raw events [measured].
- The display speed has only been measured in the virtual machine with its 20 Hz; the waiting time at 60 Hz on a real phone has
  not been measured.
- The policy of Android 17 has not been looked at.

## 7. A first start that did not complete, and system updates

Both are done by the unpacker. The app runs it before every boot and shows what it says.

### 7.1 Facts

Compared file by file, using the pack's index, on drives that had been booted [measured]:

- Windows **has not rewritten a single file that is in the pack**. It creates about 200 files (89 MB, mostly app frameworks and
  databases) and deletes 31 (under `C:\Data\ProgramData`, used when the apps were installed).
- Each of the 31 deleted files has an identical copy under `C:\ProgramData`, so restoring them needs no unpacking.
- All changes to the registry are in `POCKETNT.JOURNAL`. It records operations by path and is laid over the hives at every start,
  so it remains valid after the hives are replaced.
- The journal of the first start overlaps very little with the hives: 21 values in SYSTEM and 33 values in SOFTWARE are on both
  sides, and 9 of them have the same content, so they are not real changes. Comparing two images made 5 hours apart, the image
  changed 886 values, and only 1 conflicted with the journal.
- When the accounts are generated anew, the boot key changes with them (`01-image.md`, section 6). The journal and the contents of
  SAM and SECURITY are encrypted with the old key: if only SYSTEM is replaced and the old key is not kept, the system restarts
  over and over once lsass is up, and never reaches the shell [measured].

### 7.2 The system's own way of updating, and why it is not used

When a real phone updates, another system (UpdateOS) writes the new components into `C:` and the hives, and `C:\Data` is not
touched; at the next start `DataMigrationManager.exe` runs the migration programs one after another, which are registered in
`DataMigrationFramework\MigratorManifests` [static, from reading strings].

It is not used here: UpdateOS and the component servicing stack are not on the drive, and core does not even have the manager or
`Windows\Migrators`; besides, it is meant for upgrades between two versions of Windows.
Our updates are always the same 15254, and only the selection and the configuration change. But its outcome is adopted: **for
system content that the update changed, the new one counts; everything else stays as it is; `C:\Data` is not touched.**

### 7.3 The rule: a three-way comparison

"Old" is the pack that the present drive was made from (its index is stored as `.w10m-index` at installation), "new" is the pack
that the app brings, "present" is the file on the drive.

| Old → new | The file on the drive | Result |
|---|---|---|
| Unchanged | Any case, including deleted by Windows | Not touched |
| Changed or added | The same as the old one, or not there | Replaced by the new one |
| Changed or added | Changed by Windows, or a file of the same name that it created itself | Under `C:\Data` and `C:\Users` the existing one is kept, elsewhere it is replaced by the new one |
| Removed | The same as the old one | Deleted |
| Removed | Changed by Windows | Kept |
| The folder of an app was removed (it contains `AppxManifest.xml` and is not under `C:\Data` or `C:\Users`) | Any case | Deleted entirely, together with the `microsoft.system.package.metadata` that Windows put in it: as long as the manifest is there, Windows thinks that the app is still there. The entry in the app database does not go away with it |

Files that Windows created itself are in no pack, so they are always kept. User data therefore does not have to be listed by
directory, and no list can go out of date.

Exceptions, where the existing one is always kept:

- `config\SAM` and `config\SECURITY`, and the boot key. The key is in the class names of four keys in SYSTEM; when the old and the
  new differ, the old one is written into the journal.
- Hives that the journal has loaded (`Data\Users\DefApps\NTUSER.DAT` and others). The kernel recognises them by file header, size
  and time; if the file is replaced, the user settings in it no longer take effect.

**The registry**: the hives are replaced by the new ones and the journal is kept; only these records are removed from it: where
the value differs between the old and new hives and the journal wrote the same as the old hive (not a real change), or where it is
under `Services` (the image decides how services start, and the phone has no interface to change that).
In other conflicts the journal counts, so the user's settings are not lost.
HKLM values changed in the image therefore reach drives that are already in use, without another list or version number, and the
kernel has no part in it.

**What does not reach a drive already in use**:

- **HKCU values**: the user's hives (`NTUSER.DAT`, `UsrClass.dat`) have been loaded in the journal, so the existing ones are
  always kept. If the image changes a value in them, only new drives have it. There is no such need at present.
- **New preinstalled apps and frameworks**: the files arrive, but they are not registered automatically; see "App database" below.

What has to be produced anew after an update:

- `c.images`: the kernel checks by inode and ctime, so replaced files are redone automatically.
- Caches that go by "time + size" (fonts and others): replaced files get the time of the update as their time, no longer the
  pack's one time for all.
- App database: after a change of frameworks, app packages or `provxml`, a phone that is already installed does not register them
  again automatically, because `PhoneProvisioner\ColdBootDone` is already set. **Open**.

### 7.4 Repair

When the first start is interrupted, the drive is restored to the state of the pack. The condition is written in one place only
(`firstStart` in `Windows.kt`); at present it is "there is a `POCKETNT.JOURNAL` but no `POCKETNT.SETUP`".
After that, `AppPreInstaller.exe` goes on installing apps for several minutes, and by then the user may already have made settings
in the wizard; so restoring the whole drive is used only for this condition, and being killed while apps are installed is to be
handled separately, **open**.
`POCKETNT.SETUP` should therefore stay at its present moment, and another mark is used for when the apps are installed. If it were
put off until the apps are installed, being killed while they are installed would lose the settings that the user made in the
wizard.
The kernel writes `POCKETNT.APPS` when the apps have been installed; until then the app counts as "being set up" (`settingUp`): it
holds a wake lock, and the notification asks the user not to end the app. If the mark never comes, it waits 10 minutes at most.

1. Read all files once and compare size and CRC-32. The modification time is not used for this: programs can change it.
2. Delete everything that is not in the pack; what is missing or different is first copied from an intact file on the drive with
   the same content, and only if there is none is the block it is in unpacked.

An old installation without `.w10m-index` that meets a new pack is treated the same way.

### 7.5 Interruptions

New files are first put in `<directory>.part`, and the drive stays as it is. When everything has been written and has reached the
disk, the list `.commit` is written, and only then are files renamed and deleted. If it is interrupted after that, the next run
first completes the list, without needing the pack.
The kernel starts only after the unpacker has ended successfully, so it never sees a half-finished state.

### 7.6 Measurements

Virtual machine, 6 cores, complete boot inside the app, the pack is the current image (7550 files, 2.02 GB). Most of the files
were in the page cache; cold reads were not measured.

| Case | Result |
|---|---|
| Force-stopped about 5 seconds into the first boot, then opened again | Recognised; 196 items deleted, no block had to be unpacked, 1.1 seconds; then a normal boot to the wizard |
| The same, and a font deleted as well (CM pack), and force-stopped once more in the middle of the restoring | Completed after opening it again: 31 files copied, 1 block unpacked (decoded from its beginning), 26 seconds |
| Update to another image (CM pack): SYSTEM, SOFTWARE, SAM, SECURITY and the boot key differ, one file more, one file fewer | 2 blocks unpacked, 18.5 seconds. The wizard was at the page where it was before the update, the user's file and the value in `HKLM\SOFTWARE` were still there, SAM and SECURITY were not touched |
| Update back again, force-stopped at 3 seconds | Completed after opening it again, 18.6 seconds, the user's file was still there |
| Notification | No "Turn off" button during the setup; when the time was up, it changed to the usual notification by itself in the background |

2026-12-27, another virtual machine, 4 cores, with the unpacker and the kernel, without the app. Updates from the 0.6 pack to an
image with a different grouping of services (only the two files SYSTEM and SOFTWARE differ), comparing the SHA-256 file by file:

| Case | Result |
|---|---|
| A drive on which the first start and the installation of the apps were complete, stopped at the wizard | 2.2 seconds. The new grouping took effect, all 133 packages and 91 apps were there, no new refusals |
| A drive that had reached Start (a debugging drive), on which `ActivateTimeout` had been changed to 25000 with `reg` before the update | 2.5 seconds. The value was still 25000 (40000 in the image); the new `EmAckTimout` and the grouping had both arrived; the tiles were still there, and all seven system apps could be opened |
| Ended with SIGKILL once at each of 8 moments between 0.05 and 1.7 seconds; the same drive ended 15 times in a row; ended 3 times when the `.commit` list had been written and the files not yet replaced | After one more run, all 17402 files were the same as in an update without interruption |
| Only 15 MB of space left | The unpacker refused: `not enough space: 15 MB are free, 134 MB are needed`, and not one byte of the drive had changed; run again with space available, the result was the same. The app shows this sentence and does not start Windows [code, not tried in the app] |

Not tested: a real phone; an update that changes app packages or frameworks; updating in the app a drive that has reached Start;
Android ending the app for lack of memory (only a forced stop was tested).
