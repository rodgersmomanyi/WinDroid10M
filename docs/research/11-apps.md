# 11 Our own apps: Calculator+, Photos+, Notes+, Clock+, Camera+, Browser+, and the service that registers them

**English** · [简体中文](11-apps.zh-CN.md)

State (2026-12-27; section 8, apps of Windows Phone 7 and 8: 2026-12-31): all six apps and the service are in the image (from 0.7 on). `apps/build.py` makes the files; `apps/image.py`
collects them in `work/build/w10m-apps` and writes the lists for the image tool.

Marks: [measured] has run in the VM; [static] comes from disassembly, import tables or strings; [inferred] there is no direct
evidence.
**Scope**: Android 16 virtual machine. Not tried on a real phone.

## 1. Why our own, and what was written

31 of the 37 entries in the phone's app list are Store apps. Store apps need a licence that only Microsoft's Store can give, so
they do not open; WinDroid does not get around this. That is why we write the few that are used often ourselves:
native ARM64, one process for each app, no background tasks, only public interfaces (exceptions in 3.4), English and Simplified
Chinese, icons of their own.

| App | Version | What it does | What it does not do |
|---|---|---|---|
| Calculator+ | 1.0.13 | Standard calculation, memory, history | |
| Photos+ | 1.0.15 | The pictures in Pictures, Camera Roll and Saved Pictures; zoom, delete, information; opens .jpg .jpeg .png .bmp .gif | |
| Notes+ | 1.0.21 | Text files, recognises the encoding, search; opens .txt .csv | |
| Clock+ | 1.0.7 | World clock (106 cities), timer, stopwatch | No sound (section 5) |
| Camera+ | 1.0.6 | Preview, taking photos, switching cameras (09-camera.md) | |
| Browser+ | 1.0.10 | One web page at a time, favourites, history | No downloads, does not save passwords, no tabs |
| App Settings | 1.0.0 | Opens WinDroid's settings, in Android (12, section 8) | No program, no process; cannot be uninstalled |

Toolkit and how to write them: `apps/common/README.md`. Package name `W10M.X`, publisher `CN=W10M`, family name
`W10M.X_rsp95p9r8zdam`. The test program `W10M.Probe` does not go into the image.

**The build is reproducible** [measured]: building from a different folder, and building again after deleting all intermediate
files, give exactly the same files. It was not so before: the folder of the build was written into the `.pdb`, and the program
carried the number of the `.pdb` (20 bytes). `apps/image.py` only copies files that have been tried and writes the two lists; it
does not build. `image.py --same` compares the files on the drive with the delivered ones by checksum.

**The checksum field in `resources.pri` is 0**: our `pri.py` does not know its algorithm, and Windows accepts it all the same
[measured].

## 2. Developer mode

- Our packages are not signed. They are registered with `RegisterPackageAsync(DevelopmentMode)`, which needs
  `AllowDevelopmentWithoutDevLicense` = 1 in `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock`, the same value as
  the switch in "Settings > Update & security > For developers". No test certificate is put into the image. The price: anyone who
  has the phone in their hands can register unsigned packages. WinDroid turns it on only for its own apps, and the user can turn
  it off in Settings.
- **The image does not have this value; setup.exe turns it on, only once** (from 1.3.2 on). Reason: if it is on from the first
  start, Windows' installer accepts a package that it normally refuses because of its signature (Microsoft.AAD.BrokerPlugin)
  [measured: same image, kernel and setup.exe, differing only in this value; with it off, the result is the 133 packages of a
  complete installation].
  - Order: Windows' own apps are complete (`AppsComplete`, including the case of giving up after three starts) → turn on → write
    `DeveloperMode` = 1 in our own key → register our first app. The value is written first and the record after it, so an
    interruption between the two does no harm.
  - Before turning it on, it waits at most 10 seconds until oobe has written `AppInstallerCompleted`: without that, oobe would run
    the installer again at the next start, when developer mode is already on. In the real order, oobe writes it by itself within
    0.13 seconds after the installer ends, without the user having to press anything, so there was no waiting at all [measured,
    twice]. If it does not come, the mode is turned on all the same and that is logged.
  - If the value is already there (0 or 1) it is not changed, only the record is written. Once there is a record it is never
    changed again, so after the user has turned it off in Settings, neither a restart nor an update turns it on again.
  - It is not turned on when the image has none of our apps. Microsoft's own registry does not have this value.
  - While it is off, our apps stay as they are: no attempt is made (it would be `80073CFF`), and it does not count as a failure;
    once it is on, the service continues the next time it runs.
  - Drives updated from a trial version whose image had this value: the apps are all there, the value is gone. There is nothing to
    register then, and it is turned on all the same.
  - [measured] Once each. With the installer started by a test script: turned on once complete; when it gave up only at the third
    start, nothing the first two times, then it was turned on and the six were registered; a new version of Clock+ coming after
    the user had turned it off (not touched both times, registered after it was turned on again); it was 0 before we came; apps
    all there but value and record missing; none of our apps in the image. In the real order, one interruption each at the tile of
    Settings and at that of Browser+: both ended with the 133 packages of a complete installation plus our six. A drive was really
    updated in the app once, and all six apps opened afterwards. Not tried: the service being started by "Start is ready" after an
    interruption.
