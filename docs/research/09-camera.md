# 09 Camera: the phone's cameras as video devices of Windows, and a camera app of our own

**English** · [简体中文](09-camera.zh-CN.md)

State (2026-12-27): Windows sees both cameras, front and back; MediaCapture, Media Foundation and the XAML preview all get
pictures; our own app "Camera+" can preview, take photos, switch cameras and show the last photo.
The privacy switches (those of Windows and that of Android) all work. All tests of the kernel pass (88). The kernel part has been
merged into `kernel/`.

Marks: [measured] run in the virtual machine; [static] from disassembly, import tables or scans; [inferred] no direct evidence.
**Scope**: an Android 16 virtual machine, whose two cameras are virtual (they give a colour gradient and a moving square). **Not
tried on a real phone**; SELinux is off in the virtual machine.

## 1. Conclusions

- The camera enters Windows as a media source DLL of our own (`pntcamera.dll`): with `CustomCaptureSourceClsid` written in the
  registry key of the device interface, Media Foundation loads it. None of Microsoft's files is changed. [measured]
- The pictures are obtained by Camera2 in the Android app's process and go through shared memory directly to the Windows program
  that uses them. The camera itself **adds no process**, and the FrameServer service does not run. [measured]
  Total number of processes (including the Android app itself and the two used for testing): 26 before opening "Camera+", 28
  after; Android's limit is 32 child processes.
- Android's camera is open only while a Windows program is taking pictures. If the program stops, is suspended or is ended, or the
  Android app goes to the background, the camera is closed (section 5). [measured]
- **Windows' switch "Privacy > Camera" is checked by the kernel**, not only by the DLL: the DLL is in the app's own process, and
  the app can get around it (section 4; this really happened). [measured]

## 2. The path

```
Camera2 (the Android app's process) → shared memory (4 slots, NV12) → \Device\PntCamera (kernel) → pntcamera.dll (media source, in the user's process) → Media Foundation / MediaCapture → app
```

| Part | Where | What it does |
|---|---|---|
| Android app | `Camera.kt`, crate `w10m-camera` | Lists the cameras; opens and closes them as the kernel asks; converts YUV to NV12 in the limited range of BT.601 and puts it into shared memory; asks for the CAMERA permission when it is needed for the first time |
| Shared memory | `driver/common/camera.hpp` | 4 slots of 4 MB each; woken by futex; the Windows side can only read, and `VirtualProtect` cannot make it writable either; only programs that have consent map it; when the stream ends the memory is given back to the system, and no picture remains |
| Kernel | `src/nt/camera.cpp` | The device `\\.\PntCamera`; only one stream at a time; permissions; announces two device interfaces (KSCATEGORY_VIDEO_CAMERA) |
| Media source | `driver/camera/main.cpp` | About 16 KB, for ARM64, and since 0.7.5 also for ARM32 programs, in `SysArm32`; section 11 |

Converting one 1920x1440 picture takes 150-194 µs on the Mac. The average latency for reading a picture is 1-9 ms (from Android's
timestamp until the program has it). [measured]

## 3. Making Media Foundation use the media source inside the process

- `EnableFrameServerMode` (`HKLM\SOFTWARE\Microsoft\Windows Media Foundation\Platform`): when it is missing or 0, the media source
  is in the program's own process; when it is 1, the way is through the FrameServer service. [static] mfcore.dll
- In a complete start of the phone, `LegacyCameraSecurity.exe` runs every time; if this value **does not exist**, it writes 1, and
  our source then fails with 80070003. It also writes it on a kernel without a camera: drives used with 0.6 and 0.6.1 all have a 1
  in their journal. [measured]
  So the kernel sets it to 0 at the beginning of every session, whatever it was before: our source cannot work in the FrameServer
  service, and nobody would have a reason to want 1.
- Also written anew at every start: the media source's `InprocServer32`, and each camera's `CustomCaptureSourceClsid` and name.
  The content of the registry is "image + our changes + journal", with the journal last, so this step has to be done once more
  after the journal has been read; if a value has not changed, nothing is written to the journal.
  The test `camera` first spoils these values and then begins a new session. [measured]
- When `DeviceCensus.exe` starts for the first time it opens every camera, only to read the formats. Desktop programs therefore
  ask for the user's consent only when they really start taking pictures (Start); programs in an app container ask at
  initialisation. [measured]

## 4. Permissions: who may use the camera

