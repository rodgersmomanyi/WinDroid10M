# 01 Assembling the C: drive and the registry from CBS packages

**English** · [简体中文](01-image.zh-CN.md)

Tool: `crates/w10m-image` (Rust, runs on the host). Input: `work/cabs`, `DeviceImaging/*FM.xml`; output: `work/rootfs/<profile>/`.
Marks: [measured] checked against all the data by the tool or a script, or run on PocketNT in the virtual machine; [code] from the
disassembly or the strings of the system's binaries; [inferred] no direct evidence.

## 1. Conclusions

| | full | core |
|---|---|---|
| Purpose | A complete image close to that of a retail phone + command line debugging tools | What is needed to reach Start and the small built-in apps |
| Packages | 293 / 347 | 256 / 347 |
| Microsoft's files | 8916, 2934.4 MB | 7537, 1977.9 MB |
| Our own files | 70 | the same |
| PE: ARM64 / ARMNT / x86 (resources, winmd) | 2560 / 1674 / 1283 | 2297 / 1663 / 1101 |
| SOFTWARE (keys / values / size) | 105902 / 179683 / 32.6 MB | 105744 / 179217 / 32.6 MB |
| SYSTEM (keys / values / size) | 11626 / 30829 / 4.7 MB | 6062 / 21213 / 3.3 MB |
| SAM, SECURITY | 13 users, 1781 groups (section 6) | the same |
| Build time / memory | 11 s / 0.9 GB | 5-13 s / 0.7 GB |

Sizes are uncompressed, MB = 10^6 bytes, without the hives. All figures are those of the 0.7 image, except the last row, which was
measured earlier.

**Released images**: `w10m-pack info` shows the id in a pack; an installed drive records the same id in `.w10m-image`. Update
tests need the old copy, so the released trees and packs must all be kept, and checked against each other with `w10m-pack verify`.

```
cd <project root>
cargo build --release --manifest-path crates/w10m-image/Cargo.toml
crates/w10m-image/target/release/w10m-image build --profile crates/w10m-image/profiles/core.toml --out work/rootfs/core --replace
```

Other subcommands: `plan` (only lists what is taken and left out, and the sizes), `accounts` (the list of accounts and the hash of
its inputs, used by `guest/provision.sh`), `dump <hive> [key] [--depth n] [--raw]`, `verify <drive>`, `manifest <wcp.dll> <file>`.
For drives that have been started (see 06, section 9):

- `settle <drive>`: merges the registry journal `POCKETNT.JOURNAL` into the hives, including the hives that programs loaded
  themselves, by the rules of the kernel's replay; records whose place cannot be found are listed.
- `provisioned`: turns the changes made by one first start into a directory; `build --provisioned directory` merges it into the
  image.
- `digest <build>`: the SHA-256 of a drive, by which the two make sure that it is the same drive.

