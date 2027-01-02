# WinDroid: design

**English** · [简体中文](DESIGN.zh-CN.md)

WinDroid starts unmodified Windows 10 Mobile ARM64 10.0.15254 inside an ordinary Android app (no root, no VM, no instruction
translation of any kind for ARM64 code), gets to Start and runs the built-in apps. For personal study and research only.

This document holds only the decisions and their reasons. The evidence is in `docs/research/`. Marks: **decided**; where something
still has to be verified, the text says which phase will answer it.

Development goes in phases, which this document and `docs/research/` call by their numbers:

| Number | Content |
|---|---|
| M0 | Offline experiment with the composition code of `win32kbase.sys` |
| K1, M1, M2 | Command-line programs; services and lsass; RPCSS, CoreMessaging, MinUser |
| M3, M4 | dwm draws a picture; another process submits graphics |
| M5, M6, M7 | Accounts and sihost; the real shell; provisioning at the first start |
| M8, M9, M10, M11 | Start; touch; built-in ARM64 apps; integration into the app |
| A1, A2, A3 | 32-bit command-line programs; 32-bit C++ apps; .NET Native, Edge, Silverlight, XNA |

## Names

From 0.7.2 (2026-12-28) on, the app and the project are both called WinDroid. Versions up to 0.7.1 were called W10M and were never
published.

Internal identifiers do not change with it:

| Stays the same | Reason |
|---|---|
| App ID `run.w10m.app` | With another ID, Android would take the update for a different app, and the installed Windows with all its data (more than 2 GB) would stay behind in the old app |
| Windows app packages `W10M.Camera` and so on, publisher `CN=W10M` | To Windows, a renamed one is a different app, and the existing data would be lost |
| Service `W10MApps`, `C:\Programs\W10M`, registry keys, `crates/w10m-*`, `w10m-*.toml`, `windows.w10p`, `.w10m-image`, Gradle properties `w10m.*`, log tags `W10M*`, update tool `run.w10m.update`, project root folder `android_windows_phone_arm64` | Scripts, the image build and installed drives use these names |

Files made earlier (such as `w10m-0.7.1.apk`) keep their names, too.

## 1. Five premises from the research

| Premise | Consequence | Evidence |
|---|---|---|
| The system packages are 347 cabs for making images, not a ready system | We assemble the C: drive and the registry | 01 |
| **The shell is inside `dwm.exe`** (status bar, navigation bar, the code that starts Start) | dwm has to run as it is; it cannot be replaced by a compositor of our own | 03 §2, §4, verified independently |
| **Start is not UWP/XAML** but a UIX program, started by Execution Manager | Getting to Start needs neither AppX nor XAML; only getting to Settings does | 03 §4 |
| The phone has only session 0 and no winlogon; windows and messages are in the user-mode MinUser.dll, and messages between threads go through CoreMessaging in the kernel | Most of PocketNT's desktop window code is of no use; NtMIT/NtRIM have to be written new | 03 §2, §4.1 |
| Calculator, Edge, Store and others exist only for ARM32 | Instruction translation is needed, for ARM32 only | 04 |

## 2. Overall structure

```
Android app (Kotlin)              installing/unpacking, display, touch, foreground service, log
  └─ libw10m.so (executable)      user-mode NT kernel, C++, derived from PocketNT
       ├─ session host + zygote    shared memory, framebuffer, forks every Windows process
       ├─ NT part                  memory, objects, files, registry, ALPC, processes, tokens, WNF
       ├─ window part              CoreMessaging / MIT / RIM, D3DKMT, for 15254
       ├─ DComp part               maps win32kbase.sys and calls only its composition code
       └─ ARM32 engine             takes over svc #0xffff (after Start)
Microsoft's files, unchanged       services, lsass, svchost, sihost, dwm, MobileUI, starthost, apps
```

Every Windows process is a Linux process; Windows code runs directly on the CPU, seccomp turns `svc` into SIGSYS, and the kernel
code in the same process handles it.

## 3. Key decisions

### 3.1 The kernel is based on PocketNT and stays in C++ (decided)
It already has about 30,000 lines of working kernel code, covering loading, memory, ALPC, services and WARP. Rewriting it in Rust
would only delay the first picture.
New parts with clear boundaries are in Rust: putting the image together with `w10m-image`, packing and unpacking with `w10m-pack`,
and perhaps later an ARM32 translator of our own. The Android layer is in Kotlin.

`kernel/` is a separate branch whose only target is 15254; we do not maintain compatibility with both 15254 and 26100. The
desktop-only parts (pntshell, desktop theme, console host) do not go into the product.