- **After it is turned off, none of our apps opens** [measured]: "Can't open developer app …", with the buttons "uninstall" and
  "close". Do not tap "uninstall".
- Turning it off in Settings writes `AllowDevelopmentWithoutDevLicense` = 0 and `AllowAllTrustedApps` = 0, it does not delete
  them; turning it on first asks "Turn on developer mode?", and writes 1 to both values. It needs no network, survives a restart,
  and the apps open again at once. [measured]
- An update of the image has to keep the user's choice (w10m-image already does).

## 3. The service W10MApps (`apps/setup`, setup.exe 1.3.3)

It is started by three triggers, ends when it is done, and never stays resident. It has four tasks: register our apps (3.1,
turning on developer mode before that, section 2), get uninstalls written to the drive (3.2), restore lost system apps (3.5), and
make Windows register the phone's cameras for apps (from 1.3.3 on, 09-camera.md section 10). The last three have nothing to do
with our apps or developer mode.

| Trigger (type 7, action 1, GUID `7D2A2816-0C5E-45FC-9CE7-570E5ECDE9C9`) | WNF state | `Data0` (little-endian) |
|---|---|---|
| 0 | Start is ready `418A063EA3BC3875` | `7538BCA33E068A41` |
| 1 | AppPreInstaller.exe has ended `11900B29A3BC5875` | `7558BCA3290B9011` |
| 2 | an app was uninstalled `0D83063EA3BD9075` | `7590BDA33E06830D` |

### 3.1 Registering the apps (needs developer mode)