| Check | Where | Explanation |
|---|---|---|
| The `webcam` capability in the manifest | Kernel | Refused without it; checked at every call |
| Windows' master switch and the switch of each app | Kernel; the DLL also asks `DeviceAccessInformation` | The master switch is Allow **and** this app is Allow. Everything else counts as not allowed: not asked yet (Prompt), no value, a value that cannot be read. The Allow of the master switch is written by Windows at the first start [measured] |
| The management policy `AllowCamera` | Kernel, for all programs | Windows itself checks it only on the way through MediaCapture (`MFCaptureEngine.dll`) [static]; programs that use Media Foundation directly get around it, so the kernel also looks at `PolicyManager\current\device\Camera` |
| Android's CAMERA permission | Android app | Android's question appears when pictures are taken for the first time; after a refusal, Windows gets 80070005; it asks again at the next use |

Desktop programs (not in an app container) are not subject to Windows' switches, the same as on a PC; `AllowCamera` and Android's
permission apply to them as well.
With `AllowCamera` = 0, a desktop program gets 80070005 when it reads pictures, and Android's camera is not opened; after the
value is removed, it can read again. [measured]

What the kernel reads is the value that the Settings app writes: `Value` in
`HKCU\Software\Microsoft\Windows\CurrentVersion\DeviceAccess\{Global or the package's SID}\{E5323777-F976-4F5B-9B55-B94699C46E44}`.
It is checked when use is requested and when taking pictures begins, and once more every second while pictures are taken; a
program that no longer asks gets no pictures either after 1.5 seconds. When it is changed to not allowed, the program loses that
memory at the same moment; otherwise it would see the pictures of the next program.

An app cannot write Allow into this value itself: the kernel does not let app containers change the keys that DeviceAccess and
`AllowCamera` are in (02-kernel.md, section 21, test `consent`). [measured]
**What cannot be stopped yet**: programs that go around the kernel and change the session's shared memory directly (02-kernel.md,
section 25). So this switch governs apps that keep to the rules and those that just give it a try; it is not protection against
malicious apps.

**Two mistakes that were found only in an app, both corrected:**

1. The DLL used to call `DeviceAccessInformation.CreateFromDeviceClass(VideoCapture)`. For VideoCapture this version of Windows
   looks up `{E6327CAD-DCEC-4949-AE8A-991E976A79D2}` (the class of audio output devices),
   not the camera. [static] The result was always "nothing has been said", so choosing "No" in Windows had **no effect** on our
   source. [measured] Now it queries by the camera's own class (`CreateFromDeviceClassId`), and only "allowed" counts as consent.
2. An app that has the `webcam` capability, but not yet the user's consent, could open `\\.\PntCamera` directly, without the DLL,
   and start taking pictures. [measured] Now the kernel checks this.

Three ways were tried with two test packages that differ only in one capability - using the device directly, Media Foundation,
MediaCapture: [measured]

| Case | Device used directly | Media Foundation | MediaCapture |
|---|---|---|---|
| No `webcam` capability | Error 5 | 80070005 | 80070005 |
| Has the capability, user not asked yet | Error 5 | 80070005 | Windows shows its question |
| User chose "No" | Error 5 | 80070005 | 80070005 |
| Turned on in Settings | -- | -- | Pictures (`CaptureElement` in XAML) |
| Changed to not allowed during the preview | -- | -- | `Failed` event 80070005, Android's camera closes |

"Camera+" was also tried: with the master switch off, and with only its own switch off, it is 80070005 in both cases, and the
camera was not opened.
"--" marks a cell that was not tried separately. For "device used directly" the kernel test `camera` also covers: no capability,
not asked, about to ask, No, master switch off, allowed, changed to not allowed while pictures are taken, and `AllowCamera`.

## 5. When the camera closes [measured]

| Event | Result |
|---|---|
| The program stops taking pictures | Closes at once |
| Leaving the app with Home (during the preview) | Closed when checked 3 seconds later |
| The Android app goes to the background | Closes within 2 seconds; continues after returning to the foreground |
| The program is killed | Closes within 1 second |
| The program still has the stream open but no longer takes pictures | Closes after 1.5 seconds, opens again when it next takes one |

Pictures are not written to the log or to any file; there are only the photos that the app itself saves.

## 6. The speed of the pictures

| Frame rate range (Camera2) | Per second |
|---|---|
| 7-30 | About 4 (31 pictures in 8 seconds) |
| 15-30 (used now) | About 20 |

"Camera+" drew 299 pictures / 15.1 seconds on the screen, that is 19.8 per second; read directly with Media Foundation, without
the app, it is also about 19.7. [measured] So the app loses no pictures.
**Where the limit of 20 per second comes from is not known yet**: it may be the virtual camera itself. Asking for a fixed 30 when
there is enough light is a later step.

## 7. "Camera+" (`apps/camera`)