### 3.2 System call numbers and structures (decided)
Call numbers are handled as in PocketNT: read from the stubs in ntdll and win32u at start, not hard-coded. Structures are checked
against 15254; the table of differences is in 02.
A call without a handler must log its name and arguments; it must not silently return success.

### 3.3 Microsoft's system files are not changed (decided)
The files on the drive stay as they are. Where it is really needed, only the image in memory is patched, and all patches are
listed in one table (module, place, original bytes, reason).

| Module | Place | Original instruction | Changed to | Reason |
|---|---|---|---|---|
| `wowarmhw.dll` | the only `msr tpidr_el0, x?` | `D51BD040` plus the register number | `nop` (`D503201F`) | It would overwrite the host's thread pointer; the TEB address for 32-bit code is supplied by the translation engine |

### 3.4 Graphics composition (decided, M0 passed)
`dwm.exe`, `dwmcore.dll` and `MobileUI.dll` run as they are. For the kernel half of DirectComposition, Microsoft's code is used
directly: `win32kbase.sys` is mapped into user mode and only the composition part in it is called; the driver is not patched.
Windows, messages, input and D3DKMT are implemented by our kernel.

Evidence (`research/03-shell.md` section 11, reproduced): all 25 single-process checks and all 10 multi-process checks passed;
only 60 kernel functions are needed at run time, 37 of which have to be written new; there is no direct access to kernel
structures and there are no privileged instructions.

- Not adopted: writing our own compositor (the shell is inside dwm and would disappear with it); moving all of win32k into user
  mode (254 kernel functions, and input, PnP and a GDI driver would have to exist first).
- Rewriting the marshalling of resources ourselves is only a local replacement, for when individual resource types cause trouble.
- Our kernel is responsible for the checks that the driver does not make: only dwm can create the composition connection; the
  unprocessed commits of each process have a quota.
- M3 has proved that the real dwmcore can draw a picture with this code: it flips the primary surface directly, and the kernel
  copies the changed part to the framebuffer.
- The image must keep `win32kbase.sys`; the kernel checks it by its time stamp, and with another file composition is not enabled
  and a clear error is reported.