- Windows does not register apps for the system account, so the service only compares `C:\Programs\W10M\<package>` with
  `HKCU\Software\W10M\Apps` (the phone user's; name = version), and starts `setup.exe update` with the user's token only when
  there is something to do.
- Only folders beside its own are accepted. Permissions: full for the system and administrators, read-only for users and app
  containers (the SDDL is in `w10m-service.toml`). 14 kinds of changes were tried on a new drive with three identities: the system
  succeeded with all, users and app containers could only read and run, and the other 12 all gave error 5 [measured].
- **What the user uninstalled is not installed again**: only when an app is in the list, without an extra mark, and Windows does
  not have it, was it uninstalled by the user [measured]. The marks after the version:

| Record | Meaning | Next start |
|---|---|---|
| `1.0.6.0` | Registered, and Windows named this version, too | Acts only when there is a newer version |
| `<old version> began` | Registration began and was interrupted, or Windows did not answer for two minutes | Registers again |
| `<old version> began 2` | Two starts have failed already | Registers again |
| `<new version> failed` | All three starts failed, the log says so | Not touched any more until there is a newer version |

- At most two attempts per start, stopping at success: after an interruption while the tile is written, the first attempt fails
  because of the old tile (`80073CF6`) and the second succeeds (as in 3.5). The first registrations of Browser+, Photos+ and
  Clock+ were each interrupted once at the tile, and all came back; Clock+ was interrupted once more during the second attempt
  [measured]. One that fails does not affect the others [measured].
- [not prevented] An update fails at three starts in a row (`failed`), the user then uninstalls the old version, and later a still
  newer version comes: it will be registered again. Seen only from the code, not tried.
- When Windows does not answer for two minutes, the service stops there and continues at the next start; that does not count as a
  failure [measured], with a trial version that waits only 0.1 seconds.
- **Two errors of 1.3.0 and before** (they never got into any release of the app): (1) After a failed first registration it wrote
  `0.0.0.0` without `began`, the start after that took the app for "uninstalled by the user", and the app was gone for ever (found
  with Clock+); 1.3.1 treats a bare `0.0.0.0` as `began`. (2) After two minutes without an answer, the error code of the
  asynchronous operation is still 0 and was taken for success; the "is registered" in the log was false.
- While AppPreInstaller.exe is running, the service ends at once (0.04 seconds); as soon as AppPreInstaller.exe has ended, trigger
  1 starts the service again [measured].
- When the processes are used up (the kernel refuses, error 1450) it tries again every 10 seconds, at most 12 times. [measured]
  With the limit set to 22: refused the first time, started 11 seconds later, everything registered.
- The first registration of an app takes about 4–16 seconds; the number of processes did not go above 27.

**Getting an app back after uninstalling it by mistake**: as the system account, run
`reg delete HKU\S-1-5-21-2702878673-795188819-444038987-2781\Software\W10M\Apps /v W10M.Clock /f` (without `/v` it is all of
them), then restart Windows. Without a restart, starting just the service registers it as well, but the app list shows it only
after a restart. The app's own data was already deleted when it was uninstalled. [measured] once, Clock+: first the mark was
deleted and the service started, then a restart; only deleting the mark and then restarting was not tried separately.

### 3.2 Getting uninstalls really written to the drive (nothing to do with our apps or developer mode)

The reason is in 06-provisioning.md 6.7: the tile service keeps "delete this row" only in memory. If it is ended by force that is
lost, and an empty entry that cannot be removed stays in the app list.

The solution: 10 seconds after the last uninstall, stop `tiledatamodelsvc` once with Windows' own "stop"; it closes the database,
and Windows starts it again right away. At most three stops each time; if it has not stopped after 10 seconds it is left alone,
and it is never ended by force.
While `setup.exe update` is running, the service waits for it; while AppPreInstaller.exe is running, the service ends first. Start
restarts along with it, and the app list jumps back to the first page.

| Uninstalled [measured] | All processes killed | After the restart |
|---|---|---|
| Excel | after 20 seconds | gone |
| Money, 8 seconds later Movies & TV | after 20 seconds | both gone |
| Clock+ | after 20 seconds | gone |
| Weather, 7 seconds later View 3D; only setup.exe, developer mode off | after about 23 seconds | both gone |
| Skype, while AppPreInstaller.exe was running (run once more on a used drive, not a real first start) | about 25 seconds after it ended | gone |
| Word, with a trial version that gets no answer from WNF | after 70 seconds | gone, no loop |

[not prevented]
- The database is written about 11–12 seconds after the last uninstall (once it was 20 seconds). If it is killed before that, the
  change is still lost.
- If there are exactly 29 processes at the moment of the uninstall, the service itself may fail to start. Not seen.
- Entries that are already empty cannot be removed: no function was found that checks the tile service against the list of app
  packages; `ITileManager::DeleteTilesForApp` would fit, but is not public, so it is not used.
- What the user can do: change the size of any tile right after uninstalling, and the deletion is written to the drive with it
  (06-provisioning.md 6.7).

### 3.3 Default apps

`HKLM\SOFTWARE\Microsoft\DefaultApplications` (read by ocdefaults.dll). Only types that pointed to an app that does not open, or
that had none, are changed:

| Type | Changed to | Before |
|---|---|---|
| .jpg .jpeg .png .bmp .gif | Photos+ | `Microsoft.Windows.Photos_8wekyb3d8bbwe` |
| .txt .csv | Notes+ | none |
| http https .htm .html (only in images with Browser+) | Browser+ | `Microsoft.MicrosoftEdge_8wekyb3d8bbwe` |
| .pdf | not changed | `Microsoft.MicrosoftEdge_8wekyb3d8bbwe` |

- Changed in a running system, it takes effect only after Windows is restarted; in the image it is effective from the first start
  on. [measured]
- When the package it points to does not exist: "Search for app in the Store? [Yes][No]". When there is no default and there are
  several apps to choose from: "Choose an app to open …". [measured]

### 3.4 Interfaces that are not public

All of them only read and do not change Windows:
- `UMgrGetSessionActiveShellUserToken` of `usermgrcli.dll`: gets the token of the phone's user. A service under the `.\DefApps`
  account needs a password that only Windows' own deployment knows.
- `NtQueryWnfStateData`: asks "how many times has an uninstall been published in this session"; otherwise it is not known when the
  last one was. Without an answer the service waits 10 seconds and stops once, and starts within a minute after that do not count
  as uninstalls (the stop restarts Start, which starts the service again; otherwise there would be a loop).
- The three WNF triggers themselves.

### 3.5 Restoring lost system apps (from 1.3.0 on, nothing to do with our apps or developer mode)

**Reason**: when an app that brings a tile is being registered and Android ends all processes just after the tile was written, the
old tile stays on the drive, the next registration fails once (`80073CF6`, inside it `80070127` "Adding a tile failed"), and only
the one after that succeeds [measured]. AppPreInstaller.exe tries only once, and oobe does not start it again after that, so this
app (Settings, for example) is gone for ever.

**Solution**: the service starts `setup.exe windows` with the user's token. It asks Windows about each one
(`FindPackagesByUserSecurityIdNamePublisher`) and registers only the missing ones, at most twice.

- The list has the ten that are there after a complete installation: Settings, File Explorer, the file picker, Cortana, the lock
  screen, AppResolverUX, AccountsControl, BioEnrollment, ContentDeliveryManager, ContactSupport. Three others in `SystemApps` are
  never registered and are not in the list.
- What is already there is never registered again: that would lose the app's legacy links (06-provisioning.md 6.3). Nothing is
  registered either when Windows does not answer.
- The Store's packages (file packages) are not touched: Windows continues them itself. Six such packages were interrupted once
  each, and all came back by themselves at the next start [measured].
- The user cannot uninstall any of these ten: Windows' own `IsUninstallable` answers 0 for all of them [measured]. Four of them
  can be seen in the app list (Settings, Cortana, File Explorer, and "Get Help", which is ContactSupport), and a long press on
  each offers only "Pin to Start"; Skype, for comparison, has "Uninstall" [measured]. So "missing" always means lost, not the
  user's choice, and they can be restored on old drives, too.
- It also works with developer mode off: Settings was registered at the first attempt, in about 1.5 seconds [measured].
- It checks only until everything has been complete once. Then it writes `AppsComplete` = 1, and only then does the kernel write
  `POCKETNT.APPS` (02-kernel.md). Without `POCKETNT.APPS`, an old `AppsComplete` does not count and is cleared to 0 first. Old
  drives that already have `POCKETNT.APPS` are checked once, too.
- If one can never be registered: each start counts only once, at the third start `AppsComplete` is written all the same, and the
  log says which one it is.
- After restoring something it stops the tile service once (the way of 3.2), so that the new tile is written to the drive as well.
- Every line of the service goes into the kernel's log with `[debug] [apps]`, using the instructions that ntdll itself uses for
  printing (`x16` = 1, `brk #0xF002`, `brk #0xF000`), which our kernel always answers (trap.cpp). `OutputDebugString` and
  `DbgPrintEx` do not get there: without a kernel debugger ntdll only raises an exception that nobody handles [static] [measured].
  The result of the registration is also in `%LOCALAPPDATA%\W10MApps.txt`.

[measured] Once each, with 1.3.0 and its release candidates (the way of restoring system apps is the same in 1.3.1, except that
"no answer" no longer counts as success). oobe on the drives was not finished:

| Situation | Result |
|---|---|
| Settings already lost, `POCKETNT.APPS` there (a drive of 0.6) | Restored after about 3 seconds, `AppsComplete` = 1 |
| Just interrupted, in the real order: the installer fails first, then the service checks | Restored in about 2 seconds, and only then does the kernel write `POCKETNT.APPS` |
| Interrupted again during our own registration (1.3 seconds after the check began), then started | The installer failed once more, the service restored it again |
| Interrupted earlier (0.7 seconds) or later (when `hubtilerestorehost` started) | Nothing was missing at the next start |
| Trial version with one additional app that can never be registered | No mark at the 1st and 2nd start, mark at the 3rd, no more checks at the 4th |
| Nine system apps interrupted one after the other while their tile was written, oobe starts the installer | All came back, the app list is the same as after a complete installation |
| Interrupted when the service itself had just written the tile, no installer at the next start | The service does not come (see "A gap"); after `sc start` the first registration gave `80073CF6`, the second succeeded |
| Service started while the installer was still working | Ended after 40 milliseconds, registered nothing; came again 3 milliseconds after the installer ended |
| Complete drive that is past the first setup | One additional process for 0.24 seconds, only once; no change in the package database |
| Used drive of 0.6.1, changed to the new service | One additional process for 0.5 seconds, only once; no packages added or removed, but Windows' own deployment history had two lines fewer, the reason was not looked into |

Repeated once each with a newer kernel (with sound, permission checks and the new rule for `ChecksApps`) and 1.3.1: in the real
order, restored in about 4.5 seconds, and only then the mark; Settings that can never be registered (the trial version looks for
it in our broken folder): mark at the 3rd start. That drive still had the old folder of Settings; the same was done again with the
folder deleted, with the same result, so the new rule really does not look at the folder. [measured]

**The last round before the release of 0.7** [measured]: setup.exe 1.3.2, once each. A used drive of 0.6.1, updated by the app's
own unpacking program and started the way the app does it; the service was started by "Start is ready" every time:

| Situation | Result |
|---|---|
| Update | 53 files, 3.4 seconds; none of the user's files (public folder, documents, pictures) changed |
| No trace of ours on the drive (the same as a phone updated from 0.6.1) | System apps complete → developer mode turned on 15 milliseconds later → 7 seconds after the service started, all six were registered; packages 149 → 155 |
| Started once more | The service ended at once, no second process; in the package database only the counter that Windows itself changes at every start was different |
| Clock+ has the bare `0.0.0.0` left by 1.3.0 | Registered |
| Notes+ was uninstalled by the user | Not installed again |
| A broken app | Two attempts at each start, not touched any more after the third, nothing done at the fourth; the others not affected |

The archive of that drive had lost the mark, so file permissions were not enforced in these runs; the round of the six apps with
enforced permissions was with the same kernel and 1.3.1 (another drive), and nothing was refused.

**A wait of two minutes, seen on one drive only, reason not found** [measured]: on an incomplete copy of the used 0.6.1 drive
(without `security.bin`, and without the 12 file attributes that tar lost), Windows did not answer the registration request for
two minutes at two starts in a row, and once refused it with `80073CF6` (inside it `C0000022`).
The four copies after that all registered the four apps within 12 seconds: two complete ones (everything changed at once, or the
apps put there only after three starts), one that lacked only `security.bin`, and one made again exactly like the first (lacking
both, same order and kernel, another session beside it as well, only setup.exe was already 1.3.1). So these two things are not
enough to cause the wait, and there was no way to make it appear again. The difference in the logs: in the run that waited, the
service process being called ended by itself 0.3 seconds after it started, and was started again later; in the three runs without
the wait whose logs were kept, it was there all the time [measured]. The kernel was later corrected for "the service process being
called has ended, and the caller waits for ever" (10-wifi.md section 5), which may be the cause [inferred]; since it cannot be
reproduced, it cannot be proved with the new kernel either. When it happens, 1.3.1 does not lose apps, and the log says so clearly
(3.1).

**A gap**: if the first setup is not finished yet and an interruption comes exactly while the service is restoring, then oobe has
already recorded that the installation has ended and does not start the installer again, Start is not ready yet either, and none
of the three triggers comes. The service runs only after the user has finished the first setup and Start is ready [inferred], from
the triggers and 06-provisioning.md 6.1; the whole of oobe was not gone through.

## 4. Measurements and lessons

Memory is Pss; time is from the tap to the appearance of the process / until the page is drawn. The VM is faster than a phone.

| App | Memory | Start |
|---|---|---|
| Photos+ | list 68 MB, looking at a picture 91, enlarged 127, 104 after making it smaller again | |
| Notes+ | 62 MB | 260–590 ms / 1.2–2.2 s |
| Clock+ | 53 MB; dwm 21% while the stopwatch runs | 300–370 ms / 1.0–1.2 s |
| Browser+, local web page | 101 MB | 1.5–2.0 s from the appearance of the process until the web page is drawn; 2.6–3.0 s with the processor slowed down |
| Browser+, https://example.com | 99–105 MB | 1.6–1.8 s; 2.5–3.0 s with the processor slowed down |

The numbers for Browser+: 5 times each, Windows never ended it, and it used 0.3–0.6 seconds of processor time until the web page
was drawn. The target of "slowed down" was one third, not checked separately; the Mac's load was 10–14 at the same time (other
work).
The scroll bar fades out only after about 4 seconds; to compare pictures, use the ones from before it fades out.

