# 07 Graphics: from dwm.exe to the framebuffer

**English** · [简体中文](07-graphics.zh-CN.md)

Status (2026-12-26): M3 and M4 have passed. In a normal boot the unmodified shell (dwm.exe, MobileUI) and the first app, oobe.exe,
are shown on the screen: the "Welcome" page of the first boot and, after touching "Next", the second page (section 12). On the
debug drives (where oobe was skipped, section 13), Start, Settings, Storage and File Explorer can also be started by touch and
show their own pictures. All pictures are drawn by dwmcore, dxgi, d3d11 and d3d10warp.dll on our kernel. No Microsoft file was
modified, and there is no memory patch.

Marks: **[observed]** comes from run logs, disassembly or public symbols; **[inferred]** is concluded from observations and was
not verified separately.

## 1. Results and evidence

| Item | Result |
|---|---|
| Test | `kernel/tests/run.sh dwm`, ran for 62 seconds without a break, passed |
| Process | The same process at second 8 and at second 63 (same start time), 23-25 threads, about 96-121 MB (two runs) |
| Idle power use | 3-5 clock ticks of CPU in total during these 55 seconds |
| Picture | 1440x2560, one colour per row; top (0,255,0), bottom (170,170,170), as requested (linear 0.4 = sRGB 170) |
| Regression tests | 29 at that time; all those about the picture passed |

**One difference from the plan**: the plan says "mDWM.dll without the shell". mDWM.dll can start the compositor, but it never
creates a display target, so it will never draw anything [observed]. The test therefore uses our own `dwmhost.dll`
(`kernel/tests/gfx/dwmhost.c`): it has the same exports as mDWM, and in addition creates a desktop target and a gradient
background. It is loaded only when the debug option `POCKETNT_APISET` names it, which is off by default; no system file was
changed. Once M6 puts the real MobileUI in its place, it is no longer needed.

**Not verified**:
- It has run only as the shell user of the test virtual machine, not inside the app; the virtual machine has SELinux turned off,
  and whether executable mappings of the driver code in shared memory are allowed on a real phone is still unknown.
- For frame rates and the cost of WARP see section 10.2, for how the death of a graphics process is handled see section 10.4.

## 2. How the desktop's picture reaches the display (former open question 2)

[observed] The order of events in one frame:

1. `NtDCompositionBeginFrame` → `GetConnectionBatch` → `GetFrameLegacyTokens` → `GetFrameSurfaceUpdates`
2. First frame: `D3DKMTCreateDevice`, create a BGRA8 (format 87) primary surface of 1440x2560, `SetVidPnSourceOwner1`,
   `SetDisplayMode`
3. WARP draws with its own threads; `D3DKMTRender` submits only synchronisation commands
4. `D3DKMTPresent`: window 0, flags `0x401004` (Flip, PresentCountValid, PresentRegionsValid), token model 0
5. `ConfirmFrame` → `SetSyncRefreshCountWaitTarget` → wait for the vertical blank event → `DiscardFrame`
6. `D3DKMTGetDeviceState` type 4, reads the present statistics

Conclusion: dwmcore does not go through composition surfaces and does not use present tokens; it **flips the primary surface of
the display source directly**.

Our implementation (`win32k/scanout.cpp`): on a flip, what is new is copied into the shared framebuffer and the session host is
notified; from then on the host no longer composes windows itself and only passes on "this part has changed". The protocol to the
app has not changed. Because the copy is finished before Present returns, the buffer can be reused at once.

### 2.1 Why the display target was empty at first

[observed] dwmcore treats the lack of a display target as "occluded" (`0x087A0001`) and drops the whole frame. The target must
also meet two conditions:

- A **list of monitors** must be set on the target (target method +0x28; the monitor objects come from device methods +0x1A8 and +0x1B0).
  Setting only the flags is not enough.
- The flags at 0x7EC of `NtUserDisplayConfigGetDeviceInfo` types -2/-11 must have bit 1 and bit 2 (primary monitor); otherwise it
  returns `0x8898009D`.

## 3. WARP and its kernel half (15254)

[observed] The counterpart of d3d10warp.dll is BasicRender.sys. Microsoft has published its symbols, so the protocol can be read
completely. It differs from the 26100 version, which PocketNT supports.

Escape (type 0), the first u32 is the number:

| Number | Size | Purpose | Our answer |
|---|---|---|---|
| 0 | 0x38 | Device start: device pointer, 4 KB status page | +0x1C = 1, +0x20 = 0 |
| 1 | 0x10 | Asks on which node to put it | node 0, engine 1 |
| 3 | 8 | Protocol version | 2 |
| 4-7 | | Virtual addressing mode | not supported; WARP does not use it when bit 0 at +8 of the adapter's private data is 0 |

Command `SYNC {0x18, start event, completion event}`; the answer is `SYAK` in the same place:

- **Start event**: set by the kernel when it is the turn of these commands; WARP's thread waits for it
  (`AcquireSharedSurfaceAccess`).
- **Completion event**: set by WARP when it has finished drawing; until then the kernel does not continue this context
  (`WaitForUMD`, used before every present).

Implementation: one ordered queue per context, and one host thread that waits for all completion events, the equivalent of
BasicRender's worker thread. "Set and reset immediately afterwards" also counts as completion (counted by `releases()`).

Fences: for type 3 the value is written directly in the structure; only type 5 (monitored) has a pointer to an array.

## 4. The display clock

Refreshes are calculated from the performance counter, 60 per second unless `POCKETNT_REFRESH_RATE` names another number from 30 to
240 (anything else changes nothing), the n-th one at `n * 10^7 / rate`. The app passes the rate of its setting "Display refresh
rate"; "Auto" is the fastest mode of the phone's screen at its present size. dwmcore says with `SetSyncRefreshCountWaitTarget` which
refresh it waits for, and the clock thread wakes up only at that moment, so there are no timed wake-ups when idle. A flip counts as
"displayed" only from the next refresh on, and the statistics are answered accordingly.

This is a clock of our own. It has the rate of the phone's screen, but not its phase, and it goes on at its rate if Android changes
the screen's (battery saver).

Whoever asks for the rate gets this one: `NtGdiGetDeviceCaps` (`VREFRESH`), `NtUserEnumDisplaySettings`, `NtUserQueryDisplayConfig`,
`NtUserDisplayConfigGetDeviceInfo` and `NtGdiDdDDIGetDisplayModeList`. dwmcore passes it on: `IDCompositionDevice::GetFrameStatistics`
of another process says 60 and 120 [observed]. `NtGdiDdDDIGetScanLine` reads the same clock; the vertical blank is the first part of
a refresh, so that a program woken by the blank finds the line there. The test is `refresh`.

A flip copies whole rows in one piece where it can: for the whole screen 0.4 to 0.7 ms in dwm.exe, row by row 0.75 to 1.0 ms
[observed, m4client with "full", virtual machine, 1440x2560].

What a faster clock costs: section 13.11.

## 5. The driver code (win32kbase.sys)

- Only its DirectComposition part is called. Initialisation: `DCompositionSessionInitialize(1)`, the token manager (0x167328), the
  SFM token event (0x5A648).
- The addresses are valid only for the file with the timestamp `0xE71B774D`, which is checked on loading; if it does not match,
  there is no DirectComposition.
- The dxgkrnl function table 0x167C40-0x168400 is filled with placeholders that "stop when called and report the name"; 0x167DB8
  (present history, answers 0 entries) and 0x167EB8 (present queue event) are implemented.
- Imports that are not implemented also stop and report their name; they never return silently.

**Memory patches to Microsoft's code: none.**

| Module | Location | Original bytes | Reason |
|---|---|---|---|
| - | - | - | none at present |

(The function table and the token manager are the driver's own data, which on a real phone are filled in by dxgkrnl and
`InitializeGre`; they do not count as patches.)

## 6. Changes the product needs

1. The product must keep `Windows\System32\win32kbase.sys` (core already keeps it). When the file is missing or its timestamp is
   different, the kernel writes `[dcomp] NO DIRECTCOMPOSITION: …` in the log and says which file and which timestamp.
2. core also needs HWRPanel.dll (added back) and at least one keyboard that is turned on (section 11, item 5, image data).
3. Check executable mappings of shared memory (memfd) inside the app.
4. Service triggers: at first the image had all `TriggerInfo` removed, and oobe therefore stopped at a black screen (section
   12.4). Now the triggers for RPC interfaces are kept (`01-image.md` section 7).

## 7. Findings that affect other parts

- [observed] ALPC: when a port is waitable (attribute bit 0x40000) and not in LPC mode, or is bound to a completion port, a
  receive on an empty queue returns `STATUS_UNSUCCESSFUL` at once, whatever the timeout (ntoskrnl 0x4210A4-0x421220).
  CoreMessaging relies on this; without it dwm's render thread hangs.
- [observed] A wait must remember how often the object has been set: an event that is set and then reset must also release the
  threads already waiting.
- [observed] `0x8898008D` appears in the log in great numbers, but it is the initial value of a result variable in dwmcore; normal
  frames have it too, and it is not an error in itself.

## 8. Not finished

