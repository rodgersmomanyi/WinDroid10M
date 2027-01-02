# 08 Messages and input: MinUser, CoreMessaging, MIT/RIM

**English** · [简体中文](08-input.zh-CN.md)

Status (2026-12-26): the message part of M2 has passed, and sihost is ready; touch has passed all the way from the app's protocol
to a button of oobe (section 6, "Verification").

Marks: [measured] has been run in the virtual machine; [static] comes from disassembly, import tables or scans; [inferred] has no
direct evidence.
**Scope**: everything was run under adb shell of the virtual machine (SELinux off, more rights than the app); nothing has been
verified inside the app's sandbox.

## 1. Conclusions

- **Decision: we write MIT/RIM ourselves and do not run the code of win32kbase/win32kmin.** In this system both window messages
  and CoreMessaging are done in user mode, and the kernel's half is not used (section 2); what remains to be written are the ten
  or so `NtRIM*` that ISM uses to read the touch device, and they are not worth bringing in 408 kernel imports (205 of them from
  win32kmin).
- Between threads of one process: posting, sending, sending to each other and thread messages are all correct. Between different
  processes: MinUser has **no** window messages, which is its design; processes use CoreMessaging between them. [measured]
- CoreMessaging works both between threads and between processes, and needs no new kernel calls apart from ALPC and waiting.
  [measured]
- `WNF_UMGR_SIHOST_READY` is published by the system itself, sihost keeps running, and the event `NavigationServer Started` is set
  (what M5 requires of sihost). [measured]

## 2. Why the kernel's CoreMessaging is not needed

The switch is `EnableMitInputProcessing` in `HKLM\Software\Microsoft\Windows NT\CurrentVersion\Windows`. Microsoft's own DebugMenu
calls it "Enable or Disable converged input stack": 0 is off, 7 is on. [static]

| Evidence | Content |
|---|---|
| Who reads it | MinUser, dwmcore, CoreUIComponents, ISM, InputHost, win32kbase (`gbEnableMit`); when the value does not exist, every place in user mode treats it as 0 |
| Image | It does not have this value. It is not in the registry, and none of the 875 component manifests would write it (the same search finds values that are known to exist, so the search itself works) |
| MinUser | It goes through the kernel only when bit 2 is set: `NtMITInitMinuserThread`, `NtMITMinuserWindowCreated/Destroyed`, `NtMITPrepareSend/ReceiveInputMessage`, `NtMITPeekForInput` |
| Run logs | A normal boot (still without the shell) has no call of any `NtMIT*` or `NtRIM*`; dwm with the test host (07-graphics.md) has only one `NtMITUpdateInputGlobals` and the RIM registrations of section 6, and no `NtMITCoreMsgK*` |

So what runs here is the "off" kind, the old input stack. **Do not turn this value on**: that would make the whole kernel MIT a
requirement.

What the kernel's half looks like has been found out too, in case it is needed one day [static]: `NtMITCoreMsgKOpenConnectionTo`,
`GetConnectionHandle` and `Send` are built on ordinary ALPC. The kernel asks CoreMessagingRegistrar for a connection and accepts
it on an ALPC port of its own; there are two global connections, 1 for input delivery and 2 for input focus; every message is a
one-way datagram of at most 0xFFA7 bytes, preceded by a header of 0x58 bytes. This part is small, and if it is ever really needed,
writing it ourselves is still cheaper than bringing in win32kbase.

## 3. Window messages (MinUser)

- The queue of each thread is an I/O completion port: `NtSetIoCompletionEx` posts, `NtRemoveIoCompletionEx` takes; events to be
  waited for are attached to the same port with wait completion packets, so `MsgWaitForMultipleObjectsEx` waits for a single
  object. All of these are calls we already have. [measured]
- Windows and threads are looked up only in the tables of **this process**. Posting to a window of another process gives 1400,
  posting to a thread of another process gives 1444. This is not a defect; do not add it in the kernel. [static] [measured]
- By default window numbers are unique only within a process: **the first windows of two processes have the same number**. After
  `SetClassScope(class name, instance, 2)` (exported by MinUser) the numbers are assigned by CoreMessagingRegistrar and are unique
  in the whole system; another process can then find the window's thread and process with `GetWindowThreadProcessId`, but still
  cannot send it messages. [measured]