- Without a first screen within about 10 seconds, Windows ends the app.
- An app can be ended directly at any time, so state is saved after every tap.
- After the file picker has been opened, the waiting app is suspended, and with many processes it may be ended; the kernel now
  puts it last in line (02-kernel.md section 5).
- Specify Microsoft YaHei UI for large amounts of Chinese: 124,000 characters 0.75 seconds, 8–11 seconds without it. Without word
  wrap, 20,000 lines take more than 30 seconds, so above 4000 lines the text is always wrapped.
- Long press: up to 0.6, XAML's `Holding` does not arrive here, so our apps use a timer that starts when the finger goes down.
  From the kernel of 0.7 on it does arrive (seen with a test program; not tried in our apps, and they were not changed). Content
  inside a `Button` does not get the press; use an ordinary panel.
- The time zone rules come from tzdata 2026f, not from the 2018 ones in the image; 1945 moments were checked, up to the year 2036.
  The rule of Havana cannot be expressed, so it is not there.
- `launch.exe` cannot open an app by its app ID; with a protocol address it can.
- In the kernel, `GetTickCount64` counts from the start of Android, not from the start of Windows. To find out whether Windows has
  been restarted, use a volatile key in the registry.

## 5. The timer of Clock+

The timer uses the system's scheduled notifications. [measured]