Rendering first uses Microsoft's own WARP (rendering on the CPU, no instruction translation involved), to make sure it is correct;
once that is stable, PocketNT's Vulkan display driver is connected for speed.
**Scope of the GPU driver (decided)**: only for StartHost.exe; the other processes (including dwm) still use WARP. Since 2026-12-29 the
driver also works for 32-bit programs and for textures between processes, and `POCKETNT_GPU` can name programs or say `apps`. From 0.7.9 on
the app has a second switch for that, "Draw apps and DWM with the GPU", off by default: each program costs one process more. What apps
needed beyond that came with 0.8.0; of phones, a Pixel 10 has been tried (07-graphics.md sections 13.19 and 13.20). For a frame
similar to Start, WARP needs 11 to 14 milliseconds and 53 to 64 milliseconds of CPU time; the driver on a VM (the Mac's GPU) needs
2.1 to 2.3 milliseconds and about 3.4 milliseconds of CPU time [measured; does not stand for the speed of a phone's GPU].
The biggest unknown is whether a picture drawn by the driver can be opened by dwm's WARP; that is verified first. When the phone
lacks Vulkan features it needs, the GPU process is killed or the device is lost, it falls back to WARP automatically;
during first setup and installation the GPU process is not started (limit on the number of processes). Off by default; the app's
log page has the switch "Draw Start with the GPU", which is passed to the kernel as `POCKETNT_GPU=1` at the next start.
The virtual machine's GPU lacks three features (stream output, geometry shaders, clip distance) and strictly speaking does not
reach Direct3D 11.0. Decision: let it through for StartHost.exe only, because none of the screens tried use them;
if it ever does use one, creation fails, a log line is written and it falls back to WARP; it does not draw wrongly. Other programs
must still have the full set of features.
In the log, `[start] drawn by GPU <name>` or `[start] drawn by WARP, because …` says who draws Start. Until it has run on a real
phone it stays off by default: the VM lacks `VK_KHR_external_memory_fd`, and the copy-free path has never run.
An image that contains `pntd3d.dll` must not be combined with a kernel from before the merge of 2026-12-26 14:45 (all programs
would switch to the GPU, with wrong colours), so the two are always released together, and the app always passes `POCKETNT_GPU`
explicitly.
**The ring on Cortana's tile**: it moves for about 32 seconds after each return to Start; with WARP that takes about 3 cores (103
core-seconds), with the GPU about 15 core-seconds [measured, once each]. Windows' own way is to make the tile smaller, then the
ring does not move;
the default layout is Microsoft's and is not changed; the user can change it with a long press on the tile. Lowering the
resolution cannot be used for speed: the packages only have interface resources for 1440x2560.

The image has shell resources for one resolution only, 1440×2560, and without fallback another size
fails to load (measured: 1080×2400 gives 0xE0554958). By default (since 0.8.1) Windows nevertheless gets the device's own resolution; a setting goes back to 1440×2560. With the device's own,
`kernel/src/fs.cpp` (`resolve_nt_path`) falls back from missing `<Name><W>x<H>.dll` / `<W>x<H>/` lookups to `1440x2560` without
modifying Windows files on disk (measured on Galaxy S25 Edge, SM-S937B, Android 17 at 1440×3120). It does so only in `C:\Windows` and
`C:\Programs` and only for who reads: a missing file of the user's stays missing (`kernel/tests/src/sizes.c`).
The app scales the picture in proportion and shows it centred with black around it; touch coordinates are converted with the same
ratio.

### 3.5 How it starts (decided)
In the real order of the phone: the work of smss is done by the kernel → wininit → services / lsass → services → dwm (with the
shell) → sihost → Start.

The start of the shell has four waiting conditions, all of them WNF states. The kernel can publish WNF itself, so during
development they can be let through by hand one by one, to debug the later parts separately.
**Letting them through exists only as a debugging switch; for acceptance all of these must be off.**

### 3.6 Trimming the services (decided)
Telephony, wireless, Bluetooth, update, telemetry and test services are disabled in the registry; svchost processes are merged by
group, because from Android 12 on the child processes of all apps together may by default not be more than 32 (measured on a VM:
at 41 the system killed 9, the main process of the session among them). The user can turn this limit off in the developer options,
but the default configuration must be able to run within it.
The list is in the image's configuration, with a reason for each entry, and is not hard-coded in the kernel.

### 3.7 Accounts and security (decided)
The machine SID is the one hard-coded in the image's ACLs, `S-1-5-21-2702878673-795188819-444038987`. The contents of tokens
(capabilities, package identity) have to be right, but access checks let everything through at first. Consequence: there is no
isolation inside Windows; isolation relies on the Android sandbox alone.

### 3.7 Supplement: messages and input (decided)
In this system, window messages and CoreMessaging both work in user mode. The kernel's half is controlled by the registry value
`EnableMitInputProcessing`, which neither the image nor any of the 875 component manifests sets. So the input code of
win32kbase/win32kmin (408 kernel imports) is not brought over; we only write the ten or so `NtRIM*` that ISM uses to read the
touch device. **Do not set this value in the image**, otherwise the whole of kernel input becomes necessary. For the evidence see
`research/08-input.md`.

### 3.7a Death of a process (decided)
The kernel's state is changed by each process directly in shared memory. If a process is killed with SIGKILL in the middle of a
kernel call, the locks can be recovered, but the data may be only half changed (measured in M0: when resources were created and
shared over and over, about one kill in 1150 in the middle of a call made the compositor crash; ended at call boundaries, not one
of 120,000 failed). Therefore:

1. When we end a process ourselves, we always wait for the boundary of a kernel call, and send no SIGKILL to a thread that is in
   the kernel. This covers `NtTerminateProcess`, the end of a job, and shutdown.
2. Every thread marks in shared memory whether it is "in a kernel call" and which locks it holds.
3. When a process is killed by Android, the session host looks at the marks: if none of its threads was in a call, it cleans up in
   the normal way; otherwise it recovers the locks, logs the reason, and **all of Windows starts again**.
   A real phone does the same: `sihost` is marked by the system as a critical process, and a real phone restarts when it ends;
   measured: after the graphics session ended, LaunchAppSvc did not start dwm again.
   The kernel does not rebuild dwm itself. An unexpected end of a critical process goes the same way. The app starts Windows again
   when it gets the restart signal; after more than 3 times within 3 minutes it stops and shows the reason.
4. Cleaning up is done by a dedicated thread of the session host; the composition thread must not do it.
5. Updates of shared structures are written in an order in which "being killed halfway can only leak, never release too much".

**Data is not damaged by a forced kill**: Android may kill all processes at once at any time, so databases that are on the drive
must be intact at all times.
ESE maps the database read-only, then uses `NtProtectVirtualMemory` to make individual pages copy-on-write, and writes them back
only after it has computed their checksums.
The kernel must make these pages belong to that process alone; the old kernel let the changes go straight into the file, so after
a forced kill the checksums of `pacman.edb` were wrong and the system never came up again [measured].
This is corrected in `vm.cpp` and covered by the test `view`. Forced kills at the same 12 random moments, with every page's
checksum verified [measured, under adb shell]:
before the correction, all 12 checks found bad pages and one drive was ruined; after it, 12 forced kills, 0 bad pages, and Start
was reached again every time.
**Not covered**: power loss (Android's own file cache is lost, too); a real phone. A drive that was started with the old kernel
may already be damaged and has to be reinstalled.

### 3.7b Protected processes (decided)
Some system services are marked `LaunchProtected = 2` in Microsoft's registry and exit with "access denied" when they are not in a
protected process; the registration of app packages depends on them.
So the kernel implements this NT feature: the protection level is requested by the creator according to the system's
configuration, and given only to unmodified system files; a process with a lower level that opens it gets only the limited rights
that ntoskrnl allows.
Where it is weaker than a real phone: the Android side can read all memory. Start does not depend on this; it is registered by
pacman.

**Licences of Store apps (decided)**: apps distributed by the Store (26 of them, such as Calculator and Alarms) need a licence
before they start, and only Microsoft's Store can give it.
WinDroid does not get around this: it does not change Microsoft's files, does not extract keys, does not forge licences, and does
not answer in Windows' place (the kernel answers "not supported" to class 0x86 of `NtQuerySystemInformation`). So these apps
cannot start.
ARM64 apps of our own take over the common functions (3.11); apps that users wrote themselves, or open-source ones, can be
installed through "For developers" (3.9). The ARM64 apps that come with the system (Settings, File Explorer) are not affected.

### 3.7c Network protection (decided)
The app package service requires the Windows firewall service to be running, so the kernel provides a minimal filtering platform
device that lets it start. It stores the rules, but the rules have no effect on sockets; the log says so clearly.
The real protection is done by our socket layer: by default it accepts only connections from this device, and drops all TCP
connections from outside and all UDP datagrams that were not asked for, which is stricter than the phone's original inbound rules;
outbound traffic is not restricted.
Current state (measured in the app): no listening TCP ports, only UDP 5353 for name discovery.

### 3.7d Code signing (decided)
The kernel answers 0 for the code integrity options (`NtQuerySystemInformation` 0x67): the image's boot configuration turns on
neither test signing nor flight signing.
The consequence is that 6 packages signed under a development root certificate fail to register (CloudExperienceHost,
AAD.BrokerPlugin, MiracastView, DevicesFlow, MicrosoftEdge, PrintDialog).
The only `ci.dll` in the installation packages is a test version, which turns on flight signing by itself and makes wintrust
accept Microsoft's test root certificate; the image does not contain it, and we do not answer the way it does.
For the evidence see `research/06-provisioning.md`.
**When developer mode is turned on (decided)**: the image does not set `AllowDevelopmentWithoutDevLicense`. If it is already on
while Windows installs its own apps, these 6 packages are no longer refused because of their signature: AAD.BrokerPlugin registers
successfully, and the other 5 fail later with `0x800413A0` [measured, same image, kernel and setup.exe, differing only in this
value]. So the service W10MApps (from 1.3.2 on) turns it on once, after Windows' own apps are installed and oobe has recorded that
the installer has ended, and then registers our apps; if the user turns it off later, it stays off. [measured, once each] Forced
kills while the tile of Settings was being written and while our first app was being registered: after the next start there were
133 packages plus our 6 both times, and none of those 6. The first case was run once more on the image of 0.7, with no manual
change to the C: drive, with the same result. Not seen: the service being started by "Start is ready" in the second case (that has
to wait until the user has gone through the setup pages); in the test it was started with `sc start`.

**File permissions (merged into the kernel, only logs and does not refuse; released with 0.6)**: up to version 0.5 the kernel did
not use the file permissions recorded in the image's `security.tsv`, and files without a permission record of their own were open
to all Windows programs.
How it works: `w10m-image` also writes a binary `security.bin` (731 kinds of permissions and an index of paths, about 0.5 MB,
shared read-only by all processes); when a file is opened, the file's own permissions are looked at first, then the table, then
what is inherited from the folder; measured cost 1.2 microseconds more each time, 2.0 microseconds for registry files.
`security.tsv` stays only on the development machine as the source and no longer goes into the installation package; without
`security.bin` the kernel does not check, and writes `[files] THE RIGHTS OF FILES ARE NOT KNOWN: reason` into the log. The
permissions of a new file are written on the file at once. Measured in the app (2026-12-26, brand-new virtual machine with 4
cores): an installation from nothing took 116 seconds for 43 packages and 91 apps, with a peak of 28 child processes, the same as
version 0.5; the log recorded 10 accesses that would be refused, and there were no crashes or restarts.
At first it only logs and does not refuse (`POCKETNT_FILES=log`); enforcement comes only when every refusal has an explanation,
and is released as a version of its own. Apps without the corresponding capability are not allowed to read below the user's
profile folder.
It works only for drives that have been managed by the new kernel since their first start (there is a mark in the root folder).
Drives of versions 0.4 and 0.5 can be used as before, but are not checked: for files without a permission record the old kernel
answered "everyone may do anything", and Windows' programs wrote that back onto the files (on one drive of version 0.5, 2,699 of
3,037 permission records contained it). The original permissions cannot be restored, and calculating with them anyway would keep
the setup wizard from writing to its own folder [measured]. To get file permissions, the drive has to be reset.
Shared memory: the session's shared memory is writable in every process, and a program that deliberately bypasses the kernel can
use it to change its identity, forge touches and run code in other processes (found by reading the code, 02-kernel.md §25);
read-only mappings would not stop it either, the real boundary is Android's app sandbox. Version 0.7 does not change this; later
user32 gets a read-only view, for stability.
In 10 sessions of common operations there were 23 kinds of accesses that would be refused; before blocking is turned on, the
reason for each has to be explained. Note: one start with `POCKETNT_FILES=off` and the drive loses its mark for good (the app
never starts that way).
What it cannot do: to Android, all Windows processes are the same user, so it makes programs behave as on a real phone, but it
cannot stop code that bypasses our kernel. The permissions of objects (events, sections, processes, directories, ports, tokens)
are already enforced.
**Level of acting on behalf of a client**: version 0.5 ignored the limit a client sets for a service (identification only) and
always gave the full level; the fix is written and comes with the next release.

### 3.7e Secrets of each device (known weakness)
The account database is generated once, when the image is made, with Microsoft's offline code, so all installations of the same
image share the boot key, the machine SID and the policy keys.
The secrets that arise at the first start (DPAPI, passwords of service accounts, master keys) are different for each installation
and do not go into the image. That is acceptable as long as it is only for our own use; if others are to use it later, they have
to be generated anew on the device before the first start. `w10m-image verify` refuses an image that carries a user's answers or a
machine's secrets.

### 3.8 App registration (direction decided)
The packages contain no app database at all; a real phone generates it at its first start. We run a complete first start in the
test environment on the development machine and put the resulting databases into the APK;
the phone does not repeat this. The precondition is that the provisioning process can run through on our kernel (M7).

### 3.9 Storage and APK (decided)
Windows' files are compressed with a context-mixing coder of our own (`crates/w10m-pack`), put into the APK as an **asset that is
not compressed again**, and unpacked into the app's private folder at the first start, without using the network.
It was chosen for "smallest size"; the basis is a measurement of the `core` configuration (2015 MB):

| Method | Size | Time to unpack (host) |
|---|---|---|
| tar + xz -9e | 613 MB | 23 seconds |
| w10m-pack + LZMA | 498 MB | 9 seconds |
| **w10m-pack + new coder** | **430 MB** | 357 seconds |

The price is a wait of several minutes at the first start: 325 seconds on the test VM, with a memory peak of 1.18 GB; it may be
longer on a phone. The packing tool keeps `--codec lzma`; if the speed of the first start matters more later, changing one
parameter is enough, and the APK grows by 68 MB.

Every block is independent and has a SHA-256, every file has a CRC-32; after an interruption it can continue, and only when
everything is complete is it renamed and becomes valid.
**First start interrupted**: when the drive has a registry journal but no "usable" mark, it is repaired from the pack's index:
what is extra is deleted and what is missing is added, usually without unpacking (measured in the app: 0.6 seconds).
**App updates**: "old pack, new pack, current state" are compared three ways and only files that the image has changed are
replaced; hives are replaced by the new ones and the journal is kept, so `C:\Data` and the user's settings are not lost.
SAM, SECURITY and the boot key always stay the old ones. For the rules and tests see `research/05-app-packaging.md` section 7.
**Processor features (known problem of version 0.6, to be fixed in 0.7)**: the processor features that the kernel reports to
Windows are a fixed list. On a phone without AES instructions, Windows' cryptography library would use them all the same, and is
expected not to start; phones with AES and CRC32 are not affected. This changes to reporting what the phone really has, by the
rules of 15254's ntoskrnl.
**32-bit forwarder DLLs**: Microsoft's image has only the 17 forwarder DLLs for ARM64 (`System32\forwarders`), so 32-bit programs
that link directly to kernel32.dll, version.dll and so on cannot start. The 17 in `Windows\SysArm32\forwarders` are written by us
(`kernel/driver/forwarders`), and hold only forwards, 127 functions that only return a constant, like the ARM64 originals, and 1
inferred forward (`__C_specific_handler`, based on the import table of Rhenium); for functions that the image lacks no substitutes
are written, they are listed in `left-out.txt`.
**The Z: drive (a gap of version 0.5, closed in version 0.6; in the test `outside`, none of about 690 names gets out)**: the
kernel mapped the whole Android file system as Z:, originally for convenience in development. In the app it was only not listed
and could still be opened by path, so Windows programs could bypass the file permissions and read and write the app's own private
files (registry journal, copies of images, kernel log).
The app has not requested the storage permission, so the user's photos and the data of other apps could not be reached through it.
This changes to having no Z: by default, only a development switch turns it on; no NT path (volume names, `..`, symbolic links
made by programs) may lead out of the given drives, and there are tests for it.
**Sound (implemented since, see 02 §26; this was the design)**: up to version 0.5 no program has any sound. Microsoft's audio parts (MMDevAPI,
AudioSes, AudioSrv, AudioEndpointBuilder, PhoneAudioSvc, audiodg) are all kept as they are, and not replaced by PocketNT's
`pntaudio.dll`.
The lowest layer uses Windows' own mechanism: we write an "audio endpoint plug-in", loaded by audiodg, which hands the mixed sound
to the app through shared memory, and the app plays it with AAudio; the separate `pntsound` process is dropped.
The Plug and Play part of the kernel (`nt/pnp.cpp`) has to be able to report this device; at present it always answers "no
device". Output only at first; recording came with 0.8.0 (02 §26).
`EnableProtectedAudioDG` stays as in the image (not set); programs that require a protected audio path get Windows' own refusal.
The volume keys go to Windows while Windows' screen is in front. Android allows only 32 child processes for all apps together, so
sound must not raise the peak of 28 at the first start.
Unverified risk: that audiodg accepts the plug-in is only read from code; if the plug-in is refused, a sound card driver would be
simulated in the kernel instead, which needs a decision of its own.
**Files in and out** (`SharedFiles.kt`, with version 0.6): the app puts `C:\Data\Users\Public` (documents, downloads, music and so
on) as a location into the phone's own Files app, for copying in both directions; it does not appear until the first start is
complete.
Only the system's file picker can access it (`MANAGE_DOCUMENTS`); other apps get only the one file that the user selected. `..`
and symbolic links cannot lead out of this folder; file names that Windows does not allow are changed automatically.
Check: in the development version, `am instrument -w run.w10m.app.dev/run.w10m.app.FilesCheck`, 20 items passed.
**Users installing apps** [measured]: choose "Sideload apps" (the author's `.cer` has to be opened first) or "Developer mode" in
Settings → Update & security → For developers, then tap the `.appx` in File Explorer; the framework packages it depends on have to
be tapped first.
Developer mode does not check whether the signer is trusted: a package with any signature is installed, and there is no warning.
When an installation fails there is often no message at all: if a framework package is missing or the signer is not trusted,
Windows only writes an event log entry and shows no message; that is its own behaviour, not a message that we lost [read from
code, not compared with a real phone].
**The app reports the phone's state to the kernel** (`Device.kt`, through the screen socket; everything is sent again after each
connection, and then again when it changes; the kernel ignores lines it does not know):
`B level plugged charging` (without a battery the level is -1, and Windows gets "no battery" instead of 0%);
`N type metered validated interface number` (the kernel reads the addresses itself, and informs Windows whenever the line
changes; the type is `none` too while Android lets the app into no network, for example with a VPN that must be on);
`Z time zone` (follows Android while "Set time zone automatically" is on; once the user has chosen one in Windows, the user's
choice counts). Windows cannot change the phone's clock.
**Apps are not installed in advance (decided)**: it was once considered to put the result of a first start directly into the
image. Now the first installation takes only 1 to 2 minutes and runs at the same time as the setup wizard, while installing in
advance would make the APK larger and would mean dealing with the secrets of each device, so the product does not do it; the tool
is kept as an option for very slow phones.
**Killed in the middle of an installation**: before `POCKETNT.SETUP`, the app restores the drive to its original state; after it,
the drive is not reset, and Windows itself continues the installation, going through the list once more from the beginning. The
price is two or three missing legacy links (`ms-cortana:` and so on); no effect of that has been found.
**Apps that get lost, and the repair (decided, from 0.7 on)**: Windows first writes the tile and then finishes the registration in
the StateRepository. If it is killed exactly between the two (for Settings, measured as up to 150 to 300 milliseconds after the
tile is written), the next registration runs into the old tile and fails (`0x80070127`), and only the one after that succeeds.
- For system apps registered from `C:\Windows\SystemApps`, the installer tries only once per start, so they get lost: of the 9
  that are registered after `POCKETNT.SETUP`, each was killed by force at exactly this moment, and all 9 failed at the next start
  [measured]. 0.6.1 has this problem, too.