The camera app that comes with the system is a Store app; it has no licence and does not open. So we wrote one of our own, with
the toolkit in `apps/common`: the program is 75 KB.

- It gets the pictures with `MediaFrameReader`, turns them itself, reduces them to half size and draws them into a
  `WriteableBitmap`. A photo is simply the next complete picture, so the preview does not stop while a photo is taken.
- Photos are saved as JPEG in `C:\Data\Users\Public\Pictures\Camera Roll` (given by `KnownFolders.CameraRoll`, checked on the
  drive). [measured]
- **The size of a photo is the size of the video stream** (1920x1440 at most), not the full size of the sensor.
- Orientation: photos of the back camera are turned by sensor angle + holding angle, those of the front camera by sensor angle -
  holding angle; the preview is turned by the sensor angle, mirrored for the front camera; photos are not mirrored.
  Of the two cameras with four ways of holding the phone, 7 combinations were checked by the colours in the four corners of the
  photo, and all are correct (the front camera held upright was checked separately, by a screenshot). [measured] The virtual
  machine has no gravity sensor, and the holding angle was written in by the test package; **the part with Android's sensor has
  not been tried**.
- Leaving the page gives the camera back; there is a separate message for a refusal, for use by another program and for no camera;
  after a refusal the last picture is not kept.

Two lessons: in an app, `CreateFile2` cannot open any device (error 4252), `CreateFileW` has to be used; without attention to this
the program silently uses the default angle, which in the virtual machine happens to look right.

## 8. One thing corrected in the kernel along the way

When an app requests the camera, `RuntimeBroker.exe` queries a device object **without a name**. The kernel used to treat this as
"a query without conditions" and returned all devices; RuntimeBroker then accessed a null pointer in deviceaccess.dll and ended,
and the app got 800706BA. Now it returns INVALID_PARAMETER (`src/nt/pnp.cpp`), and the test `camera` has a line for it. [measured]

## 9. Not done yet