| Situation | Result |
|---|---|
| App in the foreground, in the background, already ended | The banner appears within about 3 seconds after the time is up |
| "Snooze" tapped | Comes again after 9 minutes, also after a restart of Windows |
| Windows was restarted before the time was up | On time |
| Windows was not running when the time was up | Lost (twice) |
| Another Android app in the foreground, or the phone asleep | Not tried |

There is no sound, and the page says "without sound". To be changed once the kernel has sound.
[idea] Windows may not be running when the time is up, so a reliable alarm has to be sounded by Android: the app tells the kernel
the time, the Android app registers it as an exact alarm of `AlarmManager` and posts an Android notification when it is due, and a
tap on that starts Windows. Not done.

## 6. Browser+ (`apps/browser`)

### 6.1 What it is

XAML's `WebView`, an address bar, one web page at a time. The engine is EdgeHTML 15.15254 from 2017, in the app's own process and
without security updates; the start page says so clearly and asks the user not to use it for banking and the like.

- Opens only http and https; no script interface; all permissions that web pages ask for are refused; new windows open in the same
  place; files are not downloaded, a message is shown.
- With an invalid certificate the web page is not opened, and there is no "continue anyway". http pages are marked "Not secure".
- An address without http is tried with https first; only if it does not open is there a button "Try without encryption (http)".
- For `tel:`, `mailto:` and `sms:` the user is asked first; addresses of other apps are never opened.
- Only favourites, history (at most 200 entries, without user names and passwords in addresses) and settings are saved. By default
  cookies and web page data are cleared at every start; this can be turned off.
