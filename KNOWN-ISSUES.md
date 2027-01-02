# Known issues

State of 0.8.2. "Tested" means virtual machines with Android 12 and 16 unless another version or a phone is named.

## Will not work

- **Online services of Microsoft** that have been shut down for this Windows (including Microsoft Store downloads and sign-in;
  all 28 preinstalled Store apps open locally, and Word, Excel, and PowerPoint create and edit local documents offline as of 0.7.6,
  while OneNote and features requiring retired online endpoints still ask for sign-in and will not connect).
- **Phones with memory pages of 16 KB.** Windows' programs are made for pages of 4 KB.
- **Telephony, SMS, Bluetooth, NFC**: not goals. On Android 12 and later the status bar shows the signal of the phone's SIM cards, two at most; calls and messages in Windows
  fail, and mobile data shows as Ethernet. Make calls, emergency calls too, with Android.

## Phones

- Almost all testing is done in virtual machines. A Galaxy S26 with Android 17 reaches Start; Camera+ failed there with 80004005 in
  0.7 and was repaired in 0.7.1, which has not been confirmed on that phone yet.
- **Android ends an app's child processes beyond 32**, and Windows with them. Turn on *Disable child process restrictions* in the
  developer options; the app leads there. Without it WinDroid keeps its processes few, and closes apps in the background sooner.
- **Android 8.1 to 11** have been run in virtual machines only, never on a phone: setting up, Start, apps, keyboard, web pages, the app's own pages.
  Their Linux was a new one (6.12); phones of that time have 4.4 to 5.4, and a fault that comes from there would not have been seen. SELinux was off in
  those machines. Sound ran on 10 and 11 only, because the virtual machines with 8.1 and 9 have none. There is only the software adapter, as on Android 12.
- **Android 8.1 cannot install a released APK**, because its signature needs Android 9. A build of your own works. Android 8.0 is not supported.
- Android 12, and some phones with 13, have no switch for that; it takes a command over adb, which the app shows.
- Windows fills the screen in the phone's own resolution, although it only has pictures for 1440x2560: some of its pages may look odd. Without *Use
  native device resolution* (Settings → System) the picture is 1440x2560, scaled to the screen, with black borders.

## Windows

- **Sound** starts with the second start of Windows; the app says so after the first setup. Recording works since 0.8.0; Android asks for
  the microphone when a program records for the first time, and without a yes the sound is silence.
- **Wi-Fi**: Windows' Wi-Fi page shows the phone's networks. Choosing one, or switching Wi-Fi, opens Android's own list, and Windows follows. This
  has been tested in a virtual machine only, not with real Wi-Fi.
- **Camera**: Camera+ takes pictures. Windows' own Camera does so in virtual machines and on a Pixel 10. On a Galaxy S26 with 0.7.9 both failed
  with `887a0004` when the GPU draws apps; the repair in 0.8.0 has not been confirmed on that phone yet. Video works since
  0.8.0, tested on a Pixel 10, and the phone encodes it: about 20 pictures a second at 1920x1080 there, and about 15 in the dark, where the phone's
  camera gives no more. Where the phone cannot encode a size, Windows does it in software, with about 5 to 10. Photos, File Explorer and
  Movies & TV play them since 0.8.0, and other H.264 videos; WMV does not play. Large videos are shown with 6 to 8 pictures a second on the
  Pixel, without falling behind, as Windows scales them in software. Windows' own stores a photo taken with the
  phone upright lying on its side, as Windows does not learn how the phone is held; Camera+ turns it. Windows' privacy switch for the camera stops
  ordinary apps, not ones that try to get around it.
- **The GPU draws Start, and apps, only if you turn it on** (Settings → System). Of phones only a Pixel 10 (PowerVR) was tested with it; if
  something looks wrong on yours, turn *Draw apps and DWM with the GPU* off and please report it.
- **Android's apps in Windows, and Windows as the home screen**, have been tested in a virtual machine, and little on phones. Windows keeps the apps in
  groups of about 21: uninstalling one *in Windows* removes its group for a few seconds, until WinDroid brings it back, and the group's tiles from Start
  for good (choose the apps in WinDroid's settings instead), and "Recently added" shows a whole group when one of it has changed. With more than
  about 165 apps some groups are larger; when something changes in one of those, it takes longer, and its apps have to be pinned to Start again. Windows allows 20 packages of developers in all; 4 are Microsoft's, 7 our own apps, and up to 8 are for Android's apps; if you
  have installed many yourself, some Android apps may not fit, and the settings say so. An app that is not running shows its plain background until it
  has drawn, 0.1 to 0.5 s in the test. Notifications, badges and work profiles are not in Windows.
- **Apps for Windows Phone 7 and 8 (`.xap`)** have been tested in a virtual machine only: Angry Birds, and small Silverlight and XNA apps of our own; XNA's sound
  not at all. Files as the Store delivered them carry its copy protection, and those made for the x86 emulator have no program for a phone: both are refused.
  Games that ask the Store for their licence run as a trial. After uninstalling one with a program of its own, its folder stays on Windows' drive.
- **Windows allows 20 apps from outside the Store**, and about 8 are free (see above). When there are more, installing fails and the page says so.
- **A tile can only be a rectangle if its app has a picture for that.** Android's apps and our own have one; some apps that you install do not, and Windows
  then offers small and medium only.
- **ARM32 programs** start slower than ARM64 ones (3.9 s against 1.1 s for the same small app) and take about three times the memory.
- **Vibration** has been tested in virtual machines, which have no motor: how strong it feels, and whether 35 ms is right for the navigation
  bar, only phones can show. A first version, with which everything vibrated for 35 ms, ran on a Nubia NX769J.
- **A setup that was cut off** is put back or completed at the next start. Afterwards two or three old link types
  (such as `ms-cortana:`) can be missing.
- Our own apps need Windows' **developer mode**, which WinDroid turns on once, after Windows' own apps are installed. If you turn it
  off in Settings, they do not open until it is on again. Android apps that are listed go on opening, but new ones are not added.
- Settings → System → About → More info shows meaningless characters for MEID and IMEI: there is no modem to ask.
- File Explorer lists the marks of downloaded or shared files (`….jpg:Zone.Identifier`) as files of their own.
- Browser+ and native Microsoft Edge (EdgeHTML 15 / 15254) are as old as this Windows: modern web sites using newer JS/CSS features may render imperfectly or show grey squares for small icons.
- Windows' built-in Device Portal (`WebManagement.exe`) relies on the kernel-mode `http.sys` driver and is not started; use WinDroid's built-in **Web Device Portal** (in **Settings → Files & Windows Apps** or **File Transfer**) instead for LAN/localhost file transfer and app sideloading.
- SmartScreen of this Windows sends the addresses of opened web pages to Microsoft and has no switch.
- Every installation has the same machine identity and the same boot key for its account database.

## Reporting

Use the [bug form](../../issues/new?template=bug.yml). The log is in the app under *Settings → Logs*; it can hold names of files and
apps, so look through it before you attach it. Wishes have [a form of their own](../../issues/new?template=feature.yml); questions
go to [Discussions](../../discussions/categories/q-a).