`verify` also checks: AntiTheftSvc has an RPC trigger; the image contains nothing that belongs to one particular phone or user
(machine identifiers, keys, the user's answers in the first setup, see 06, section 9);
the licence files that Microsoft ships with the apps are kept as they are, identical to the originals in
`Programs\CommonFiles\Xaps`. core and full both pass [measured].
The tool cannot read two hives in an old format (`settings.dat`, `BCD-Template`); `verify` lists them.

**Our own files**: files that do not come from Microsoft are written in `[[ours]]` in the profile. There are 26 of them, and another
48 belong to our apps (`own-apps.toml`). 0.7.5 had 22: no 32-bit `pntd3d.dll`. 0.7 had 21: no 32-bit `pntcamera.dll`. 0.6 had 18: no `pntcamera.dll`, `pntspeaker.dll` or `setup.exe`.

| File | Purpose | Run before the build |
|---|---|---|
| `Windows\System32\pntd3d.dll` | The Direct3D 11 driver for the phone's graphics processor, see 07 | `bash kernel/driver/umd/build.sh work/build/driver/pntd3d.dll`; build it under exactly this file name, because the name is written into the file |
| `Windows\SysArm32\pntd3d.dll` | The same for 32-bit programs, see 07, section 13.19 | `bash kernel/driver/umd/build.sh work/build/driver/arm/pntd3d.dll arm` |
| `Windows\System32\pntcamera.dll` | The phone's camera, as a media source of Media Foundation, see 09 | `bash kernel/driver/camera/build.sh work/build/driver/camera/pntcamera.dll`; the name of the output file is written into the file, so another name gives another hash |
| `Windows\SysArm32\pntcamera.dll` | The same for 32-bit programs, Windows' own Camera among them, see 09, section 11 | `bash kernel/driver/camera/build.sh work/build/driver/camera/arm/pntcamera.dll arm` |
| `Windows\System32\pntspeaker.dll` | Sound output, see "Sound needs only one file" below | `bash kernel/driver/speaker/build.sh work/build/kernel-snd/pntspeaker.dll` |
| `Programs\W10M\setup.exe` | The service W10MApps, see 11 | `apps/build.py setup` |
| 17 DLLs in `Windows\SysArm32\forwarders` | Forwarding files for 32-bit programs, `kernel32.dll` and others, see 04, section 12.4 | `bash kernel/driver/forwarders/build.sh work/build/driver/forwarders` |

- The same source gives the same files [measured]. The profile holds the SHA-256 of each file, and `build` and `verify` accept
  only that one; when the source changes, the profile has to change. `verify` reads `profiles/full.toml` by default; `--profile`
  names another.
- They are not signed and not in `signed.tsv`, so they cannot run in a protected process. Their owner and rights are those of the
  Microsoft file that `rights_of` names, and are written in `security.tsv`; a directory that is in no package (here
  `SysArm32\forwarders`) gets the rights of the directory which that Microsoft file is in.
- Rules that can be removed as one block (2026-12-27): they are written in a separate profile file, which `full.toml` brings in
  with the single line `includes = ["own-apps.toml"]`, and they come last. Delete that line and the whole block is gone, from
  `core.toml` too.
  Our own apps, developer mode and the default apps are done this way: `own-apps.toml` has the 48 files of six apps and 11
  registry values, but not the value for developer mode (see below). The service W10MApps is not in this block; its rules are at
  the end of `full.toml`, and every image has it. After `setup.exe` or an app is rebuilt, the checksums in the profile must be
  changed with it, or the build stops. Images with and without this block have both been built, and both pass `verify`; they
  differ only in the files of the apps and in 7 values of `DefaultApplications`.
- Before a release, look at the last line of `verify`, `consent` (2026-12-27). It looks only at the drive itself, not at the
  profile, so it also sees what has got into the image without being asked for: app packages whose name begins with `W10M.` (from
  every `AppxManifest.xml` on the drive), whether developer mode or sideloading is on (`AppModelUnlock` and two policy keys), and
  which file name extensions our apps open by default.
  It only reports, and fails in a single case: when the image itself carries a value for developer mode or sideloading (0 counts
  too, it means that the user turned it off), or setup.exe's mark `W10MApps\DeveloperMode`. An image without this block must give:
  `consent      own apps: none; developer mode: off; default apps of ours: none`, followed by the state of Wi-Fi. Side builds
  (core) with and without the apps have both been tried [measured]. The present profile should give: six apps (Browser,
  Calculator, Camera, Clock, Notes, Photos), `developer mode: off in the image, switched on by setup.exe for our apps` (written
  only when our apps are on the drive and `setup.exe` contains the name of this value),
  `.bmp .gif .htm .html .jpeg .jpg .png http https .txt .csv`, and at the end `Wi-Fi: off`.
- Wi-Fi is a separate block too, `wifi.toml` (2026-12-27). It is not in the image: since 2026-12-29 the app brings `pntwifi.dll`
  and the kernel switches the services on (10-wifi.md, section 2), so no new image is needed. For an image that has it, the kernel
  and `pntwifi.dll` must both have the patch for joining; if one lacks it, the Wi-Fi page asks for a password that has nowhere to
  go. To bring it in, write `"wifi.toml"` in `includes`; nothing else needs to change:
  `start = "package"` lets WlanSvc start as the value in Microsoft's package says, whatever the "disabled" rule in `full.toml`.
  Both have been built [measured]; the last line of `verify` says `Wi-Fi: on`, `off`, or `INCOMPLETE` (only one of WlanSvc and
  pntwifi can start; the kernel then offers no adapter).
- Sound needs only one file, `pntspeaker.dll` (2026-12-27), used together with a kernel that has sound; the three sound services
  are still "on demand" in the profile, and the kernel starts them itself once it sees this file and the apps are installed.
  `ChecksApps` of the service W10MApps and `setup.exe` 1.3.0 are a pair as well: if one is missing, the kernel does not write
  `POCKETNT.APPS`.
- The switch for developer mode keeps the user's choice after an update (2026-12-27) [measured, on the development machine, with
  the registry of 0.6.1 and a real journal]: the 0.7 image does not carry this value; `setup.exe` 1.3.2 writes 1 once, after
  Windows' own part has been installed, and notes `W10MApps\DeveloperMode` = 1; for the reason see 06-provisioning.md, section 5.
  A 1 that came with an old trial image and that the user never touched is removed in the update together with the old image (the
  same if it was turned off and on again), and `setup.exe` then writes it (tested by deleting this value, not on an updated
  drive). In an update from 0.6.1, a 0 or 1 in the journal stays as it is. After it has been turned off in Settings
  (`SetIsDeveloperModeEnabled` writes 0, it does not delete), the 0 in the journal survives all later updates, whether it was
  turned off on 0.6.1 or on an image with the apps. Once it is off, Windows no longer opens our apps. Values of
  `DefaultApplications` that a program has changed are kept in the same way.
- When a whole folder is ours (2026-12-27): `[[directory]]` can have `rights = '<SDDL>'`, and the `[[ours]]` below it then have no
  `rights_of`. `security.tsv` gets only one more line, and the kernel passes it on to everything below, including files that
  Windows puts there later.
  A directory that Microsoft's packages already have, a directory in between with rights of its own, or an SDDL that cannot be
  inherited makes the build fail. At present `Programs\W10M` uses it.
- The forwarding files do no harm with an old kernel; they are just not found [inferred, not tested].
- **`pntd3d.dll` can only be paired with kernels from after 2026-12-26 14:45.** Earlier kernels give every program the graphics
  driver as soon as they see this file, whatever the app's switch says: in a test of dwm with an old kernel, it loaded pntd3d.dll
  instead of WARP, and the colours of the picture were wrong; the new kernel still uses WARP by default, and the dwm test passes
  [measured]. With an old kernel, set `POCKETNT_GPU=0` or delete this file from the drive.

