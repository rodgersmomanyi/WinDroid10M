# 12 Android's apps in Windows

State (2026-12-30): the phone's Android apps can be in Windows' list of apps and on Start, and WinDroid can be the phone's home screen. Both are
off until the user switches them on (Settings > Android apps).

Marks: [measured] has run in the VM; [static] comes from reading code or files; [inferred] there is no direct evidence.
**Scope**: Android 16 virtual machine with 105 apps that a launcher shows, 100 of them open-source apps from F-Droid; for larger numbers a test app with up
to 900 entries. A first test version ran on one user's phone; what went wrong there has been repeated and repaired in the virtual machine only.

## 1. What happens

| Step | Who | Section |
|---|---|---|
| The names and icons of the chosen apps become packages in `C:\Data\Programs\W10MAndroid` | `AndroidApps.kt`, `AppPackages.kt`, `Sign.kt` | 2, 5 |
| Windows registers those folders where they are | setup.exe, `mode=android` | 2 |
| Start and the list show them like any app; a tap asks Windows to start the entry's program | Windows, unchanged | |
| The kernel makes no process of that program. It tells the app which entry it was | `kernel/src/nt/android.cpp` | 3 |
| Android opens the app, in full, over Windows | `AndroidApps.open` | 4 |

The Android app runs in Android, as if its launcher had opened it. No window of it is in Windows, and Windows' task switcher does not know it;
Android's does.

## 2. The packages

**Registered as folders.** A folder with an `AppxManifest.xml` is registered as it is (`RegisterPackageAsync(DevelopmentMode)`): nothing is
packed, signed or unpacked. That needs developer mode, like our own apps (11, section 2).

**Many apps in one package.** A manifest may have many `<Application>`. Each is an app of its own in the list, with its own name, icon and
colour, and can be pinned.

| | Windows needs [measured] |
|---|---|
| a package with 1 entry | 0.7 s |
| a package with 100 entries | 6.2 s |
| a package with 101 entries | refused, `80080204` (the manifest is not valid) |
| more than 20 packages of developers in all | refused, `80073d11` |