## 4. CoreMessaging

- Ports: `\BaseNamedObjects\CoreMessagingRegistrar` and `\CoreUISystemWindowIDManager` are created by the CoreMessagingRegistrar
  service; each session also creates `[CoreUI]-PID(n)-TID(n) {guid}` when needed, and the other side connects to it directly.
  [measured]
- The registration service requires a real impersonation token; the existing `NtAlpcImpersonateClientOfPort` satisfies it.
  [measured]
- Point-to-point messages in one boot (log counters were added for this and have since been removed): the process of InputService
  → sihost, 5 requests and 5 replies; sihost → the svchost of WPTCBCritical, 1 and 1; the 4 connections to the registration
  service come on top of that. [measured]
- Between threads: the work is left in the other side's session (entry 16 of the session interface) and carried out by the other
  side's message loop. The other side is woken up whether it waits in the session's own loop or in `GetMessage`. 1000 pieces of
  work were all completed in order; 1000 round trips take about 80-110 ms. [measured]

### A defect of CoreMessaging.dll itself

`Windows.System.DispatcherQueue` of this version (interface 603E88E4, whose entry 7 returns `IAsyncAction`, unlike the
`TryEnqueue` that was made public later) loses work at random: +0xA0 of the work object is the "cancelled" flag, which the
constructor does not clear; if the heap memory it gets happens not to be 0 there, this piece of work is silently skipped, and its
state stays at Started.

[measured] 4 times 1000 pieces each, 17 lost, and the flag of all 17 was not 0; the flag of the 2983 that were carried out was 0.
This is not a problem of the kernel, and Microsoft's file is not changed. Apart from KernelBase's forwarding, Windows.UI.dll is
the only one in the system that refers to the function creating it; if some part of the user interface ever fails to do something
now and then, this is a place to look first.

## 5. sihost and `WNF_UMGR_SIHOST_READY`

That sihost exits with 0 says nothing: `wWinMain` only writes the result to ETW and then always returns 0. The real causes were
two errors in our kernel, both corrected:

| Symptom | Cause | Correction |
|---|---|---|
| Starting the shell's components gives 80070005 | When RPC sends a message under the identity of an impersonated user, the context handle of the ALPC security attribute is -2, meaning "the identity of the sending thread at this moment"; we ignored it and used the identity from the time of connecting (NETWORK SERVICE) | `nt/alpc.cpp`: -2 takes along the effective token of the sending thread; an unknown handle returns INVALID_HANDLE and is logged, and is no longer silently replaced by the connection's token |
| UserManager refuses `UMgrQueryUserContext`, and sihost ends with 80270234 | The PrincipalSelfSid argument of `NtAccessCheckByType` was ignored, so S-1-5-10 in an access control list never matched | `nt/token.cpp`: the given SID takes the place of S-1-5-10 |

The order after that [measured]: sihost loads the shell's components → MobileShellExt calls `UMgrLaunchShell` → UserManager
publishes the state (about 0.16 seconds after sihost starts). The published value is the session number, here 0; MobileUI's
callback does not look at the value, only at whether it has been published [static].

Two more things corrected at the same time (not limited to sihost):

- Guard pages of thread stacks: when a call into the kernel, or the kernel writing to a user buffer on its behalf, hits a guard
  page, the stack now grows just as when the program itself hits it; when the stack is used up, C00000FD is reported.
- `NtSetInformationProcess` class 0x29 (reserving stack space for fibers) used to just answer success, so the stacks of all fibers
  were at the same address. Other unknown classes also just answered success at that time; now all of them are refused and logged,
  see 02-kernel.md section 3, row 29.

A session without `--boot` now takes about 10 seconds longer to end, because sihost keeps running; this affects only the time of
the tests.

## 6. Touch

ISM.dll (in dwm) is the only component that reads input devices directly, using the RIM functions through MinUser; from there it
sends the input to the windows through CoreMessaging, no longer through the kernel. We give it an ordinary HID touch screen and
take no shortcut of our own. The implementation is in `win32k/rim.cpp`.