| Item | Explanation |
|---|---|
| Real phone | The results in sections 1 to 8 all come from the virtual machine |
| Default settings of MediaCapture | The default is sound and pictures. There is a microphone since 0.7.10 (section 14); "Camera+" still asks for pictures only |
| Which way the phone is held | Windows gets no orientation sensor, see the end of section 11 |
| CameraCaptureUI | Not tried. (MFCaptureEngine works: Windows' own Camera takes its photos with it) |
| Full-size photos, a fixed 30 pictures | Later. Video recording: sections 14 and 16 |
| One irregularity of the test package | After a direct use of Media Foundation had failed, the test package went to the background and was ended by the system 5 seconds later (it did not complete its suspension in time). When left after a preview, it was suspended normally. [inferred] The test package itself did not clean up; this was not cleared up |

## Measured in the merged Android app (2026-12-27, virtual machine)
- On a drive that had been started with 0.6, `EnableFrameServerMode` was 1 (a kernel without a camera lets Windows write it too),
  and the camera reported 80070003; the kernel was changed to write 0 in every session after reading the journal, and since then
  it works. [measured]
- Refusing Android's permission: the program gets 80070005, and the camera was not opened. After two refusals Android no longer
  asks, and the Android app shows an explanation from which the settings page can be opened; after allowing it there, come back
  and try again; Windows does not have to be restarted. [measured]
- Pressing the Windows key, pressing Android's home key, turning off the screen: the camera closes; after returning to the Android
  app the preview continues. [measured]
- "Camera+" with `POCKETNT_CAMERA=pattern` (a picture for tests), started from the shell, shows "The camera does not work:
  80004005" after "Yes" is answered, every time; the kernel received no request to start taking pictures, and did not refuse
  anything. [measured]
  With the same picture, two test programs that are not in an app container (Media Foundation, 1280x960, 1280x720, 640x480;
  MediaCapture taking a photo) both work, so it is not a matter of the size or of the source of the pictures. In the app, with
  Android's camera, it works. For the cause see section 10: FrameServer had run on that drive, and not on this one.
- Opening the camera app from the shell with `launch.exe app://…` returns 0 but does not start it; touching it in the app list
  works; the cause was not looked into. [measured]

## 10. 80004005: Windows had not registered the camera's picture sources (a fault of 0.7, repaired in 0.7.1)

With 0.7 installed on a real phone (Android 17), "Camera+" shows `The camera does not work: 80004005`. It has nothing to do with
the phone, the camera or the version of Android; in the virtual machine the same screen was reproduced in two ways. [measured,
2026-12-27] The repair has not been confirmed on that phone yet.

- To get a preview, an app has to use `MediaCapture.FrameSources`. It lists only cameras that are in
  `HKLM\SOFTWARE\Microsoft\Windows Media Foundation\FrameServer\SensorGroups`; if there are none, the collection is empty, and
  "Camera+" reports this as E_FAIL. [measured]
- This registration is written only by the service FrameServer when it starts (`MFInitializeSensorGroupStore` and others,
  mfsensorgroup.dll). It is a service on demand, triggered through RPC by the first program that uses the camera through it;
  but we make the camera bypass it (`EnableFrameServerMode` = 0, section 3), so on a new drive, or on one updated from 0.6, it had
  never run at all. On the drives used for testing before, it happened to have run, so this was not noticed. [measured + static]
- The identifier of a registration is computed from the device name; the two cameras are always `C1A4EA30…` (back) and `7DC37F0F…`
  (front), the same from one virtual machine to another. The registration stays in the registry and has to be done only once.
  [measured]

The repair:
- `setup.exe` 1.3.3 (the service W10MApps, which runs every time "Start is ready") compares "the cameras present" with this
  registration, and starts FrameServer once if any is missing. Measured: both cameras were registered in 0.2 seconds, and the
  service then stopped by itself, so it does not take up one of the processes for long. If it could not be started (for example
  because the number of processes was used up), it is tried six more times a little later, and again at the next boot.
- "Camera+" 1.0.5: while the registration is not there yet, it shows "Windows is setting up the camera...", and tries again every
  second, for 25 seconds at most; once it is registered, the picture appears by itself. For other errors, it writes after the
  error code which step it was (1 MediaCapture, 2 reader, 3 start, 4 later), and the log has it too.
- `Camera.kt`: at the moment when Android's camera service restarts, `openCamera` throws IllegalArgumentException, and the whole
  Android app exited; now it tries again a little later, as with other failures.
- To reproduce it: delete the two registrations above and the value `SGCH`, then open "Camera+".

## 11. 80040154 in Windows' own Camera (repaired in 0.7.5)

On a real phone (Galaxy S26, Android 17) Windows' own Camera shows "Can't start your camera", 0xA00F4246(0x80040154). Again neither
the phone nor Android has anything to do with it. Measured in the virtual machine on 2026-12-28, except where noted. On that phone the
message went away with it, the camera was opened, and the program ended soon after for another reason (section 12).

- 0x80040154 is "class not registered". `Microsoft.CameraApp.WP.exe` (2017.125.41.0) is an **ARM32** program, so the media source is
  loaded into a 32-bit process. We had it only for ARM64, and had registered it only in the 64-bit part of the registry. A 32-bit
  test program for Media Foundation got the same 80040154 from `ActivateObject` for both cameras. "Camera+" is ARM64 and works.
- The repair: the image has `Windows\SysArm32\pntcamera.dll`, and the kernel, where that file is there, writes the class and
  `EnableFrameServerMode` = 0 also below `WowAA32Node`. The path in the registry stays `%SystemRoot%\System32\...`; wow64.dll makes
  `SysArm32` of it.
- An image from before that need not be made again: an APK that was built where the component is at hand carries it as an asset below
  `add/`, and `Windows.addFiles` puts it on a drive that lacks it before Windows starts. Tried with the image of 0.7.1.

With that the preview came, and **the shutter ended the program**: an access violation in the 32-bit KERNELBASE.dll, which read
its pointer to the user's number and date formats, and the pointer was 0.

- It was right when the process started, and was cleared about 160 ms later. The pointer is 8 bytes behind the status block that
  KERNELBASE.dll gives to `NtNotifyChangeKey`, to hear of changes of the user's settings. A 32-bit program's block has 8 bytes.
  The kernel wrote 16, because it asked `process().peb32` whether the program is a 32-bit one, and nobody sets that for the
  process itself. Now it asks `wow::active()` (`src/nt/keywatch.cpp`).
- So the pointer was 0 in every 32-bit program that had asked for these formats once (seen in Calculator and Photos, too), and
  whichever then turned a text into a number with OleAut32.dll would have ended in the same way. [the last part inferred]
- The test `io32` has two lines for it, which are wrong with the kernel before; `camera32` is new.

What works now in Windows' Camera, in the virtual machine: preview, photos with both cameras, switching between them, opening it again.

What does not:
- **Video**: "we weren't able to save the video", 0xA00F425D(0x80004005), as there was no microphone. Repaired in 0.7.10, section 14.
- **A photo taken with the phone upright is stored lying on its side** (1280x720, EXIF orientation 1), and the signs on the buttons
  lie on their side, too: Camera asks an orientation sensor how the phone is held, there is none, and it takes the phone for one
  that is held sideways. [the reason inferred] "Camera+" turns its photos itself.

## 12. Windows' own Camera ended by itself on the phone (0x505, repaired in 0.7.5)

With the repair of section 11 the phone (Galaxy S26, Android 17) opened its camera, and Camera ended shortly after. The phone's log, which
the user sent, has the reason: `child ... exited with 0x505`. That is 1285, ERROR_DELAY_LOAD_FAILED: a program called a function of a library
that Windows loads only at that moment, and the library was not there.

- The library is **`VideoSinkOTA.dll`**. Media Foundation's video renderer (mfsvr.dll) reaches it through mfpalwp.dll when it
  starts to show the preview. [read in the code; that it is loaded about 1 s after the camera starts is measured]
- **Our image did not have it.** `core.toml` dropped the two packages that have nothing else of use in them,
  `Microsoft.AVCore.VideoSinkOTA_Internal.guest` (32-bit) and `Microsoft.RELEASE_TEST.MSN.MainOS` (64-bit), as "test side of
  Miracast". That was a guess from the names, and wrong. [measured]
- **Why the virtual machine never showed it**: its test drive was made from the `full` image, which has the file, and was brought to the
  files of `core` later without losing what it had. So all tests of Camera ran with a file that no phone had.
- Measured in the virtual machine, always on the same drive: without the two files Camera ends with 0x505 about 1.6 s after the camera
  has started, as on the phone; with them preview, photos with both cameras and switching work. The same on that drive after all other
  libraries and programs that only `full` has were removed from the system folders, too. The result on the phone itself is not known yet.
- The repair: `core.toml` keeps the file. For a Windows that is installed already, an APK can carry it like the component of section 11. The
  file is Microsoft's, so a build takes it only when it is told to, `-Pw10m.add=DIRECTORY` (with `Windows/System32/...` and
  `Windows/SysArm32/...` in it), and such an APK is for one's own phone and not for others.