- Apps that come from installation packages (the Store kind) need no repair: Windows first continues the installation itself and
  fails once, then the installer installs it again and succeeds; all 6 came back within the next start [measured].
- The repair: the service W10MApps adds missing system apps with Windows' own `RegisterPackageAsync`, with at most two attempts,
  and registers only what is missing (registering again would lose legacy links); only when all are there does it write
  `AppsComplete`, and on that basis the kernel writes `POCKETNT.APPS` (document 02 section 5, document 11).
  Users cannot uninstall any of these 10 system apps (Windows' package manager was asked), so they can be added on old drives
  where they are missing, too. Those of the Store kind are not added, because it cannot be told whether they were lost or
  uninstalled by the user.
- Our own apps run into the same old tile. If the first registration is killed, 1.3.0 treats the app as "uninstalled by the user"
  from then on; 1.3.1 tries twice within the same start, keeps the mark "not finished" after a failure, and gives the app up only
  after three starts have failed, until the next new version.
  [measured, setup-1.3.1-rc1, once each] The first and the last of the six killed while the tile was written, and killed again
  during the second attempt: all were completed at the next start. An app uninstalled with Windows' own call does not come back,
  even when the image has a newer version. Killed 6 times in the middle of an update: the old version was there all the time, the
  next start changed it to the new version, and the data files did not change. Not tried: uninstalling with a finger on the
  screen, and being killed in the middle of an uninstall.
- End to end [measured]: on one drive, 9 apps were interrupted once each, and then the service once more during its own
  registration; in the end the app list was the same as after a complete installation (installer and service were started by a
  script).
  Another drive went the user's way: only "Next" on the welcome page and the region page was pressed, and oobe started the
  installer itself; everything was killed by force while the tile of Settings was written; at the next start oobe returned to the
  licence page and started the installer again, the service then added Settings, and all 133 packages were there, without any
  manual step.
**The crash of pacmanserver**: a double free of Microsoft's own, met only when the update of a built-in app that is already
registered is interrupted; it has not been seen on drives that finished their first start normally. It recovers after one crash;
that was so in all 6 replays (document 02 section 5). The app still keeps the automatic restart: at most 8 times (during first
setup) or 5 times within 3 minutes, with a short notice each time.
**Open**: when an update changes an app package, it is not registered again automatically.

### 3.10 ARM32 apps (decided, in parallel with Start)
Merged into the main kernel (`kernel/src/wow/`); 32-bit command-line programs work; the engine makes the APK about 0.35 MB larger
[measured]. The kernel switches to the translation engine at the only entrance of `wowarmhw.dll`, `svc #0xffff`; `wow64.dll`,
`wow64win.dll` and the 32-bit DLLs stay as they are.
dynarmic comes first; only if its performance is not enough will we develop a Rust translator of our own. The engine's code is
separate from the main path, and ARM64 processes do not load it.

### 3.11 Limit on the number of processes (2026-12-27, after feedback from a real phone)
On a real phone, 0.6 had "most apps do not open". The entries of the app list were tapped one by one in the app on the virtual
machine (35 entries, each tap checked against the package name in the log) [measured]:
- 28 Store apps: after the tap Windows creates no process, shows no message either, and stays in the list. The reason is the
  missing licence (3.7b).
- 7 system apps (Cortana, File Explorer, Get Help, Settings, Storage, zSystemInfo, zTools) all open; with the real phone's system
  call filter rules added (`arm64_app_filter`, 220 calls, taken from `libandroid_runtime.so` of Android 16), the five that were
  tested open as well. SELinux has still not been tested.
- **After several system apps were opened in a row, all of Windows was ended**: 24 processes when idle (16 of them svchost), 33
  after opening 5 apps, and above 32 Android first kills the child process it has known longest, which is the main process of the
  session. It happened in one round; in another it stayed at 33 and did not happen; on a real phone the child processes of other
  apps count as well.

**The solution (iDroid's approach is adopted)**: an ordinary app cannot lift this limit itself, only the user can, in Android. The
app checks before it starts Windows, and shows a guide first if the limit has not been lifted (`ChildLimit.kt`, `Guide.kt`):
- Step 1 opens "About phone" (scrolled to the build number, to be tapped seven times); step 2 opens the developer options
  (scrolled to "Disable child process restrictions").
  On return to the app it checks again, and Windows starts by itself once the limit is lifted. This setting survives a restart of
  the phone (a `persist` property) [static].
- The way of telling is the same as Android's own: first the global setting `settings_enable_monitor_phantom_procs`, then the
  property `persist.sys.fflag.override.…`; if neither is there, the limit applies.
- Phones without this switch (Android 12, some with 13) are shown the ADB command to run on a computer; on Android 12 the result
  cannot be read, and the user confirms it.
- "Start without it" can still be chosen. Then the app starts two small processes that only wait, before the kernel, and Android
  kills those first [measured: after filling up to 34, exactly these two were killed, and all 24 Windows processes were still
  there], and it tells the kernel a process budget of 28.
  The rule is in AOSP's `services/core/java/com/android/server/am/PhantomProcessList.java` (`trimPhantomProcessesIfNecessary`, the
  same in the three versions 12, 14 and 16) [static]:
  it cleans up only above 32 and ends only as many as are too many; first the child processes of the app that is least important
  to the system (the largest oom adj), and within one app the ones it has known longest, which are these two.
- When the main process gets SIGKILL, the app says that this limit is very probably the reason, and "Try again" goes back to the
  guide.

[measured, virtual machine, Android 16] From the guide on, both steps were done by touch and Windows started by itself; after the
limit was lifted, 62 child processes existed at the same time and none was cleaned up.

Fallback (in progress): the kernel's process budget `POCKETNT_PROCESSES` (0 means no limit), which ends the app that Windows has
suspended and that has not been used for longest before the budget is exceeded; merging svchost processes, to lower the number and
the memory when idle.

The everyday functions of the Store apps are taken over by ARM64 apps of our own (`apps/`: calculator, photos, notes, clock,
browser; in progress).

### 3.12 Wi-Fi (works in the virtual machine, not tested with real Wi-Fi)
Windows' own Wi-Fi service and pages show Android's current Wi-Fi; the traffic goes through Android's sockets as before. "Connect to
a network" and the switch are handed to Android, whose own list opens and where the user confirms it: an ordinary app cannot switch
networks silently. Windows is online whenever the phone is, whatever its Wi-Fi service makes of it. For the services no new image is
needed. See research/10-wifi.md.

### 3.13 Camera (works in the virtual machine, not tested on a real phone)
The phone's cameras become video devices of Windows through a media source of our own, `pntcamera.dll`: Camera2 takes the pictures
in the app process, and they go through shared memory directly to the program that uses them, not through FrameServer. But the
"frame sources" that apps can see are registered by FrameServer when it starts, so when that registration is missing, `setup.exe`
(from 1.3.3 on) starts it once (0.7 lacks this step, and Camera+ reports 80004005; research/09-camera.md section 10). The camera
is opened only while a program takes pictures. The `webcam` capability, Windows' privacy switches and `AllowCamera` are checked by
the kernel; Android's permission is requested by the app. Pictures are not written to files or logs. **Known gap (2026-12-27):**
the kernel does not check the permissions of registry keys yet, so an app container could in theory write "allow" itself; Windows'
privacy switches therefore stop ordinary apps, but not an app that bypasses them on purpose. The next version first refuses writes
to DeviceAccess from app containers; complete permission checks for the registry come after that. Our own app Camera+ does the
preview and takes photos (the system's camera app is a Store app and does not open). The 32-bit media source has not run yet and
is not put into the image for now. For details see research/09-camera.md.

## 4. Display and input
- The kernel does not use calls that are not on the seccomp whitelist for Android apps, such as `futex_waitv`.
- The screen resources are for 1440x2560 only; the system always runs at this resolution, and the app scales it in proportion to
  the real screen.
- The framebuffer is in shared memory, with PocketNT's Session/Link protocol; touch enters the kernel through the same channel,
  and NtMIT/NtRIM then hand it to the input management inside dwm.
- The three keys Back, Start and Search are provided by the system's own software navigation bar.

## 5. Main risks

| Risk | When we will know | Countermeasure |
|---|---|---|
| The CoreMessaging / MIT protocol is not public; only 14 of the 115 calls have an implementation of the same name | M2–M3 | Extend the mapping of a2 to cover MIT/RIM |
| A process is killed by Android in the middle of a kernel call | Already measured in M0 | See 3.7a; if that is still not enough, run the composition calls in the host process, which is not killed separately |
| Provisioning at the first start does not run through | M7 | Generate the databases ourselves, following their format |
| WARP is too slow or uses too much power | Measured after M3 | Connect the Vulkan display driver |
| Restrictions of the sandbox on a real phone (SELinux, executable memory) | Needs a real phone; reading Android 16's policy leads to the conclusion that it is allowed | The test VM has SELinux turned off, so this **cannot be tested** on the VM |

## 6. Clear limits
- Telephony, SMS, mobile networks, Bluetooth and NFC are not goals. Camera and Wi-Fi are goals since 2026-12-27 (3.12, 3.13).
- Functions that need Microsoft's online services (downloads from the Store, signing in to accounts, Maps, Cortana's online
  search) may be unusable because the services have stopped.
- DRM and licence checks are not bypassed (3.7b).
- 4 KB memory pages are required; phones with 16 KB pages are not supported.
