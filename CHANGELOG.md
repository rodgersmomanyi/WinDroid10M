# Changelog

Versions before 0.7.3 were never published; they are listed so that the numbers make sense.

## 0.8.2

- **Apps and games for Windows Phone 7 and 8 (`.xap`) can be installed**: those with a program of their own, such as Angry Birds, and those made with
  Silverlight or XNA. "Unexpected token" on the page is gone, for other packages too. Files straight from the Store carry its copy protection and are
  refused; a game that asks the Store runs as a trial.
- **WinDroid runs on Android 9, 10 and 11**: tried in virtual machines, not on a phone yet. Windows is drawn without the phone's GPU there, and its
  status bar does not show the signal of your SIM cards. On Android 8.1 an APK that you build yourself works; this one cannot be installed there.
- **Windows' status bar shows the signal of your SIM cards**: bars, roaming and no service, for two cards at most. Calls and messages stay with Android.
- **A switch for vibrations from Windows**: with it off, no program in Windows makes the phone vibrate (Settings of WinDroid).
- **Apps can ask for an id of the phone**: it is a random one for each installation, not Android's.
- Installing says what to do when Windows has as many apps from outside the Store as it allows (20), and its copies of the packages are deleted.
- The picture no longer stays black with graphics drivers that draw nothing without a buffer of corners (SwiftShader 4.1).
- The questions that WinDroid asks for a name or an address move above Android's keyboard.

## 0.8.1

- **Your Android apps in Windows' list and on Start**: with icons in Windows' style, each in its own colour or all in Windows'. A tap opens the app
  itself, in Android. You choose which ones in Settings > Android apps; it is off at first. New ones are added by themselves, and what is uninstalled
  disappears.
- **Windows as the phone's home screen**: Android's Home button leads to Start. It is on the same page, and off at first. While Windows is off, a plain
  list opens the Android apps.
- **New app in Windows, App Settings**: it opens WinDroid's settings. It is on Start from the beginning, in a free place, so your tiles stay where they
  are. You can unpin it, but not uninstall it.
- **Wide tiles for Android's apps and our own**: the arrow on a tile now also makes it a rectangle.
- **Windows fills the screen by default**: it has the phone's own resolution, below the status bar (*Use native device resolution* in Settings > System).
- **Turned off is off**: coming back from the settings or from the list of Android's apps, or pressing Home, does not start Windows any more. The button
  on its page does, and WinDroid's icon.
- **Pin WinDroid**: it is in Settings > Android apps now, and Android apps open while it is pinned, too. A few need it to be
  unpinned for that; Android asks again when you come back.
- **Less work for the phone**: the screen's picture takes a shorter way to the display, programs wake each other less often, and a suspended 32-bit app
  gives back the memory of its translated code.
- **Games for Windows Phone 7 that play music**: they no longer end at the start (Plants vs. Zombies did), as the media library's service is there now.
- Tiles of Android's apps are no longer lost if Windows is turned off while it is taking in changes.
- *Restart* and *Turn off* are side by side in Settings > System.

## 0.8.0

- **The gear for the settings is in Windows' bar now, right of the search key**: it shows itself for 5 seconds at the start. Later, tap its
  place: it is there for 3 seconds, and a tap on it opens the settings. It comes and goes with the bar. The settings look like a page of Windows, have a
  search, and Windows' three keys below.
- **Windows' own Camera records videos with sound**: no more `0xA00F425D`. Android asks for the microphone at the first one. The phone encodes
  them, which makes them much smoother than with Windows' own encoder. Other Windows programs can record sound, too.
- **Videos and AAC sound play**: H.264 videos in Photos, File Explorer and Movies & TV, with small pictures of them in the lists; the phone decodes
  them. `.m4a` and `.aac` files can be recorded and played, for Voice Recorder and other apps.
- **Repairs for drawing apps with the GPU**: Camera and Camera+ open again (`0x887A0004`), no more black screen for a second or two in Word and other
  apps, and missing text is back, such as Excel's column letters.