- Looked for more of the kind: of all libraries that a program in System32 or SysArm32 of `core` imports or loads at the first call, and
  that `full` has, this was the only one missing. Libraries that a program loads by a name of its own are not covered. [measured]
- 64-bit programs that show a video through the same renderer lacked the file in the same way. Whether one ended because of it was not tried.

**Another defect was found on the way, and repaired. It was not the cause:**

- Camera asks Windows.Devices.Sensors.dll how the phone is held. That library asks SensorService by RPC, and nobody answered. It went on
  with a context handle that it never sets otherwise: with Windows' debug heap, which fills new memory with BAADF00D, the handle was
  BAADF00D each time, and reading it an access violation in the 32-bit RPCRT4.dll. In normal runs it was 1, or a piece of old text, or something
  that caused no access violation. [measured]
- Camera **survived** that every time in the virtual machine, with BAADF00D, too. [measured]
- SensorService did not start because of our image. Such a service is started when a program asks for its RPC interface; that is a trigger,
  `TriggerInfo\0`, `1`, `2` ... The image builder takes away all triggers but those of type 6 and leaves the others their numbers.
  SensorService kept 2 to 6. Windows' list of interfaces (`NetworkServiceTriggers\Triggers`) had no trigger of any service whose numbers
  do not begin with 0, so services.exe seems to stop at the first number that is missing. [the list is measured, the reason inferred]
- Now the kernel gives SensorService's triggers the numbers from 0 on before Windows starts (`count_triggers`, `src/registry.cpp`), also
  on a drive that is installed already. The service starts, and the access violation is gone, with BAADF00D, too. [measured]
- The same is done for EFS (Action Center asks it each time it opens or closes) and for bssvc, the service for the notifications and
  background tasks of Windows Phone 8 apps. Its client, BNSClient.dll, got 800706D9 (no such interface) before. Now the service starts
  when it is asked and answers after 80 ms; it does not start by itself, and there is no process more. [measured on the VM] An
  app that asks it for the phone's id got an error all the same: the id comes from the firmware's variable `DeviceID`, which was
  left out because content protection in mf.dll asks for the same id [from names and import tables]. Now this service gets one,
  a random one, and nobody else does (11, section 8.4).
- **Still so**: bthserv, lfsvc, NetSetupSvc, SEMgrSvc and wehsvc have the same gap (bthserv and NetSetupSvc are disabled
  anyway). Nobody has tried what happens when the others start, so they are left alone. The image builder still makes the gap.

So that the next log says more: the lines about an exception name the library and the callers now, and the last four are written once more
behind the list of calls, where the log page shows them.

## 13. 887a0004 in both camera apps when the GPU draws apps (repaired in 0.7.10)