- Scripts that run for more than 30 seconds are stopped.

### 6.2 [measured]

- Clearing: in this version `WebView.ClearTemporaryWebDataAsync` clears cookies, too (Microsoft's documentation does not say so),
  including those of other sites embedded in the page. With the switch off, cookies and localStorage are still there after the app
  was ended by force; "Clear now" works.
- A password typed into a form on a web page and sent cannot be found in the user's whole folder or in the registry files (UTF-8,
  UTF-16); the same search does find the control word.
- Opening .htm from File Explorer: shows the file name, no mark, and the star is not available. Landscape (looking at the layout
  with a package of its own) and Chinese were both looked at; with Chinese as the first language, Baidu is the default.
- Pop-ups: `alert` is not shown, `confirm` always returns false.
- Search: Baidu and DuckDuckGo work. Wikipedia, BBC and MDN are readable, with some things wrong. bing.com fails with status 0.
- Wcmsvc has to start automatically: disabled or on demand, none of four web pages opened; with automatic start all did.
- At the first https, Windows gets root certificates from ctldl.windowsupdate.com (149 of the 151 are not in the image).
- There is one more process, smartscreen.exe. With the limit at 28 and no test programs, Browser+, SmartScreen, Calculator+ and
  Clock+ together make 27; nothing was refused and nothing was ended.

| Web page | Pss | Private |
|---|---|---|
| Local web page | 92 MB | 32 MB |
| Hacker News | 122 | 49 |
| Wikipedia article | 188 | 107 |
| Baidu | 211 | 126 |
| BBC | 159 | 63 |

### 6.3 Web pages that make the engine stop