Output: `c/` is the content of the drive; `report.json` lists every package, and for every rule its reason and how much it
dropped; `security.tsv` is the SDDL of files and directories (over 6900 entries, which the host's file system cannot store);
`security.bin` is the same content for the kernel to map directly (`src/packed.rs`; for the format and its use see 02-kernel.md,
section 24). It carries a version number and the SHA-256 of `security.tsv`, and `verify` checks that the two agree. For five of
the directories (the root of C:, `Data`, `Data\Users` and so on) no package says anything, and we decided (`UNSAID`); if a package
does say something, the build stops;
`attributes.tsv` has the file attributes that are not the default (306 entries: path, tab, FILE_ATTRIBUTE_* in hexadecimal), for
`w10m-pack --attributes`;
`absent.tsv` has the program modules that are in the packages but not on the drive (330 for core, 109 for full), for `verify`;
`signed.tsv` has the programs signed by Microsoft: SHA-256, signing level, the kinds of protected process allowed, path (4918 for
core); by it the kernel decides what may run in a protected process.
Two builds from the same input give an output directory that is the same byte for byte [measured]. A failed build leaves only
`<out>.partial`; `--replace` renames first and then deletes the old one.

## 2. Decompressing the manifests (DCM + PA30)

- All 875 `.manifest` files are `DCM\x01` + PA30. The base is a resource of `servicing\wcp.dll` (type 614, name 1), 9066 bytes of
  XML.
- The decoder is our own (`src/pa30/`). It supports only the RAW type, and explicitly refuses the transforms for executables. The
  main points of the format:
  - Header: `PA30`, a FILETIME, then a bit stream (low bits first, the first 3 bits are the number of padding bits): type set,
    type, flags, target size, hash algorithm, hash, preprocessing buffer, patch buffer.
  - Integers: the number of nibbles in unary, then the nibbles.
  - Patch: rift table, Huffman code lengths by block (main table 600, length table 256, alignment table 16), matches in the style
    of LZX. The window begins with the base, and the target follows it.
  - Huffman is the reverse of DEFLATE: the numerically smallest codes are the longest.
- **There is no hash in the PA30 headers.** In all 875 headers the algorithm is 0 and the hash is empty, so a comparison with a
  hash in the header is impossible. The check used instead is stronger: the SHA-256 of the decoded result must appear in the
  package's signature catalogue `update.cat`.
- [measured] 875/875 decode successfully, have the length given in the header, are well-formed XML, and have their SHA-256 in
  `update.cat`; so do 347/347 `update.mum`. The tool enforces the check in every build, and any mismatch is a failure. The
  signature chain of `update.cat` itself has not been verified.

There is no need to fall back to running `msdelta.dll`.

## 3. Placing the files

- `update.mum` and the manifests agree completely on the target and the SHA-256 of 9335 files [measured]. The key that joins them
  is the path inside the cab: `name` in the manifest is the source path inside the component's directory, and target =
  `destinationPath` + the last part of `name`.
- Macros:

| Macro `$(runtime.…)` | Location |
|---|---|
| bootdrive | `C:\` |
| systemroot, windows | `\Windows` |
| system32, drivers, wbem | `\Windows\System32`, `…\drivers`, `…\wbem` |
| system, fonts, inf | `\Windows\System`, `\Windows\Fonts`, `\Windows\INF` |
| programdata, startmenu | `\ProgramData`, `\ProgramData\Microsoft\Windows\Start Menu` |

- Partitions: MainOS → `C:\`; Data → `C:\Data`; EFIESP → `C:\EFIESP` (only the boot configuration BCD is kept, no boot loader is
  installed); UpdateOS is a different system and is not placed.
- **`System32` of the ARM32 packages (`arm64.arm`, `*.guest`) → `SysArm32`, data files included.** Evidence:
  - [code] For this architecture wcp.dll and CbsCore.dll use `\SystemRoot\SysArm32\`, `SysArm32\drivers\`.
  - [code] The ARM64 `AppPreInstaller.exe` has `%systemdrive%\Windows\SysARM32\Provisioning\Microsoft\` written in it, which fits
    the placement of the 41 `MPAP_*` files.
  - [measured] No name clashes at all with the 1485 `SysArm32` files that the ARM64 packages bring themselves.
  - [measured] Import check: ARM64 resolved against System32 and ARM32 against SysArm32, expanded through apisetschema; 433 306
    imported functions checked in all, and only 1 ARM32 function is missing (`msvcrt!??1type_info`, referred to by 4 files,
    coreclr among them).
- [measured] There are no name clashes between the selected packages. The packages are not consistent in the case of directory
  names (`DATA\USERS`, `Data\Users`), and the tool brings them to one spelling: of the 2299 directories in all manifests, 316 have
  more than one spelling. [measured] After installation in the virtual machine (case-sensitive), none of the 9856 paths differ
  only in case.
  At the end of every build the tool compares each actual name on the drive with the spelling it should have, and fails if they
  differ, because macOS hides this kind of mistake.
- `System32\win32kbase.sys` is kept in both profiles, while the other win32k files are still dropped from core: PocketNT maps it
  into user mode and uses its DirectComposition part to produce batches for dwm. The kernel calls it at fixed addresses, so
  `verify` requires that the file exists and that its PE timestamp is `0xE71B774D`; a missing file and a different timestamp both
  fail [measured].
- The shell uses `res://module!resource` to take interface resources from other modules, and dropping a wrong module only shows at
  run time. `verify` scans all PE files on the drive for such references: if the module is not on the drive but is in a package,
  it fails, unless the profile has an `[[absent]]` rule that states the reason (at present none is needed). [measured] core refers
  to 212 modules; 20 are in no package at all (such as `ut_phoneshellui`, `ieframe.dll`), and the rest are all there. A copy
  without `HWRPanel.dll` failed as expected, and `ShellChrome.dll` was named as the one referring to it.
- core therefore keeps `HWRPanel.dll` (`ShellChrome.dll` wants its `WritingPanel.uix`) and `HWRFramework.dll` (which has the two
  COM classes that the former creates); the recognisers are still dropped.
- `System32\dllhost.exe` (the COM surrogate process) is only in the package `microsoft.mobilecore.updateos` and is taken out on
  its own by a `[[file]]` rule in the profile; it is the same version, 10.0.15254.0.
- The empty directories `EFIESP`, `DPP` and `MMOS` are mount points for other partitions of the phone, and are created by
  `[[directory]]` rules.
- [measured] Apart from the hives (and in full another 582 `.cat`/`.mum`), the SHA-256 of every file on the output drive can be
  found in an `update.mum`; checked with an independent script.

### The three directory copies at the first start

`BootPrep.exe` is a native program that smss runs according to `Session Manager\BootExecuteNoPnpSync`. [code] If
`C:\Data\FirstBoot.Complete` does not meet the condition for skipping, it copies file by file:

| Source | Target |
|---|---|
| `C:\ProgramData` | `C:\Data\ProgramData` |
| `C:\Users\Default` | `C:\Data\Users\Default` |
| `C:\Windows\System32\Config\SystemProfile` | `C:\Data\Users\System` |

The tool already makes these three copies in the build, so nothing depends on BootPrep; if it runs once more, it only overwrites.
The tool does not create `FirstBoot.Complete`, because AccountProvSvc refers to it too.

## 4. The choice of packages

The profiles are in `crates/w10m-image/profiles/`. Every rule has a reason; `core` inherits from `full` and adds more rules that
drop things.

**A pure retail image cannot be put together from this set of packages** [measured]: 6 packages on the Production side of the FM,
`RELEASE_PRODUCTION.*` and others, do not exist; there is only `RELEASE_TEST` (the mark of the release type,
`SBCPUpdatePolicy.dat`, the Miracast receiver). What the Production side originally contained cannot be known.
There are interface resources for en-US only, and for 1440x2560 only.

full takes:

| Content | Packages | MB |
|---|---|---|
| The OneCore base (mobilecore.prod, PRODUCTION_CORE) | 2 | 1577.8 |
| BasePackages | 213 | 431.6 |
| Apps on the data partition (16GBFeaturesOnData / OnSystem) | 23 | 614.2 |
| Keyboards for 8 languages | 8 | 143.9 |
| en-US speech | 1 | 47.9 |
| Continuum | 3 | 39.8 |
| Retail demo | 4 | 26.0 |
| SMS, Skype | 6 | 12.6 |
| PRERELEASE_PROTECTED (the real `startmenu.dll`, `ShellChrome.dll`, `oobeeng.dll`) | 19 | 11.9 |
| MS_SELFHOST (cmd, reg, sc, tlist, kill, tracelog, netsh, telnetd, ftpd...) | 2 | 11.3 |
| Small features (STANDARD_FEATURE_1 contains `FingerKB.dll`, used by the keyboard) | 4 | 8.5 |
| PerfMon, SystemInfo | 2 | 1.0 |
| Software navigation bar, RELEASE_TEST | 4 | 0.3 |

full leaves out (54 packages): UpdateOS, boot partitions, Qualcomm's test tools and WDTF, kernel debugging / dumps / the test
`ci.dll`, factory flashing, Microsoft's self-test apps, FieldMedic / feedback, the selfhost splash screen and feedback tile,
DebugMenu (its registration manifest is in the excluded Qualcomm test package, so it could not be registered even if it were
installed).

core also removes:

| Content | MB |
|---|---|
| The full versions of Office, MSN, Xbox, Music, Video, 3D Viewer and Wallet (the stub packages on the system partition are kept) | 593.6 |
| Keyboards: en-US and zh-CN are kept | 88.7 |
| Speech models, spatial sound | 52.6 |
| The NT kernel, win32k, drivers, INF, and 5697 keys such as `DriverDatabase` | 50.2 |
| Continuum | 39.8 |
| OneDrive, Feedback Hub | 26.1 |
| Retail demo | 26.0 |
| Ringtones other than the default ones | 24.8 |
| OCR, handwriting recognisers | 20.7 |
| Word breaking for Traditional Chinese and Japanese | 12.7 |
| The servicing stack for updates (with its x86 part), upgrade migration | 11.7 |
| Tools of the test side and tools with a user interface | 1.2 |
| Telemetry | 2.7 |

- For how services start see section 7.
- [measured] What core drops breaks no import: the missing DLLs are a subset of those missing in full. DLLs loaded only at the first
  call were not checked at first, and one was missing up to 0.7.5: `VideoSinkOTA.dll`, for which Windows' own Camera ended (09,
  section 12). It is kept now, and it was the only one. DLLs that a program loads by a name of its own were not checked.