- **Wi-Fi page, vibration and motion sensors**: Windows' Wi-Fi page shows the phone's networks and opens Android's list to choose one. Programs can make the
  phone vibrate. They can read its motion sensors if you allow it (Settings > System).
- **Full screen**: Windows can use the phone's own resolution instead of 16:9, on request up to the camera (Settings > System; off at first, experimental).
- **Restart Windows and pin WinDroid** from Settings > System. While Windows starts or ends, its own words for that are shown.
- **Windows no longer stays black after an update** that was installed while it was running.
- **Apps for Windows Phone 7 and 8 go on where they were** when they are opened again from Start.
- **32-bit programs**: some run faster, and compiling them ahead can be skipped.
- Windows' pages Storage and About show the right values, and connections no longer wait for IPv6 where it leads nowhere.

The test versions of 0.8.0 were called 0.7.10-beta1 to beta5.

## 0.7.9

- **Microsoft Edge is back**: Windows' own browser opens web pages and is the default for links, `.htm` and `.pdf`.
- **File transfer between Windows and Android**: in Settings, by a long press on the icon, or from a PC's browser (Web Device Portal,
  port 8080, off until you turn it on).
- **Install Windows apps from Android**: `.appx`, `.msix`, their bundles, `.xap`, `.cer` and `.zip`; open or share the file.
- **New performance settings**: draw apps with the GPU, choose the refresh rate, show the frame rate, and compile 32-bit apps ahead so
  that they start faster. Compiling ahead is off at first: it takes minutes and up to 15 GB of storage.
- **Fixes for Android 12 and the update dialog**: Windows starts on Android 12 with Linux 4.14, and the notes in the dialog are short,
  so its buttons stay on the screen.
- 32-bit XNA games no longer crash or stay black, and textures shared between programs show every change.

## 0.7.8

- **The app's own pages look and work like Windows 10 Mobile's Settings**: a list of pages with the back and Start buttons at the bottom, the same switches, buttons, dialogs, dots and page changes, for Settings, the download, "Windows is off", errors, and the page about Android's process limit. They are light or dark and in the accent colour as chosen in Windows (Settings > Personalization), and follow a change there at once. The fonts are Windows' own, read from its installed drive; before that they are Android's.
- The **Menu** button is a plain gear now, beside Windows where the screen has room for it.
- Windows starts in black from the first moment, without a flash of blue.
- **Settings**: "Download & update" and "Import local image file" act at once, without a page in between. A running Windows is shut down in order first, after a question. A file that is no Windows image is refused before anything is stopped.
- **Downloads** find the fastest mirror by themselves; the setting for it is gone, and an earlier choice no longer counts. The page shows the time that is left, and a download can be cancelled and resumed later.
- Coming back from Settings no longer starts a Windows that was turned off.

## 0.7.7

- **Settings menu & launcher shortcut**: long-press the WinDroid launcher icon (patterned after iDroid) or tap the top-right **Menu** button (replacing the old Log button) to open Settings with live log viewer, app version & update controls, download mirror selector, Windows image info, GPU toggle, and shutdown.
- **In-app self-update**: automatically checks GitHub Releases every 12 hours on cold start (and manually from Settings), downloads with mirror acceleration and resume, verifies SHA-256 and APK signing certificate lineage, and prompts to install with release notes. Respects the user's selected download mirror and preserves existing/local Windows images.
- **Bundled small Windows overlay updates**: small Windows drivers (`pntd3d.dll`, `pntspeaker.dll`, 64/32-bit `pntcamera.dll`), ARM32 forwarders, `VideoSinkOTA.dll`, and built-in W10M apps (~1.2 MB total) are now bundled inside the APK and synced incrementally on boot, avoiding frequent re-downloads of the ~670 MB `windows.w10p` image.

## 0.7.6

- **Office Mobile (Word, Excel, PowerPoint, OneNote)** no longer crashes on startup with `0xC0000602` due to expired embedded
  2020-01-01 offline licensing tokens and certificates, and Word, Excel, and PowerPoint can now create and edit documents locally
  without signing in.
