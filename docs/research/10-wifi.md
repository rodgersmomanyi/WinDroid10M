# 10 Wi-Fi: letting Windows show and use Android's network

**English** · [简体中文](10-wifi.zh-CN.md)

State (2026-12-29):

| Step | Content | State |
|---|---|---|
| 1 | An "Ethernet" adapter that is always there, Wcmsvc started automatically: apps know that there is a connection | Merged |
| 2 | Android's judgement decides whether "the Internet can be reached" (section 7) | Merged: kernel, app, the two settings of the image |
| 3 | A Wi-Fi adapter: Windows' own Wi-Fi page, tile and status bar icon show Android's current Wi-Fi | Merged together with step 4. The image still has WlanSvc disabled; the app brings `pntwifi.dll` and the kernel switches the services on (section 2) |
| 4 | Choosing another network, on/off, disconnecting, forgetting in Windows' page: opens Android's Wi-Fi panel (section 9) | Merged: kernel, app, `pntwifi.dll`. The image's part, `profiles/wifi.toml`, is not needed for it, and nothing refers to it yet |
| 5 | Service processes are restarted quickly after ending unexpectedly (section 10) | Merged for WlanSvc and `pntwifi` only (kernel). The other services: built and tried, not merged into the image yet |

Marks: [measured] was run in the VM; [static] comes from disassembly or symbols; [inferred] has no direct evidence.
**Scope**: an Android 16 virtual machine without real Wi-Fi; the network is given by the lines written during a test (section 3).
**The app's two classes (`Internet.kt`, `Wifi.kt`) were put into a test package and run in an Android 12 VM. With real Wi-Fi
nothing of this has been tried, nor on a real phone.**

## 1. The cause

"Cannot connect to Wi-Fi" on a real phone is really two things:

1. **The Internet can be reached, but Windows does not know it.** Sockets have always worked, but apps ask
   `Windows.Networking.Connectivity`, whose list of connections comes from Wcmsvc; the image disables this service. So
   `GetInternetConnectionProfile` returns nothing, and apps (Get Help, for example) say "Connect to the internet". [measured]
   Wcmsvc could not have started anyway: the kernel had no WMI events of NDIS, and it ended with code 4200. With those added, it
   has to be set to start automatically, because nobody starts it on demand, while 64-bit WinHTTP and WebView both need it to be
   running. [measured]
2. **There is no wireless adapter.** WlanSvc and nativewifip are both disabled, and the Wi-Fi page is empty. [measured]

## 2. The approach

An Android app without root cannot join a network by itself, and it does not need to: the phone is already in the network. So
Windows' WLAN service, pages and tiles are all used as they are, and only an adapter is attached **below** them:

```
Settings page, tile, status bar
  Wcmsvc (which connection to use, is the Internet reachable) ← WlanSvc (wlansvc / wlanmsm / wlansec) ← pntwifi.dll (ours, asks it to join)
        ↓ \\.\NDIS, \Device\{GUID}            ↓ \\.\NativeWiFiP\{GUID}
  kernel src/nt/ndis.cpp                    kernel src/nt/wifi.cpp          ← the app's "W …" lines (Wifi.kt)
```

| Part | What it does |
|---|---|
| `src/nt/ndis.cpp` | Lists the adapters, medium type, connection state. Takes the place of ndis.sys |
| `src/nt/wifi.cpp` | The interface of nwifi.sys to WlanSvc: capabilities, scan results, joining, disconnecting, on/off, signal. Takes the place of the driver |
| `src/nt/nsi.cpp`, `pnp.cpp`, `wmi.cpp` | Two adapters: Ethernet and Wi-Fi. Only one is connected at a time: Wi-Fi when Android is on Wi-Fi and WlanSvc has joined, Ethernet at all other times |
| `driver/wifi/` (`pntwifi.dll`, 9 KB) | A service, see section 4 |
| `Wifi.kt` | Reads Android's Wi-Fi and writes it as one line for the kernel |

None of Microsoft's files was changed.

**The services on a drive that is there already**: the image has `WlanSvc` disabled and does not know `pntwifi`. The app copies
`pntwifi.dll` onto the drive before Windows starts (`app/overlay`), and where that file is, the kernel adds the services
(`wifi_services` in `src/registry.cpp`), with the values that `profiles/wifi.toml` gives an image. They are defaults: what somebody
changes in Windows comes after them, nothing is written to the drive, and without the file all is as before. An image that knows
`pntwifi` itself is left alone. The start then has 28 processes at the most, as many as without Wi-Fi. [measured]