- What could still be cut (not dropped, risky): Cortana 90 MB (used by the search key and reminders), SysArm32 582 MB (ARM32 apps
  need it; it could be unpacked on demand), fonts 97 MB.

## 5. The registry

It comes from `registryKeys` in the manifests; all packages together have 128 870 key elements and 232 579 value elements.

### Rules for merging

| Case | Treatment | Basis |
|---|---|---|
| Same key and value | One is kept (3120 times) | [measured] |
| One side has `priority="-1"` (the defaults of mobilecore) | The other side wins (747 times) | [measured] apart from lists, every conflict has exactly one winner |
| REG_MULTI_SZ of the same priority | Merged, duplicates removed (54 times, e.g. `AppsUnderDefApps`) | [inferred] |
| `operationHint="replace"` | Replace | [inferred] taken literally |
| Same priority, different data | Reported as a conflict | [measured] 0 times |

Details of the encoding: the 16 hexadecimal digits of a QWORD are in the byte order of memory; the type can be a hexadecimal
number of 8 digits; an empty string is written as one UTF-16 NUL.

### ARM32 redirection (WowAA32Node)

[code] The table of rules comes from wcp.dll (0x18031dbb8) and is copied in full in `src/wow.rs`:

- `HKLM\SOFTWARE\X` → `HKLM\SOFTWARE\WowAA32Node\X`, except for the shared subtrees (such as `Policies`,
  `Microsoft\SecurityManager`, `Microsoft\Input`, `Microsoft\Shell`).