- **Word & Excel no longer hang indefinitely on "Creating..."**: fixed `NtLockFile` / `NtUnlockFile` so distinct byte-range locks
  near `2^64` (used by Office's `CsiImm.dll` / `ByteStorageOnFS`) map 1-to-1 instead of colliding on the top clamped host offset.
- **Windows' own Camera** no longer says "Can't start your camera", `0xA00F4246(0x80040154)`. It is a 32-bit program, and our
  camera component existed only for 64-bit ones. The image has both now, and an APK built beside an image brings the new one to a
  Windows that is installed already.
- **Windows' own Camera no longer ends by itself** (`0x505`) a second or two after it has opened the camera. `VideoSinkOTA.dll`,
  which Windows loads before it shows a video, was left out of the image by mistake. New images have it; for a Windows that is
  installed already, see `w10m.add` in `docs/research/09-camera.md`, section 12. In virtual machines it takes photos with both
  cameras; the result on a phone is not known yet.
- Windows' sensor service starts when a program asks for it. Without it Camera worked with a value that nobody had set.
- When a program dies, the log names the error, the library and the callers once more at its end.
- A 32-bit program no longer loses its number and date formats shortly after its start, which could end it (Camera at the shutter).

## 0.7.5

- Auto-download `windows.w10p` directly from GitHub Releases with China mirror acceleration and SHA-256 verification.
- Keep full bundles for preinstalled Store stub apps and upgrade them automatically in `W10MApps`.

## 0.7.4

- All 28 preinstalled Microsoft Store apps now open and render cleanly (Alarms & Clock, Calculator, Camera, Excel, Feedback Hub,
  Groove Music, Maps, Messaging, Money, Movies & TV, News, OneDrive, OneNote, Outlook Calendar, Outlook Mail, People, Phone,
  Photos, PowerPoint, Skype, Store, Tips, View 3D Preview, Voice Recorder, Wallet, Weather, Word, Xbox).
- Registry: enable Store `ApiBypass` (ARM64 and `WowAA32Node`), restore `MapsBroker` to demand-start, and populate
  `DeviceTargetingInfo` defaults at boot and in `full.toml`.
- Kernel: add virtual no-SIM RIL device (`\Device\PntRil`) for Phone, handle `ProcessMemoryExhaustionInfo` (`0x3E`) for Outlook
  Mail/Calendar (`HxTsr.exe`), map `\BaseNamedObjects\AppContainerNamedObjects` for OneNote (`RuntimeBroker`), and allow
  single-register Thumb-2 `LDM`/`STM` in `dynarmic` for Skype.
- App: strip the expired `SGSignature` trailer from Xbox SmartGlass `7.rsrc` before boot so Xbox opens past 2024.

## 0.7.3

- The app can be built without Windows files. Such a build starts a Windows that is installed already, or asks for a pack
  (`windows.w10p`) that you made yourself.
- The source is a repository now, with a licence (GPL-3.0), documentation in English, and builds by GitHub Actions.
- Releases are signed with the project's own key. Android accepts it as an update of the earlier versions.

## 0.7.2

- The project is called WinDroid, and has a new icon. Files and settings of Windows stay.

## 0.7.1

- **Camera+** no longer fails with 80004005 on a new or updated installation: the cameras are now entered in Windows' list by its own
  service, once, when they are missing there.
- Camera+ waits while the cameras are being set up, and names the step at which an error happened.
- The app no longer ends when Android's camera service restarts.

## 0.7

- Sound, camera, battery, time zone.
- Six apps of the project's own: Calculator+, Photos+, Notes+, Clock+, Camera+, Browser+.
- System apps whose installation was cut off come back at the next start.
- Turning Windows off from the notification.
- Apps cannot change `C:\Windows` and `C:\Programs`.
- Processor features are reported as the phone has them.

## 0.6 and before

- 0.6.1: the guide for Android's child process limit.
- 0.6: packs that unpack in seconds, Windows' folders in Android's Files app, no drive Z: any more.
- Earlier: from `cmd.exe` over services, the compositor and the setup wizard to Start and the first apps; ARM32 programs.