**A drive without these services** has no Wi-Fi adapter, and everything goes through the
"Ethernet" one as before. The first program of the session looks whether `WlanSvc` and `pntwifi` are there and not disabled, and
decides for the whole session (`wifi_init`). Otherwise, with a new kernel on an old drive, the Wi-Fi adapter would be connected
but without a WlanSvc to speak for it, and Wcmsvc would tell apps "no connection": the test `nlm` failed this way all five times,
and passes since the correction. [measured]

Only services and administrators can open the driver's file `\\.\NativeWiFiP`. Otherwise any app could read the network name or
disconnect the adapter.

## 3. The lines between the app and the kernel

| Line | Direction | Meaning |
|---|---|---|
| `W <on 0/1> {<in use 0/1> <security 0 none/1 password/2 account> <dBm> <MHz> <name, hexadecimal>}…` | App → kernel | The networks nearby, the one in use first |
| `s W look` | Kernel → app | Someone is looking at the Wi-Fi list, it may scan now |
| `s W panel` | Kernel → app | The user has chosen another network in Windows, moved the switch, disconnected or forgotten a network: open Android's Wi-Fi panel (section 9) |
| `W back` | App → kernel | The user has come back from the panel; or the panel was not opened (the app is not in front, Windows is shutting down) |

The `s` stands before everything that a program's process, and not the session's host, says to the app. Until 2026-12-29 the app
waited for a line without it, so it never heard `W look`, and never asked for the names of networks. [static; found by Nguyễn Văn
Khánh]

Privacy:

- Names are not written to the kernel log, nor to logcat. 16 kernel logs were searched (as text, UTF-16, hexadecimal), and the
  name of the test network was not in them. [measured]
- **The address of the access point (BSSID) is not given to Windows**, because it can tell where the phone is. The kernel computes
  a local address from the name (`02:…`).
- When the app does not know the frequency it writes -1 (which can happen without the permission), and the kernel then uses 2437
  MHz.
- Passwords do not pass through here: the profile given to Windows contains placeholder text (`known to Android`).
- With only step 3 merged and without section 9, Windows asks for a password, and that password is of no use. After an invented
  password was typed in as a trial, it was not found in the logs, nor in the 81 files changed on the drive, and neither was a
  profile for that network. [measured]

**Location permission**: Android gives network names only to apps with the "precise location" permission; having
`NEARBY_WIFI_DEVICES` does not change that [Android documentation]. The app asks for it only when the user opens Windows' Wi-Fi
page, and first explains what it is for. Without the permission the network is called "Wi-Fi" in Windows, and it is still shown as
connected and the Internet can be reached. [measured: with lines without a name] "Without the permission Android still gives the
type of encryption and the signal strength" is [inferred].

How we know that someone is looking: WlanSvc by itself scans only at startup (2–3 times), when Action Center is opened (1 time)
and when the Wi-Fi page is opened (2 times). [measured] `W look` is sent only for a scan that takes place while
`SystemSettings.Phone.exe` is running and not frozen.

## 4. pntwifi: why a service of our own is needed

Windows joins by itself only networks it has the password for; but the password is with Android, and the user should not have to
type it again. So someone has to tap "Connect" in the user's place.