- `Classes` is shared, but `CLSID`, `Interface`, `DirectShow`, `Media Type`, `MediaFoundation` → `Classes\WowAA32Node\…`, with 4
  CLSIDs as further exceptions.
- `SYSTEM` is not redirected.

At run time 32-bit processes use the same set of rules, in two places [code]: `wow64.dll` has a tree (0x6790), by which it
rewrites the path when a 32-bit program opens a key; and there are 73 registry links, created by `smss.exe` at boot, which connect
the keys that both sides must see back to the shared copy.

### Security descriptors

- Keys: the SDDL is converted to binary, inherited downwards by the rules for CI/IO/NP, CREATOR OWNER and generic rights, and
  written into `sk` cells. PocketNT ignores them at present, but AppX deployment checks them (see 06-provisioning.md).
- `opaqueObject` (the `Security` of services, AppID permissions, WMI, WNF): a base descriptor plus the ACEs that packages append.
  Where there are only appended parts, it starts from the default owner, DACL and label selected by `flags`.
  The three tables of defaults and the rules come from `UpdateAPI.dll` (ResourceAccessControl), which Microsoft used when making
  images [static]; see `compose` in `merge.rs`. In core 271 objects use these defaults.
- The descriptors of the hive roots are the usual values of desktop systems [inferred].

### The hives and PocketNT

- Written are `SYSTEM SOFTWARE SAM SECURITY DEFAULT DRIVERS`, and `NTUSER.DAT` (from HKCU) to `Users\Default`,
  `Data\Users\Default`, `Data\Users\DefApps`, `Users\user` (PocketNT now reads the last one).
- The format is regf 1.5, with `lh`/`ri` lists and `db` big data.
- [measured] The code that reads hives in PocketNT's `registry.cpp` was compiled unchanged for the host and read the 7 hives of
  full and 4 of core; the result is the same line for line as the tool's `dump` (285 586 lines for SOFTWARE). The unit tests also
  read them with the third-party library `nt-hive`.
- `CurrentControlSet` is not written; the kernel creates the link according to `Select\Current`.
- HKLM\BCD is another file: `EFIESP\efi\Microsoft\Boot\BCD`, 112 keys, from `Microsoft.EFIESP.Production` and
  `Microsoft.MS_BOOTSEQUENCE_RETAIL.EFIESP`; StorageSvc loads it by path through `bcd.dll`. Its content is the same line for line
  as the one made by hand [measured].

### Compared with `make_rootfs.py` (Windows 11)

| Item | Windows 11 | Here |
|---|---|---|
| Hives | Copied from the image | Generated from the manifests |
| `Select`, `Setup`, `ComputerName`, `Session Manager`, environment variables | Come with the image | All in the packages; the tool does not have to add values |
| Directories | Creates user directories, `Temp`, `LogFiles`, `winevt\Logs`, `AppRepository` | The same, but under `C:\Data` as ProfileList says |
| pntd3d | Copied in | The same, with `[[ours]]` (section 1) |
| comctl32 v6, pntaudio, pntshell, font substitution | Copied in | Not done, for the kernel / shell part to decide |
| Accounts | Created when lsass runs for the first time | Already in the image, see section 6 |

When PocketNT starts it rewrites the computer name, ProfileList (to `C:\Users\user`) and the start types of services; this has to
be looked at again when adapting it to 15254.

## 6. Accounts (SAM and SECURITY)

### How the image of a real phone gets its accounts