The last line decides it: one package for each app would not only be slow, it would end after some ten apps. That limit is a value of Windows'
licence policy, which we leave alone. Among the 20 are four of Microsoft's, which this image has with a developer's signature: Edge, Finance, News and
Weather [measured: Windows' list of packages, origin 5; ours have origin 4]. Seven are our own apps (11). With all 20 taken Windows
does not take a newer version of one either, so 19 can be used.

**What Windows does not replace.** A *new* package may have 100 entries. A newer version of a package it *has* fails if there is too much in it: `80073cf6`,
"Adding a tile failed with unexpected error" (`80070057`). [measured, entries with names of 12 letters, without wide pictures]

| Newer version of a package | Taken | Refused |
|---|---|---|
| only names changed | 32 entries | 33 |
| the pictures of all changed | 22 | 23 |
| 30 entries, the pictures of so many changed | 4 | 6 |
| 100 entries, 2 changed | | refused |

All of it fits one rule: 1980 bytes for each entry, 880 more if its pictures are others, 4 for each letter of its name and 2 for each of the first 40, and
about 65,500 in all. With wide pictures (section 5) each letter costs 8. [measured, all pictures changed: names of 12 letters 21 entries taken, 22
refused; 40 letters 20 and 21; 70 letters 18 and 19; 100 letters 17 and 18. The two with 70 letters and the one with 21 entries were calculated first and measured then.] The tile service writes a package's change to its database (ESE, set to use little memory) in one transaction, whose undo
information probably has that much room [inferred]. The database engine takes no other setting from the registry unless its program asks for it [static].

**A refused version is not without harm**: Start goes on showing the package's apps, but after the next start of Windows they are gone [measured]. So setup.exe
never leaves it at that: it tries again after a second, for the tile service can also have been ended by Android on the way, which gives the same
error; then it removes the package and registers it anew. That always works, but the tiles that were pinned from it leave Start.

The same result also comes when Windows is just being turned off, with `8007045b` in its text (ERROR_SHUTDOWN_IN_PROGRESS). Up to 0.8.1-beta3 setup.exe then
removed packages that nothing was wrong with [seen in the log]. Now it stops there, and the app goes on with it after the next start.

**So a package is light, if possible.** Its apps are about 21, so that any change can be made in its place, and there are at most 8 packages, with which 19 of the 20
places are taken; packages of the user's own make them fewer (below). That is enough for about 165 apps. Beyond that as few packages as possible become heavy, with up to 100 apps; a change in one of those
means removing it and registering it anew, some seconds more, and its tiles have to be pinned again. An app stays in its package,
because a pinned tile belongs to the package; a new one goes to the smallest.

**When Windows has no room.** At the limit Windows does not take a newer version of a package it has either [measured]. Then the smallest of our packages
is removed and the others take its apps; if there is only one, it is removed and registered again. What still does not fit is left out, and
the settings say how many there are and what to do. [measured: with one free place 100 of 105 apps were listed; after a package of the user's
was gone, "Try again" brought the other 5 in 1.0 s.]

**Developer mode is the user's.** setup.exe switches it on for these apps only as it does for our own: once, and never against a "no". The job of
the installer (11) switches it on each time, because the user has asked for that very package; a list that keeps itself up to date must not do so. While
it is off, what is listed stays and opens, nothing new comes, and the settings say why (`80073cff`) [measured].

**Versions.** Each change has a higher version (`1.0.<n>.0`). `list.json` beside the folders says what is in which version; without it everything is made
anew [measured]. Of a replaced version Windows leaves an empty folder in `AppRepository\Packages`; the app takes it away.

**When it is done again.** Android says when an app is installed, updated or removed (3 s later, for they come in groups); also at each start of
Windows, after a change in the settings or of the language. If nothing looks different, Windows is not asked at all. If the user uninstalls one in
Windows, its whole package goes, about 21 apps, as Windows can only uninstall packages; it comes back a few seconds later, with a hint where single apps can be hidden.
Tiles that were pinned from it do not [measured]. The test version 0.8.1-beta2 had marked the packages so that Windows offers no "Uninstall". That was taken back, and setup.exe removes the mark.

**The job.** `Queue\*.job` with `mode=android`, `loose=<folder>|<folder>`, `pkg_name=<package to remove>|...`,
`product_id=<theirs>|...`, `anew=1`. The answer in `Status` has
`message=<folder>:<HRESULT>|...`. After a removal, or with `anew`, Start is started again: it keeps some of the old pictures when many change at once
[measured with a change of all colours].

**The installer has to end with the tile service.** After a removal the tile service is stopped, so that the removal reaches the disk. Windows' installer (`AppXSvc`)
goes on using the instance it knew, and Start never hears of what it registers from then on: apps that were all taken away and chosen again did not
come back until Windows was started again [measured, 4 of 4]. So setup.exe stops the installer as well, and also before a job if the tile service is younger than
the installer. A lock keeps it from doing so while another job registers something.

**The chosen ones.** All apps at first. An app that is installed later is added (this can be switched off). Whoever has been left out stays
out, also when it is installed again.

## 3. No process: the kernel answers

A tap leads to `NtCreateUserProcess` for the entry's program, with `-ServerName:<Id>.AppX<hash>.mca`. `start_android_app()` looks at the path
first: `\??\C:\Data\Programs\W10MAndroid\...\android.exe`. For every other program it is one comparison, and nothing changes.

- It sends `A <Id>` to the app and returns `STATUS_CANCELLED`. No process, no memory, no DLL, no splash screen of Windows.
- `android.exe` is a line of text. Windows only asks that the file is there [measured].
- The Id is "A" and 12 hexadecimal digits of the SHA-256 of the Android app's name, so it is the same for ever, and pinned tiles stay valid. The
  kernel takes letters and digits only, and the app opens nothing but what it finds under an Id in its own list. A Windows program that starts such an entry
  can therefore open a listed app, as a tap can, and nothing else.
- **Why an error is the right answer**: a success would have to come with a process that somebody waits for. The shell shows no message for the error,
  does not try again, and turns back to where the tap was [measured]. A placeholder that runs and ends at once looks the same, but takes longer and
  costs a process.

30 launches in a row: 30 opened, and as many Windows processes after as before [measured]. The test is `android` in `kernel/tests`.

## 4. Opening, and the way back

- `FLAG_ACTIVITY_NO_ANIMATION`: otherwise Android pushes the app in from the side while Windows' list turns away and back behind it. An animation of
  our own is ignored for a new task [measured].
- `SPLASH_SCREEN_STYLE_SOLID_COLOR` (Android 13 and later): the app's colour, without its icon, until it has drawn. Android 12 shows the icon.
- [measured, single frames of recordings]: about 0.1 s after the tap the app's page is there; its content after about 0.45 s when it was not running, and
  0.28 s when it was. These depend on the app and the device.
- "Zero flashes" is not reached in full: an app that is not running has a page of one colour for as long as it needs to draw.
- Back leads to Windows' list as it was left.
- **While WinDroid is pinned** (Android's screen pinning), Android opens nothing outside of WinDroid's own task, and says nothing to the program that tried. So
  the app is opened as a part of that task: WinDroid stays pinned, Back leads to Windows. [measured: 51 apps opened one after the other while
  it was pinned, 41 of them in this way.] An app whose manifest asks for a task of its own
  (`singleTask`, `singleInstance`, documents) cannot be; for it WinDroid is unpinned and asks to be pinned again when the user comes back. Android puts its question
  each time, a "no" ends it, and on a phone with a screen lock unpinning locks the phone [measured]: the app is there after the unlocking. The same is done if
  WinDroid is in front again within 1.5 s, as an app's first page can also be one that only opens another in a task of its own [measured, with a web app].

**The home screen.** `.HomeScreen` is a second entrance to the same activity with Android's category HOME. It is switched off in the manifest, and so
WinDroid is not among the launchers, until the user switches it on and answers Android's own question. A "no" there switches it off again.

- Android's Home button comes as a new intent and becomes the Windows key: Start [measured].
- After a restart of the VM Windows began by itself, and Start was there about 3 s after Android was ready [measured]. A phone will take longer.
- **A phone must not be without a way to its apps.** Whenever Windows is off, starting or broken, the page has a link to a plain list of all Android
  apps (`AppsActivity`), which needs nothing of Windows.
- Android asks which home screen to use after it has been switched off here, if there is more than one other [measured].

## 5. The icons

An icon in Windows 10 Mobile is a white sign on a plate in the user's accent colour. Android's are coloured, with a plate of their own shape. `Sign.kt`
makes one of the other, on the phone, without a list of known apps:

1. The app has a layer for icons of one colour (Android 13): that is the sign.
2. An adaptive icon: the front layer is the sign. If it is empty or fills everything, both layers together are taken as a picture.
3. An old icon: the colour that is the same or changes evenly along the shape's edge is the plate; what differs from it is the sign.
4. No sign can be found (photographs, drawings): the picture itself, up to the edges, as games have it in Windows. Its cut corners get the colour of its rim.

Three pictures for each: 176 pixels for the list and small tiles, 300 for the medium tile, and 620x300 for the wide one. They are PNG files with grey and
opacity only. The signs take up 66 % and 42 % of the height, as Windows' own do. **Windows offers the wide size only to an app whose manifest names a
picture for it** (`Wide310x150Logo`): without it the arrow on a tile goes from medium to small and back [seen, up to 0.8.1-beta3, for these apps and for our own].
An app of somebody else's without that picture cannot be made wide. Instead of the accent each app has the colour of its own icon, darkened until white can be read on it, unless the user
switches that off.

Looked at one by one: 105 apps. Most look as if they were made for Windows. Weak ones: a sign that consists of a full disc only, and a compass of which the ring is
left. Much of a coloured icon's detail is lost; the style wants it so.

## 6. Measured

| | |
|---|---|
| 105 apps for the first time, into 5 packages | pictures 0.8 s, Windows 11 to 12.5 s |
| 225 apps for the first time, into 10 packages, one of them heavy (0.8.1-beta3) | pictures 2 s, Windows 25 s |
| from there to 0.8.1-beta4: wide pictures, 8 packages, App Settings | pictures 1.8 s, Windows 29 s |
| 1000 apps, 10 packages with 100 each, in the place of 10 others | pictures 4 s, Windows 236 s |
| another colour for all of 225 apps | Windows 26 s |
| one app installed or removed in Android | Windows 1.0 to 2.4 s, after the 3 s of waiting |
| nothing has changed | no job |
| storage for 145 apps, pictures and manifests | about 3.7 MB, 26 KB for each (21 KB before the wide pictures) |
| switched off | all packages, tiles and the folder are gone after 5 s |

What saves storage: a line of text instead of a program, grey pictures, no copy of an unchanged picture, no left-over versions.

## 7. Limits, and what is open

- What sections 2 and 4 say about large numbers and about pinning has not been tried on a real phone. There, times, memory pressure on Windows in the background,
  and launchers that insist on being the home screen are open.
- "Recently added" in Windows' list shows all apps of a package after a change of one, because the package is new to Windows.
- Only apps of the phone's main user; none of a work profile.
- Notifications, badges and live tiles of Android apps are not in Windows.
- Android's gestures and its task switcher are as before. With gestures and another home screen than the maker's own some phones lose the animation
  between apps [inferred].

## 8. App Settings

An entry in Windows that opens WinDroid's own settings: `W10M.Settings` in [`apps/settings`](../../apps/settings), a package like our other apps (11, section 2),
but without a program. `settings.exe` is a line of text, and the kernel answers its start as in section 3, with the Id `settings`.

**It cannot be uninstalled.** Windows' own way for that: the list of apps keeps a mark for each product, which `MakeAppsUninstallableTask` in `RDXService.dll`
sets. setup.exe takes it away from this one product, and registers the package once more so that the list shows it. The menu then has only
"Pin to Start" [measured]. Before WinDroid itself removes the package it puts the mark back.

**It is pinned once.** The interfaces of the phone's tile service have no name in any file of the image. Their places are read from `oobeeng.dll`, which pins
Windows' first tiles, and from `RDXService.dll` [static], and were tried [measured]:

| | |
|---|---|
| class | `{b9e511fc-e364-497a-a121-b7b3612cedce}` |
| to read, `{698d57c2-...}` | slot 4 all tiles, 9 one app, 10 one tile |
| to write, `{d622eede-...}` | slot 4 takes a changed tile; `80070129` if somebody was faster: read it and try again |
| a tile's place, 32 bits | 0-10 row, 11-18 folder (0 is Start itself), 19-22 column, 23-26 height, 27-29 width, both upper bits set |

The interfaces answer only the phone's user, in a process that the service has started; others get `80070005`.
The tile goes to the first gap that is large enough, otherwise below the last one, so no tile of the user's is moved. A value in the user's registry
(`Software\W10M`, `SettingsPinned`) says that it has been done: whoever unpins it is not asked again. After five starts without success it is left at that.

**When all 20 places are taken**, as with ten packages of 0.8.1-beta3, Windows refuses App Settings at first. The Android apps then go into 8 packages, and
setup.exe tries once more after that, in the same session [measured with 225 apps].