With 0.7.9 and "Draw apps and DWM with the GPU" on, a Galaxy S26 showed "Can't start your camera", `0xA00F4246(0x887A0004)`, in Windows' Camera, and
"The camera does not work: 887a0004 (1)" in Camera+. The setting is the condition: with WARP both work.

- 0x887A0004 is DXGI_ERROR_UNSUPPORTED. Media Foundation makes its Direct3D device with `D3D11_CREATE_DEVICE_VIDEO_SUPPORT`, and the
  runtime accepts that only from a driver with the interface of 11.1. Ours had 11.0. [measured, in the virtual machine with the same setting]
- With 11.1 the camera opened, but the preview was black: its pictures are NV12 textures, which the driver did not know. They are two
  images on the GPU now, one of luma and one of colour (07-graphics.md section 13.20).
- **Windows' Camera** [measured, with the final build]: preview, photos and change of camera, in the virtual machine with the GPU for all, for Start only
  and off, and on a Pixel 10 with the GPU for all and for Start only.
- **Camera+** [measured]: the same three settings in the virtual machine. On the Pixel only as far as Windows' question "Let Camera+ access your
  camera?", which is for the owner of the phone to answer; so its preview there was not tested.
- **Not tested:** the Galaxy S26 itself.
- Video failed with `0xA00F425D(0x80004005)` until there was a microphone (section 14). Camera keeps the mode it was left in: after a try at a video it
  opens in video mode the next time, with the button grey, until one goes back to photos with the small button beside it.

## 14. Video in Windows' own Camera: 0xA00F425D (repaired in 0.7.10)

"Sorry, we weren't able to save the video", `0xA00F425D(0x80004005)`. Camera records sound and pictures, and Windows had no device to record from.
Now there is one, for all programs (02-kernel.md, section 26, "Recording"), and the video is written: H.264 and AAC in an MP4 file.
[measured, in the virtual machine and on a Pixel 10]

Two more faults came to light with it:

- **Sound was lost in pieces of about 10 ms** on the phone: 1.8 s of 40 s, and more with the detailed log. If a program wants no delay, Media Foundation
  records with a buffer of 10 ms, and what does not fit in is gone. [read in mfcore.dll; that Camera uses this mode is inferred] The kernel
  sets Windows' own value for it, `PullModeBufferDuration` below `Windows Media Foundation\Platform\SAC`, to 1 s, for 64-bit and 32-bit programs.
  After that 0.15 s of 35.6 s and 0.16 s of 83 s were missing, while the phone was hot and all its cores were busy. [measured]
- **The picture stopped when the video size was changed in Camera's settings**, and a video taken then could not be opened. Camera starts our media
  source again while it runs, and still waits for the pictures that it asked for before. `pntcamera.dll` threw these requests away, so none
  came, none were asked for, and after 2 s the camera rested. They stay now. The test `camera32` has a line for it: of 8 pictures
  asked for before the change 1 came with the old library, and all 8 with the new one. [measured]

**How many pictures a second, with Windows' own encoder.** (Since 0.7.10-beta4 the phone encodes: section 16.) That one works in software, and Camera is an ARM32 program, so the encoder is translated. In the virtual
machine 96 % of the processor time of a recording is translated code, spread over more than ten threads. [measured; that most of it is the encoder is
inferred] The largest size of 16:9 is Camera's default. Measured, pictures a second in the finished video:

| | 1920x1080 | 1280x720 |
|---|---|---|
| Virtual machine | 13 | 19 |
| Pixel 10, warm (Android's thermal status 1 to 2) | 5 to 6 | 10 |
| Pixel 10, hot (status 3) | not measured | 5 to 7 |

- Naming 15 pictures a second for 1920x1080 does not change what Camera takes by default. [measured, and taken back] Without the large sizes
  Camera would take 1280x720, but its photos in 16:9 would shrink to that, too, as both come from the same list; so they stay.
- An encoder of our own that uses the phone's solves it: section 16.

Watching the videos in Windows: section 15.

## 15. Videos in Photos, File Explorer and Movies & TV (repaired in 0.7.10)

Photos said "It looks like we don't support this file format" to every video of Camera, and File Explorer had no small pictures for them. The same
happened with an H.264 file made with ffmpeg, while MPEG-4 part 2 played: so it was not the recording. [measured] Microsoft's decoder for H.264,
`msmpeg2vdec.dll`, is loaded and then gives nothing to work with (`c00d36b4`), in 64-bit and in 32-bit programs. It asks for system
information class 0x86, which belongs to Microsoft's licence protection and stays "not supported" here. [measured; that this is the
reason is inferred] Nothing was done to that decoder. Windows has one of ours beside it, which lets the phone decode.