| Item | State |
|---|---|
| Presenting composition surfaces | Implemented, see section 12 |
| D3D resources shared between processes | Textures and fences are implemented, through NT handles or global handles (section 13.8). For keyed mutexes, and a texture, a mutex and a fence sharing one NT handle, see section 13.14 |
| Input sinks looking up a window | The driver's own handle table is empty (section 12.3), so input sinks of kind 3 have no window. Touch is dispatched by `win32k/`; no effect seen so far |
| dxgk Escape type 1034 (40 bytes) | Called by dwm, unknown, refused |
| dxgk Escape type 1032 (head-mounted displays) | Implemented: 0 of them |
| `NtGdiDdDDIGetDisplayModeList` | Implemented: the panel's only mode (screen size, A8R8G8B8, the refresh rate of section 4, progressive); the structure follows the public documentation and was not checked against dxgkrnl of 15254 |
| `NtGdiDdDDIQueryProcessOfferInfo`, `TrimProcessCommitment` | Implemented, answer 0 bytes (`OfferAllocations` is not implemented, so no memory has been offered). The structures were read from the disassembly of the caller, PsmServiceExtHost.dll |
| `NtGdiDdDDIGetYieldPercentage` | Implemented: a valid device gets the answer 0% (the structure layout `{hDevice, percentage@4}` is from memory, not checked, and no call was tested either) |
| `NtMapCMFModule` | Not implemented, no effect at present |
| `NtHWCursorUpdatePointer` | Accepted and discarded (a phone has no pointer) |
| Other screen sizes | UIX has resources only for 1440x2560 (see section 11); the app always gives the kernel 1440x2560 and scales by itself |
| SELinux, running inside the app | M4, quotas, `torn` and oobe have been verified only as the shell user of the test virtual machine |

## 9. Tests and debug options

Graphics tests among the regression tests (`kernel/tests/run.sh`): `dwm` (M3), `m4`, `quota`, `torn` (death of a graphics process,
section 10.4); the last three are in `kernel/tests/gfx/test.sh`; and `gpu` (section 13.19). The measurements in this note (starting apps repeatedly,
measuring frame rates and CPU, killing sessions at random, comparing pictures point by point) were made with one-off scripts that
are not in the repository.

Debug options (they affect only tests): `POCKETNT_FLIPSTATS=1` logs the number of frames and the CPU every 2 seconds;
`POCKETNT_POOLSTATS=1` logs the pool use of every process every 2 seconds; `POCKETNT_DIE_IN=service:N` makes the process that
calls this service for the N-th time kill itself with SIGKILL (inside the driver, holding the driver's locks, if the driver
allocates memory during this call; otherwise when the driver returns).

## 10. M4 and after

### 10.1 M4: a visual of a second process