The engine ends itself with 0xC0000602 and the app ends with it; the app cannot prevent that. Two styles are known:
1. The value of `clip-path` is `initial`, `unset` or any `var(…)` (GitHub's style sheet). `none`, `inherit` and `inset(…)` are no
   problem.
2. In the value of a custom property there is a space after the parenthesis: `--a:var( --b )` (www.microsoft.com stops at the same
   place; the rule was not found in the files that were fetched, [inferred] it is generated by a script).

5164 names in the engine were tried with `initial`, and only `clip-path` stops it. [inferred] It is an error of the engine itself;
Microsoft's files are not changed, so it stays like this.
The address is noted down before a web page is opened. At the next start, if the engine stopped, the reason is explained and the
page is not opened again automatically; if all of Windows was ended, it only says "This page was open last".

### 6.4 SmartScreen

- When a web page on the public network is opened, Windows starts smartscreen.exe, which connects to Microsoft's servers; it does
  not start for pages on this device. [measured] What is sent is the address of the web page; that is Microsoft's own statement,
  we have not looked at the contents of the connection.
- WebView really does follow `EnableWebContentEvaluation` in `HKCU\Software\Microsoft\Windows\CurrentVersion\AppHost` (if it is
  not there, the one in HKLM is used, which is 1 in the image): set to 0, neither of two web pages started it, and there was no
  connection of it either; after deleting the value it was there again. [measured]
- **The phone has no switch for this**: "Settings > Privacy" has no "General" page; `ms-settings:privacy-general` only opens the
  home page of Settings; apart from the web engine, smartscreen.exe and AppXDeploymentServer.dll, no program in the image mentions
  this value. [measured] [static]
  The settings page of 1.0.7 said "switch it in Privacy > General", which was wrong. It now says: Windows sends the addresses of
  web pages to Microsoft, and the phone has no switch to turn that off.
- We do not change it: it warns about dangerous websites, and this engine has no security updates anyway.

### 6.5 Later: "Open in Android's browser"

Many of today's websites do not open in an engine from 2017, while an Android phone always has a modern browser. A place for it is
already reserved in the menu (the hidden button `android`); it is not implemented.

- **Only when the user taps it**: it never switches over by itself, and scripts of web pages cannot trigger it. It appears in the
  menu and on the page shown after the engine has stopped.
- **Only http and https**: the app checks once, and the Android side checks once more. Everything else (`intent:`, `file:`,
  `content:`, `javascript:`) is never accepted.
- **Path**: app → a device of the kernel (like `\\.\PntCamera`, accepts only one address, limited in length) → the existing socket
  → the Android app → `Intent.ACTION_VIEW`, category `BROWSABLE`, no package specified, so that the user's default browser opens
  it.
- **The Android side confirms first**: it shows the complete host name, "Open in Android's browser?". Reason: other Windows
  programs can open this device as well, and must not be able to take the user to some address unnoticed. It asks every time and
  offers no "don't ask again".
- **What is not taken along**: cookies, form contents and history do not go over; the user name and password in an address are
  removed first.
- **Coming back**: Android's Back key returns to the Android app. Windows may have been suspended or ended by then; Browser+
  handles that as in 6.3.
- To be changed: a device in the kernel, a dialog in the Android app, a button in the Windows app.

### 6.6 Conclusion

Browser+ is in the image from 0.7 on, and is the default app for http, https, .htm and .html. The condition was that it works with
the limit of 28 and with file permissions enforced; both were tried (section 7).

What users will meet: when the kernel has ended the browser in the background, opening it next counts as a new start, the cookies
are cleared, and with them the logins. The switch in its settings can turn this off.

## 7. The six apps with file permissions enforced

Without `POCKETNT_FILES`: changes by apps to C:\Windows and C:\Programs are really refused, elsewhere there is only a log line
(02-kernel.md section 24).

**The drive used**: a brand-new drive stops at the first page of the first setup, where no app can be opened (not even
`ms-settings:`), and only the user may press the buttons on those pages. So a copy of an old debugging drive was used, with the
permissions of a new drive put on these two folders and the mark written: 0 old descriptors left.
It is not the same as a drive on which the user went through the first setup. When `PrivacySettingsPageAccepted` was removed from
the debugging drive, Windows did not go to Start but showed "Choose settings", so the copy keeps it (only for testing).

| [measured] | Result |
|---|---|
| Calculating, adding a city, saving a text through the file picker, looking at a picture | All normal; after Windows was ended by force and started again, the data was all there |
| The timer of Clock+, another app in the foreground | The banner appeared on time |
| Browser+: cookies, favourites, a zip, https web pages, history | Normal; after a restart the cookies were gone, favourites and history were still there |
| Camera+ | Opens. The command-line session has no camera, so **no photo has ever been taken with permissions enforced** |
| What was really refused in the log (the list is complete) | Nothing |
| For comparison: roles.exe in an app container changes C:\Programs\W10M | All 12 kinds refused, error 5 |
| Registering the six apps by command on a new drive | 4 seconds, all succeeded |
| Limit 28, no test programs, the six apps opened one after the other | All opened; the kernel ended the one suspended for longest three times, nothing was refused; Browser+ returned to the web page it had been on |

Without the variable, the phone user's own ordinary programs (not in an app container) can still change C:\Programs\W10M, with
only a log line [measured]. With `POCKETNT_FILES=on` that is refused, too (3.1).

## 8. Apps of Windows Phone 7 and 8 (.xap)

State (2026-12-31): WinDroid installs them from its page for apps, like an .appx. The code is in `Xap.kt` (the package), `Manifests.kt`,
`kernel/driver/phone8` (a library for the app's folder), `apps/setup` (the capabilities) and the kernel.

### 8.1 Why installing them failed

A game of 2015 showed it, one with a program of its own. Each point only came to light when the one before it was solved. [measured]

| What happened | Why | Now |
|---|---|---|
| "Unexpected token (position:TEXT @1:2 …)" on the page | The manifest begins with a byte order mark, as Visual Studio writes them. Android's parser takes one in bytes, not in a text | `Manifests.kt` finds out the encoding, for .appx and bundles as well |
| Windows' installer refuses the file, `80073CFF` and `8103011A` | It asks for the Store's licence. WinDroid leaves that alone | The app is unpacked and registered as a folder in developer mode, like our own apps (section 2) |
| The app may use nothing that it declares | The package has no place for `ID_CAP_…` | setup.exe adds them to `RequiredCapabilities` of the package's chamber; the kernel grants those that Windows has for any app, and no others |
| The game ends at its start: it does not know its product id | `GetTaskHostInfo` knows the answer only for apps that the execution manager has started | our `AgHostSvcs.dll` in the app's folder says it |
| It ends again: no id of the phone | bnservice.dll makes that id of the firmware's variable `DeviceID`, which did not exist | see 8.4 |
| Touches are up to 6% beside the finger | Windows makes the window smaller by its bar after the game has asked for the size | the library asks for the whole screen, which such games had on Windows Phone 8 |

### 8.2 What becomes of the file

The folder gets an `AppxManifest.xml` with what `WMAppManifest.xml` says. The name of the package is the product id, as Windows itself names them.

| Kind | Program | `WMAppManifest.xml` | `AgHostSvcs.dll` of ours |
|---|---|---|---|
| program of its own ("Modern Native") | the app's | deleted; with it Windows takes the app for a Silverlight one | yes |
| Silverlight | Windows' `AGHost.exe` | stays, with the version 8.1: the host takes no other in a package | no |
| XNA | Windows' `AGHost.exe` | as Silverlight | yes |

Since all of them say 8.1, Windows does not do for an app of 7.x what it otherwise does for the sake of old habits. No case is known where that
matters, except for the one in 8.3.

### 8.3 Games made with XNA

- The host runs a game as one only if `GetTaskInstanceInformation` says that the task is of kind 3. For a package it never does, so our library
  says it, in `AGHost.exe` only.
- **Picture and touch were 267 pixels apart.** With a bar on the screen, `PlatformInterop.dll` has Windows put the picture at the top. The
  place of a touch is moved to fit only for apps older than 8.0, and ours say 8.1. To say 7.1 instead is no way out: the game then hangs before its first line.
  So our library lets `PlatformInterop.dll` find no bar (the value `IsUserManaged`, in this process only). Then both are in the middle. [measured]

### 8.4 The id of the phone

`DeviceID` is 32 random bytes, made once for each installation and kept beside the drive. It is not Android's id, and nothing of the phone is in it. Only the
host of bnservice.dll gets it. Anyone else is told that there is no such variable, as before, content protection in mf.dll among them.

### 8.5 What is refused, and limits

- **A file straight from the Store** is encrypted (`WMAppPRHeader.xml`). The page says so; WinDroid does nothing about it.
- **Trial or bought**: a game that asks the Store gets no licence here and runs as a trial, with what its maker left open in that.
- x86 files for the emulator, files without their program, and damaged ones are refused with the reason.
- **20 packages** is the limit for everything from outside the Store (12, section 2). About eight are free, fewer with Android's apps in the list. The page says what to do at `80073D11`.
- The title may stand in a library (`@AppResLib.dll,-100`). It is read once, in the first language that the library has.
- **Uninstalling does not free all the space**: Windows leaves the folder of an app that was registered as one in `W10MSideload\Apps`, for an .appx and for a
  .xap with a program of its own. Those of Silverlight and XNA apps it deletes. Installing the app again uses the same folder. [measured]

### 8.6 [measured]

All in the Android 16 virtual machine. **Nothing of this has been tried on a real phone.** The Silverlight and XNA apps are small ones of our own, no apps of others.

| | Result |
|---|---|
| The game: installed, installed again, uninstalled in Windows, installed afresh | `hr=0` each time, and it starts |
| Played: menus, the first level, the slingshot; to Android's home and back | Works, in the whole screen, touches are exact |
| Silverlight 7.1 and 8.0 | Start and draw; the button of the 8.0 one counts taps |
| XNA 7.1, upright and across | Picture in the middle; a tap at (300, 600) arrives at (298, 601) and (301, 601) |
| XNA 8.0 | Installs, starts and draws; touches measured only with the library before the last |
| .appx with a byte order mark, in UTF-16, with a blank in a file's name; a bundle; a signed one; a .zip with its frameworks | Installed |
| Sound of XNA games, sensors, background agents, toasts | **Not tried** |