**The path.** `pntvideo.dll` (`driver/video`, for ARM64 and ARM32) is a transform of Media Foundation in the program's own process: H.264 in, NV12
out. It gives the pieces to the device `\Device\PntVideo` (`src/nt/video.cpp`), which puts them into shared memory (`driver/common/video.hpp`).
The app decodes them with MediaCodec (`Films.kt`) and copies the pictures back (`crates/w10m-camera/src/films.rs`). There are 8 seats for films at
the same time. The memory is given to the app when the first film begins; programs can only read it.

**How Media Foundation finds it.** At its start the kernel writes our class to `Classes\MediaFoundation\Transforms`, and names it for H.264 below
`Transforms\Preferred`, where Windows has its own. **32-bit programs have a list of their own**, below `Classes\WowAA32Node`; Photos and
Movies & TV are such programs. The files and entries of Windows' decoder stay as they are.

**Large films without falling behind.** `msvproc.dll` brings each picture to the size of the screen with the processor, in several threads of
translated ARM32 code, also when the GPU draws. [measured, by sampling the threads of the player] So a Pixel 10 shows 6 to 8 pictures a second of a
film of 1920x1080 with 30. Media Foundation's answer to that was bad: once more than about a second late, it had the file give nothing but the
pictures that a film can begin at, reached the end after 4 s, and the picture stood still for the rest. Now our decoder answers `IMFQualityAdvise`
and looks at the clock itself: it leaps to where the film should be, then makes the pictures half as wide and high (the app does that while it
copies them), then hands on fewer. Without the GPU it begins so. Who only reads a file (small pictures, a converter) gets every picture in full
size. Other things that were tried:

- RGB from our decoder instead of NV12 did not make it faster: the time goes into the change of the size, not of the colours. [measured, taken back]
- Handing on all 30 pictures did not help either, not even with six fast cores and the GPU: 360 of 360 were taken, but the screen
  changed only 8 to 12 times a second, against 10 to 15 now. [measured, in the virtual machine]

Measured with a film of 12 s, 1920x1080, 30 pictures a second, in Movies & TV; in brackets the pictures that Windows got:

| | Before | Now |
|---|---|---|
| Pixel 10, first film after a start | stops after 4 s (32) | to the end (74) |
| Pixel 10, next film | a pause of 4 to 5 s in the middle (101) | to the end, at most about 1.5 s without a new picture (78) |
| Pixel 10, the GPU draws apps | too slow, pauses (not counted) | to the end (89) |
| Virtual machine, 2 cores, first film | stops after 4 s (34) | to the end, one pause of 3 s (46) |

"Before" is a version of our decoder that began with 15 pictures a second and then waited for Windows to ask for fewer. "Now" was counted shortly
before the last small change; with the final build the film was played to the end once more on the Pixel, without a count. Camera's own recordings had 5 to 10 pictures a second then and lost few.

**What was tried.** [measured] In the virtual machine: small pictures in Photos and File Explorer; playing, pausing, jumping and playing again in Photos;
Camera's look-back; a film with B-frames, one that has to be turned, one whose player was killed in the middle. On a Pixel 10: a recording
of Camera (1920x1080) from Photos, File Explorer and Camera (there with an earlier build), and the film above. Whether sound and pictures are
exactly together was not measured. The tests `movie` and `movie32` read a film
from the beginning, after a jump, with small and with fewer pictures; there the kernel's host only pretends to decode (`POCKETNT_VIDEO=pattern`).

**What is left.** WMV does not play. H.265 was not tried, nor were videos in Edge. A film that the phone cannot decode ends with an error.

## 16. The phone encodes Camera's videos (0.7.10)

`pntvideo.dll` has a second class, an encoder: NV12 in, H.264 out (`driver/video/encoder.cpp`). It uses the seats and the shared memory of
section 15 the other way round: Windows' pictures go to the app, which encodes them with MediaCodec (`Recordings.kt`), and the pieces come back.
Windows' own encoder, `mfh264enc.dll`, stays registered and unchanged.

**How Media Foundation finds it.** By `Transforms\PreferredByOutputType`, for 64-bit programs and, below `Classes\WowAA32Node`, for 32-bit
ones. [read in mfplat.dll and mfreadwrite.dll] If the encoder that is named there does not accept the type of the output, the next one is taken. So ours
begins at the phone as soon as it learns that type, and refuses it if the phone cannot do it: then Windows encodes as before. [measured with a
phone that is only pretended, `POCKETNT_VIDEO=refused`; no real phone refused]

