# Architecture

An overview. The reasons, measurements and open questions are in the notes: [DESIGN.md](DESIGN.md) and [research/](research),
whose numbers are given in brackets here.

## The idea

A Windows program for ARM64 is ordinary arm64 code. On an arm64 phone it can run as it is, up to the point where it asks the operating
system for something: the instruction `svc`. WinDroid's kernel is what answers there. Everything above it, from `ntdll.dll` to Start, is
Microsoft's and unchanged on the drive.

## One start

1. The app checks the phone and unpacks the pack if there is no drive yet.
2. It starts the kernel, `libpocketnt.so`, which is a static Linux program and no library; Android only lets apps start programs from the
   folder of their libraries.
3. The kernel reads the registry, does the work of `smss`, and starts `wininit`, then `services` and `lsass`. The services bring up accounts,
   RPC, the app model and the shell, in the order of a real phone. (03, 06)
4. `dwm.exe` starts. In Windows 10 Mobile the shell is inside of it: status bar, navigation bar, and the code that starts Start.
5. At the first start Windows' own installer registers the built-in apps, while the setup wizard asks its questions.

The marks `POCKETNT.SETUP` and `POCKETNT.APPS` on the drive say that this has been completed. A drive without the first is put back into
the state of the pack at the next start.

## The kernel (`kernel/`)

**Processes.** Every Windows process is a Linux process, forked from a small helper, with the kernel mapped into it. There is no kernel process that
answers calls: a thread that makes a system call runs the kernel's code itself. State that belongs to all, such as objects, handles,
windows and registry changes, lies in shared memory, with locks that survive the death of their owner. (02)

**System calls.** A seccomp filter turns every `svc` of Windows code into a signal. The handler finds the call by its number, which the
kernel has read from `ntdll.dll` and `win32u.dll`. A call that nobody has written yet is logged and fails.

**Memory.** Windows' allocation rules, sections, guard pages and copy on write are kept on top of `mmap`. DLLs that processes have in common are in
the phone's memory once. Pages must have 4 KB.

**Registry.** The hives are Microsoft's format and are read only; changes go to a journal beside them. An update of the image changes the hives
and keeps the journal.

**Files.** Drive C: is a folder in the app's storage. Names, links, streams, rights and sharing follow NTFS as far as the system depends on them.
A path cannot lead out of the drive.

**Windows, input, picture.** The phone's Windows keeps windows and messages in user mode, and needs only a small part of `win32k`. For
DirectComposition the kernel maps Microsoft's own `win32kbase.sys` into the process and calls its composition code; the driver is not
changed. `dwm` draws with Microsoft's software renderer (WARP) into a frame that the app shows. Touch arrives as a HID touch screen. (07, 08)

**GPU.** A display driver of our own (`driver/umd`) can hand Direct3D 11 of Start to `pntgpu`, a process with the phone's Vulkan driver.
Off by default, and it falls back to WARP if anything is missing.

**ARM32.** 32-bit programs run in Microsoft's WOW64. Where `wowarmhw.dll` would switch the processor to 32-bit code, dynarmic translates it
instead. 64-bit processes do not contain any of this. (04)

**Protected processes and signatures.** Some services insist on running protected. The kernel grants that to files that are Microsoft's and
unchanged, by a list of hashes made with the image. What Windows asks of the licence driver gets the answer "not supported", so apps from
the Store do not start.

**Death of a process.** Android can kill any process at any moment. The kernel ends processes at the edge of a system call; if one is killed inside
of it, or a critical one dies, Windows starts anew, as a phone would.

## Devices

| Device | In Windows | On Android |
| --- | --- | --- |
| Screen | the primary surface of `dwm` | shared memory, presented by `crates/w10m-screen` via EGL/GLES 3.0 (`AHardwareBuffer`s as textures on a phone's GPU, 128-row banded texture uploads and shader BGRA→RGBX swizzle on virtual ones, with CPU NEON fallback), only what has changed |
| Touch, keys | HID digitizer, virtual keys | the app's view |
| Speaker (10) | an endpoint plug-in in `audiodg`, `driver/speaker` | a ring in shared memory, AAudio, `crates/w10m-sound` |
| Microphone (02, section 26) | an endpoint plug-in in `audiodg`, `driver/microphone` | AAudio input, open only while a program records, `crates/w10m-sound` |
| Vibration (02, section 27) | the device that a phone's motor has | a line `V <strength>`, `VibratorManager` |
| Camera (09) | a media source for Media Foundation, `driver/camera` | Camera2, frames in shared memory, `crates/w10m-camera` |
| Videos (09, sections 15 and 16) | a decoder and an encoder for Media Foundation, `driver/video` | MediaCodec, pictures in shared memory, `crates/w10m-camera` |
| Network | sockets of Windows on sockets of Linux | the connection that Android has |
| Battery, time zone | device and registry | lines from the app |

**Android's apps (12).** The app writes a few packages with one entry for each Android app, and `setup.exe` registers them. Windows lists them like its own.
When it wants to start one, the kernel makes no process, but sends the app a line `A <id>`, and Android opens the app over Windows.

## The app (`app/`)

A foreground service holds the session, so Windows runs on when another app is in front. An activity shows the frame, scaled to the screen,
and passes touches on. Kernel and app talk over an abstract socket: lines of text, and file descriptors for the frame, sound and camera.

Android ends an app's child processes beyond 32. The app checks the setting that lifts this and leads the user to it. Without it the kernel
keeps a budget and ends suspended apps first.

## The image (`crates/`)

There is no ready image of this Windows, only its packages. `w10m-image` puts them together: it reads the manifests, picks the packages of a
profile, writes files and registry hives, resolves rights, and records what it did. `w10m-pack` makes one file of it: blocks that unpack
independently, each with a SHA-256. It knows three ways: unpack, repair a drive to the state of the pack, and update from one pack to
another while keeping what the user changed. (01, 05)

## The apps (`apps/`)

Six small programs in C++ and XAML, and `setup.exe`, a service that registers them, restores system apps whose registration was cut off, and
starts Windows' camera service once so that apps can see the cameras. It also registers what the user installs, and the entries for Android's apps. They are built with clang and lld, without a Windows SDK: headers come
from `Windows.winmd`, import libraries from the DLLs. (11)