```
App (or the POCKETNT_INPUT file) → session host host.cpp → ring in session memory (64 moments) → a kernel thread in dwm → completes the NtRIMReadInput that ISM is waiting in
```

The ring holds "which fingers are down at this moment", not changes. Presses, moves and releases are found by the reading side, by
comparison with what it last knew, so even if it falls more than 64 moments behind, no finger stays down for ever.

### Registered types [static; the touch one measured]

| Type (hexadecimal) | 1 | 2 | 4 | 8 | 10 | 20 |
|---|---|---|---|---|---|---|
| Device | mouse | keyboard | pen | touchpad | **touch screen** | other HID (three times) |
| Buffer length | F0 | 78 | 108 | 3A8 | 6F0 | 28, 28, 1 |

The length for the last three pointer devices is always 0x60 + number of contacts × 0xA8: pen 1, touchpad 5, touch screen 10. At
present only the touch screen exists; the other types can be registered, and their read requests wait for ever.

### Order of events [measured]

1. `NtRIMRegisterForInput(type, usages*, count, for observers only*, device event, timer, timer, context, callback, manager*)`: if
   there is a touch screen, the device event is set at once.
2. `NtRIMOnPnpNotification`: calls the user callback once for a new device, number 2, with an argument of 0x30 bytes: manager,
   device handle, 2 (arrival; 3 is departure), 2 (HID), unknown, usage 4, usage page 0xD, context, callback.
3. In the callback ISM calls, in this order, `GetDevicePreparsedData` (asking for the length first), `GetDeviceProperties`,
   `GetSourceProcessId`.
4. `NtRIMReadInput(manager, buffer*, length, event, device*, type*, IO_STATUS_BLOCK*)`. Another read while one is already waiting
   gets the answer success, and the first one goes on waiting: ISM does this after a device has arrived.

HID description data: ISM uses only `HidP_GetCaps`, to get the usage and the usage page, so the data we give has only the file
header and these two items and describes no field [static]. If another program ever wants to parse reports, this has to be
completed. `GetDeviceProperties` gives the HMONITOR on which the touch screen is; ISM uses its top left corner to turn the
coordinates into ones relative to the screen.

### Layout of a frame (the part that ISM 15254 reads) [static]

| Offset in the frame header | Content | Offset in a contact (0xA8 each) | Content |
|---|---|---|---|
| 18 | number of contacts | 8 (u16) | pointer number |
| 28 (u64) | ISM passes it on as it is, meaning unknown; we fill in 0 | from 10 on | the public `POINTER_TOUCH_INFO`: 10 type (2 = touch), 14 pointer number, 18 frame number, 1C flags, 20 device |
| 34 | no contacts left; read only for the touchpad | 30, 40 | pixel coordinates, raw pixel coordinates; ISM reads the latter |
| 3C, 40 (u64) | milliseconds, performance counter | 38, 48 | hundredths of a millimetre |
| 58 (u64) | address of the array of contacts (directly after the frame header) | 9C, A0 | pressure; unknown, we fill in 0 |

The pointer number is new for every press; the app's finger numbers may be reused.

### The multi-touch protocol between the app and the kernel

One line of text with one line feed stands for **all** fingers at one moment, UTF-8/ASCII, with one space between fields:

```
T <milliseconds> <number of fingers> [<finger number> <state> <x> <y>]…\n
```

| Field | Meaning |
|---|---|
| milliseconds | decimal, `MotionEvent.getEventTime()`; the kernel at present only checks the format and uses the time of arrival |
| number of fingers | 0 to 10; 0 means that all have left |
| finger number | 0 to 2³²-1, `getPointerId()` |
| state | `d` pressed, `m` held down (moved or not), `u` released, `c` cancelled by the system |
| x, y | pixels of the desktop, integers, the same as in the `m` line; anything outside the screen is moved to its edge |

- Example: `T 5012 2 0 m 110 200 1 d 700 2000`: number 0 moves, and at the same time number 1 is pressed.
- A finger that was down before and is not written in this line counts as released. When `d` meets a finger of the same number
  that is still down, the old one is released first.