- [code] The component installer in wcp.dll (`GroupTrusteeInstaller`, grouptrustee.cpp) loads `offlinelsa.dll` and
  `offlinesam.dll`. The condition is that `System32\AccountProvSvc.dll` exists.
- The data comes from `<groupTrustee>` in the manifests, which only two packages have: Microsoft.MainOS.Production (10 accounts,
  176 groups) and Microsoft.Comms.guest. `offlineProvisioned` in the registry and SecurityManager take no part in creating
  accounts; the updater reads them.
- `Control\Lsa\OfflineLSA\DBOptions` gives the machine SID `S-1-5-21-2702878673-795188819-444038987` and `CreateEmptyAuditPolicy`;
  `OfflineSAM\DBOptions` is empty.

RIDs are assigned in the order of creation, from 1000:

| RID | Name | Basis |
|---|---|---|
| 1000-1028 | `ReservedGroup1`...`29` | [code] created until RID ≥ 0x404 |
| 1029 | `ServiceUserGroup` | [code] [measured] |
| 1030 | `DefAppsCapabilitiesGroup` | as above |
| 1031-2780 | `CapabilityGroup1`...`1750`, **RID = 1030 + N** | as above |
| **2781** | **`DefApps`** | as above; before, this was only inferred |
| 2782-2790 | PRINTSVC, VSSTDCOLSVC, WPAUDIO, WPCOMMSSERVICES, WPCRITICAL, WPNETWORK, WPNETWORKDRM, WPNETWORKPII, WPNONETWORK | sorted by name [code]; the order "accounts first, then groups" is [inferred], but no ACL uses these RIDs |

Checked against the ACLs [measured]: the registry values, key descriptors and `security.tsv` of the image mention 384 different
RIDs (44 838 times in core), and all of them are in the SAM. `verify` checks this every time, and fails if one cannot be found.
Another, independent piece of evidence: comparing `ServiceCapabilitySID` + `BoundServiceGroups` of the capabilities in the
registry with the group members in the manifests by RID = 1030 + N, 146 agree completely, 27 are subsets, and there is no
contradiction.

### What the tool does

The content of the SAM is produced by Microsoft's DLLs, not written by hand:

1. `guest/provision.c` (an ARM64 Windows program) copies the order of calls in wcp.dll and calls the `…External` functions of
   offlinesam / offlinelsa. The ordinary versions need `NtLoadKey`, which PocketNT does not have.
   They write to a separate place, `\Registry\Machine\Provision`, so that the running system's own lsass does not get mixed in.
2. `guest/provision.sh <device directory>` compiles, runs and fetches the result, in about 3 seconds; it is stored as
   `accounts.tsv` (1.6 MB of text).
3. The build imports it. `accounts.tsv` begins with the SHA-256 of the inputs: the list of accounts, provision.c, three DLLs, the
   three keys `Lsa` / `ProductOptions` / `UILanguages`.
   If one of them differs, the build fails and says which one. `--without-accounts` builds a drive without accounts.

- Repeated runs (three pairs of results compared) differ only in the timestamps of the domains, 2 meaningless bytes of RXACT, and
  the random keys (the boot key and `PolEKList`, which is encrypted with it) [measured]. So the result has to be cached and must
  not be made anew each time.
- The boot key is in the class names of `Control\Lsa\{JD,Skew1,GBG,Data}`, and `Lsa\SecureBoot`=1 is needed as well; without it
  lsass cannot decrypt the database and loads no security package [measured].
- `SECURITY\SAM` is a link to `SAM\SAM`. The NT kernel creates it at startup; here it is written in the hive, and PocketNT can
  follow it.

### The result on PocketNT

`guest/check.sh <device directory>` checks on a freshly installed drive; all of this is [measured]:

- `LookupAccountName` finds all 1794 names (13 users, 1781 groups), with RIDs the same line for line as in `accounts.tsv`.
- A service whose `ObjectName` is `.\DefApps` runs as `…-2781`, and the 57 groups in its token are exactly those in the SAM. The
  groups of WPNETWORK (102), WPCRITICAL (41) and WPNONETWORK (87), compared by hand, agree too.
  Condition one: the account must have `SeServiceLogonRight`. It is not in the image, because on a real phone AccountProvSvc
  grants it at the first start; check.sh grants it itself.
  Condition two: the service must be created at run time. For services already in the hive, the kernel at present changes
  `ObjectName` to LocalSystem.
- `AccountProvSvc` gets past 80070534. For comparison: with the same kernel, a drive without accounts stops at 80070534; a drive
  with accounts goes on to log on LocalService, and stops at `NtLoadKey`, which the kernel refuses (80070005).
  On the present kernel it stops even earlier, at 80070FA0 (an empty list of device interfaces); the two comparisons above used a
  copy of AccountProvSvc.dll with one instruction changed, which skips this step. The copy is only on the test drive; the file in
  the image is not changed.
- If the key `HKU\<SID>` of each account is also created beforehand, AccountProvSvc itself grants DefApps the right to log on as a
  service and writes the `_SC_*` passwords for its 16 services, after which `.\DefApps` services can start without check.sh
  granting anything; it stops at `NtLoadKeyEx`, which loads the DefApps profile.
- The time from the first start of a new drive until the services are available fell from about 1.0 seconds to 0.3 seconds: lsass
  no longer has to run once first to create the database.