[observed] The `m4` test (`kernel/tests/gfx/test.sh`) passed twice. dwm.exe (with the test's `m4host.dll`) starts
`C:\t\m4client.exe`; the client uses dcomp.dll to create a device, a blue visual of 400x300 and a shared handle for it, and passes
the handle to dwm through a pipe; dwm duplicates the handle, opens it as a visual and puts it below the root. Six seconds later
the client moves it from (200,300) to (800,1800). In both screenshots the blue pixels are exactly this rectangle, the rest is
dwm's own picture, and both processes are still there at the end.

[observed] `D3DKMT_PRESENT` of 15254 has a pointer to the dirty regions at +0x5A0 (the sub-rectangle at +0x40 then covers the
whole picture). `scanout.cpp` copies only these rectangles to the framebuffer and notifies the host.

### 10.2 The cost of WARP (1440x2560)

[observed] The test virtual machine has 6 cores, its host is an Apple M4; m4client changes something in every frame:

| Case | Frame rate | dwm's CPU per frame | Other |
|---|---|---|---|
| Small change (one rectangle) | 60 | 0.6-1.5 ms | |
| Change of the full screen | 60 (at most 18-22 ms between flips) | 16-24 ms, that is 98-143% of one core | copying to the framebuffer 0.7-1.05 ms |

[inferred] This is enough for booting and debugging. When the full screen changes, the CPU time of one frame is already close to
the frame interval of 16.7 ms, and a phone's cores are slower than an M4, so smooth full-screen animations on a phone need the GPU
(a Vulkan driver).

### 10.3 Quotas per process

Implementation (`dcomp/memory.cpp`, `dcomp/state.hpp`):

- The header of every pool block records `{magic, tag, size, account, prev, next}`, and accounts are kept per process (`Account`,
  with statistics per tag).
- When a process uses more than 64 MB of pool, `pool_alloc` returns null (except for the window manager).
- Above 32 MB, `CommitChannel` and `ProcessChannelBatchBuffer` have to wait: they are let through if the previous commit used no
  new memory, or if the window manager has begun a new frame since then; otherwise they wait for a new frame.
  `STATUS_QUOTA_EXCEEDED` is returned only when there is no window manager.

[observed] Two earlier versions that failed:

1. Returning `STATUS_QUOTA_EXCEEDED` after waiting for 1 second: dcomp.dll treats it as a fatal error, and the app ends with
   0xC0000602. So as long as there is a window manager, we only wait.
2. Waiting at every commit once over the limit: it stops for ever, because the driver never gives the memory of batches (tag
   `DCba`, 0x90 bytes) back to the pool but keeps it for reuse. So only growth is held back.

[observed] The `quota` test: dwm.exe is stopped with SIGSTOP for 12 seconds while the client commits without waiting; after its
use had reached 32 MB, it waited for 7.3 seconds; once dwm continued, the commits returned to full speed (about 65,000 every 2
seconds), nothing failed, and both processes were still there.

### 10.4 Death of a graphics process (DESIGN 3.7a)

The earlier approach (restarting only the graphics session and reloading the driver) has been removed. It now behaves like a real
phone: the session ends with "has to boot again" (the protocol's `x` line, exit code 4), and the app starts Windows again; the
kernel does not rebuild dwm. Before the end there is a line `WINDOWS HAS TO START AGAIN: reason` in the log. Three cases:

| Case | How it is decided |
|---|---|
| A process is killed inside the driver | It has a thread registered as being in the driver, and that thread holds a lock or is not in a pure wait. The driver's state in session memory may be only half changed, and there is no way to know which part |
| A process makes an error inside the driver and ends itself | The same as above if it holds a lock of the driver. Without a lock only this process ends |
| dwm.exe ends in any way | Unless the whole session is ending (0x40010004) |

[observed] Why the end of dwm is enough: when only dwm.exe was killed in a boot that was running normally, no program started it
again in the 40 seconds that followed, and sihost and the others went on as usual; the process of LaunchApplicationSvc merely
learned that its child process had exited. Without dwm there is no picture.
[observed] The `torn` test: the client dies in `CommitChannel`, dwm dies in `ProcessChannelBatchBuffer` while holding a lock, dwm
is killed outside of any call; all three end with exit code 4 and one line with the reason, no process is left behind, and the
picture of the next start is right.
[observed] Two errors were corrected: the line with the reason sometimes named another thread's system call; and when a process
made an error inside the driver, the code that ends the process asked the driver, again on the same thread, to clean up, waited
for a lock that this thread itself was holding, and never finished.

## 11. The real MobileUI (towards M6)

[observed] In a normal boot LaunchAppSvc starts dwm.exe with the image's API set, it loads MobileUI.dll, and it stopped at these
points, in this order:

| # | Symptom | Cause | What was done |
|---|---|---|---|
| 1 | dwm exits with 0x88980003 | Our `NtUserRegisterSessionPort` allowed only the System account. win32kbase 0x71320/0x71668: the Window Manager group (S-1-5-90-0) is checked only when the API set `ext-ms-win-mobilecore-boot-l1-1-0` is missing; on the phone any caller may do it, and the first one gets this role | Changed (`win32k/dwm.cpp`) |
| 2 | UIX 0xE0554958 "Resource not found: res://HwrPanel!WritingPanel.uix" | core had no HWRPanel.dll | Added back to core |
| 3 | MobileShellComponents fails fast, mobiledisplaymanager.cpp:302 | There was no monitor | Implemented (QueryDisplayConfig, DPI information, monitors, `win32k/panel.cpp`) |
| 4 | Terminal manager | Not implemented | Implemented (`nt/ttm.cpp`) |
| 5 | fingerkb.dll+0x3062d4 writes to address 0 | No keyboard is turned on, see below | Image data (see below) |
| 6 | Fail fast 0xE0464645, HRESULT 0x80070002 | The push notification platform does not start, see below | Registry transactions implemented |
| 7 | Fail fast 0xE0464645, HRESULT 0x80070005 | Creating the Immersive Shell Broker is refused, see below | Did not appear again on a new drive |

[observed] With a screen of 1080x2400 UIX throws 0xE0554958 even with HWRPanel.dll; with 1440x2560 it goes on. The image has
resources only for 1440x2560.
[observed, 2026-12-30] With the native resolution setting (opt-in then, the default since 0.8.1) and a `resolve_nt_path` fallback in `kernel/src/fs.cpp` that maps
missing `<Name><W>x<H>.dll` files and `<W>x<H>/` directories to `1440x2560` (without modifying files on disk), a Galaxy S25 Edge
(`SM-S937B`, Android 17) boots to Start at full `1440x3120` (and Settings → System → About reports `1440x3120`).

**5 (FingerKB)** [observed]: `sub_305f60` goes through the list of "languages that are turned on", `{count, id[]}` (the low 16
bits of an id are the language, bits 20-23 the index), and reads Image, StackId, StackIndex and Label of
`HKLM\Software\Microsoft\Input\Locales\loc_%04x\InputMethods\%d`; when the result is empty it writes to address 0 on purpose (line
number 299). The list comes from `System\RemoteInputLocaleManager` (InputLocaleManager.dll). `Enabled` of all 162 keyboards in the
image's registry is 0; `HKLM\Software\Microsoft\Input\BootRequest`, to which `MCSF\Settings\TextInput/PreEnabledKeyboard` points,
is empty. After running `reg add HKLM\Software\Microsoft\Input\Locales\loc_0409\InputMethods\1 /v Enabled /t REG_DWORD /d 1` first
during boot, this stop no longer appears, and dwm gets as far as item 6. `"en-US.1" = 1` in
`HKLM\Software\Microsoft\Input\BootRequest` makes InputLocaleManager turn the keyboard on by itself; the image already has this
change.
[inferred] On a real phone the manufacturer's customisation package or the first boot (OOBE) turns on at least one keyboard; the
product's image has to do the same (this is data, not a code patch).

**What 0xE0464645 is** [observed]: many modules of the shell (uixmobile, ShellChrome, FingerKB, MobileUI, CoreMessaging and
others, 19 in all) contain the same function: its argument is an HRESULT, the out-of-memory kind takes another path, and all
others do `RaiseException(0xE0464645, 1, 1, {hr})`. It happens in methods that uixn calls through `SpInvokeMethod` or
`SpGetPropertyValue`, and uixrender's `__except(FailFastExceptionFilter)` turns it into a fail fast. The 0xF0464645 that
NtRaiseHardError sees is the same code plus 0x10000000 (HARDERROR_OVERRIDE_ERRORMODE). How to find the cause: with a breakpoint at
`kernelbase.dll+112ee0` (inside RaiseException), `POCKETNT_BREAKDUMP=3,16` shows the HRESULT and the caller; with a breakpoint at
`kernelbase.dll+112d9c` (inside OutputDebugStringW), `POCKETNT_BREAKDUMP=0,400` shows wil's failure text.

**6 (0x80070002)** [observed]: ShellChrome `sub_1ce840` calls
`CoCreateInstance(CLSID_NotificationController {31143611-AC65-4568-AE76-8A9DAD50EA88}, CLSCTX_ALL, INotificationController)`. The
server, NotificationController.dll, is in `svchost -k UnistackSvcGroup`, and the push platform it depends on, wpncore.dll, fails
to start: `mirroringaccount.cpp(128)` throws 80070002. wpncore `sub_18008e908` first calls `NtCreateRegistryTransaction`, then, in
the transaction, `NtCreateKeyTransacted` for
`HKCU\Software\Microsoft\Windows\CurrentVersion\PushNotifications\CurrentMirroringAccount`: if the key is new (disposition 1), it
closes it and calls `NtRollbackRegistryTransaction`, and the key disappears with that; if it exists already (disposition 2), it
reads the value `CurrentMirroingAccountId` (sic) and throws if there is none. Our kernel ignored the transaction and the journal
(`POCKETNT.JOURNAL`) kept this key, so only the first boot, with a clean journal, got through, and every one after it failed.
After this key had been deleted from the journal, this item no longer appeared (`dwm` got as far as item 7). The kernel has since
implemented registry transactions (nothing enters the journal before the commit; undone on rollback or when the last handle is
closed; test `transaction`). A drive that was used with the old kernel still has this key: delete it once, or use another drive.

**At present** [observed]: with registry transactions implemented and a new image (with HWRPanel.dll and BootRequest), dwm.exe is
there throughout a normal boot, and the real MobileUI draws the boot picture (black background, Windows logo, "Not For Resale").
The shell then started the first app, `\PROGRAMS\OOBE\oobe.exe`. oobe.exe sends dxgk Escape type 1032 (76 bytes) many times per
second: dxgi's `SAdapterDesc` sends it when it describes an adapter (hAdapter is 0), and the layout
`{adapter LUID, count@8, id@0xC[16]}` comes from dxgi's code; [inferred] by the numbers in d3dkmthk, as remembered, it is
WIN32K_HMD_ENUM (head-mounted displays), and 1034 is WIN32K_LPMDISPLAY_CONTROL. 1032 now gets the answer 0 of them. The stack of
oobe's render thread shows that the real loop is UIXRender
`Device::OnRender → InitializeDx → GetFirstMatchingMode → CDXGIOutput::GetDisplayModeList`: because `NtGdiDdDDIGetDisplayModeList`
was refused, dxgi throws a C++ exception, and the next frame begins again (a new D3D11 device, describing the adapter, and hence
1032). [observed] Static analysis: GetFirstMatchingMode uses `DXGI_ENUM_MODES_SCALING` and looks for B8G8R8A8_UNORM (87) first,
then, if there is none, for R8G8B8A8_UNORM (28). The kernel now answers with the panel's only mode.

For the stops after oobe and what was done about them see section 12.

**7 (0x80070005)** [observed] (on an old drive; not reproduced on a new one, recorded here for reference): ShellChrome's clipboard
helper (`clipboardlegacyhelper.cpp(12)`, `sub_1f0038`) calls
`CoCreateInstance(Immersive Shell Broker {228826AF-02E1-4226-A9E0-99A855E455A6}, CLSCTX_LOCAL_SERVER, IImmersiveShellBroker)` and
gets E_ACCESSDENIED. The server, ImmersiveShellServiceProvider.dll, is in sihost.exe and was already answering other calls.
Immediately before, DcomLaunch logged an access check that was refused (wanted 0x20006, allowed 0x20019). The AppID `{2FD08A73-…}`
is RunAs Interactive User, with Launch/Access permissions. [inferred] The permission check of COM activation (the token of the
caller, dwm, against the security descriptor of the AppID) does not pass on our kernel; which side's check it is has not been
confirmed yet.

## 12. An app's picture: from the swap chain to the screen

### 12.1 Results

| Item | Result |
|---|---|
| Picture | "Welcome" and the list of languages, less than 22 seconds after the start. The same in three boots of brand-new drives |
| Touch | Touching "Next" (1065,2271) leads to "Let's get going" (tried twice, worked twice) |
| Not done | Going through oobe to the end: only the user can accept the licence terms, so it was not continued from here |
| Known problems | The "home country or region" box on the second page is empty at first and is filled only after a while. The text of the licence page is now shown (section 13.8) |

[observed] The stripes in the boot logo: in an earlier screenshot the logo had two more gaps of empty rows than the complete one
(1134-1241, 1350-1403): dwm was ending, WARP's threads had stopped in the middle of drawing, and after a wait of 500 milliseconds
the unfinished picture was copied to the screen. Presenting now waits until the drawing is finished (`wait_until_finished`). The
logo is complete in three consecutive pictures of the same boot (about 1 second apart) and in another boot.

### 12.2 The way of one frame (15254, from the disassembly of dxgkrnl.sys and win32kbase.sys) [observed]

1. The app's dxgi creates 3 shareable textures (the low two bits of the allocation flags are both 1) and a shared fence, gets NT
   handles from `ShareObjects`, and binds them with `NtBindCompositionSurface`. Arguments: +0x10 attributes (0x78 bytes), +0x88
   binding {+8 semaphore handle, +0x10 shared fence handle, +0x18 kind, +0x1C count, from +0x20 on 0x18 bytes per buffer, the
   first item being the shared texture handle}.
2. `IDCompositionDevice::CreateTargetForHwnd` calls `NtUserCreateDCompositionHwndTarget`. On the phone only the app's own
   navigation window is allowed, and the result is a handle to the system visual of that window (win32kmin 0x12560). Without it
   oobe rebuilt everything in every frame, in an endless loop.
3. The app presents (`D3DKMT_PRESENT`, the token is at +0x168): wait for the semaphore → win32kbase's callback (RVA 0xB0B8) finds
   the surface, opens its handle in dwm and writes the token → the token is queued behind the GPU work the context already has →
   set the queue event.
4. dwm's token thread takes the token with `GetPresentHistory`, waits for the app's fence on its own context (table entry
   0x168318), and after drawing signals and releases the semaphore. +0x10 in the arguments of this wait is a union: for a
   monitored fence it is a pointer to the value, for other fences the value itself. Here it is the latter.

The entries that matter here in the table that dxgkrnl fills in for win32kbase (base address 0x167C20): 0x167DB8
GetPresentHistory, 0x167EB8 the queue event, 0x1680C8 signal immediately, **0x1680D0 the object type of shared textures, 0x1680D8
the object type of shared fences**, 0x168310 and 0x168318 signal and wait by the GPU. (The earlier statement "0x1680D8 is the type
of shared resources" was wrong.)

Token: {model, size, binding id@8, contents@0x10}. Model 2 (swap chain): fence value@0x10, logical surface@0x18, flags@0x3C,
surface handle@0x40, LUID@0x48, number of dirty rectangles@0x334, rectangles@0x338.

### 12.3 Our side (`dcomp/`, `win32k/dxgk_share.cpp`)

- The memory of shared textures and fences is in session memory, and the handles point to session objects, so dwm can read them
  without copying.
- When a session is opened we now also do what win32kmin.sys does and we had missed: `CInputManager::CreateSessionGlobal`
  (win32kmin 0x11A80). Without it the unused entries in the input sink are empty, and dwm fails at win32kbase+0x1CAC0.
- The driver's own table of window handles is a table with a single empty entry. Before, there was no table, and dwm failed at +0xC2C58.
  Not finding a window is no error to the driver.
- `dcomp/answers.inc` (generated by `kernel/tools/phone_answers.py` from two system files): 531 functions that win32kbase imports
  do nothing but "return a constant" in the phone's win32kmin.sys, and we now return the same constants. The other functions that
  have not been written still stop and say their name.

### 12.4 Triggers: the cause of the black screen

[observed] With all of the above added, the screen had only the status bar and the navigation bar. oobe's main thread had stopped
in oobeeng.dll → `AntiTheftIsDeviceCapable` → an RPC endpoint lookup. AntiTheftSvc is a service that is started on demand by an
RPC interface trigger (D837700E-...), and the rule of the image tool at that time removed all triggers, the reason given being
"device, network or policy". Counted from the manifests of the packages: of the 75 services with triggers, 40 have an RPC
interface trigger and 37 a custom system state (WNF) trigger, and that reason applies to neither.
[observed] With this one trigger added back, and a kernel with `nt/trace.cpp` (event tracing sessions, by which triggers are
delivered), AntiTheftSvc started right after oobe did, and oobe went on. Whether WNF triggers work on our kernel, and what it
means that they are missing, has not been tried.

## 13. Start and the apps (debug drives)

**Everything in this section except section 13.8 was obtained on debug drives.** There are two kinds of debug drive: one on which
oobe is marked as completed, and one on which oobe continues from after the licence page (section 13.9). Only the user can accept
the licence terms, so the tests did not go all the way from the licence page to Start. "Picture" means seen in a screenshot, "log"
means seen in the kernel's log. The screenshots are not in the repository.

### 13.1 Results

| Item | Result | Evidence |
|---|---|---|
| Start | App list and icons, scrolling by touch | picture |
| Settings (ARM64) | First page; the "System" subpage; the back key goes first to the first page, then to Start | picture |
| Storage (ARM64) | StorageSense.exe opens the Storage page of Settings | picture |
| File Explorer (ARM64) | First page with its menu; the back key first closes the menu, then leaves | picture |
| Windows key | From an app back to Start | picture |
| Theme | The light theme and the magenta accent colour are still there after the second boot; they take effect as soon as they are chosen (section 13.4) | picture |
| Preinstalled Store apps | All 34 packages that are specific to an architecture are ARM32 | package files |

### 13.2 "Loading..." is the shell's picture

[observed] "Loading...", the moving dots and the splash screen with the app's icon are drawn by the shell: with the process of
Settings frozen (SIGSTOP) right after its start, the same picture still appears on the screen. So it does not say that the app has
drawn anything; only content that the app alone has counts.

[observed] The order of events in the shell (MobileUI, ViewManagerInterop.dll) when an app appears on the screen:
`OnRequestNavigateToView` → `BeginPresentView` → `SetWindow` → `OnRequestEndPresentView(view, 1)` → `put_IsClientWindowReady(1)` →
`HandleAppChromeProxyPresented` → `NtModerncoreGetNavigationWindowVisual`. When the app is not registered with the process state
manager (PSM), the "End" does not come and the picture stays at "Loading...". The registration failed because ALPC's query
`AlpcConnectedSIDInformation` was refused; this has been fixed.

`NtGdiDdDDIWaitForVerticalBlankEvent` is now implemented (Settings calls it); it was not the cause of the problem above, and no
visible change from it was seen either.

### 13.3 The crash on leaving an app

[observed] File Explorer ended with 0xc000027b after it was left with the back key (once). The call chain is
`CommitMemoryLevelChangeCallback` of RMClient.dll, through twinapi.appcore, to the fail fast; two lines before it,
`NtQueryInformationProcess` class 0x45 was refused, which RMClient's `GetAppMemoryInformation` uses. [inferred] The crash was
caused by this refusal. This class is now answered, and so is `NtQuerySystemInformation` class 0x7B (which the same function asks
for next).
[observed] Afterwards the same process was left with the back key 6 times and did not end, and there was no 0xc000027b in the log.
For a longer test see section 13.6.
[observed] After the crash, starting it again in the same session only produced a new app container token, no new process, and the
screen stayed at Start. This has been reproduced on purpose, see section 13.6.

### 13.4 The picture did not change when a theme was chosen

[observed] The kernel's `NtNotifyChangeKey` used to return only "pending" and never signalled. Windows.UI.ApplicationTheme.dll
(which both Settings and File Explorer load) opens `Control Panel\Theme` with KEY_NOTIFY (RVA 0x9288) and waits for changes
through `RegNotifyChangeKeyValue`.
[observed] With registry notifications implemented (nt/keywatch) the problem is gone: the accent colour and the light mode take
effect at once in Settings, the status bar, the navigation bar and Start (debug drive).

### 13.5 The default tiles

[observed] The default tiles, the wallpaper and the translucent tiles appear after oobe has ended normally, and are still there
after another boot. Debug drive, gone through once.
[observed] The earlier debug drives had no tiles because oobe was skipped: Start applied the layout before any app was installed.
In the normal order oobe itself starts AppPreInstaller, and Start is started only at the very end. Neither the kernel nor the
image was wrong here.
[observed] `DefaultLayouts.xml` puts Skype (column 1, row 0) and Edge (column 1, row 1) next to Phone and Messaging. Edge is not
in the image. Skype is registered (DeploymentState 2), but the MDIL binding that follows fails (0x80073cf9), so there is no tile:
DeploymentExt.dll uses `GetSystemWow64DirectoryW` to find MDILBinder.exe and gets SysWOW64, while the program is in SysArm32.
KernelBase (0x12aae0, 0x190bdc) chooses SysArm32 only when system information class 0xB5 lists 0x1C4, and our kernel listed only
ARM64 at that time (for what happened later see 06-provisioning.md 3.3).
ETW providers: `65cacb72-8567-457a-bc48-e16b67fb3e27` (layout), `8d43f18f-af82-450a-bfb7-d6f1b53570ba` (tile model).

### 13.6 Reliability

All on debug drives: from the tap until a picture appears that only that app can draw. For each app only the first time is a new
process; the others return to the process that is still running.

| Boot | Starts | Failures | Time |
|---|---|---|---|
| The first one, after 0xc000027b was corrected, in turn | 40 | 0 | Settings: median 970 ms; File Explorer: median 804 ms |
| The same boot, File Explorer 10 times in a row | 10 | 0 | 785 to 1040 ms |
| The second boot of another drive, old kernel | the session restarted at the 9th | 1 | dwm.exe crashed, see below |
| The second boot of yet another drive, corrected kernel, in turn | 20 | 0 | new processes 1623 ms and 1437 ms, the others 711 to 1112 ms |

**Lock-free lists.** [observed] dwm.exe ended with 0xc0000005 at `ExpInterlockedPopEntrySListFault` of ntdll.dll, called by a
worker thread of d3d10warp.dll. `RtlInterlockedPopEntrySList` may read an element that another thread has just taken and freed.
Windows knows this one instruction and, after the fault, begins again at `ExpInterlockedPopEntrySListResume`; only more than 0x400
times at the same address counts as a real error (ntoskrnl.exe 15254, 0x194314). Our kernel used to report the exception directly.
The correction is `pop_again` in trap.cpp; the test `poplist` failed all 3 times on the old kernel and passed all 3 times on the
new one. The 32-bit ntdll.dll does not export these names; it was not examined.

**App processes that are killed.** [observed] After SIGKILL was sent to an app's process (in the foreground or in the background),
the app could not be started again in the same session (6 taps, no new process in any case). The cause: the three symbolic links
Global, Local and Session of the app container already exist at the second start, and the kernel did not know OBJ_OPENIF. After
the correction, Settings and File Explorer were killed 12 times (6 each in the foreground and in the background), and all 12
starts after that succeeded, in 1.2 to 2.5 seconds. When an app is killed in the foreground, Start comes back by itself.

### 13.7 Copy-on-write file views

[observed] ESENT.dll maps the database read-only and then changes single pages to PAGE_WRITECOPY. The kernel used to let those
writes go into the file, which damaged the database. After the correction the session was killed at random 12 times, with no bad
page. Loss of power was not tested. Test: `view`.

### 13.8 The licence page and global shared handles

[observed] The text of the licence page is drawn by mshtml.dll, whose texture is shared through a global handle. Once this was
implemented, the text is shown, can be scrolled, and can be selected (an ordinary drive). The text is tou.htm in a compressed
archive inside `System32\en-us\oobehtm.dll.mui`; it has no links.

The rules come from the disassembly of dxgkrnl.sys 15254 [observed]:

- Handle = generation << 30 | index << 6 | 2. The session is not checked on lookup.
- `QueryResourceInfo` writes only the sizes and copies no data; an unknown handle gives 0xC000000D.
- For `OpenResource` the count, the size of the runtime data and the size of the resource data must be equal, otherwise
  0xC000000D; a total buffer that is too small gives 0xC0000017. The data of the allocations lies back to back, without alignment.
- The creation flag 0x10 (RestrictSharedAccess, which mshtml uses) comes with a list of those allowed, at first only the creator.
  `ConfigureSharedResource` changes the list, and only the device that created the resource may do so. Both ways of opening check
  the list.

Test `shared`: a second process, refusal, granting and withdrawing, comparison byte by byte, and the release after a process has
ended by TerminateProcess or by a signal. For keyed mutexes see section 13.14.

### 13.9 oobe after the licence page (debug drive)

The licence and privacy pages of the wizard are answered only by the user in person; a drive without the answers does not get to
Start, and that is Windows' own rule. The image and the app write no answer, and `w10m-image verify` refuses an image that
contains one. After the licence page come, in this order: date and time, Wi-Fi, Choose settings, who owns the device, Cortana, All
done, and then Start appears by itself.

- The choice of time zone takes effect and is saved now that the kernel implements `NtSetSystemInformation` 0x66 (the list marks
  the chosen time zone, and `time /t` changes accordingly at the next boot).
- Known problem: the text in the time zone field on the page is always empty, and the time field does not change with the time
  zone; there is no refused call in the log, and the cause was not examined.

### 13.10 Settings and File Explorer (debug drive) [observed]

- All ten top-level categories of Settings can be opened. The "24-hour clock" switch is still on after the session is restarted.
- Tapping the search box brings up the touch keyboard; typing "color" gives suggestions and search results, and tapping a result
  opens the Colors page.
- File Explorer: This Device, Documents, the folders and files in it. On tapping a .txt the shell activates Word; that is a 32-bit
  Store app, and it did not start.
- Windows itself wrote "Non-Production Errors.txt" into Documents: a production self-check that says there is no Secure Boot. Left
  as it is.
- `NtDesktopCaptureBits` (which dwm.exe calls when an app is started and when the task switcher is opened) is implemented
  (`dcomp/driver.cpp`); only the window manager may call it. The cards of the task switcher show the real pictures of the apps;
  tapping a card switches to it, and tapping X closes only that one app (picture and log).
- The search key opens Cortana's page, and no consent page appeared (picture). No text was typed there: it would be sent to
  Microsoft's servers.

### 13.11 Frame rates while scrolling (WARP, 1440x2560, virtual machine with 6 cores) [observed]

One value every 2 seconds; for processor time, one core is 100%.

| Picture | Frames per second | Everything | StartHost / app | dwm |
|---|---|---|---|---|
| Start, at rest | 0.7 to 0.9 | 2% | 0.1% | 0.9% |
| Tiles of Start | 23 to 43 | 295% | 270% | 22% |
| App list of Start | 19 to 60 | 301% | 269% | 29% |
| Settings | 46 to 57 | 46% | 7% | 36% |

[inferred] The bottleneck is Start's own drawing: it redraws the whole screen in every frame (3.69 megapixels per frame), while
Settings only moves what is already there. Start is where a Vulkan driver gains most.

**With a faster display clock** (section 4) [observed 2026-12-29, the same kind of virtual machine, WARP; frames per second, and
processor time of all of Windows, for m4client of dwm.exe alone; a finger scrolls up and down for 8 seconds, two or three times]:

| Picture | 60 Hz | 120 Hz | 240 Hz |
|---|---|---|---|
| Settings | 60, 56 to 57% | 117 to 118, 111 to 118% | 179 to 185, 175% |
| Settings, in the app | 59 to 60, 57 to 65%, the app itself 9 to 10% | 118 to 119, 87 to 95%, the app itself 14 to 15% | not measured |
| App list of Start | 54, 433 to 465% | 60 to 66, 452 to 461% | not measured |
| m4client, a small square | 60, 5 to 6% | 119 to 120, 6 to 17% | 230 to 240, 12 to 23% |
| m4client, the whole screen | 60, 92 to 123% | 118 to 120, 196 to 223% | not measured |

So 120 Hz costs one and a half times to twice the processor time where the pictures are ready in time, and gives next to nothing
where Start draws with WARP.
The virtual machine's own screen has 60 Hz: how it looks, and what it does to a phone's battery, has not been seen.

### 13.12 A study for a Vulkan driver: why Start redraws every frame, and how much faster it can get

**Start has to redraw the whole screen; it is not something our kernel refused.** uixrender.dll (with full symbols):

- [observed, disassembly] The swap chain is FLIP_DISCARD with a waitable object (`Device.InitializeDx`, SwapEffect 4, Flags 0x40);
  it uses the old `Present`, without dirty rectangles (`Device.CommitScene`, vtable 0x40); `Device.PaintScene` draws the complete
  draw list in every frame.
- [observed, breakpoints] 31 to 32 draws per frame, at most 40.
- [observed, simpleperf, 2000 Hz, 5 seconds] 96.6% of StartHost's time is in code generated by WARP, 1.6% in the kernel, the rest
  in Start itself and in DLLs.

**A smaller screen does not work.** [observed] With 1080x1920 and with 720x1280 dwm.exe ends with 0xe0554958: "Resource not found:
res://ShellChromeAssets1080x1920!Constants.uix". Microsoft's packages have only 1440x2560 (33 `_Res_` packages).

**Measurement.** A small program with a frame similar to Start's: wallpaper, 13 translucent tiles, 18 icons and texts, 32 draws in
all, 1440x2560. [observed]

| | Drawing finished | Including fetching the picture back into memory | Processor time per frame (with fetching back) |
|---|---|---|---|
| WARP (virtual machine with 6 cores, Apple M4) | 10.8 ms | 10.6 ms (14.2 ms another time) | 53 to 64 ms |
| PocketNT's driver through the virtual machine's Vulkan (GPU of the same M4) | 0.7 to 0.9 ms | 2.1 to 2.3 ms | about 3.4 ms (program 0.7, pntgpu 2.7) |

Both methods give the same picture; the two points that were spot-checked differ by at most 1 level. A phone's GPU is much slower;
this only shows how much processor time is saved.

**Vulkan in the virtual machine.** [observed] It passes the host's GPU through ("Apple M4", 1.4.323), but has neither
`VK_KHR_external_memory_fd` nor null descriptors, so PocketNT's pntgpu does not start here. An AHardwareBuffer can be mapped with
mmap in two processes, but importing it into Vulkan fails (-2). A copy of it for the experiment, changed to share ordinary memory
and to copy the parts in use before and after submitting, does run. The drivers of old phones may lack these two as well.

There is no kernel32.dll on the phone (it is inside kernelbase.dll), so the product's pntd3d.dll must not link to it.

### 13.13 Start with the GPU driver, dwm stays on WARP (debug drive)

Off by default; `POCKETNT_GPU=1` turns it on, and only for `C:\PROGRAMS\Start\StartHost.exe` (decided by the full path; a program
of the same name elsewhere does not count). The code is our own and does not change Microsoft's files:

- `pntd3d.dll` (`driver/umd`): the Direct3D 11 user-mode driver inside the Windows program (32-bit ones: section 13.19); it imports only kernelbase.dll and
  ntdll.dll;
- `pntgpu` (`driver/gpu`): an Android process that runs Vulkan; one for each program that uses the GPU, ending with its last
  device;
- `win32k/gpu.cpp`: the kernel's half, which starts pntgpu, manages the shared memory, and notices its death.

**Sharing textures with WARP.** [observed] WARP in dwm opens a shared texture by its own rule and ignores the pitch in the
description: width and height are first rounded up to even numbers, and the pitch is the even width times the bytes per pixel. The
description is 24 u32: `{3, width, height, 1, format, pitch, size, 1, 1, 0, bind, 1, 0×10, 0x80, 0}`. After every Present DXGI
calls RotateResourceIdentities; the driver exchanges only the allocations and the memory, and the images stay where they are.

**The picture.** [observed, compared point by point] Tiles, after scrolling, a folder, the app list, the alphabet, after going
back; dark, and light with the magenta accent colour: at most 2 levels (of 255) different from WARP, and at most 3 points per
picture that differ by 2 levels. Since the ring has been able to move, the clock and the ring are excepted: the ring is at a
different moment in the two sessions.

**Frame rate and processor time while scrolling** [observed, virtual machine with 6 cores]

| Picture | WARP | GPU driver |
|---|---|---|
| Tiles | 42 to 44 frames, 361% | 44 to 50 frames, 62% |
| App list | 57 to 60 frames, 365% | 60 frames, 91% |
| At rest | 1% | 3% |

**Falling back to WARP by itself.** [observed]

| Case | Result |
|---|---|
| The GPU lacks a feature that Direct3D 11.0 must have, or pntgpu fails as soon as it starts | WARP from the beginning for this session |
| SIGKILL to pntgpu while scrolling (4 sessions, twice in each) | The first time "device removed", and the same StartHost goes on with a new pntgpu; the second time it changes to WARP |
| SIGKILL to pntgpu while the ring is moving (22 sessions, twice in each; after the display modes of section 13.15 were corrected) | It went on displaying every time, no black screen (seen in pictures) |
| pntgpu does not move (SIGSTOP) | Treated as lost after 10 seconds, then as above |

**Starting apps repeatedly.** [observed, debug drive; the same code, one session each, Settings and File Explorer in turn, judged
by the picture]

| Driver | Starts | Failures | Shared textures: created / released |
|---|---|---|---|
| GPU | 40 | 0 | 235 / 231 |
| WARP | 40 | 0 | 235 / 231 |

Later series, under the same conditions [observed]:

| Kernel | Driver | Sessions | Starts | Failures |
|---|---|---|---|---|
| Two release candidates before 0.4 | WARP | 3 | 60 | 0 |
| 0.4 | WARP | 3 | 50 | 0 |
| The last tree before the merge, without `POCKETNT_GPU_LACKS` | GPU | 1 | 40 | 0 |
| Same as above | WARP | 1 | 40 | 0 |
| `kernel/` after the merge (with log lines added) and the pntd3d.dll in the image | GPU | 1 | 40 | 0 |
| 0.5 (the descriptors of directories, ports and tokens are checked too) | WARP (`POCKETNT_GPU=0`) | 1 | 40 | 0 |
| Same as above | GPU (`POCKETNT_GPU=1`) | 1 | 40 | 0 |

In the two sessions of 0.5 there is no crash, no exception and no "START AGAIN" in the log.

The number of shared textures left over varies between 4 and 11, depending on the moment of counting, and does not grow with the
number of starts.

**pntd3d.dll and the kernel must be replaced together.** The image has contained pntd3d.dll since 2026-12-26 (`[[ours]]` in
`profiles/full.toml`, checked by checksum). A kernel from before the merge (0.4 and earlier) lets every program use the GPU as
soon as it sees this file, whatever the switch says; the `dwm` test therefore gets wrong colours [observed]. The kernel after the
merge does not load it without `POCKETNT_GPU`. The driver is built with `kernel/driver/umd/build.sh DIRECTORY/pntd3d.dll`; the
same source code gives the same file.

In an even earlier GPU session Settings once jumped to address 0 and exited (window procedure, MinUser fail fast). That code also
leaked textures; the exit has not been seen again since, and its cause is unknown.

**Not tested:** exporting the GPU's own memory (`VK_KHR_external_memory_fd`). The virtual machine does not have it, so only the
way with copying has been run.

**Feature level.** Decided: only StartHost.exe is an exception and may use the GPU driver on a GPU that lacks stream output,
geometry shaders or clip distances; no other feature may be missing, and for all other programs any missing feature means WARP.
The driver then claims 11.0 to StartHost, so creating these things must fail: the driver checks the instructions of a shader when
it is created (`needs_of`, `driver/umd/main.cpp`) and, if something is missing, reports "device removed"; the kernel logs a line,
and this session uses WARP from then on. Queries for stream output count too.

The GPU of the virtual machine lacks exactly these three [observed], so this path can be tested here:

| Test | Result [observed] |
|---|---|
| A test program really creates a geometry shader, a clip distance, stream output and a stream output query | All four get 0x887A0005, the next device is WARP, and the same calls succeed |
| The same program, without `POCKETNT_GPU_LACKS=ok` | WARP from the beginning |
| The same program renamed `C:\t\StartHost.exe`, `POCKETNT_GPU=1` | WARP from the beginning |
| StartHost, with shader number 1, 5, 9 and 14 forced to fail (`POCKETNT_GPU_FAIL=N`), the last two while in use | The same StartHost goes on with WARP, the tiles are complete (seen in pictures) |

**One line in the log** says who draws Start, and it is written again at every change: `[start] drawn by GPU Apple M4`, or
`[start] drawn by WARP, because ...` (the switch is not on, there is no pntgpu, there is no pntd3d.dll, what the GPU lacks, how
many times it was lost, a missing feature was needed).

**Giving textures back.** When `pfnDeallocateCb` is given a resource handle, the count must be 0 and the list must be a null
pointer; with a list pointer Direct3D returns E_INVALIDARG, and the kernel hears nothing of it. [observed] So every time Start was
left and entered again, 3 textures (42 MB) stayed behind; after 46 of them the session's shared memory was used up, and the whole
session ended. This has been corrected.

When shared memory is nearly full (64 MB left), the kernel refuses new shared textures and no longer ends the session. When a
device is destroyed, the textures it still has are released with it: after a device is lost, Direct3D does not release them
itself.

**Processes and memory** [observed, with Settings and File Explorer both open]: 30 kernel processes with either driver (2 of them
belong to the test script), and 1 pntgpu more with the GPU driver. StartHost 78 MB (WARP 61 MB), pntgpu 25 MB; all processes
together 781 MB (WARP 693 MB). Before the texture leak was corrected StartHost had 135 MB. There is no pntgpu during installation
and oobe [inferred: only StartHost.exe can start it, and in the logs looked at it started only around the end of oobe].

**Features that Start uses** [observed, tiles, list, folder, ring]: only vertex and pixel shaders. pntgpu writes a log line at the
first use of each of the other features (geometry, tessellation, compute, stream output, clip distances, unordered access), and
none appeared.

Variables (only for tests): `POCKETNT_GPU_LACKS=ok` gives any program the driver even on a GPU that lacks features,
`POCKETNT_GPU_FAIL=N` makes the N-th shader fail, `POCKETNT_GPU_MEMORY=copy` forces copying, `POCKETNT_GPU_NULL=0` tests the path
without null descriptors, `POCKETNT_TEXTURESTATS=1` logs the creation and release of every shared texture.

### 13.14 The ring of the Cortana tile: keyed mutexes

[observed] Persona.dll draws the ring on its own thread and device (the pictures are GIFs in PersonaAssets.dll) and hands it to
Start through a shared texture of 304x354. It needs three things that were missing before (`win32k/dxgk_mutex.cpp`,
`dxgk_share.cpp`):

1. `NtGdiDdDDICreateKeyedMutex2` with flag 1 (NtSecuritySharing): there is no global handle; the structure has been checked
   against d3d11.dll 0xEFB88.
2. `NtGdiDdDDIShareObjects` sharing three objects at once: texture, mutex, fence.
3. `NtGdiDdDDIOpenResourceFromNtHandle` giving all three back to the opener (mutex 0x54, fence 0x64).

A waiting thread looks every 100 milliseconds whether the owner's process still exists; if not, it returns WAIT_ABANDONED, so
nobody waits for ever. The GPU driver additionally needs `OpenResource`: two devices of the same process share one pntgpu, so the
opened texture is the same image. Textures of other processes: section 13.19.

[observed] The ring appears. It moves once when Start appears, and again every time one returns from an app to Start; it does not
move on returning from the app list.

**What it costs.** The GIF changes its frame every 30 milliseconds, and every frame makes uixrender redraw the whole of Start,
which takes WARP about 50 to 60 milliseconds of processor time each time. [observed, debug drive, virtual machine with 6 cores,
wide tile; the 88 seconds after returning from Settings to Start with the Windows key, measured once each]

| Processor time (core seconds) | WARP | GPU driver |
|---|---|---|
| StartHost | 93.5 | 1.9 |
| dwm | 9.2 | 7.9 |
| pntgpu | none | 5.3 |
| Total | 103 | 15 |

With both drivers the ring moves for about 32 seconds, and after that Start uses 0. During that time WARP takes about 3 cores on
average. For the time when Start first appears, about 22 seconds had been measured earlier; why this differs was not examined.

**Tile size** [observed, WARP, a new session for every size, the size confirmed by the picture, core seconds of StartHost in the
28 seconds after returning to Start]

| Cortana tile | Core seconds |
|---|---|
| Wide | 71, 75, 81, 75 |
| Medium | 84 (measured only once) |
| Small | 3, 4 (the ring is shown but does not move) |

This is the only way found that belongs to Windows itself: the user presses the tile for a long time and makes it small. The
default size in the image was not changed. Note: once the size has been changed in a session, the ring no longer moves at any size
in that session, so the session has to be restarted after the change before measuring; at the beginning this led to a wrong 0.

**No other Windows setting was found.** [inferred, from static analysis] Start's modules query neither "play animations" (SPI
0x1042) nor battery saver; dwmcore has no setting that lowers the frame rate; `FrameRate` in uixrender is only a trace event. The
edit mode of a tile offers only "unpin" and "resize" [observed].

**A slower display clock** [observed, an experiment, the code has been removed]: animations advance by time and skip the frames
they are too late for, so they last just as long. This is our clock, not a setting of Windows, and it was not adopted.

| Clock | Core seconds in the 32 seconds after Start appears |
|---|---|
| 60 Hz | 68 |
| 30 Hz | 63 |
| 20 Hz | 41 |

### 13.15 Start stayed at "Loading..." or a black screen for ever: display modes were 4 bytes short

[observed] dxgi.dll counts 44 bytes for each display mode (0x55AD8), and our `NtGdiDdDDIGetDisplayModeList` filled in only 40. The
last 4 bytes kept what was in memory before; one of their bits means stereo display, and when it is set DXGI drops the mode,
uixrender.dll (`Device.GetFirstMatchingMode`) gets no mode, and so tries again endlessly.

- [observed, tried once] With 0x10 written on purpose: on WARP Start stays at "Loading...", with two processes at full load.
- [observed] Without writing it on purpose, a black screen appeared twice in the tests of losing the device; a trace of one of
  them shows the same endless queries.
- [inferred] It could also happen by chance in a normal start; this has not been seen.

All 44 bytes are now filled in. The test `keyed` checks this with a buffer filled with 0xFF.

### 13.16 The kernels of 0.6 and 0.5 compared; why a background host without a task ends (evening of 2026-12-26)

Neither kernel was changed; the same virtual machine, the same drive, run alternately.

**Until Start is complete** [observed]: 10 starts for each setting, all 40 succeeded. The time runs from the start of the kernel
until the whole picture is the same as the reference picture.

| `POCKETNT_GPU` | 0.5 | 0.6 |
|---|---|---|
| 0 | 7.6 seconds (7.1 to 8.2) | 7.6 seconds (7.0 to 8.4) |
| 1 | 7.6 seconds (7.0 to 8.0) | 7.3 seconds (7.0 to 8.0) |

Apart from the clock and Cortana's ring, the 20 pictures with `POCKETNT_GPU=0` are identical; the 20 with `=1` differ from them by
at most one colour level. Counted from the starts and ends in the log, there are at most 24 to 25 processes at the same time, the
same for both kernels.

**Five rounds through all places** [observed, milliseconds, minimum/median/maximum], `POCKETNT_GPU=0`, from lifting the finger
until the part appears that only this picture has:

| | 0.5 | 0.6 |
|---|---|---|
| App list | 854/907/1054 | 862/903/1075 |
| Settings | 1034/1051/1367 | 1027/1103/1459 |
| Touch keyboard | 463/472/521 | 416/468/489 |
| File Explorer | 822/871/1100 | 821/825/1285 |
| Task switcher | 291/348/371 | 301/362/416 |
| Search key | 966/972/996 | 967/1011/1208 |
| Back to Start | 584/978/1027 | 571/976/1020 |

ContactSupport (32-bit), until the white page and the button first appear: 9.1 seconds against 5.4 seconds, with `=1` 9.9 seconds
against 4.6 seconds. The title text may not have been drawn yet at that moment, so this is not the time until "the page is
finished". On tapping a .txt in Documents, neither kernel can open it, and sometimes "Could not launch the file" is shown: the
apps that can open files are all Store apps.

**Background hosts without a task** [disassembly of bisrv.dll and psmsrv.dll 15254; observed]: at first sight this looked like an
error in 0.6, but it is Windows' own rule:

- A background host (for example Cortana's backgroundTaskHost.exe) stays for another 60 seconds once it has no task
  (`EmptyHostTimeoutForNonMixedModeHost`, default 60000 milliseconds; mixed hosts 300000; our registry sets neither).
- A timer of BrokerInfrastructure (bisrv.dll, in the DcomLaunch host) looks once every half of the shorter limit, that is every 30
  seconds.
- When the time is up, `PsmpTerminateJobObject` of psmsrv.dll ends its job, with status 1; it is started again the next time it is
  needed. This is not a crash. With the search key pressed at the same moments on both kernels (70, 140 and 209 seconds after the
  host's start), the host ended at 209.98 and 209.97 seconds.

The access violation at RPCRT4.dll+0x5598c in sihost.exe (reading 0x2d00000035) occurs with both kernels, but not in every
session; the program handles it itself and goes on running. The cause was not examined.

### 13.17 A drive on which the rights of files are known: 0.6, `POCKETNT_FILES=log` (debug drive, evening of 2026-12-26)

The drive was set up by the 0.6 kernel itself, so it carries the mark "rights are known"; oobe was merely marked as completed, and
nobody accepted the licence or the privacy settings. In the logs of 10 sessions, every session has "the rights of 6546 files of
the image are known", and none has "IS NOT COMPLETE".

**Starts** [observed]: no start failed. The 5 after the preinstalled apps had been installed took 6.8 to 8.0 seconds. There are no
tiles, and Start stays at the app list, so this number cannot be compared directly with those of 13.16. What can be compared is
two copies of the same drive, one always with `log`, one always with `off`, 8 times each, in turn:

| | Mean | Median | Range |
|---|---|---|---|
| `log` | 9.88 seconds | 10.18 seconds | 9.17 to 10.43 seconds |
| `off` | 9.75 seconds | 10.09 seconds | 8.99 to 10.35 seconds |

The difference is 0.13 seconds, less than the differences between single runs: no slowdown can be seen, and this measurement
cannot resolve a smaller one. Both are about 2 to 3 seconds slower than usual, because the files are not in the cache when two
drives are used in turn: the same drive started 4 times in a row takes 10.2, 6.8, 6.8 and 7.9 seconds.

- **A single `off` removes the mark** [observed; rights.cpp], and from then on `log` too only writes "THE RIGHTS OF FILES ARE NOT
  KNOWN". The first comparison was therefore void: `off` and `log` had used the same drive.

**All places** [picture, log]: five rounds with `POCKETNT_GPU=0`, one with `=1`; every place appeared every time. No program
showed an error on the screen. On tapping a .txt Windows asks whether to look for an app in the Store (no button was pressed).

**The list of refusals**: 23 kinds (program, account, path, right requested). At present they are only logged, and all were let
through. By program:

| Program | Path | Requested |
|---|---|---|
| svchost `netsvcs`, LOCAL SERVICE | `C:\Data\SharedData`, `…\ServiceProfiles` | listing directory attributes (100080) |
| svchost `LocalService`, LOCAL SERVICE | `System32\IPHLPAPI.DLL` | a handle that may only query |
| RuntimeBroker | `C:\DPP`, `C:\EFIESP`, `C:\MMOS`; `C:\Data\PROGRAMS`, `…\WINDOWSAPPS`; `ProgramData\Microsoft\Windows` (create a subdirectory), `…\Caches` (write); `profext.dll` | 100080; 100001; 4; 2; query only |
| DataMigrationManager (in a container) | `C:\Data\ProgramData` | 80 |
| mdilbinder (in a container, only while an app is being installed) | `C:\Data\ProgramData` to `…\AppRepository\PACKAGES`, 5 levels in all | 80 |
| FileExplorer, SearchUI, backgroundTaskHost (in a container) | `ProgramData\Microsoft\Windows\Caches` | READ_CONTROL (20000) |
| backgroundTaskHost (Cortana, in a container) | its own `LocalState\DeviceSearchCache` and the files in it | includes ACCESS_SYSTEM_SECURITY (1000000) |

[inferred] The last row would be refused on a real Windows too, unless the account has SeSecurityPrivilege; this needs a separate
look with `on`. Not covered: oobe's own pages (this drive skipped them).

**One session of 15.8 minutes** [observed], 20 rounds, switching between pictures without a pause, `POCKETNT_GPU=0`:

| After the start | Processor time | Cores used on average | Memory (PSS) | Open files | Threads | Processes |
|---|---|---|---|---|---|---|
| 10 seconds, no app opened yet | 13 seconds | | 588 MB | 2154 | | 26 |
| 8.5 minutes | 824 seconds | 1.6 | 1073 MB | 3390 | 752 | 32 |
| 15.7 minutes | 1532 seconds | 1.6 | 1068 MB | 3369 | 754 | 32 |

15 measurements in the second half: memory 1025 to 1104 MB, files 3336 to 3447, no upward trend. Open files are Linux descriptors,
not NT handles. Before 8.5 minutes there is only one measurement: the first measuring script failed and stopped. The processor
time is mainly that of StartHost and dwm: while something moves, Start redraws the whole screen with WARP (13.11). wininit jumped
from 7 MB to 32 MB at second 648 and then stayed there: the kernel rewrote the registry's index at that moment (once). No crash,
no START AGAIN; the times for switching were the same in the first ten rounds and in the last ten.

### 13.18 An option: pntgpu without using up Android's number of child processes [only read in source code, not tried] (2026-12-27)

The present state [code]: every Windows program that uses the GPU has a pntgpu of its own; they do not all share one. One for
Start, and one more for each such app; it is a child process of the kernel and counts towards Android's 32.

How Android counts [source code: `PhantomProcessList.java`, android16-release]:

- It looks at the cgroup of each app process in turn, and a pid in it that ActivityManager itself does not know counts as a
  "phantom process". Processes that it started itself (services with `android:process` in the manifest) do not count.
- When the limit is exceeded, it sorts them by the oom adj of the parent process first, among equal ones the newer first, and then
  ends them starting from the **end**. Our processes all have the same parent process, so the oldest are ended first: the
  session's host and the first services. That is why all of Windows is gone once the limit is exceeded, and not just one app.

It could be done like this:

1. Declare several services in the app, each with a process of its own (`android:process=":gpu0"`, `":gpu1"`, ...), one for each
   program that uses the GPU.
2. The kernel sends the app a line with three descriptors (socket, shared memory, log); the app binds the service and hands the
   descriptors over.
3. The service loads pntgpu's code as a library. That code hardly needs any change: it now uses global variables and calls `_exit`
   on an error, which is still right with one process per program.

The price: each such process carries Android's runtime environment and is larger than pntgpu's 25 MB; how much larger has not been
measured.

Not chosen:

- Putting it into the app's main process: one error in the phone's GPU driver would end the app and all of Windows.
- One pntgpu shared by all programs: the global state would have to become one copy per program, and one crash of the driver would
  make all programs lose their devices at the same time.
- `isolatedProcess`: [inferred] such a process may not open the GPU device.

Decision (27 December): not done now. From 0.6.1 on the app first guides the user through lifting Android's limit; the GPU is off
by default, and the cost in memory has not been measured.

### 13.19 The driver for more programs: 32-bit ones, textures between processes, A8, kept pipelines (2026-12-29)

What Start does has not changed: `POCKETNT_GPU=1` is still for StartHost.exe only, and dwm stays on WARP. `POCKETNT_GPU` may also name
programs (`a.exe,b.exe`), or say `apps` for every program. Nothing in the app sets either; they are for tests, and each such
program has a pntgpu more, which counts towards Android's 32 (section 13.18).

**32-bit programs.** `Windows\SysArm32\pntd3d.dll` is the same source, built with `kernel/driver/umd/build.sh DIRECTORY/pntd3d.dll arm`. The
ring and the arenas are mapped below 4 GB for it, and copies of 32 KB and more go through the kernel (`Escape::Copy`), because the
program's own memcpy is translated. The kernel checks that both ranges are the program's.

**Textures between processes.** Each process draws to an image of its own on the GPU; what all see is the kernel's memory, in WARP's
layout (section 13.13). Behind the pixels stands a `SharedTail` (`driver/common/protocol.hpp`): a count that goes up with every change, and
whether WARP is drawing into the texture now. So a process takes the memory into its image only when it has become newer.

- An image goes to the memory with a flush if another process has the texture, or can open it by its global handle; the buffers of
  a swap chain only with a present. A texture that only two devices of one process share has one image and is not copied: that is
  the ring of the Cortana tile (section 13.14). If another process opens such a texture later, it sees it from the next flush on.
- WARP names a shared texture in the allocation list of `NtGdiDdDDIRender` only with the first commands that use it, or once per turn
  with its keyed mutex, and never says so when it later draws into it [observed]. So the kernel remembers per context what was named,
  and counts a change after every one of its commands. dwm is the exception: it only reads the programs' pictures.
- After it has got a keyed mutex, a program with the GPU driver waits until the commands of the one before are done, for 3 seconds
  at most; WARP's own commands wait in the kernel's queue.

The test `gpu` (`tests/gfx/gpu.c`, and `tests/arm32/gpu32.c` from the same source) has two programs share textures, with a global handle and
with a keyed mutex; 64-bit and 32-bit, each with the GPU and with WARP. Needs `pntd3d.dll` in both folders.

**A8_UNORM.** Vulkan has this format only with VK_KHR_maintenance5. Without it an A8 is an R8 whose red is the alpha: when it is
sampled, drawn to, blended, cleared, and written by a compute shader. The virtual machine's GPU does not have the extension, so this
path is what the tests run [observed: 13 checks, the same as WARP but for one rounding by one level, which was there before].

**Kept pipelines.** pntgpu keeps what the GPU's driver has compiled in `$TMPDIR/pntgpu.vkcache`, one file for all programs, written after 2
seconds without work. The file has a checksum, and the GPU and its driver's version have to be the same;
else it is ignored. It only saves time.

**What it costs** [observed, virtual machine with 6 cores]

| Flush after a draw into | before | now |
|---|---|---|
| a texture of its own, 1440x2560 | 0.02 ms | 0.02 ms |
| one that a second device of the process has, 304x354 (the ring) | 0.02 ms | 0.02 to 0.05 ms |
| one that other processes may have, 1440x2560 | 0.03 ms, and they saw nothing of it | 2.2 ms; in a later session of the same machine 4.6 to 5.7 ms |
| a swap chain's buffer, with the present, 1440x2560 | 6.4 to 7.2 ms | 6.5 to 7.0 ms |

**A new driver with an older kernel** (the image may be newer than the app) draws as before; only a texture that was first shared inside
one process stays empty in another one [observed].

With WARP, which is what everybody has who does not switch the GPU on, flush and present take as long as before: 0.6 to 0.8 ms in three
rounds each.

**The virtual machine is not steady with many pntgpu one after the other** [observed]: a memory block is refused now and then
(`[gpu] no arena of 64 MB` says at which step), Vulkan extensions are missing in one process and there in the next, and the machine itself
ended several times, in its own gfxstream and MoltenVK. The build from before did the same. Such tests run one at a time, with the older
build beside them.

**Not tested:** any phone. That is the memory which the GPU exports (`VK_KHR_external_memory_fd`, here only the search for memory types and
the dedicated allocation are new), a GPU whose queues for drawing are not the first family, and one with VK_KHR_maintenance5.

### 13.20 What apps ask of the driver that Start does not (0.7.10, 2026-12-29)

"Draw apps and DWM with the GPU" (0.7.9) gave the driver to every program. A user's phone (Galaxy S26) then showed no camera (09-camera.md
section 13) and black pages in Word. All of the following was found with a Pixel 10 (PowerVR, memory shared with the GPU) and with the
virtual machine (Apple M4, memory copied); none of it happens with WARP.

**All of Windows was black for one to two seconds, the navigation keys too.** [measured on the Pixel: whole black pictures at every
press of Camera's shutter; none any more in 26 pictures of Camera and 60 of Word] dwm has a swap chain of its own with two buffers.
It does not draw each time: it also presents the *last* buffer once more, or copies from it what has not changed. The driver never
exchanged the images of the two, so the one that dwm took for the last frame had never been drawn to. Now `rotate()` exchanges the surfaces, and
`Surface::newer` says that the frame is in the memory of the kernel and not in the image; it is fetched only when it is read. dwm names the
buffer that it has just presented *last* in the list; `Device::shown` keeps which image that was.

**Pictures that flicker between old and new, or stay black** in apps' own swap chains: the same with the buffers that dwm reads. There the
order after a present is that of the kernel's memory. The test is `chain` (`tests/gfx/test.sh`).

**Text and icons missing where the GPU's memory is a copy** (virtual machine; phones that lack an extension): a staging texture or a buffer that
a shader reads was not brought to the GPU before it was used. Word's text was missing for that. `touch()` in `bind_stage` does it now for typed,
structured and raw buffers, and for indirect draws and stream output.

**Text cut off in the middle of the picture** [measured on the Pixel: Excel had no letters over its columns, and row numbers only down to half
of the "14"]. Direct2D keeps the shapes of letters in one typed buffer. Direct3D 11 allows 2^27 elements in one; Vulkan's
`maxTexelBufferElements` is 65536 on the Pixel's GPU and 67108864 in the virtual machine, which therefore never showed it. Everything beyond read as nought. Now, when a
view has more elements than that, the shader is translated once more with the buffer as plain words (`Key::large`, `from_words` in `dxbc.cpp`), which
have no such limit; the program notices nothing. `POCKETNT_GPU_TEXELS=65536` gives any GPU this limit for a test, and `gpu` runs one of its rounds so.

- Not covered: the first 16 slots of a stage only; not formats with parts of unequal size (R10G10B10A2, R11G11B10); and not typed buffers
  that a shader *writes*. All of these end at the limit as before. No app is known that needs them.

**Direct3D 11.1.** The driver had the interface of 11.0. The runtime refuses a device with `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` with
0x887A0004 then, whatever else the driver can do. It has 11.1 now: parts of constant buffers, `ClearView`, copies within one texture,
forced sample counts, `msad4`, and NV12 (a camera's pictures) as two images. It has no functions for video decoding.

**After an app update Windows stayed black** although it ran: the page of the old installation reported that nobody looks at the screen
*after* the new page had appeared. Only the page that is there now may say so (`Session.page`).
[measured: three installations over the running app]
In the virtual machine an update can also leave the old Windows running beside the new one, which then stays at the logo and may
damage the registry's journal. The app ends such processes before each start, but knew them only by their folder, and an update changes that; now
it knows them by name, too (`Windows.endStrays`). Seen only with the `wrap` property that these tests set, never on the Pixel. [measured]

**The virtual machine ended once** while Word was open, with a GPU timeout on the Mac's side (`kIOGPUCommandBufferCallbackErrorTimeout`). It did not in the
five rounds after that. The cause is not known; section 13.19 has the same of older builds.

**Still so:** deleting some 40 photos at once in File Explorer made Windows stand still for about a minute on the Pixel, with three
processes busy and the clock going on. Not compared with WARP or an older version.