- When a frame contains `c`, all releases in this frame carry the cancelled flag; `ACTION_CANCEL` writes all fingers as `c`.
- A line with a wrong format is ignored as a whole.
- The old `m <x> <y> <buttons>` is still valid: on the phone button 1 is simply one finger (number 0), and moves without a button
  are ignored. The other lines are unchanged. Do not mix the two.

### Verification

- [measured] The `touch` test registers and reads the way ISM does, and checks the device, the description data, two fingers,
  repeated presses, cancelling, and the old protocol.
- [measured] ISM in dwm in a normal boot: 18 frames entered its touch handler, and all 18 returned 0 (seen with `POCKETNT_BREAK`).
- [measured] Hit testing, and apps receiving touch: with the pages of oobe (the wizard of the first boot) on the screen, tapping a
  button goes on to the next page; the pages for welcome, region, date and Wi-Fi have all been gone through (the last two come
  after the licence page and were seen on a test drive on which "Accept" had been tapped by mistake; that drive has been deleted).
- [not determined] What the shell itself draws in dwm (the three keys of the navigation bar, the buttons in Action Center) does
  not react to taps, while edge swipes and Start work; ISM reads the frames but gives them to nobody.

### Rules for tapping by script

Before every tap, make sure which page is on the screen; never tap blindly by time: "Next" on the pages and **"Accept" on the
licence page are in the same place**, and when a page appears is not fixed either. The licence agreement is for the user in person
to decide, and scripts do not accept it. How it is done: sum up the pixels of the title area and compare the sum with a list of
pages on which tapping is allowed; the licence page is not on the list, and without a match there is no tap. A drive that serves
only to look at the later pages must be marked "for debugging only" and must not get into the image or the app.

### Not implemented

`NtRIMDeviceIoControl`, `NtRIMSetTestModeStatus`, observers (`*InputObserver*`, `ObserveNextInput`), `NtRIMAreSiblingDevices` and
26 `NtMIT*`. Nothing has called them in the boots so far [measured]; if one is called, it fails according to its own return type
and is logged (02-kernel.md section 4). The two timers given at registration never fire.

`NtMITUpdateInputGlobals` (win32k/mit.cpp) is implemented: ISM uses it to report that "somebody is using the device". It updates
the time of the last input (SERVERINFO +0x1500) and publishes `WNF_ISM_LAST_USER_ACTIVITY` (0x418B1D24A3BC0835, no data) at most
once every 0.5 seconds; both ShellChrome.dll and startmenu.dll contain this state name. Only the window manager may call it. The
behaviour comes from win32kbase [static]; dwm calls it once when it starts [measured].

### The on-screen keyboard needs a keyboard that is enabled

FingerKB.dll asks InputLocaleManager for the enabled keyboards, and when it gets an empty list it ends the process by writing to a
null pointer on purpose (fingerkb+3062d4, dwm ends with C0000005). In the image `Input\Locales\loc_*\InputMethods\*\Enabled` is 0
for all languages: on a real phone the manufacturer's customisation turns one on, namely
`TextInput/PreEnabledKeyboard/<language>.<index>` in `Microsoft.Input.InputServer.policy.xml`, written to
`HKLM\Software\Microsoft\Input\BootRequest`, value name `en-US.1`, DWORD 1.
[measured] The next boot after writing it takes this request and changes `loc_0409\InputMethods\1\Enabled` to 1. This value
belongs to the image and has been added there.

### Navigation windows (win32k/navigation.cpp)

How the shell composes the pictures of the apps: the app's CoreUIComponents registers its window with
`NtModerncoreRegisterNavigationWindowHandle`, and the kernel gives each window a system visual; the app attaches its picture to it
with `NtUserCreateDCompositionHwndTarget`, and dwm gets it with `NtModerncoreGetNavigationWindowVisual` and puts it into its own
tree. [measured]

- Only a window registered by the process itself can get the target, once per window; when the process ends, the window goes with
  it.
- mshtml used to register another window in oobe whose visual nobody fetched, and the text of the licence page was therefore
  empty. The cause was that the PhoneNT bit was missing in SuiteMask (02-kernel.md section 5); now mshtml takes the phone's path
  and no longer registers a window, and the text is shown [measured].