## 7. How services start

The profile has `[[service]]` (postponed to `demand` or `disabled`, each with a reason), `[[dependency]]` (removed from every
`DependOnService`), `[[trigger]]` (`TriggerInfo` keeps only the types listed; the services in `except` keep all of theirs, and a
name there that has no trigger to lose makes the build fail) and `[[drop]] keys`. Rules only ever delay a start, they never bring
one forward; a rule that matches no service makes the build fail.
`services` in `report.json` lists which services each rule changed, and what the original values were.

`[[group]]` (2026-12-27) moves a service from one group of svchost.exe to another, that is, to another process: it changes the
group name after `-k` in `ImagePath`, and the two lists under `Windows NT\CurrentVersion\Svchost`.
The build fails in these cases: the accounts (`ObjectName`) differ; only one side has a restricted SID (`ServiceSidType` 3); the
service is not of the type that shares a process (`Type` is not 0x20);
a service has no list of privileges (which amounts to all the privileges of the account); the privileges that the process gains by
it are not exactly the `gains` written in the rule. `svchost` in `report.json` lists the result.
**It does not check `esent.dll`**: two services with databases, put together, silently lose data; check this yourself before
adding a rule. For what was merged and why, see `06-provisioning.md` 7.4.
When `from` and `into` name the same group, this adds a service of our own (whose `ImagePath` already names that group) to the
list that svchost.exe reads. Such a service must have `RequiredPrivileges` too; otherwise the whole process gets all the
privileges of the account, and the build stops.

The values come from `02-kernel.md`, section 5 (tried one by one in the virtual machine):

| Content | Number |
|---|---|
| Started automatically | 24: RpcSs, RpcEptMapper, DcomLaunch, Power, Dnscache, nsi, SystemEventsBroker, AccountProvSvc, ProfSvc, UserManager, StorageSvc, LaunchAppSvc, BrokerInfrastructure, CoreMessagingRegistrar, TaskSchedulerSvc, pacmanservice, execmanservice, InputService, CryptSvc, FontCache, BFE, MpsSvc, PhoneSvc, powernotif (the kernel answers its question about the battery; the status bar needs it) |
| Drivers changed to on demand | 55 |
| Other services changed to on demand | Schedule, SamSs, 3 for audio, Dhcp, NlaSvc, DusmSvc, JITCache, CDPSvc, WLID2MSA, MediaDataSvc |
| Disabled | Telephony and radio (without PhoneSvc), Bluetooth, telemetry and crash reports, selfhost debugging, system updates, file sharing and IPsec, Hyper-V guest services; NetSetupSvc, WSearch. 48 in all (`report.json`) |
| No longer disabled | BFE, MpsSvc: the deployment engine writes firewall rules when it registers an AppX package (the rules have no effect on sockets, see `06-provisioning.md`, section 8). PhoneSvc: the licence page of oobe waits forever for a state that only this service publishes (same note, 7.1) |
| Dependencies removed (nsiproxy, Afd, Tdx, Tcpip) | 17 places: all are drivers that PocketNT replaces. nsi and BFE are real services, and dependencies on them are left as they are |
| `TriggerInfo` | Only type 6 is kept (RPC interface, 76 triggers); 93 triggers are removed, belonging to 54 services (68 of them are type 7, that is WNF, not tried yet) |

- **Do not disable `dmwappushservice`**: PhoneProvisioner would wait for it forever, and the table of services shows nothing
  wrong. After a change, look at the three gate states in the output of `kernel/scripts/vm.sh boot`.
- [measured] The new core was started 3 times from a brand new drive and 7 times from a drive that had been started before: no
  automatic service was missing, `WNF_DEVM_PROVISIONING_COMPLETE` was published by the system every time, and there were 20 to 22
  Linux processes.
  More services run at the first start, because apps are being registered: the present core has 32 the first time (at most 27
  Linux processes) and 25 to 28 afterwards (at most 21); the difference is all services started on demand.
  In both starts all three gate states were published by the system; the value of `WNF_UMGR_SIHOST_READY` is the session number,
  so a 0 is normal.