- It needs only the two privileges `SeChangeNotifyPrivilege` and `SeImpersonatePrivilege` (`RequiredPrivileges`). [measured: it
  was put into a process of its own, the other privileges were turned off, and then Android's network was changed] Normally it is
  in netsvcs, where the process has the privileges of all its services, so at present this setting does not restrict anything.

- It runs in WlanSvc's process, netsvcs, under the LocalSystem account, **without adding a process**. [measured]
- It waits on `\\.\NativeWiFiP\ANDROID` (the read returns only when Android has changed networks), and then asks WlanSvc to save a
  profile and connect.
- **Every network nearby has a profile**, with placeholder text as its password, and does not connect automatically. So Windows
  treats them as known networks, and does not ask for a password when the user taps "Connect" [measured]; Android asks for the
  real one. For networks that are not nearby the profile is deleted. Profiles that pntwifi did not write itself (the user typed a
  password in Windows, or chose "Connect automatically") are rewritten into its own.
- **It must be a saved profile**: Wcmsvc's `ConnectionAggregator::UpdateProfileNlaStatus` goes only through the saved profiles of
  the adapter before it tells others that "the Internet can be reached". [static] With a temporary profile the Internet could be
  reached, but the tile said "No Internet" and the status bar had no icon; with a saved one both are right. [measured]

## 5. Errors found along the way

| What was seen | Cause | What was done |
|---|---|---|
| When a network disappears at just the wrong moment, the process of WlanSvc ends with 0xC0000409 (wlanmsm frees a block of memory twice) | The request to join was completed with a failure on the spot. wlanmsm sees the failure and frees the record of the request, but the thread pool still receives the completion of the same request and frees it once more [static] | The failure is reported a little later, the request is left pending first. After that, four rounds in a row of changing networks quickly, and no process ended [measured] |
| Android's Wi-Fi was off at the end of the last session and is on this time, but Windows stays offline | WlanSvc stores the state of the switch and turns the radio off first when it starts; but our adapter still answered "on", so the service and the page contradicted each other | The adapter remembers Windows' switch and reports changes; pntwifi turns it on when Android has a new network. Now it is online 1 second after Start appears; before the correction it took 14–16 seconds or stayed offline [measured] |
| As soon as the process of some service ends, web requests may hang for ever (it has to do with the Wi-Fi adapter, not with joining a network) | The kernel simply deleted ALPC requests that had not been answered. rpcrt4 ends an asynchronous call only when it receives "cancelled" (type 12) [static], so wlanapi in wcmsvc waited for ever while still holding a lock; WinHTTP asks wcmsvc for the route on every request [measured, the threads' stacks] | When the server side disappears, the requests are returned to the client as "cancelled", and only then is the closing of the connection reported (`src/nt/alpc.cpp`) |
| Startup waited 2 seconds longer, and the host's connection could even be refused | The host process has to wait for the lock of the process table to register the two adapters; the first program was holding it while waiting for the host to begin looking after the processes, so the two waited for each other until the limit of 2 seconds. With the host 400 milliseconds late: 2.1 seconds, refused 8 times out of 8 [measured] | Now the first program registers them itself |
| After Wi-Fi was turned off in Windows, it turned itself on again as soon as the signal changed | Every W line set the switch again | It only follows when Android's switch has really changed |

### Two 32-bit errors corrected at the same time (they affected all ARM32 apps)

1. **HTTPS failed completely in 32-bit programs** (WinHTTP, WinINet, 0x80090331, nothing was sent at all). When a process other
   than the parent asked, `ProcessWow64Information` was 0, so lsass read the parameters of the 32-bit program in the 64-bit
   layout. Now the 32-bit PEB of every process is recorded in the shared state. `https32.exe` gets 200. [measured]
2. **32-bit programs crashed when an RPC message was larger than about a page** (rpcrt4). The ALPC views are above 0x3000000000,
   and the address was truncated. Now they are mapped a second time below 2 GB; the test `port32` sends 1200 views of 2 MB back
   and forth. [measured]

## 6. The number of processes

Processes left after a complete start in the VM (not counting the app's own): [measured]

| Grouping | Always there | At most |
|---|---|---|
| WlanSvc, pntwifi, NcbService stay in LocalSystemNetworkRestricted | 22 | 28 |
| Moved into netsvcs | 21 | 27 |

NcbService used to stop after it had started; since the return value of `NtAlpcCancelMessage` was corrected it keeps running, so
it has to be moved along with the others, or it would take up a process all by itself. None of these DLLs uses `esent.dll`
directly, so they do not conflict with BITS in netsvcs. [static]

## 7. How "the Internet can be reached" is decided

Windows used to check this itself (ncsi.dll): an HTTP request to `www.msftconnecttest.com`, or a DNS query for `dns.msftncsi.com`,
which must give the fixed 131.107.255.255. When a network of the Ethernet type is connected again, this version does only the DNS
half. [measured] If a proxy or a VPN gives every name a fake address, this step fails: after the network has been disconnected and
connected again, Windows says "No Internet" while the connections of programs are fine. [measured]

Android has already checked the network (`NET_CAPABILITY_VALIDATED`), so its word is taken instead. This is done with Windows' own
settings; no answers were made up for Microsoft's names:

| `HKLM\SYSTEM\CurrentControlSet\Services\NlaSvc\Parameters\Internet` | Value | Microsoft's value | Effect |
|---|---|---|---|
| `EnableActiveProbing` | 0 | 1 | Microsoft's servers are no longer asked |
| `PassivePollPeriod` | 2 | 15 | How often it looks, in seconds |

With that off, ncsi.dll looks only at three things that the network layer tells it [static, and the behaviour agrees with it
[measured]], all of them answered by our kernel (nt/nsi.cpp):

1. Table 18 of IP: this adapter has received more packets than last time. Android does not let apps see the counters, so this
   number keeps growing while the network is connected.
2. Table 24 of IP: how many routers the received packets have passed. 8 or more count as the Internet (`MinimumInternetHopCount`).
   The answer is 16 when Android says that the Internet can be reached, otherwise 1.
3. Whether there is a route to an outside address through this particular adapter (`GetBestRoute2`). If there is none, it takes
   "the Internet can be reached" back. When Android says that it cannot be reached, the answer is "none"; questions that do not
   name an adapter are answered as usual, and sockets are not affected either, otherwise the sign-in page could not be opened.

1 and 2 are not measured values; they only serve to pass on Android's conclusion, and the code says so too.

The values of NLM, in a VM with such a proxy: [measured]

| Step | Value |
|---|---|
| After startup | 42 (IPv4 Internet), there at once; when it looks every 15 seconds, the wait is up to 16 seconds |
| Network disappears → comes back | 0 → 42 |
| The same network, Android says that the Internet cannot be reached → can be reached again | 22 (local only) → 42, within one or two seconds |
| A new network, not confirmed by Android yet → confirmed | 3, then 22 → 42 |
| 130 seconds without any event | still 42 |

- The kernel log contains no queries for Microsoft's test names. [measured]
- Looking every 2 seconds takes 5 clock ticks per minute (0.08 % of one core); every 15 seconds, it is too little to measure.
  [measured, VM]
- The two sides must be released together: with the settings but without these answers from the kernel, Windows never has the
  Internet. The other way round does no harm: with a new kernel on a drive with the old settings, both startup and reconnecting
  give 42, only up to 15 seconds later. [measured]
- Apart from ncsi.dll, only `wifinetworkmanager.dll` mentions `EnableActiveProbing`, and it belongs to a service that is turned
  off in the image. [static]

**When Android itself cannot tell** (the manufacturer's check server cannot be reached; Google's servers, for example, are blocked
in some places), the app asks once (`Internet.kt`): when the network has `INTERNET`, does not have `VALIDATED`, is not a sign-in
page either (`CAPTIVE_PORTAL`), and Windows is on the screen. What it asks is what Windows used to ask,
`http://www.msftconnecttest.com/connecttest.txt`; only status 200 with exactly `Microsoft Connect Test` as the content counts as
reaching the Internet, and redirects are not followed. The first time is after 5 seconds, so a phone on which Android decides
normally never sends this request; after a failure it asks again after 30 seconds, after 2 minutes, and then every 10 minutes. The
User-Agent in the request is the one Windows itself uses, `Microsoft NCSI`; Android's default one would give away the model of the
phone. Cleartext is allowed for this one host only (`network_security.xml`).

- This class was put into a test package by itself and run in an Android 16 VM: a redirect, a sign-in page, one character too many
  and no answer do not count, only the correct answer does; the real server answers in about 0.1 seconds. [measured]
- The result on Android 12 is the same. [measured] It has not been tried in the app, nor on a phone that really cannot tell.

## 8. Android's limits, and whether Shizuku helps

| What | Ordinary app | With Shizuku (as shell) |
|---|---|---|
| Current network, online or not | Possible | The same |
| Name, networks nearby | Needs the location permission | Does not need the location permission |
| Joining another network | Can suggest it, the user confirms in Android | Can join directly |
| Turning Wi-Fi on and off | Can only open the system panel | Can switch directly |

The right-hand column has not been tried. iDroid uses its raised privileges only for the first two: the name of the current
network, scanning and the scan results (only the idea was taken as a reference) [static: from reading its source code]; joining
and switching directly are [inferred], because shell has `cmd wifi connect-network` and `svc wifi`. Conclusion: **not worth it
now**. It only saves one permission request and one confirmation, while the user would have to install another app and start it
again after every reboot.

## 9. Choosing another network in Windows

The app cannot change networks by itself; only the user can, in Android's panel. So "Connect" in Windows opens Android's Wi-Fi
panel (`Settings.Panel.ACTION_WIFI`), the user chooses the network and types the password there, and Windows follows. **The
password does not pass through Windows, nor through the app.** Where Android has no such panel, its page for Wi-Fi opens. Android's
panel "Internet" would not do: it belongs to the status bar, so the app would not hear when it is closed.

| The user, in Windows | What happens |
|---|---|
| Taps another network, "Connect" | The panel opens; Windows shows that it is connecting until Android has changed over (at most 60 seconds) |
| … chooses a third network in the panel | This attempt ends as a failure, and Windows then joins the one that Android really uses. The panel is not opened again |
| … closes the panel without choosing anything | After 3 seconds it goes back to the original network, and the page says "Can't connect to this network". If Android is just between two networks, it waits 12 seconds |
| … taps "Cancel" | After about 2 seconds it goes back to the original network |
| Turns Wi-Fi on or off, disconnects, forgets a network | The same panel is opened; if nothing has changed in Android, Windows goes back to Android's state |

- During the attempt Windows stays online: the phone is still in its original network anyway (see "When WlanSvc has not joined a
  network" below). Only when WlanSvc really joins is the adapter disconnected for about 0.4 seconds.
- The panel is opened only when Settings is in front. What Windows does by itself (restoring the switch at startup, for example)
  does not count.
- With Wi-Fi off in Android, the switch in Windows does not stay on: WlanSvc's own "on" at startup is taken back at once, and the
  user's when they come back from the panel without having turned it on.
- It is opened at most three times a minute; the count starts again when Android changes networks or turns Wi-Fi on or off. The
  fourth time is treated as "the panel was not opened", and this attempt ends as a failure.
- Gaps that are still open: after the user has left Settings, the program can still have the panel opened until the moment the
  system suspends it; on/off does not look at whether Settings is in front, because the tile in Action Center uses it too, so a
  program that can control the radio can also open the panel. Both are subject to the limit of "three times".
- WlanSvc's request to join (0x1280F8) is **left pending** until there is a result. If it is accepted first and the failure is
  reported later, WlanSvc stays at "associating" for several minutes. [measured]

### What the page waits for

This page (`WlanMediaManager.dll`, in `SystemSettingsBroker.exe`) does not always ask WlanSvc, so the two may contradict each
other: [static]

- When the notification "connection started" arrives, it asks WlanSvc once; there is no connection yet at that time, so it shows
  "Connecting".
- The notification "connection complete" counts only if the page itself started the connection. One started by pntwifi after a
  cancellation does not count.
- In all other cases it only waits for the network manager's `WNF_SEB_NETWORK_STATE_CHANGES`, and only if the value differs from
  the last one does it ask WlanSvc once more, reading the signal strength at the same time.

Our adapter used to be connected all the time, even when WlanSvc had not joined a network, so after a cancellation the network
manager said nothing (checked in the log), and the page stayed at "Connecting" for ever. [measured] Now, when WlanSvc joins a
network, both adapters are disconnected first; once it has read the last message, and another 250 milliseconds have passed, the
Wi-Fi adapter is connected. This gives the network manager a change to report, and the page asks once more. [measured]

### When WlanSvc has not joined a network

**Until WlanSvc has joined, Android's network is behind the "Ethernet" adapter, exactly as when there is no Wi-Fi adapter; only
after it has joined is it behind the Wi-Fi adapter.** So whatever WlanSvc does, programs are never worse off than before.

- The reason: Wcmsvc tells apps about the Wi-Fi connection only when WlanSvc has already joined the network. The network used to
  be always behind the Wi-Fi adapter; so while WlanSvc had not joined, web requests worked and the network manager said that there
  was a network, but apps got "no connection" from `Windows.Networking.Connectivity`: 60 times out of 60 when nobody made it join,
  and also during the whole attempt when a network was chosen in the page. [measured]
- When it goes back to "Ethernet": the process of WlanSvc ends (at once), an attempt chosen by the user begins (at once), or it
  has left a network and has not joined the next one within 3 seconds. When Android changes networks, these 3 seconds start again,
  so that "Ethernet" does not flash up.
- So during an attempt the status bar has no Wi-Fi icon, and the connection that apps see is called "Ethernet" and reaches the
  Internet. [measured]
- The short disconnection on joining lasts at most 3 seconds; when the time is up the session's host connects the adapter, even if
  the process of WlanSvc is already gone. Test: `join`, where a process is killed in the middle of joining, and Android's network is
  back within half a second. A version that kept "joining" as a state, for WlanSvc's process to end, left all programs without a
  network from then on. [measured]
- **A switch in Windows cuts nobody off.** For a while every connection asked whether Windows' Wi-Fi is on and Android has a network.
  But WlanSvc starts with the switch as it was in the last session, and Android says "none" while it changes networks, and with some
  VPNs; and connections that existed went on all the same. So sockets do not look at any of this; the switch opens Android's panel.

At one time it was built as "when WlanSvc leaves the network, the adapter is disconnected", like a real adapter; but then all of
Windows had no network whenever WlanSvc hung or ended, even though the phone was online.

### The page stops after a failure

When an attempt fails, the page shows "Can't connect to this network" and a "Close" button, and **does not update the list any
more until the user taps "Close"**. All causes of failure lead to the same state. [static] So when another network was chosen, or
the panel was closed without choosing anything, WlanSvc and the network manager are right at once, but the page has to wait until
the user taps "Close". After that it is right immediately. [measured]

## 10. After the process of a service has ended unexpectedly

Android can end our processes at any time, so it matters how long Windows takes to start the service again. Windows decides by the
`FailureActions` of each service. Microsoft's settings are mostly slow, and after two or three times the service is not started
any more: for Wcmsvc, for example, they are 120 seconds, 300 seconds, not started again. While it is away, every request of
WinHTTP and WinINet fails at once (1753) [measured]; after the third time there is no network until the user restarts Windows
[static].

**One rule**: for a service that runs in svchost, if its settings make it wait 60 seconds or more, or do not start it again in the
end, or if it has no settings, they are changed to 1 second, 5 seconds, and 30 seconds every time after that (the count starts
again after a day). Not changed: those set to "restart the phone" (RpcSs, DcomLaunch, PhoneSvc and others); BFE, MpsSvc and
StateRepository, whose processes are critical processes: when one ends, all of Windows ends, so the settings are of no use
[measured]. The licence service also fits the rule but is not changed: nothing that has to do with licences is touched. Another 62
services in the image that are only started on demand fit the rule too and are not listed: on the drives that were tried none of
them was running.

The process was ended four times in a row (`kill -9`); how many seconds until each service was running again: [measured, VM, one
round per process]

| Services in the process | Before | 1st time | 2nd time | 3rd time | 4th time |
|---|---|---|---|---|---|
| Wcmsvc | 120, 300, not again | 1.4 | 5.6 | 30.4 | 30.0 |
| WlanSvc, pntwifi | 120, 300, not again; pntwifi has no settings | 1.2 | 4.9 | 30.3 | 30.4 |
| ProfSvc (same process) | 120, 300, not again | 1.0 | 4.9 | 30.1 | 22.9 |
| UserManager, TokenBroker (same process) | no settings: not again | 0.9 | 4.9 | 30.1 | 22.9 |
| BITS, NcbService (same process) | 60, 120, not again; 5, 5, 300 | 1.0; 0.6 | 4.9; 0.0 | 30.1; 0.2 | 11.5; 0.2 |
| nsi, netprofm, FontCache, WinHttpAutoProxySvc | 120, 300, not again; 0.1, 0.1, not again; 60, 120, not again; 0, not again | 1.1–1.3 | 5.1 | 30.0–30.4 | 30.2 |
| Dhcp, TimeBrokerSvc, NgcCtnrSvc | 120, 300, not again; NgcCtnrSvc 1, 10, not again | 1.0 | 4.9–5.2 | 30.1–30.2 | 29.9–30.0 |
| Dnscache, CryptSvc, NlaSvc | 120, 300, not again; 60, not again; 0.1, 0.1, not again | 1.0 | 5.0 | 29.9–30.0 | 30.0 |
| AppXSvc | 120, 300, not again | 1.1 | 5.0 | 30.3 | 30.2 |
| NgcSvc | 1, 10, not again | 0.9 | 4.9 | 30.0 | 30.0 |
| LaunchAppSvc, StorageSvc, tiledatamodelsvc | 10, 10, (10,) not again | 0.0–0.9 | 0.0–1.0 | 0.2–0.8 | 0.3–1.6 |
| CDPSvc | 3, 3, not again | 1.1 | 5.1 | 30.2 | 30.1 |
| WininetCacheSvc | 10, 10, not again | 1.0 | 5.3 | 30.2 | 30.0 |
| Audiosrv (no sound device, started by hand) | 60, 120, not again | 1.0 | 5.0 | 30.1 | 30.0 |
| AudioEndpointBuilder (as above) | 60, 120, not again | 1.0 | 5.1 | 30.0 | 30.1 |
| CDPUserSvc, PimIndexMaintenanceSvc, UnistoreSvc, UserDataSvc, WpnUserService | 10, 10, 10, not again | 1.3–1.6 | 5.0–5.1 | 30.3 | 22.3–30.7 |

Where it is less than 30 seconds, another program or service needed it earlier, and Windows started it on demand.

**What is merged** is one line of this table: the kernel gives `pntwifi`, which is ours, 1, 5, and 30 seconds, and leaves WlanSvc's
own settings alone. That is enough, because `pntwifi` depends on WlanSvc, and starting it starts WlanSvc too. In the app, with the
process ended once each time: without these settings the Wi-Fi icon was still gone after 4 minutes 25 seconds; with them the
process was there again within 2 seconds and the icon within 10. Without WlanSvc Edge loaded a new page all the same, since
Wi-Fi is not in the way of the connection (section 9). [measured, Android 16 VM, one time each]

## 11. Not done yet

| Item | Notes |
|---|---|
| A real phone, real Wi-Fi | Not tried. Open with it: whether each manufacturer's Android has the panel, how long it is between two networks there (we wait 12 seconds), scan results. The VM's kernel has no simulated wireless adapter, and Android cannot turn on its Wi-Fi there. On Android 12, `Wifi.kt` was given networks made with `WifiInfo.Builder`: name, type of encryption, disconnecting, no name, and not asking repeatedly are all right [measured]; scan results have not been tried |
| The page stops after a failure | An idea: let WlanSvc replace this attempt instead of letting it fail. Not tried |
| Mobile data | Shown in Windows as "Ethernet"; no mobile adapter was made |
| NSI 0x120013, 0x12000B | Refused; no harm was seen |
| Get Help | No longer says "Connect to the internet", and the server answers; after that its own `SupportApp.WinRT.dll` accesses a null pointer and it ends. [measured] It looks as if the result of the Microsoft account sign-in is empty. [inferred] It has nothing to do with the network and was not dealt with |

## 12. IPv6 addresses without a way out

Some networks give a phone IPv6 addresses and then let nothing out over IPv6. Browsers for Android try both ways at once. Windows'
HTTP stacks try one address after the other, IPv6 first, as RFC 6724 has it.

What a request takes to a name with a silent IPv6 address and an IPv4 address that answers, one after the other: [measured, VM with
Linux 6.12, a route into a device that swallows everything]

| | WinHTTP | WinINet |
|---|---|---|
| Before | fails after 60 s (12002), every time | fails after 60 s, then 0 s |
| Now | 19.5 s, then 0 s | 19.5 s, then 0 s |

- **The limit.** Linux repeats the first packet of a connection for 127 seconds, Windows gives up after 21. WinHTTP allows 60 for all
  addresses together, so it never came to the second one. Now it is repeated three times (`TCP_SYNCNT`), for IPv4 too: 15 seconds,
  and 19 from Linux 6.5 on, where the first repetitions come every second. So a connection that takes longer than that to be made
  fails, as it does in Windows.
- **The memory.** When such a connection gets no answer, the session remembers it for the present network, and addresses of
  2000::/3 count as unreachable from then on, which is rule 1 of RFC 6724, so IPv4 comes first (`src/nt/addrsort.cpp`). It is
  forgotten when Android's network changes, or when one of these addresses answers. Test: `stranger`.
- **Why not simply IPv4 first**, which would also spare the 19 seconds: it would hold in all networks for the sake of the broken ones.
  Many mobile networks have IPv6 only; IPv4 goes through a translation at the operator's there (464XLAT). And Windows does not do it.