### The keyboard and the phone's keys (win32k/rim.cpp, input.cpp)

In the phone's shell no win32k window has the focus, so keys can only be read as touch is, by ISM in dwm itself through RIM. The
kernel used to have no such device, and the volume keys, the back key and the keys of a real keyboard were all "sent to window 0
of thread 0", with no effect at all [measured]. Now `NtRIMRegisterForInput` has three devices:

| Device | Registered type | Data |
|---|---|---|
| Touch screen | 0x10 | frames, see above |
| Keyboard | 2 | `KEYBOARD_INPUT_DATA`, 12 bytes per entry: unit, scan code, flags (1 release, 2 prefix E0), extra value; ISM leaves room for 10 entries at a time |
| Keys | 0x20, usage 1 / page 0x0C (consumer control) | HID report of 7 bytes: number 0, then at most three usages that are held down, 16 bits each |

When 0x20 is registered, arguments 3 and 4 are the number of usages and the table of them, each entry {usage, page}, 16 bits each
[static, checked by a test].

**Why the keys need a device of their own.** [measured] When the same keys come from the keyboard, the volume keys work (the
volume bar appears), and the back key has no effect at all. ISM turns a usage into a button number and then passes it to the shell
(`System\RawShellButtonRouterInput`) [static]:

| Usage | Button number | Virtual key |
|---|---|---|
| 0x224 | 2 | A6 back |
| 0xE9 / 0xEA / 0xE2 | 5 / 6 / 26 | AF / AE / AD volume up, down, mute |
| 0xB5 / 0xB6 / 0xB7 / 0xCD | 22 / 23 / 24 / 25 | B0 - B3 playback |
| 0x223, 0x225, 0x226, 0x227, 0x22A | 34, 35, 36, 37, 38 | AC, A7, A9, A8, AB |
| 0x183, 0x18A, 0x192, 0x194 | 30, 31, 32, 33 | B5, B4, B7, B6 |

Numbers from 13 up are turned back into virtual keys by ISM according to `ButtonsAsVKeys` (1 in the image); the table it has for
this agrees with the one above, and that is the check of the table above. The search key AA (usage 0x221) is not in this table of
ISM's and does nothing.

The device's description (`HIDP_PREPARSED_DATA`) is parsed by Microsoft's hid.dll: a header of 0x2C bytes, then 0x68 bytes per
field, then 0x10 bytes per collection. The lowest bit of a field's flags does not mean "array" but "the same array goes on in the
next field"; with this bit set where it should not be, hid.dll reads beyond the fields, and there is 1 usage too few [measured].

**A key takes only one way** (`phone_takes`):

- A win32k window with the focus gets the keyboard's keys as before; only when there is none do they go into the keyboard device.
  The phone's keys and the Windows key always belong to the shell.
- A key is released where it was pressed, even if the focus changed in between.
- Keys that a program sends with `SendInput` do not go into these two devices: they did not get there before either, and ISM
  itself sends keys too.
- The `ACTION_DOWN` that Android sends again and again while a key is held: for a key of the keyboard it is a repetition (the scan
  code comes once more); the phone's keys have no repetition, and the report only says which are held.
- When the picture leaves the screen (the last display client sends `z 0 0` or disconnects), all keys that are held are released.
- When the reading side falls more than 256 times behind, it compares states instead, so no key stays down for ever.

The keyboard and the keys are not in the list of devices (nt/pnp.cpp): if the phone saw that a real keyboard is attached, it might
no longer show the on-screen keyboard [inferred].

**What was seen** [measured, pictures; debug drive: the first setup was skipped, and nobody accepted the licence or privacy pages]

- Volume up, down, mute: Windows' own volume bar appears on Start.
- Back: the "System" page of Settings → the home page of Settings → the app list from which it was opened; if the on-screen
  keyboard is open, it is closed first. On Start nothing changes.
- The search box of Settings: `wifi`, backspace twice, `12`, left arrow twice, `x` give `wix12`; Shift, hyphen, Home, End, Delete
  and Enter (opens the search results) are all correct; one press with five repetitions gives six `b`; when the picture leaves the
  screen while `c` is held, there is only one `c`, and it does not repeat any more.