- Programs removed: `WinsockSec.exe`, `C:\test\netlogctl.exe` and two `DuMigrationProvisioner`, the first two together with their
  schedules (two GUIDs under `WPTaskScheduler`).
  They are tools for testing and upgrading, and would run at every start. (The reason given earlier, "needs `conhost.exe`, which
  is not in the image", is wrong: the phone's console is in csrss, see [02-kernel.md](02-kernel.md), section 20.) All manifests
  and the whole drive were searched: no other program starts the first two; the last two are started by
  `DataMigrationManager.exe`, and `PhoneProvisioner.exe` has their paths in it too. What it uses them for was not analysed one by
  one; with them removed its result did not change [measured]. The only references left are the names of message files of event
  providers and the entries in SecurityManager.
- The phone's image has no LSM or DeviceInstall service; the special treatment of them in the kernel has no effect here.

## 8. Facts for the kernel and the shell

- **Paths**: the user directories are in `C:\Data\Users`; `%ProgramData%` = `C:\Data\ProgramData`; `TEMP` =
  `C:\Data\SystemData\Temp`; LocalService / NetworkService are in `C:\Data\SharedData\ServiceProfiles`.
- **The machine SID is fixed**: `S-1-5-21-2702878673-795188819-444038987`; for accounts and RIDs see section 6.
- **`Winlogon\Shell` = `coreshellhost.exe`, and this file is in no package**; nor is the manifest of
  `microsoft.windows.zstartapp`, which `MPAP_zStartApp_001` points to. The real Start is the ARM64
  `Programs\Start\starthost.exe` + `startmenu.dll` (see `03-shell.md`).
- **`kernel32.dll`, `advapi32.dll`, `shell32.dll` and others are not in System32**, only in `System32\forwarders` (17; ARM64 only
  in Microsoft's packages; we add those for ARM32, see section 1). Of the 30 KnownDLLs, 10 have no file in System32, so missing
  ones must be allowed when `\KnownDlls` is created.
- The default value of `Wow64\arm` is `wowarmhw.dll` (this confirms the inference in `04-arm32.md`).
- `MediaDataSvc` is an ARM32 service: `WOW64=1`, its DLL is only in SysArm32. Its package has it start by itself; it is on demand here (section 7).
- `HKLM\DRIVERS` is a separate hive, which PocketNT does not mount; whether user mode needs it is unknown.

## 9. App registration and the first start

This section is an analysis of the image's content from before anything was run; for the actual sequence and the results of
registration see `06-provisioning.md`, which prevails where the two differ.

What the packages contain (full):

| Content | Location | Number |
|---|---|---|
| Preinstalled app packages | `Programs\CommonFiles\Xaps` | 45 |
| App packages of the full versions | `Data\SharedData\Provisioning\tempXaps` | 17 |
| System apps (already unpacked, with AppxManifest.xml) | `Windows\SystemApps` 13, `Windows\DockingController` 1 | 14 |
| `mxipcold_*.provxml` | `Programs\PhoneProvisioner\Microsoft` | 55 (and 2 OEM) |
| `MPAP_*.provxml` | `SysArm32\Provisioning\Microsoft` 41, `System32\Provisioning\Microsoft` 4, `Programs\CommonFiles\Provisioning` 8 | 53 |
| `mxipupdate*_*.provxml` | `Windows\Migrators`, used only in system upgrades | 123 |

The packages contain **no** ready-made database at all: no `StateRepository-*.srd`, no `pacman.edb`. They are all created at the
first start.

The sequence expected before it was run:

1. smss runs `BootPrep.exe`, which copies the three directories of section 3. [code]
2. services starts `AccountProvSvc`: the accounts are already in the image; it grants logon rights, writes the services' passwords
   and creates the profiles. [code], the first two [measured]
3. `PhoneProvisioner.exe` processes `mxipcold_*`: most are `AppMetadata` (pointing to `System32\Manifests\*PackMan.xml`, which
   registers the old-style shell programs such as Start and the settings pages); the rest are framework packages, `InboxPackage`
   and policies. It then starts `PhoneProvisionerOEM.exe` and `MvProvisionHost.exe`, and records that it is complete in
   `Software\Microsoft\PhoneProvisioner\ColdBootDone`. [code]
4. OOBE (`oobeeng.dll`) starts `AppPreInstaller.exe`, which processes `MPAP_*`: [code] (the order, frameworks first and then apps,
   is [inferred])
   - `InboxPackage`: gives the `AppxManifest.xml` in SystemApps.
   - `AppXPackage`: gives the stub package, the licence file that comes with the package, and the full package that
     `AltPackagePathOnData` points to.
5. Deployment goes through `pacmanserver.dll`, `InstallerWorker.exe` and the AppX deployment service, and writes `pacman.edb` and
   StateRepository. [inferred] from strings and imports, not traced.

`PhoneProvisioner.exe` is started by TaskSchedulerSvc, see `06-provisioning.md`.

Check of the references in the provxml files [measured]:

- In full, every `AltPackagePathOnData` has its file; in core 10 are missing, which are exactly the full versions of apps that it
  drops; the stub packages in the matching `AppXPath` are all there.
- For 6 references no file can be found anywhere in the packages, and their registration will fail: `SoftAPPackMan.xml`,
  `SpeechCPL.xml`, `ZunePackMan.xml`, `NocenterSettingsPackMan.xml`, and the `AppxManifest.xml` of MessageDialog and zStartApp.

## 10. Open questions

1. AccountProvSvc cannot run completely yet; that has to wait until the kernel supports an empty list of device interfaces and the
   loading of hives (section 6).
2. Whether the SAM made by offlinesam is the same as that of a real phone's factory image cannot be compared: there is no SAM of a
   real phone. What is the same is the code, the input and the RIDs.
3. ~~Where the table of keys shared with WowAA32Node is at run time~~: found, it is in `wow64.dll`, together with the 73 links
   that `smss.exe` creates (section 5).
4. The descriptors derived from the rules of `UpdateAPI.dll` have not been compared with a real phone (there is no registry of a
   real phone).
5. It has not been checked on a device whether every `user.nt.attributes` is there after unpacking (the packer accepted the whole
   `attributes.tsv`).
6. MapsBroker is disabled at present, with the reason "map downloads". But `MosHostClient.dll`, which the map control uses, opens
   and starts it, and the image has Maps [proven]. Changing it to `demand` should cost one more process, and only when it is
   used; this has not been tried, so 0.7 leaves it as it is, and it can be considered later.