**The parameter sets come too late at the phone.** Windows wants them with the type of the output, before the first picture; Android's encoders tell
them only after one. So an encoder gets one picture that nobody sees, tells its sets and is released, and a second one makes the film. With
`stop()` and a new start of the same encoder the film began with pictures that refer to the one that nobody has: in the virtual machine the
first picture that a film can begin at was number 30. [measured] For the same reason a new encoder is made after the end of a film; `flush()` there ended
in an error on the Pixel. [measured]

**How many pictures a second.** Camera, films of 4 to 14 s, pictures a second in the finished file [measured]:

| | Windows' encoder (section 14) | The phone's |
|---|---|---|
| Pixel 10, 1920x1080, the camera gives 30 | 5 to 6 (light not noted) | 20 |
| Pixel 10, 1920x1080, in the dark | not measured | 15 |
| Pixel 10, 1280x720, in the dark | 10 (light not noted) | 14 |
| Virtual machine, 1280x720 | 19 | 20 to 29 |

- In the dark the phone's camera exposes for 67 ms, so it gives no more than 15; our app allows it that, for the light. The 20 are from a test build that
  did not allow it. What holds that one at 20 instead of 30 was not looked into.
- The Pixel was at thermal status 1. Bit rate and colour matrix are what Camera asks for; a picture that a film can begin at comes every 30.

**What was tried.** [measured] In the virtual machine: recording with a pause, leaving Camera while it records and recording again, playing the film to its end in
Photos. On the Pixel: the films of the table, and playing that of 1920x1080 to its end in Photos. The Pixel saw a dark room only, so its colours were
compared roughly; in the virtual machine they are right. The tests `filming` and `filming32` make films with Media Foundation's writer, 1920x1080 and
1000x600, and read them back: each piece is that of its picture, at its time, also with gaps between the rows; and a film by Windows' encoder.
Not tried: other phones, hours of recording, whether sound and pictures are exactly together.

## 17. AAC sound: `pntaac.dll` (0.7.10)

Voice Recorder could neither save its `.m4a` files nor play them. [reported by the contributor of pull request 38, on a Nubia NX769J] `pntaac.dll`
(`driver/aac`) has two transforms for Media Foundation, written for this project; the decoding itself is done by FAAD2 2.11.4. Nothing in it is taken
from Microsoft's `MSAudDecMFT.dll`, and that file is neither changed nor loaded by it.

**What is registered** (`registry.cpp`), for 64-bit programs and below `Classes\WowAA32Node` for 32-bit ones:

| Class | What it is | What is done |
|---|---|---|
| `{8C6D1E2A-4F3B-4A79-9E51-2D7A0C8B6E41}` | our decoder, AAC to PCM or float | a class of our own, named by `Transforms\Preferred`, so that it is the first one. Microsoft's decoder `{32D186A7-…}` stays registered and comes second |
| `{BBA922ED-0AB7-40A7-9E69-495984866A23}` | the ReMuxer, between AAC with ADTS headers and raw AAC as in `.m4a` | **this is Microsoft's class, and ours stands in its place**: `InprocServer32` names `pntaac.dll`. The writer of `.m4a` files asks for this class only. The project's owner decided so for pull request 38 |

The values are in memory only, and only while the file is on the drive. On a drive that had run with `pntaac.dll`, Microsoft's path was back at the next start
without it, and the journal had no trace of ours. [measured, 64 and 32 bit]

**What it can do.** AAC-LC, HE-AAC and HE-AAC v2, mono to 5.1, ADTS or raw. The decoder works with whole numbers and gives 16 bit; the float output is
made from these. Sounds of 5.1 channels come in Windows' order. A frame that is broken is left out, and the next one is tried.

**Two changes in FAAD2** ([THIRD-PARTY.md](../../THIRD-PARTY.md)). On ARM32, Windows' compilers put a check before each division, and a divisor of 0 ends the
program (`c0000094`). FAAD2's detector of sudden sounds in HE-AAC v2 could divide by 0 after a damaged frame. [measured: a 32-bit program ended; on ARM64 the
same division gives 0] The divisor is now checked, and ARM32 for Windows uses FAAD2's portable C instead of its assembler, as ARM64 does.

**What was tried.** [measured, virtual machine] The tests `aac` and `aac32`: a tone of our own as ADTS to PCM and to float, through the ReMuxer to raw AAC and
back, a `.m4a` file made by Media Foundation's writer and read back, and broken input, with buffers that end at a page nobody may read. For a minute each,
24,294 transforms (64 bit) and 9,502 in two runs (32 bit) got broken input: no fault, no buffer left locked. Not tried: Voice Recorder itself, because Windows on the test drive
stops at its first setup pages. The contributor recorded, saved and played with it on the Nubia, with an earlier state of this code.