- The Windows key goes back to Start.
- After typing with a real keyboard, `ENG` appears in the top left corner, the on-screen keyboard is closed, and tapping the same
  input box again does not bring it back; it appears again after the app has been opened anew and the focus was gained by touch.
  The volume keys and the back key do not cause this.

### A deadlock (corrected)

The kernel holds the session's user lock during a whole win32k service, so the order in `NtRIMReadInput` is "user lock → `g_mu`",
while in the thread that dispatches input it was "`g_mu` → user lock". If another manager with a device asked for its next read
just while input was being dispatched, the two waited for each other, and then all of Windows stood still [measured]. The kernel
of 0.6 has this too: the test `readers`, with four readers, stopped after about 520 frames; on the phone only one manager has a
device there, the one for touch, and going by the code it could be hit only during boot [inferred]. Now both sides take the user
lock first.

## 7. Regression tests

| Test | Content |
|---|---|
| `messages` | All kinds of messages between threads, waiting for events and messages at the same time; two processes looking up each other's window numbers, threads and processes, and posting across processes giving 1400 |
| `queue` | CoreMessaging's work between threads: the order of 1000 pieces; 1000 round trips with a thread that waits for window messages |
| `boot` | One more line, `NavigationServer Started`; `WNF_UMGR_SIHOST_READY` must now be 0 |
| `stack` | Growing and using up the stack in the program, in kernel calls and in fibers |
| `touch` | See section 6; the touches are written by `run.sh` into the `POCKETNT_INPUT` file during the run |
| `setting` | Settings of processes, threads, tokens and registry keys can be read back; an unknown class gives C0000003, a wrong length C0000004; the two ways in which win32k services that are not implemented fail |
| `buttons` | Keyboard and keys: repetition, release, two keys at once, `z 0 0`; the report of the keys is parsed by Microsoft's hid.dll; a reader that is 300 times behind |
| `readers` | Four managers read 4000 touches at the same time |

CoreMessaging between processes is covered indirectly by `messages` (the window numbers come from the registration service) and
`boot` (sihost becomes ready); there is no test of its own, because the session protocol requires code generated from Microsoft's
internal interface descriptions.

## 8. The bar with the three keys

The shell draws the bar (Back, Start, Search) in `dwm.exe` and slides it away for a finger, a film or the lock screen. The kernel gets no word
of it: there is only a line for Windows' own tracing, `NavigationBar: Visible=%1` [static]. The app needs to know, because its key for the settings
belongs to the bar, and its own pages have the same bar. So it looks for the bar in the picture (`Keys.kt`).

**The bar** [measured, 1440×2560, 1344×2992, 1440×3120, 1080×2400; in Windows' units, 1/360 of the width at 1440 and 400 %]:

- 48 high, at the lower edge. Three keys, each 112 wide, stand together in the middle, however wide the screen is. A key that is pressed looks no other.
- Black with signs of `BFBFBF` in the dark mode, `CCCCCC` with black signs in the light one; with "Apply color to navigation bar" a dark shade of the
  accent colour. So the colours are read from the picture, too.
- It comes in about 250 ms, fast at first, and goes in about 170 ms, slow at first.
- A finger hides it that begins on it and moves up: 80 units in 150 ms were enough, 75 were not, and once 90 were not. A finger that begins up to 26 units above the
  edge brings it back; 30 units of way were enough, 15 were not, and once 90 were not.

**How it is found**: 16 points on the signs have to have one colour, and 15 points beside them that of the bar. This is tried at the bar's place and
down to 22 units below it, for a bar that slides. It is done when a part of the picture is new that touches the lowest 48 units, and once more 150 ms after
a change, because Windows may draw while the app looks.

**Hidden by whom**: when the bar goes within 2 s after a finger has pulled it up, the user has hidden it; otherwise Windows has. The app's own pages
follow only the user.

**The other way round**: when the user hides or shows the bar in the app's settings, the app moves a made-up finger over Windows' bar, looks whether
that has helped, and tries up to three times. Windows is told for this time that somebody looks at it (`z w h`), as otherwise it says nothing of what it
draws.
