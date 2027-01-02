# 02 PocketNT (26100) compared with 15254, and test runs of the kernel

**English** · [简体中文](02-kernel.zh-CN.md)

The code is in `kernel/` (copied from PocketNT's `kernel/`, `driver/` and `setup/`, then changed). Line numbers of original
PocketNT files refer to `kernel/src/` of the PocketNT repository.
Marks: [measured] it was run in a virtual machine; [static] derived from disassembly, PDB types or scans, not verified by running;
[inferred] no direct evidence.

**Scope**: all runs were made in the adb shell of a virtual machine (SELinux off, more rights than an app). **Nothing at all has
been verified inside the app sandbox.**
There are no system files of 26100 here, so whether the changes cause regressions on 26100 has **not been verified** either.

## 1. Conclusions

- **M1 is reached**: the single command `vm.sh boot` starts everything in the order smss (done by the kernel in its place) → the
  real `wininit.exe` → services.exe, lsass.exe → automatic services, and is stable after about 6 seconds.
  `LSA_SUBSYSTEM_INITIALIZED`, `SC_AutoStartPhase1Done` and `SC_AutoStartComplete` are all set by the system itself; no event or
  state is forced. [measured]
- StorageSvc publishes `WNF_OS_CRITICAL_BOOT_SERVICES_READY` by itself; SystemEventsBroker, LaunchAppSvc and execmanservice all
  reach RUNNING; with the start types proposed in section 5, the system publishes `WNF_DEVM_PROVISIONING_COMPLETE` by itself.
  [measured]
- AppContainer tokens can be created and read back, and processes can be started with them; programs in the container find the
  system's RPC endpoints. The information classes of job objects follow the rules of ntoskrnl, including freezing. [measured]
- The session is one whole: when a critical process dies, a process dies holding a lock, or driver state is damaged, all of
  Windows starts again, as a phone would restart (section 9). [measured]
- In the app the kernel itself takes only **1** Linux process (the session host); all others are Windows' processes. A process
  that has ended is gone within 13 milliseconds and leaves no zombie (section 5). [measured]
- The network ports of services are not visible from outside (section 15); written data is neither lost nor reordered when a
  process is killed (section 16). [measured]
- Processes end only at the boundary of a kernel call; processes killed by Android are checked and cleaned up by the session host
  (section 9). [measured]
- `WNF_UMGR_SIHOST_READY` is also published by the system itself, and sihost.exe keeps running (for the cause and the fix see
  08-input.md section 5). [measured]
- Window system: the phone edition of 15254 has no classic win32k. Windows are managed by `MinUser.dll` in user mode, and the
  picture depends on DirectComposition (`src/dcomp/`, see 07-graphics.md).

## 2. Symbols

msdl.microsoft.com has PDBs for this version (in `work/symbols/`, downloaded by `kernel/tools/fetch_symbols.py`):

- There are: ntdll (**with full types**), win32u, kernel32legacy, rpcrt4, sechost, services, lsass, svchost, csrss, csrsrv,
  basesrv, win32k.sys, win32kmin.sys, smss, wininit, winlogon, dwm, sihost, gdi32, dxgi, d3d10warp, ucrtbase, sspicli,
  forwarders/user32, wntdll, wow64, wow64win, wx86cpu, wowarmhw. All except ntdll have only public symbols.
- There are not (404): ntoskrnl, KernelBase, win32kbase, combase, rpcss, MinUser, lsasrv, dwmcore, CoreUIComponents,
  CoreMessaging, d3d11, twinapi.appcore, Windows.UI.Xaml.

## 3. Table of differences

| # | Item | PocketNT (26100) | 15254 | What was done | Evidence |
|---|---|---|---|---|---|
| 1 | Exception frame `KiUserExceptionDispatcher` | trap.cpp:134-136: CONTEXT, machine frame, EXCEPTION_RECORD at +0x3B0 | The record follows the CONTEXT directly, at +0x390; no machine frame | Changed | [measured] |
| 2 | APC frame `KiUserApcDispatcher` | trap.cpp:160-161: CONTEXT at +0x30, KCONTINUE_ARGUMENT at +0x20 | CONTEXT at +0x20, uses `NtContinue` | Changed | [measured] |
| 3 | `brk #0xF001 / 0xF002` | trap.cpp: F002 is taken for an assertion | F001 is the assertion (C0000420), F002 is the debug service; x16=1 is print | Changed | F001 [measured], F002 [static] |
| 4 | Version number | boot.hpp:17 has 26100 hard-coded | Read from the version resource of ntdll | Changed | [measured] |
| 5 | End of the CSR static data `BASE_STATIC_SERVER_DATA` | nt/csr.cpp:120-123: 0x9C8, pointer to itself 0x9E8 | 0xB30, pointer to itself 0xB50 | Changed | [measured] |
| 6 | LPC | None | lsass, lsasrv, csrsrv, smss, wininit, dwm and wow64 still use classic LPC | New nt/lpc.cpp, built on ALPC ports | lsass [measured], the others [static] |
| 7 | Boot key | Not needed | lsass asks wininit for it through `\Security\WxApiPort` | nt/alpc.cpp answers in place of wininit | [measured] |
| 8 | KsecDD 0x39006A | Succeeds at once | Must pend, otherwise lsass has an access violation | Pends if there is an output buffer | [measured] |
| 9 | AFD request 44 (address list) | None | Used by rpcss when it starts; it crashes if this fails | Added | [measured] |
| 10 | User connection USERCONNECT | 0x248 bytes | 0x240 bytes; MinUser also uses `NtModerncoreProcessConnect` | Added win32k/minuser.cpp | [measured] |
| 11 | SERVERINFO metrics tables | internal.hpp:39-40: 0x768, 0x8EC | Three, at 0x758, 0x8DC and 0xA60, each of 97 i32 | Changed | Screen size [measured], the others [static] |
| 12 | `KernelCallbackTable` | internal.hpp:176: numbers 2, 73, 75, 84... of user32 | MinUser has only 16 entries, and every number means something else | These callbacks are not made on the phone edition | [measured] no more crashes |
| 13 | SecMgr driver | None | The phone edition's security manager, 5 request codes; 124 files in System32 import `SecRuntime.dll` | New nt/secmgr.cpp: 0x22E028 really sets the rights, 0x226054 answers with the privilege list of the app container (section 21), the others are only acknowledged; 0x226004 is not handled | 0x22E028 [measured] |
| 14 | PnP interface list 0x470807 | Always fails | Used to enumerate disks and volumes; **even without any interface an empty string must be returned**: an answer of just length 0 makes the callers of cfgmgr32 fail | New nt/pnp.cpp | [measured] |
| 15 | Disks and volumes | One invented disk per volume | storsvc wants one GPT disk | New fs.cpp, nt/disk.cpp (section 6) | [measured] |
| 16 | Machine and user | Hard-coded POCKETNT, `…-2380912836-1000`, `C:\Users\user`, session 1 | SID `…-444038987-2781` (DefApps), `C:\Data\…`, session 0, a separate DRIVERS hive | New owner.hpp/.cpp | [measured] |
| 17 | Rewriting of services, `fix_service` | registry.cpp changes services in memory | Done by the image configuration (01-image.md section 7) | **Removed**; the kernel no longer changes any service | [measured] |
| 18 | User mode callback frame `KiUserCallbackDispatcher` | Input buffer at +0x20 | The unwind information wants the return address at +0x18 and the machine frame {Sp, Pc} at +0x20 | Changed, the buffer moved to +0x30 | Layout [measured] (`trap.exe` checks it with ntdll's unwinder); at present the phone edition has no callback started by the kernel |
| 19 | Tokens | One fixed token, administrator or SYSTEM | AppContainer, capabilities, security attributes, restricted tokens | nt/token.cpp and nt/identity.cpp rewritten (section 7) | [measured] |
| 20 | Loading of hives | `NtLoadKey` is not supported | AccountProvSvc, ProfSvc and AppX settings all use it | registry.cpp, journal operations 7 and 8 | [measured] |
| 21 | Shadow directory of directory objects, `NtCreateDirectoryObjectEx` | This parameter is ignored | Behind a container's `RPC Control` lies the public `\RPC Control`; rpcrt4 does not fall back by itself | nt/sync.cpp `find_behind`: the shadow is looked at only when opening, not when creating | [measured] |
| 22 | `PIPE_NOWAIT` of pipes | Treated as blocking | pacmanserver relies on ERROR_PIPE_LISTENING being returned at once | nt/pipe.cpp changed | [measured] |
| 23 | Port `\PdcPort` of pdc.sys (Power Dependency Coordinator) | None | Used by about 50 components; without it execmanservice gives 80004005 | New nt/pdc.cpp: every request is granted at once and never revoked, changes of phase are not announced | [measured] |
| 24 | Memory partitions, CPU sets | None | Needed by the resource policy of execmanservice | New nt/partition.cpp (classes 0, 5); system information class 0xAF | [measured] |
| 25 | Boot configuration (BCD) | None | bcd.dll and storsvc read `HKLM\BCD00000000` | The BCD of the image is mounted there | [measured] |
| 26 | Waking on events | A woken thread looks at the state just once more; with `ResetEvent` right after `SetEvent` the other waiters miss the signal | Several threads of services.exe wait for the same event and each resets it; after a miss they wait 30 seconds: about one start of the phone in five got stuck | A manual-reset event counts how often it was set, and waiters compare the count (`Object::releases`); waits of the thread pool are treated the same way | [measured] before the change only 112 of 300 waiters were released, afterwards 300 |
| 27 | Thread stacks | The guard page extends the stack only when the program itself touches it | Extended in the same way at the entry of a kernel call and when the kernel writes a buffer for the program; exhaustion reports C00000FD; fibre stacks are reserved by `NtSetInformationProcess` 0x29 | trap.cpp `grow_stack`, nt/process.cpp `reserve_stack` | [measured] `stack.exe` |
| 28 | Others | | Firmware variable calls, `NtTraceControl` 0x11, the directories `\Driver` and `\FileSystem`, `\Device\DeviceApi\SwDevice`, keyed events with a null handle, `NtUserCallTwoParam` 3/4/5 (wininit), system information classes 0x62/0x63/0x9E/0xB6 | Added | [measured] the services concerned no longer report errors |
| 29 | Calls that "set information of some class" | An unknown class is answered with success | See the table below | An unknown class is logged and answered with C0000003, a wrong length with C0000004; `syscall.hpp` `refuse_class` | [measured] `setting.exe`; one start plus the whole test suite no longer meets a refused class |
| 30 | ALPC handle attribute with type 0 | Looked up as a handle, answered with INVALID_HANDLE | After a reply with handles rpcrt4 uses it to say "the rest is not wanted"; the other fields are not filled in then | nt/alpc.cpp `gather` | [measured] 10 times in each start, found through the log of class 0x36 |
| 31 | Information about the display | `NtGdiGetCurrentDpiInfo` is missing, which amounts to "success, all zero" | The shell picks the built-in screen by the flags in it; all zero means no screen (mobiledisplaymanager.cpp:302) | win32k/panel.cpp, see below | [measured] the shell goes on loading |
| 32 | Terminal manager (TTM), requests 9 to 0x11 of `NtPowerInformation` 0x57 | None | Only in the phone edition; the shell waits for its event handle | New nt/ttm.cpp | [measured] "terminal 0 is switched on" |
| 33 | `NtImpersonateThread`, `NtImpersonateAnonymousToken` | Answer success and do nothing | rpcrt4 fetches an anonymous token in every process; before, what it got was empty | nt/token.cpp; the anonymous token has no groups at all. Setting a token across processes is answered with NOT_SUPPORTED | [measured] `token` |
| 34 | win32k services without a handler | Always return 0, which is success for services of the NTSTATUS kind | See section 4 | win32k/returns.cpp | [measured] `setting` |
| 35 | Registry transactions | Take effect at once; rollback is answered with NOT_SUPPORTED | wpncore creates a key in a transaction and rolls back if it finds that the key is new; the key stayed, from the second start on the push platform reported 80070002, and dwm ended with E0464645 | registry.cpp `RegTransaction`, see below | [measured] `transaction` |
| 36 | Waking waits when a process ends | Only registered ones are woken | Each time dwm ended, it had to wait the full 2 seconds | trap.cpp `stop_others` always wakes all | [measured] 2 seconds became 2 milliseconds |
| 37 | System information classes 0x7, 0x9, 0x15, 0x73, 0x9D | None | Length and content according to the branch table of ntoskrnl; 0x9D is "is this factory mode" | nt/system.cpp | [measured] they no longer appear in the start log |
| 38 | Integrity level of a token (`NtSetInformationToken` 25) | Only the number is changed | See below; VaultSvc uses it to turn a container's token back into an ordinary one. Before, the vault could not be opened, and the browser control of the licence page stopped with it | nt/token.cpp `change_integrity` | Rules [static], effect [measured] `token raise` |
| 39 | Flags of ALPC data views | Not handled | 0x20000: the sender no longer needs it once sent; 0x10000: the received one is used up. Every large reply of rpcrt4 relies on these two flags to free its memory | nt/alpc.cpp: it is recorded who still uses a view (its maker, messages on the way, readers), and it is freed when nobody does | [measured] `port`; before, every large reply left a block of session memory behind, and the session would end when the 768 MB were used up [static] |
| 40 | ETW (`NtTraceControl`, `NtTraceEvent`) | Only answers success | dab.dll in DcomLaunch learns through the session "UBPM" that somebody wants an RPC interface that has not started yet, and starts services by their triggers from that | New nt/trace.cpp: sessions, providers, real-time reading. No files are written; there are no events of the kernel itself and no old interfaces | [measured] `trace`; AntiTheftSvc is started by its RPC trigger |
| 41 | `NtCreateIRTimer`, `NtSetIRTimer` | None | Timers that can wake a phone from standby, used by the brokers and Power | nt/iocp.cpp: the same as ordinary timers; standby is up to Android | [measured] no more errors |
| 42 | `NtFlushKey`, `NtFlushBuffersFile(Ex)`, `FILE_WRITE_THROUGH` | Answer success | SQLite and ESE rely on their order | Section 16 | [measured] |
| 43 | `NtMapViewOfSection(Ex)`, `NtUnmapViewOfSection(Ex)` on another process | The former NOT_SUPPORTED; the latter **does not look at the process handle** and would tear down the caller's own mapping | When CreateProcess starts any packaged app, ProcThreadExtHost.dll maps the application compatibility data into the child process, which does not run yet; if that is refused, DcomLaunch ends the child with 0xC00000BB (SearchUI.exe) [static] | nt/file.cpp: the section object goes to the target process with `RpcOp::MapView`, and it maps it itself | [measured] `remote` |
| 44 | Registry link keys | Only the process that created one knows that it is a link; the journal does not have this | The user's `Software\Classes` is a link to UsrClass.dat. Keys that other processes wrote "into the link" stayed where they were, and were volatile, so they were gone at the second start; AppPreInstaller.exe therefore ended with 0x86000005 | registry.cpp: the type field of the `kCreateKey` record carries `OPTION_CREATE_LINK`; old journals can still be read | [measured] `link`; the second start gets through all apps |
| 45 | ALPC: a synchronous request not yet received when the connection is cut | When the client gives up, the message is freed but still stays in the server's queue | The server then takes freed memory from the queue, and the whole session ends with it; this happened when a service stopped | nt/alpc.cpp: a message remembers which queue it is in and leaves it when it is freed | [measured] the last item of `port`; the old kernel crashes here |
| 46 | Cross-process calls to a process that has just ended | If receiving fails, the loop does not end, and the calling thread keeps a CPU busy for ever | | spawn.cpp `recv_fds` | [measured] `remote`, answers STATUS_PROCESS_IS_TERMINATING |

More on row 38. The "mandatory policy" of a token (`NtSetInformationToken` 27) was not supported before. The Microsoft account
service sets the app's token to 0 (which allows writing to objects of a higher level) and then writes in its name. The order is
that of ntoskrnl: without SeTcbPrivilege it is C0000061, for a token that the process itself is using it is C000012B; a refusal
writes the line `[token] the policy … is refused`.
Nobody is refused in the first start or in our apps [measured]. Test `token`.

Details of row 40. Messages between programs (`EtwSendNotification` / `EtwNotificationRegister`) had never reached the receiving
side before: the kernel left the "registration number" at 0x18 in the packet as the sender's 0, and ntdll's `EtwDeliverDataBlock`
does not find that registration and drops the message without a word [disassembly].
Now -1 is written, that is, all registrations of the same GUID. In the image only MMDevAPI.dll and WinRtTracing.dll register for
such messages; MMDevAPI uses them to tell other processes that sound devices come and go. Test `trace`: the child process
registers, the parent process sends; without this line the test says "NO MESSAGE CAME" [measured].

More on row 45. When a server stops listening, the thread pool's callback leaves the answer to the thread pool to send
(`TpCallbackSendAlpcMessageOnCompletion`, which is what rpcrt4 does), and before the port is closed `TpWaitForAlpcCompletion` asks
the kernel (`NtAlpcQueryInformation` class 11) whether everything has been sent.
Before, the kernel did not know this class, the thread pool went on without waiting, and the last few answers were sent to a
handle already closed. Now it waits until the number is complete; ntoskrnl waits without limit, we wait at most 30 seconds and
write to the log (`without the last answers`). Tests `promise`, `promise32` [measured].

Details of row 31. DisplayManager.dll does **not** learn about the display from PnP properties: it uses `EnumDisplayMonitors`,
`GetCurrentDpiInfo`, `QueryDisplayConfig`, `DisplayConfigGetDeviceInfo` (1, 2, 3, 6, -7) and `EnumDisplayDevices`;
`CM_Register_Notification` only makes it look again, and `DevGetObjectProperties` is used only for wireless displays [static].
So no device properties are faked; GUID_DEVINTERFACE_MONITOR just enumerates `\\?\DISPLAY#Default_Monitor#1&0&0&UID0#{…}`, and
every place answers with the same name.
**Arrival notifications are not implemented**: the display is always there, so there is nothing to announce. The touch screen is
likewise listed in the HID interface class (nt/pnp.cpp `kClasses`).

The size is taken as the 5.2 inches of the Lumia 950 (65 x 115 mm); the image itself does not state one. The algorithm of
win32kmin (viewing distance 18 inches, result 377%, next step down in the table) gives a scale of **400%**, that is 384 DPI.

**DPI: 15254 itself has two answers, 384 and 96**, and we answer by this table:

| Asked through | Answer on the phone | Evidence |
|---|---|---|
| `NtUserGetDpiForMonitor` | 384 for processes that have declared to know about DPI, 96 for the others | win32kbase, initial value 0x10 of the process field [static] |
| `LOGPIXELSX/Y`, `dmLogPixels` | 96 | `GetDpiSetting` of win32kmin always answers 96, `GetDpiSettingWithNoDefault` and `GetWin8StyleDpiSettingFromRegistry` always 0; when the mode has no value the former is used, and when the device reports 0 win32kbase fills in 96 as well [static]. What cdd.dll really fills in was not found out [inferred] |
| `GetDpiForSystem` | This function does not exist: user32, MinUser and gdi32 do not export it | Export tables |
| DPI of a window | `GetWindowDpiAwarenessContext` and `GetThreadDpiAwarenessContext` of MinUser always answer -3 (per monitor) and do not ask the kernel; the field in the kernel is used only for processes that declared GDI scaling | [static] |

**Known gap**: Windows gives processes that do not know about DPI a smaller screen and converts the coordinates along with it; we
do not.

Details of row 35. Every process has its own copy of the registry in memory, and the journal file is the channel between
processes. So the records of a transaction first stay in the transaction and are written to the journal in one go at commit; on
rollback, or when the last handle is closed, the changes in this process's memory are undone in reverse order.
Before the commit other processes see nothing, and a process that dies halfway leaves nothing behind. **Different from Windows**:
other threads of the same process see the changes before the commit. After the transaction has ended, writing through a key opened
with it gives C0190003.
A C: drive that was started with the old kernel still has a key without a value in `…\PushNotifications\CurrentMirroringAccount`,
which has to be deleted once.

Details of row 32. There are two devices: number 1 the display, number 2 the touch screen (kind 2, description 0x10, that is the
type of RIM). The other internal requests of `NtPowerInformation` 0x57: 4 answers "no"; 7 answers 0x20 zero bytes; 5, 6 and 0x1B
are commands that can be ignored (the reasons are beside the code); the rest are logged and answered with NOT_SUPPORTED.
INVALID_INFO_CLASS cannot be used here: BrokerInfrastructure and Power would stop starting because of it.

Details of row 38 (class 25 of ntoskrnl's `NtSetInformationToken`) [static]: the level is at most 0x4000, otherwise C0000446;
**raising** it needs SeTcbPrivilege (C0000061), and the token must not be in use (C000012B); below 0x3000 ten administrator
privileges are removed; **from 0x2000 on, a container's token no longer belongs to the container**, which is just what VaultSvc
needs.

Details of row 29. Lengths and value ranges come from the branch tables of ntoskrnl [static], the counts from the record of one
start [measured]. The reason for each class is also written beside the code.

| Call | Stored and can be read back | Accepted without effect, and why | The rest |
|---|---|---|---|
| Process | 0x5 base priority, 0x12 priority class, 0xC error mode (inherited by child processes, except with `CREATE_DEFAULT_ERROR_MODE`), 0x1D critical process (an unexpected end is logged; Windows would stop the machine), 0x31 console host, 0x34 mitigation policies (they only forbid what a compromised program would do) | 0x47 whether closing an invalid handle raises an exception: `CloseHandle` turns it off once per process, and we never raise one; a request to turn it on is refused. 0x52 name for the power statistics: nobody keeps any. 0x36 exception on invalid handles: each one is logged instead, otherwise it would punish services for our mistakes | Refused; 0x23 and 0x29 are implemented |
| Thread | 3 and 0x19 priority, 0x16 I/O priority, 0x18 page priority, 0x12 critical thread, 0x26 name | 0x11 hide from the debugger: there is no debugger | Refused; 5 and 0xA are implemented, 5 does not accept primary tokens (C00000A8) |
| Token | The existing ones plus 0x1B mandatory policy | 0xE logon session count, 0x10 audit policy: bookkeeping of lsass, there is nothing here that corresponds to it; 0x11 source accepts only the system session 0x3E7 (we always answer that one) | Refused |
| System | | 0xA8 CPUs that may be used: Android arranges this for all | Refused |
| Registry key | 5 handle tags (kernelbase keeps `KEY_WOW64_*` there, about 4,700 times in one start; before, reading back always gave 0) | | Refused |
| Virtual memory | | 0 prefetch, 1 page priority: only hints | Refused |
| File | | 0x27 valid data length (in ours that area is zero), 0x2B I/O priority | Refused |
| Worker factory | 0xA stack size | 2, 3, 9, 0xB, 0xD, 0xE: how many threads there are and whether they stay; we go by "add one if there is work and no idle thread" | Refused |
| Job | Refused before already | | |

Priorities are only stored and not passed on to Linux: an ordinary app cannot raise a priority, and Android decides who runs
first.
`NtQueryInformationProcess` 0x18 (session number) always used to answer 1; the phone has only session 0, corrected. Class 1 is the
quotas and class 2 the I/O counters; before, the I/O counters were in class 1. The former 0x58 and 0x5C were made up and have been
removed.
Added later: process 0x21 and 0x27 (I/O and page priority, stored and read back; the resource manager sets them for every app),
0x45 (memory of the job it is in); system 0x7B (number of available and of committed pages).
For threads in other processes these are still refused (NOT_SUPPORTED): ending a thread, reading and writing a thread context,
making it a critical thread, queueing an APC. Suspending and resuming are possible.
Queueing an APC used to answer success and never ran it; now it is refused and logged (`[thread] an APC at …`).

The same as in 15254, no change needed [static, and the programs above all go through them]: all offsets that PocketNT writes in
the PEB (0x7A0), the TEB (0x1838) and KUSER_SHARED_DATA (0x708); RTL_USER_PROCESS_PARAMETERS up to 0x3F0 (total length 0x410, in
26100 0x448); API set v6; NLS; HANDLEENTRY; the first 0x28 bytes of SHAREDINFO.
Of `LdrSystemDllInitBlock` (length 0xD0) PocketNT only takes the address and never fills it in, so CFG is off; WOW64 for ARM32
will need it.

**The current position of a file** belongs to the file object, not to the handle: when several processes have inherited or
duplicated the same handle, they go on reading and writing from the same position. Before, the kernel first asked for the
position, then read or wrote, then moved the position, in separate steps, and two processes doing this at the same time overwrote
each other (test `position`: three processes write to one file together; release 0.4 lost 16% to 48% of the data, and when they
read together the same part was read twice). Now read/write without a position is used, which Linux does in one step [measured].
A similar place: when several programs each open the same file and ask only for the right to append (FILE_APPEND_DATA), writing
was also two steps, "see where the end is" and "write", and they overwrote each other (same test, 15% to 35% lost). Files opened
like this now have O_APPEND. Writing at offset -1 ("write to the end") is still two steps.
Whether drives made with 0.4 were damaged by this [measured]: from the first start until the apps were installed, plus 20 seconds,
only 11 writable files were passed between processes, all of them `JSByteCodeCache_*` that AppXSvc hands to ByteCodeGenerator.exe,
and every write gave its position; not one write went to the "current position", and there was no appending. The second start had
no shared files. So starting and installing are not affected; what would meet this is several programs on a command line writing
to the same redirected file together.

Not audited: the layout of the individual ALPC attributes (lsass, RPC, COM and CoreMessaging work; the security attribute was
checked against ntoskrnl, including the context handle -2); for activation contexts it was only confirmed that programs start.
Timeouts: an absolute time far away would overflow `steady_clock`; `deadline_of()` cuts it to 100 years.

## 4. Coverage of the system calls

`python3 kernel/tools/syscalls.py work/rootfs/core/c/Windows/System32 kernel/src` prints the complete list.

| | Services | Present | Missing |
|---|---|---|---|
| ntdll | 456 | 314 | 142 |
| win32u | 411 | 187 (including `src/dcomp/`, still growing) | 224 |

"Present" only means that there is a handler, **not that its behaviour is right**. The other way round, about 395 handlers of
PocketNT have no service in 15254 (classic NtUser/NtGdi).

### How services that are not implemented answer

A failure has to be visible to the caller. The services of ntdll all return NTSTATUS and get C0000002. Those of win32u are of two
kinds: the ones that return NTSTATUS also get C0000002, the ones that return a BOOL, a handle or a count get 0 and error code 120.
Each process logs each service only once, with the name, the parameters and the kind of answer.

There is no ready source for the types: win32k.sys is only a forwarding layer, and the public symbols carry no types.
`kernel/tools/returns.py` infers them from two places: how callers in the system DLLs check the return value (whoever looks at bit
31 has an NTSTATUS), and how the services in win32kbase/win32kmin themselves fail (by returning a status, or by setting an error
code; whatever sign-extends the result is not an NTSTATUS, and none of the 56 NTSTATUS services established from their callers
does that).
The result is in `win32k/returns.cpp`: four families (`NtDComposition*`, `NtDxgk*`, `NtGdiDdDDI*`, `NtRIM*`) plus single names; at
its end the tool lists services where the table and the evidence disagree, of which there are none now.
For 8 there is no evidence; they are treated as the second kind and listed after the table.

### What is really refused on the way to the shell [measured]

In the order of first use, with a screen of 1440 x 2560, until the pages of oobe appear:

| Second | Service | Who | Conclusion |
|---|---|---|---|
| 0.2 | `NtMapCMFModule` | Once in every process | The cache of language resources. `C:\Windows\rescache` is empty in the image; the answer is now explicitly C0000098 (no valid cache). ntdll uses the files on any error, so the result is the same as before |
| 0.5 | `NtTranslateFilePath` | storsvc | Has a fallback |
| - | `NtCreateIRTimer` | broker, Power | Implemented (row 41) |
| - | `NtGdiDdDDIGetDisplayModeList` | dwm | Implemented |
| - | `NtGdiDdDDIQueryProcessOfferInfo` | dxgi | Refused on purpose |
| - | dxgk escape 1034 | d3d | See 07-graphics.md |
| - | `NtCompositorNotifyForegroundChanged` | dwm | See 07-graphics.md |
| At shutdown | `NtSetThreadExecutionState` | wininit | No consequences |

Information classes and request codes: system information classes 0x49 (mshtml), 0x86 (to do with the licences of Store apps; the
kernel does not provide it and answers "not supported"), 0x8F; network 98000012, 98000022; disk 455610D4; SecMgr 22E014. None of
them is on the way "to the picture".

### Implementations that make the caller believe in a success

On 2026-12-26 the services in nt/ that "answer success or pending and in fact do nothing" were gone through once.

Corrected:

| Service | Before | Now |
|---|---|---|
| `NtNotifyChangeKey`, `NtNotifyChangeMultipleKeys` | Answered "pending" and never notified | See the next section |
| `NtFlushProcessWriteBuffers` | Only the calling thread itself went through a memory barrier | `membarrier`, all threads of the process go through one. The garbage collector of .NET depends on it. Android 8 and 9 do not let an app call it, and Linux before 4.14 does not have it: there every thread that runs its program is interrupted by a signal and passes the barrier in the handler (`barrier_in_all`). Test `barrier`, a lock that one thread takes without a barrier of its own: in 3,000,000 rounds it failed never with the signals, and 57 to 111 times without the call [measured, Android 9] |
| `NtSetDefaultLocale`, `NtSetDefaultUILanguage` | Forgotten | Written to the registry, and queries read from there (nt/locale.cpp); 0 makes the "pending" display language take effect. The image has interface resources only for English; the other 15 languages have only input method files |
| WNF states | All empty after a restart; names were numbered from 1 again, so a name kept by a broker service could be given out to somebody else | Bit 10 in the name says that the content is to be kept (80 come with the image), and for names of lifetime 1 the name itself is kept as well; all are in `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Notifications`, with {sequence number, content} in the key `Data` |
| `FSCTL_REQUEST_OPLOCK` (0x90240) | Refused | See "Oplocks" |

Not done yet, in order of importance:

1. `NtSetSecurityObject` for directories, ports and tokens: accepted, not stored; anybody in the session can open them, and there
   is a line in the log. Events, sections, processes and so on are done, see section 21.
2. `FileAllocationInformation` does not reserve space; `NtQueryOpenSubKeys` is always 0.

Formerly listed here and now done: battery and power settings of `NtPowerInformation`, and the network change notification of NSI
0x12001F, see section 17.

Without consequences (nobody ever does these things): audit messages, `NtNotifyChangeSession`, `NtSetUuidSeed`,
`NtLockVirtualMemory`, `NtResetWriteWatch` (always answers "all written", which is the safe answer), timer resolution, processor
set 0xA8, disk priority, `NtAlpcDeletePortSection` and `NtAlpcDeleteResourceReserve` (we keep nothing for them).

### Registry notifications (nt/keywatch.cpp)

The rules come from ntoskrnl 15254 [static], and each one is in the test `regnotify` [measured]:

- Only an **event** can be given; keys have no completion port, and an APC cannot be given together with the "thread agnostic"
  flag either. The form for several keys adds at most one more key. Bits outside of the filter bits, or more than one additional
  key, are C000000D.
- The filter and "include the subtree" are fixed by the **first** call on an opened key; later calls cannot change them.
- Each call notifies once. A change between two calls is remembered: the next asynchronous call answers **0** at once (not 0x103),
  the event is set, the status is 0x10C. A synchronous call answers 0x10C directly, and its wait can be interrupted by an APC.
- Closing the last handle, deleting the key, end of the thread: status 0x10B. The flag 0x10000000 (THREAD_AGNOSTIC of
  RegNotifyChangeKeyValue) keeps it valid after the thread has ended; the status block is not written then. A deleted key:
  C000017C.
- Writing and deleting values is 4; creating, deleting and renaming a subkey and loading or unloading a hive is 1 on the parent
  key; the security descriptor is 2 or 8. **Setting a value to the content it already has is no change**: no notification, and
  nothing is written to the journal.
- Changes inside a transaction are notified only at commit.

How it is done: all processes share one journal anyway. Each process puts a filter of 8192 bits into its own slot that records
which keys it is watching; a writer looks only at these bits and wakes that process only on a hit, and the process then reads the
journal and decides one by one.
There is no polling, and no thread per watch; when a process is killed, its slot goes with it.

### Oplocks (nt/oplock.cpp)

Before AppXDeploymentServer deletes the files of an old package, it asks for an RWH lock: getting it (pending) says that nobody
else has the file open, and only then does it delete. When refused, the file stays on the drive, and every later installation
tries again (3266 times in one run) [static, the count is measured].
The lock is a mark on the host file, kept together with the marks of the sharing modes; it disappears no matter how its holder
ends. Another process that wants to open the file first leaves a mark on it and wakes the holder, then waits for it to answer, to
close or to die.
Different from Windows: it goes down to "none" in one step, not to a lower level first; a writer breaks an RH lock when it opens,
not when it writes. Requests of the old kind (LEVEL_1, BATCH and so on) were not seen in use and are refused. Test `oplock`.

**A race when a handle is closed** (corrected on 2026-12-26): the thread that looks after oplocks holds references to all files
with locks while it looks. If a program closed the last handle at just this moment, deleting the file and completing the request
were put off to that thread, which could delete a file of the same name that had just been created again.
Now `NtClose` waits until it has finished looking, and finishes the file itself. Last item of the test `oplock`: other processes
keep opening another file, 3000 times "delete on close"; before, each run had 240 to 290 requests not completed and 160 to 210
files still there, now both are 0 in 5 runs.

### Refusals that occur often

| Request | Who | Conclusion |
|---|---|---|
| System information class 0x86 | App installation, firewall rules | To do with the licences of Store apps; the kernel does not provide it and answers "not supported" |
| FSCTL 0x900A4 (SET_REPARSE_POINT) | profext.dll, the old-style links when a new user folder is created ("Application Data" and others), 72 at a time | The attributes of the volume say that it is not supported; the refusal agrees with that |
| System information classes 0x8F, 0x91 | cdpusersvc and others | There is no secure boot policy: 80430006; 0x91 answers {0, 0} |
| Disk 0x70224, information class 0x41 of the child process | psmsrv.dll: disk statistics, how much committed memory an app could give up | Only bookkeeping |
| System information class 0x6D, query and set | psmserviceexthost.dll (DcomLaunch): how much the memory compression process uses, and whether it can be taken back [static]; seen once in a run of 900 seconds | We have no memory compression, so a refusal is the truth |
| Setting system information 0x82, 0x38 | services.exe merges identical pages of services; prefetching by sysmain | We have neither |

The same "not supported" is written only once per process, and again with the count at the 10th, 100th and 1000th time
(`PN_REFUSED`).

### Priority of the gaps

| Level | What | Who needs it |
|---|---|---|
| A | `NtMIT*`, `NtRIM*`, `NtMITCoreMsgK*`, the remaining parts of composition surfaces | dwm and Start, for picture and input |
| B | Process information classes 0x20, 0x40; system information classes 0x71, 0x9F, 0x49 (all seen in runs) | Several services; it fails at present but is not fatal |
| B | `NtCreateProcessEx` (WER snapshots), `NtGetNextProcess/Thread`, `NtQueryInformationByName`, `NtSuspend/ResumeProcess`, `NtCancelSynchronousIoFile` | Crash reports, shell, files |
| B | Other levels of `NtPowerInformation`, `NtSetThreadExecutionState`, `NtPlugPlayControl`, `NtSaveKeyEx` (imported by bisrv), `NtQuerySecurityPolicy`, 4 for signing levels | Power, media, code integrity |
| C | `NtRestoreKey`, `NtReplaceKey`, `NtOpenRegistryTransaction` and KTM, mailslots, debug objects, `NtCreatePartition` | A few services |

Deliberately not implemented: `NtFilterTokenEx` returns NOT_IMPLEMENTED and `NtRevertContainerImpersonation` returns UNSUCCESSFUL,
the same as ntoskrnl of 15254 [static].
Known differences in behaviour: named timers and I/O completion ports are visible only within their own process; the `LOCAL\`
alias of NPFS for containers has not been done.

## 5. Startup and services

```
kernel/scripts/vm.sh boot [SERVICE...]     # starts the phone; once stable, lists all services, the three gate states and the number of Linux processes
pocketnt --root DIR --session NAME --boot  # for the app: the same start, no program needed
```

With `--boot` the session host first runs lsass once (only to add the SAM/LSA databases if they are missing; if they are there it
exits at once), then starts `wininit.exe` from the image, which does the rest.
For the services that run once it is stable see `tests/expected/boot.txt`. If the image has never been started, more services run
at the first start; 01-image.md has the authoritative list.

### Number of Linux processes

Android limits the total number of child processes of all apps on a device to 32. [measured, `app` of `tests`, and a measurement
with a sample every 5 milliseconds]
Beyond that, it sorts by the importance of the parent process, then by age, and **ends the oldest first** [static,
PhantomProcessList.java, android16-release]. Our processes have only one parent process, so the first to be ended are the session
host and the oldest services, and all of Windows ends with them.

| | App (`--session`) | `vm.sh boot` |
|---|---|---|
| The kernel's own | 1: the session host; one of its threads starts the processes | 3: launcher, zygote, host |
| Only for observation | 0 | 2: cmd.exe, svctable.exe |
| While sound is playing | +1 `audiodg.exe`, which ends about 30 seconds after the last sound; the thread that plays is in the app's own process (section 26) | Same as left |
| Programs that use Direct3D | Only StartHost.exe, and only with `POCKETNT_GPU=1`: +1 `pntgpu` (with names or `apps` in that variable, for tests: +1 for each such program). Off by default, WARP is used and there is no such process (see 07-graphics.md section 13.13) | Same as left |

All others are Windows' processes (at most 25 with the old image plus PhoneSvc, 24 once stable; for the numbers of the new image
see 01-image.md). So the only way to have fewer processes is to merge or remove service groups of Windows.
At the first start there are at most **28** at the same time (counted as the app does: the host, wininit.exe and the 26 that they
start), while the first app is being installed, at about 27 seconds: AppPreInstaller.exe, hubtilerestorehost.exe (or another
helper program for installing), oobe.exe, RuntimeBroker.exe, dwm.exe, sihost.exe, and 20 service and system processes.
The list was the same in five first starts, with the candidates of 0.5 and 0.6 and with `POCKETNT_FILES` set to `log` and to `on`
[measured: worked out from the start and end of each process in the log, not by sampling]. The processes for sound (and the
graphics card) may add 1 (or 2) more, which leaves a margin of 2 below 32.
The measuring script for the first start counts 32: it has the launcher, zygote, cmd.exe and svctable.exe in addition, four that
do not exist in the app.

Having a thread of the host start the processes is no slower than a separate zygote. Everything needed before and after starting
is prepared before the fork, and the child process makes only system calls, because the host has many threads.

### Process budget (budget.cpp)

If the user has turned off "child process restrictions" in Android, the app passes `POCKETNT_PROCESSES=0`: the kernel neither ends
nor refuses any process. If they are not turned off (the app passes 28, which is also the default):

- **What is counted**: the host and all child processes started by it (or by zygote), including sound and graphics card, plus
  those being started; the same as in the app. The launcher, zygote and first program that are there in addition when starting
  from the shell do not count.
- **When a new process would go beyond the budget**, the **app suspended for the longest time** is ended first: one whose job
  Windows itself has frozen (JobObjectFreezeInformation) for at least 1 second. The whole job ends with status 1, the same as
  PsmpTerminateJobObject of psmsrv.dll does; PSM learns of it from the ordinary message of the job that "there are no more
  processes", and the app starts normally when it is opened again.
- **What is never chosen**: anything not suspended (the app in front, one just resumed); a package that still has a running
  process that is not frozen (background tasks); jobs with a critical process.
- **The app that was in front just now comes last**: it is ended only if this start would be refused otherwise (see below).
- **When there is no app that can be ended**, it depends on which program is to be started:

| To be started | What may be ended | Up to which number | If there is no place |
|---|---|---|---|
| Windows' own tasks, by name: backgroundTaskHost, Groveler, SecTask, SpeechRuntime, UpdateUEFIDb, wermgr | Suspended apps (except the one that was in front just now) | 27, the last place is left to others | Refused after 0.5 seconds |
| Everything else: apps, their helper processes, services | The same, plus smartscreen and backgroundTaskHost that have been idle for 10 seconds | 29 without waiting; after waiting 1.2 seconds the last one, 30 | Waits at most 5 seconds, then ends the app that was in front just now; refused only if there is still none |
| Our service `C:\Programs\W10M\setup.exe` | The same, but it never ends the app that was in front just now | 29 | Waits at most 60 seconds: nobody is watching, but what it was to write to the drive would be lost |

- The numbers are for the default of 28; at most 3 are added, and without waiting the total does not go beyond 29. While a process
  that is ending has not quite gone, it waits up to 3 seconds more. A refusal is STATUS_INSUFFICIENT_RESOURCES (1450) and leaves
  no references behind that were meant for the child process.
- **Why tasks are recognised by name**: they are started by the same service as the programs that the user taps
  (LaunchApplicationSvc, rpcss), and the caller's stack does not show who wanted them [measured]. StorageSense.exe is not among
  them; it is "Storage", which the user opens.
- **Why 1.2 seconds**: an app that has just left the front counts only after it has been suspended for 1 second. Before, a start
  was refused after 0.5 seconds, so while switching between apps the new one was refused.
- **Once a second** the host checks: if the budget is exceeded now and an app has been suspended, it ends that app, or an idle
  helper process if there is no app; if one of the stand-ins in `POCKETNT_CANARY` is gone, the budget is reduced by 3 for this
  session.
- Log: `[process] BUDGET: ended <name> (suspended for n s), m left`, `… ended <name> (idle for n s), m left`,
  `… <name> waits for a place, m run`, `… no app to end, <name> starts all the same, m run`, `… refused <name>, m run`,
  `… Android has begun to end processes of the app, from now on n`.

**What the limit really is** [static, `services/core/java/com/android/server/am/PhantomProcessList.java` of AOSP,
`trimPhantomProcessesIfNecessary`; the rules are the same in versions 12, 14 and 16]:

- The comparison is `MAX_PHANTOM_PROCESSES < count`, default 32 (`ActivityManagerConstants.java`): **32 are still allowed, 33 are
  too many**. The number is that of all apps together, and makers of phones can change the default.
- Only those in excess are ended. They are sorted first by the oom adj of the parent app: the less important an app is to the
  system, the earlier its child processes go. Within one app, **those known the longest go first**. The "younger one first" in the
  source comment is about the sorting; ending starts from the tail of the list.
- So when we are in front, the child processes of background apps go first; when we are in the background and another app is in
  front, ours go first. Among our own, the two stand-ins (`cat`) go first, as they are started the earliest. Of processes
  discovered in the same millisecond, the one with the smaller process number goes first, which is normally them as well.
- The stand-ins count too: normally 28 + 2 = 30, without waiting at most 29 + 2 = 31, the last place 30 + 2 = 32. Then a single
  child process of another app is enough to be too many: one goes, and the kernel then reduces the budget by 3. That is why 30 is
  only the last place.

There is a second path in the same file (`checkExcessivePowerUsage`, every 5 minutes): when an app is in the background without a
foreground service and one of its child processes uses more than 25% of the processor (only 2% after 15 minutes), Android ends
**all** its child processes and the app itself. With a foreground service there is no check [static].

**What it looks like when full** [measured, test drive of the old image, budget 28, with three unrelated programs taking up
places]:

| Scenario | Result |
|---|---|
| Cortana, Get Help, Settings, Storage, draw64, page64, 14 seconds each, two rounds | All opened, Settings did not crash; SystemSettingsBroker.exe waited 2.0 seconds and 0.8 seconds (at that time the last place still took a wait of 2 seconds); only tasks were refused |
| The same six, only 3 seconds each, three rounds | All opened, at most 30 |
| Starting the service W10MApps while all 30 are taken | setup.exe ran after a wait of 6.2 seconds; during this time services.exe still started other services |

**How many there normally are** [measured, test drive with the service grouping of the 0.7 configuration and Wi-Fi added, no
graphics card process; counted as the app does]. The two lines for sound and camera are increments measured separately:

| Scenario | Number | What is added |
|---|---|---|
| Only Start (after 20 seconds and after 150 seconds) | 22, with sound 23 | Sound keeps one process permanently: svchost -k WPAudio |
| While sound is playing, and for 30 seconds after | 1 more | audiodg.exe |
| Wi-Fi page of Settings | 24, with sound 25 | SystemSettings.Phone.exe, SystemSettingsBroker.exe; Wi-Fi itself adds no process, WlanSvc and pntwifi are in netsvcs |
| Notes+ | 23, with sound 24 | The app itself |
| Its file picker | 24, with sound 25 | FileExplorer.exe; the "Choose an app" list adds no process |
| Camera+ open | 2 more | 09-camera.md: 26 before opening, 28 after, with the old service grouping |
| After several apps have been opened | Up to 28 | Suspended apps are kept, and ended only when it is full |

**Apps that are waiting for a result** (27 December). When an app opens the file picker, the camera interface or another app
(LaunchUriForResults) and waits for its result, PSM suspends it after about 0.35 seconds, just as if the user had left it.
Before, when the number of processes reached the budget, it could be the very one "suspended for the longest time" (often the only
one): when it ended, the picker closed with it, and what the user had just tapped was lost.
Windows itself knows who is waiting: for such apps the resource manager uses policies such as `UiFrozenDNK` and `UiPausedDNK`
(DNK: do not kill), chosen by modernexecserver.dll without going through the kernel [static]. All that the kernel can see is **who
was in front just now**:

- PSM gives the job of the app in front 90% of the processor (job information class 15, value {1, 9000}, from the policy
  SoftCapHigh in `SYSTEM\ResourcePolicyStore`); when it leaves the front this is first cancelled, then it gets 1% (Start) or a
  weight {3, 5}, and it is suspended 0.06 to 0.1 seconds later [measured].
- When the picker is opened: FileExplorer.exe gets its 90% first, 0.25 seconds later Notes+ loses it, and another 0.09 seconds
  later it is suspended [measured]. The "Choose an app" list is drawn by sihost.exe, and the app is not suspended then.
- So the rule is simple: the app that was the last to lose its 90% comes last. In the ordinary case of going back to Start, it is
  also the one the user is most likely to open again. If the picker opens yet another app, the rule protects only the one in the
  middle [inferred].

The foreground window of win32k is not used in the phone's shell and cannot be used to decide this.

**When the phone is short of memory** (`POCKETNT_SUSPENDED` not set, or 0; this is what the app passes). When the number of
processes is not limited, Windows keeps every app that was ever opened, suspended, and on phones with little memory Android ends
the whole app because of that. So once a second the host looks at `/proc/meminfo`. The phone counts as short of memory in two cases:

- `MemAvailable` is less than a tenth of the memory (the bound is at least 512 MB and at most 1.5 GB);
- less than a fifth of the swap is free, and `MemAvailable` is less than a third of the memory.

Then it ends the app suspended the longest. The next one goes 3 seconds later at the earliest, when nobody is still about to end,
and only if there is still too little: what an app had is free only a moment after its end.

- Which one is chosen, how it is ended and what the exceptions are is the same piece of code as for the budget above. So these
  stay: the app that was in front last; one that plays in the background, as Windows does not suspend it; one that was suspended
  less than a second ago. It never refuses a start, and it and `POCKETNT_PROCESSES` do not affect each other.
- `MemAvailable` also falls because of other Android apps. Then our suspended apps end as Android's own cached ones do, one every
  3 seconds; what remains is Windows itself, the app in front and the one before it.
- An app may read `/proc/meminfo`: SELinux allows it to every app (`allow appdomain proc_meminfo:file r_file_perms`) [policy of
  AOSP 12, 14 and 16, read]. If it cannot be read, nothing is ended.
- **Why the swap counts** [measured; a virtual machine with Android 16, 6 GB and 3 GB of zram, 14 apps opened, another program
  taking memory]: when a tenth of the swap was left, 900 to 1800 MB were still "available", most of it files that would have to be
  read again; the first bound is 598 MB there. At this tenth Android's killer (lmkd) no longer stops at cached apps. When memory was
  taken very fast it ended the app itself, which was in front ("min watermark is breached and swap is low"), and all of Windows
  with it, before a single suspended app had been ended.
- With the second bound, memory taken at 64 MB a second [measured, the same machine]: Settings ended at 18 % of the swap, the
  calculator 3 seconds later, then 23 % were free and nobody else ended. What an app had was free about a second after its end.
- The bounds are chosen from this one machine. How phones behave, whose swap is often fuller, has not been measured. When
  memory runs out within a second or two, one app every 3 seconds is too slow, whatever the bound.
- Log: `[process] MEMORY: ended <name> (suspended for n s), a of t MB were available, f of s MB of swap`.

**A cap on how many are kept (`POCKETNT_SUSPENDED=n`)**, in place of that. If more than n apps have been suspended for 1 second,
the one suspended the longest ends, until n are left. The app no longer sets it (before 0.7.9: 3 for 4 GB, 5 for 6 GB, 8 for 8 GB
and more).
It counts by job: Cortana takes two (SearchUI.exe and RemindersServer.exe are one suspended job each), so with a limit of 3, only
one other app remains while it is open [measured].
backgroundTaskHost.exe, the host of background tasks, does not count: it is small (about 26 MB), and PSM ends it by itself after
90 to 150 seconds; if it counted, a real app would be ended for it.
Log: `[process] SUSPENDED: ended <name> (suspended for n s), m kept`.

**Why PSM is not left to do it** [static]: the memory monitor of PsmServiceExtHost (RmpMemoryMonitor...) looks only at the amount
of memory, which it gets from the partition information (NtManagePartition class 0) and an event HighCommitCondition
(NtManagePartition class 5 gives it three, and it closes the other two); it picks apps by priority and usage, not by when they
were last used, and it also has a path that restarts the phone. `MaxResidentCCTApplications`, the only count in the registry, is
read in, but no place was found that uses it. To make it act by the number of processes, one would have to give it false memory
figures.
When memory is really short, this path would be the one of Windows itself: turn the phone's MemAvailable truthfully into those
events and let Windows choose. That has not been done yet: the kernel chooses itself, as said above, and creates these events but
never signals them.
The path that "restarts the phone" (RmpMemoryMonitorRebootIfAble) does not in fact restart the phone: it makes the critical
process that it is in, svchost -k DcomLaunch, end with fastfail, and the session therefore starts anew. To get there several
conditions have to hold at the same time: the commit charge has reached the "critical" level; **there is no app left that could be
ended**; bit 0 of the partition's CustomizationFlags is 1 (0x2F in our registry, so it holds);
`HKLM\System\ResourceManager\RebootOnLowCommit` in the registry is not 0 (it also holds without this value, and we do not have
it); and after waiting at most 5 more seconds the commit charge is still not below 89% of the limit. Microsoft's own switch is to
set `RebootOnLowCommit` to 0.

**Helper processes that nobody uses any more and that are still there** [measured, a session of 20 minutes without a limit on the
number; a session with budget 26]. None was found that is kept alive by our kernel (no reference that is not given back, no timer
that does not fire):

| Process | Who ends it, and after how long |
|---|---|
| smartscreen.exe | Itself: exactly 300 seconds after it last had something to do |
| SystemSettingsBroker.exe | Itself: about 10 seconds after its last client has **ended**. While Settings is only suspended it stays (still there after 15 minutes, 14 MB) |
| backgroundTaskHost.exe | PSM: frozen about 0.4 seconds after the task is done, the whole job ended with status 1 after 90 to 150 seconds |
| RemindersServer.exe | Only PSM: in wWinMain it adds a reference to itself that it never gives back; this is how Microsoft wrote it. It is frozen and resumed together with Cortana, and it is there as long as Cortana is (11 to 21 MB) |
| svchost -k wsappx (two) | Themselves: 300 seconds and 600 seconds |
| svchost -k LocalSystemNetworkRestricted, DllHost.exe | Themselves: about 123 seconds, 6 to 8 seconds |
| SpeechRuntime.exe | Cortana wants it when it opens (to wait for "Hey Cortana"), and it is refused when the budget is full; how long it takes to end by itself was not measured |
| A second RuntimeBroker.exe | Never seen |

**Memory without a limit on the number** [measured, virtual machine, WARP]. Eight addresses (Settings twice, Get Help, Cortana,
four demo apps) opened in turn, three rounds, then left alone:

| When | Windows' processes | Total PSS | Of that private | The phone's MemAvailable |
|---|---|---|---|---|
| Start, after 20 seconds | 25 | 629 MB | 360 MB | 4061 MB |
| After the last app | 35 (at most 36) | 1325 MB | 925 MB | 3412 MB |
| 5 minutes later | 32 | 1076 MB | 897 MB | 3314 MB |
| 10 minutes later | 31 | 1059 MB | 891 MB | 3523 MB |
| 15 minutes later | 32 | 809 MB, plus 232 MB swapped out | 658 MB | 3023 MB |

Nothing crashed, and no app was ended. The suspended apps stay all the time (32 to 200 MB each; the largest is Get Help, the
32-bit apps take about 100 MB each), because Windows ends them only when memory is short. They do not grow any more: there was no
new process after the third round, and the private memory of dwm.exe was 60, 65, 65, 65, 63 MB.

**Frames left behind by programs that draw directly** (fixed). Each time a program with its own swap chain (draw64, draw32, that
is every game) was ended, two of its frames stayed in the session, 29.5 MB, held by dwm.exe: after switching apps 32 times it had
grown from 60 MB to 260 MB.
Cause: when a program presents a frame, win32kbase first opens a handle to a composition surface for the window manager and writes
it into the token; whoever takes the token closes the handle. The token enters the queue only when this frame has been drawn. If
the program was frozen and ended in between (which was the case almost every time), the token was gone, the handle stayed in
dwm.exe, and so did the surface and the two frames.
Now the kernel records the handles that were "already given while the token is not in the queue yet" (`early_handles`), and after
the program has died dwm.exe closes them itself (`dcomp/graphics.cpp`). Measured again: after each end only the three frames of
Start remain, dwm.exe 60 → 62 MB. To look into it use `POCKETNT_TEXTURESTATS=1`. A case that is not covered: if a program is still
alive and only loses its device, that surface stays until the program ends.

Test `budget`: the order of ending, a job with two processes, one with a background task, one just resumed, the ones in excess,
the last place, refusal, references given back after a refusal, a stand-in ended, only two suspended apps kept; little memory, with
made-up numbers: when it begins, the pause, the end of it, who stays; tasks are refused first, other starts wait until there is a
place, idle helper processes are ended.

A process that is ended by a signal cannot write to the log itself; the host (or zygote) writes the line
`ended by signal N without a word` when it reaps it. The kernel's own threads no longer block the signals that stand for errors,
so they also have a `[crash]` line when they fail. In Windows its exit code is always C0000005; this number says nothing about the
real cause.

### When the first start is interrupted

PhoneProvisioner writes `ColdBootDone` **after it has requested the installation of the apps and before they are installed**. If
the whole session is killed at that point, pacman does not continue at the next start, and oobe and Start never appear (this was
so with interruptions at second 4, 7 and 11 of about 12 seconds) [measured].
When `WNF_DEVM_PROVISIONING_COMPLETE` is published, the kernel creates the file `config\POCKETNT.SETUP`, which means **"this drive
can be used"**.
**Agreement**: if the app finds `POCKETNT.JOURNAL` but no `POCKETNT.SETUP`, it puts the drive back into the state after unpacking
(measured in the app: 0.6 seconds, without unpacking again).

This moment must **not be postponed** to the end of AppPreInstaller.exe. oobe starts that after the region page, and in the app it
works for several minutes, during which the user may already have made choices in oobe; restoring would delete these choices.
Whoever needs to know that "all preinstalled apps are installed" has a second file for that, `POCKETNT.APPS`. The app uses it only
to decide about the wake lock and the notification, not for restoring.
The rule: AppPreInstaller.exe has ended **by itself** (being ended by a signal does not count), and `AppRepository\Packages` has
the folder of the last app on the list (Settings, 2a4e62d8-...).
It installs in a fixed order and stops at the first failure, so if the last one is there, all those before it have been dealt
with. The exit code is of no use: a normal end is 0x80070002. The file does not promise that every package is there: packages
refused within one item of the list (6, on purpose) do not stop it.

**Our service has the say (from 0.7 on).** There is another case in which an app goes missing: if the registration of an app that
brings its own tile (Settings, for example) is interrupted, the next registration comes upon the old tile and fails once
(0x80070127), and only the one after that succeeds; AppPreInstaller.exe does not run again afterwards [measured].
So the service W10MApps (`C:\Programs\W10M\setup.exe`, 11-apps.md) checks what is missing and adds it, and the kernel waits for
its word. The agreement is two values in the service's own key `Services\W10MApps`:

| Value | Written by | Meaning |
|---|---|---|
| `ChecksApps` = 1 | The image | The service on this drive does the check |
| `AppsComplete` = 1 | setup.exe, before it ends; cleared before the check | The apps on the list are all there, or it still did not work after trying in three starts |

With `ChecksApps` only the service has the say: when setup.exe ends by itself, the kernel looks once and writes the mark if
`AppsComplete` is 1; it does not look at the folder of Settings (that may be the very one that cannot be installed), and the end
of AppPreInstaller.exe does not count either (`AppsComplete` may be left over from earlier at that time). On drives without
`ChecksApps` it is as before: when AppPreInstaller.exe ends, the kernel looks whether Settings is there.
If setup.exe is killed or crashes, or the session is interrupted, there is no `POCKETNT.APPS`; it is looked at again the next time
the service runs. It has three triggers: the installer has ended, Start is ready, an app has been uninstalled.
So if adding the missing apps is interrupted before the user has finished the first setup, the installer no longer runs at the
next start (oobe has already written `AppInstallerCompleted`), and the service runs only when the first setup is done and Start
appears; until then the app's "Windows is setting itself up" lasts up to its own limit (10 minutes) at every start [inferred from
the triggers].
The test `apps` uses cmd.exe in place of setup.exe, and includes one interruption before and one after `AppsComplete` is written.
The real setup.exe (1.3.0-rc1) on a drive that had lost Settings: repaired in about 2 seconds, and `POCKETNT.APPS` was there right
after [measured, once].
The file was seen being written in three complete installations: once in the app (114 seconds, 91 apps), twice in the adb shell.
[measured]

**An interrupted installation can make the system restart once more at the next start** (the svchost of `WPTCBCritical` ends with
C0000409). This is Microsoft's own bug, not the kernel's [measured]:
- pacmanserver keeps the progress of every installation request in StateRepository and `pacman.edb`; at the next start it fetches
  the unfinished requests back (`DefaultActivityContextStore::GetActivityContextFromStore`) and notes "this one was restored".
- For a restored request it first rolls back the step it was at and then executes it, both times with **the same**
  DatabaseInserter object. If the interruption came in the step "write the app into the tile database" (event 0x23), the rollback
  leaves a pointer in the object that it owns alone; when the step is then executed, the object is copied bit by bit twice, and
  the destructor of each copy frees this pointer. In an ordinary installation every step uses a new object and the pointer is
  null, so it never goes wrong (true of all 54 packages and 216 steps).
- The order seen with breakpoints: request fetched back → rollback of 0x23 → execution of 0x23, pointer 30C8AD0 → the first copy
  frees it → the second copy frees it again → ntdll's heap check ends the process. The whole session was killed 26 times on
  purpose in this very step, and 3 times it happened; all those without a rollback were fine.
  **The same bug also shows up as C0000005**: if somebody else already uses that memory after the first free, the destructor of
  the second copy (pacmanserver+166740) fails when it reads the vtable, at +166778; the usual C0000409 is the free seven
  instructions later in the same destructor (+166794) [from comparing the call stacks in the two kinds of log].
  Seen twice, in the tests `net` and `nlm`. Whether a request had been fetched back in these two cases cannot be seen in the log
  [inferred]. The app restarts on exit code 4, the same for both; the retry rule of the tests knows only C0000409 so far.
- How then does a phone bear it [inferred]: it uses the same pacmanserver and ntdll, the kernel has no part in this, and a phone
  would restart too. It is met only if the power fails while the built-in apps are being installed, within those 0.05 to 0.1
  seconds of the about 0.2 seconds per package. The next start after the restart usually does not fetch that request back, and the
  installation goes on (1 time here, 5 times in other interruption tests), but not always, see the next item. No loop was seen,
  nor a drive that stayed broken.
  **It can happen twice in a row**: on 27 December two starts in a row on the same drive ended at the same place (WPTCBCritical,
  C0000409, same pc); a drive copied after the second one started 5 times in a row, all 5 fine [measured; a test was still writing
  to that drive when it was copied, so it is not a clean snapshot]. The cause is only a guess: before that, about six sessions on
  this drive had been ended by force about 20 seconds after their start, and perhaps each interrupted request used up one start
  [inferred]. The app's limit on the number of restarts has to leave room for this.
  **When it rolls back** [proven]: only if the product has been registered before (that is, in an update) is the unfinished
  request fetched back, otherwise it is deleted; and after it is fetched back only steps 20, 21, 23 and 25 to 28 are rolled back
  first. The request of a first installation therefore never gets here, which is why the earlier 61 forced kills that hit this
  step did not bring about a crash.
  **It recovers after the crash** [measured]: from the database of a drive that had crashed, as it was before that start, with the
  registry kept, 6 rounds were replayed. All 6 crashed exactly once (UtkUXPackMan.xml, step 0x23), the two starts that followed
  did not crash, PhoneProvisioner ended normally, and that request was not fetched back again. What Start looked like was not
  checked. The worst case, in which the journal is lost and provisioning begins anew each time, was seen for only one round and
  not carried through.
  Interrupted updates leave apps in state 3 ("being updated"), and not only the one that crashed: there were 38 on that drive.
  Whether they can be opened has not been tried yet.
  **It has not been seen on a drive of the app** [measured]: in a complete first start all 754 steps come before `POCKETNT.SETUP`,
  and after it there are only the 16 steps of Skype, without 0x23; the next two starts of a drive that had finished normally had 0
  steps and 0 rollbacks each. The test drives that crashed did so because the registry journal had been deleted before the start
  and Windows began provisioning from scratch again; in one crash the journal had not been deleted, and why provisioning began
  again that time is not known yet.
- What the app has to do is the rule that it already has: without `POCKETNT.SETUP` it puts the drive back into its original state,
  so there are no requests to restore; for an installation interrupted after `POCKETNT.SETUP` and before `POCKETNT.APPS`, it
  starts the session once more when it meets a "restart".

An earlier complete installation did not write the file: the kernel looked for the folder by `AppRepository\Packages`, and on the
drive the upper and lower case were different.
The paths on C: that the kernel itself needs now all go through `path_on_c()` (fs.cpp), the same case-insensitive lookup as when
programs open files; when nothing is found, it is logged. The test `apps` tries both spellings once each.
A sign that could be used [static]: an AppPreInstaller.exe started without parameters always publishes the WNF state
0x11900B29A3BC5875 before it ends, with a 4-byte HRESULT as data (oobeeng.dll waits for it).
**That alone is not enough** [measured]: on this image a complete run gives 0x80070002 (at the end it looks for the key
`HKLM\Software\Microsoft\ADC`, which does not exist); on a drive where it had been killed once halfway and one app was missing,
the second run also gives 0x80070002.

| Observation | Explanation |
|---|---|
| execmanservice | Needs BrokerInfrastructure to run first: that loads psmserviceexthost.dll → resourcepolicyserver.dll, whose RPC interface execman calls; otherwise 800706D9 |
| BITS | Changes itself to automatic start when it has jobs; after `com.exe` has run, the table shows "auto 1077" |
| Once the task scheduler is up | It starts PhoneProvisioner.exe, DataMigrationManager.exe, `C:\test\netlogctl.exe`, WinsockSec.exe and SecTask.exe automatically |
| lsass asks for a token for session 1 | Not handled, no consequences so far |
| PhoneSvc | It runs even without a modem, and it **must run**: PhoneOm.dll waits without limit for the WNF state 1188063DA3BC3875 that it publishes, and when it is disabled the licence page of oobe hangs with greyed-out buttons [measured]. The telephone functions themselves were not checked |
| AudioEndpointBuilder, Wcmsvc, CDPSvc, WLID2MSA | Cannot run, not analysed (not on the way to Start) |

RUNNING only means that the service has reported that it has started.

Trigger start: the on-demand services in the table are started by triggers, and those for RPC interfaces go through ETW (section
3, row 40) and BrokerInfrastructure. The image keeps 76 triggers of type 6.

### Proposed start types (now in `crates/w10m-image/profiles`)

In the virtual machine the values below were set through the registry journal, and it was started 3 times from the first-start
state: stable after about 7 seconds, 27 services running, no automatic service missing, at most 20 Linux processes, and the system
publishes `WNF_DEVM_PROVISIONING_COMPLETE` by itself; nothing is missing from what PhoneProvisioner writes to the registry,
compared with disabling no service. [measured]

Changed back to automatic (removed from the rule that starts at line 150 of `full.toml`): AccountProvSvc, ProfSvc, UserManager,
StorageSvc, LaunchAppSvc, BrokerInfrastructure, CoreMessagingRegistrar, TaskSchedulerSvc, pacmanservice, execmanservice,
InputService, CryptSvc, FontCache. Schedule stays on demand.

Disabled (none of the services that are kept depends on them, checked by `DependOnService`; only KeepWiFiOnSvc and Netlogon depend
on services among them, the former is in the list too, the latter is on demand and not used):

```toml
[[service]]
names = ["RILAdaptation", "WwanSvc", "WlanSvc", "Wcmsvc", "UtkService", "SmsRouter", "MsgSmsTransportSvc", "icssvc", "WiFiConnSvc", "WFDSConMgrSvc", "KeepWiFiOnSvc"]
start = "disabled"
reason = "phone, SIM, messages over the modem, Wi-Fi and tethering: there is no such device, Android has them"

[[service]]
names = ["bthserv", "BTAGService", "BtConnMgr", "BthAvctpSvc", "BthMAPSvc", "BtServ", "BluetoothPBAPSvc"]
start = "disabled"
reason = "Bluetooth: no radio"

[[service]]
names = ["DiagTrack", "DiagnosticSvc", "wisvc", "FlightingService", "WerSvc"]
start = "disabled"
reason = "telemetry, insider builds and crash reports to Microsoft; WerSvc also starts a process for each crash"

[[service]]
names = ["DebugOutput", "debugregsvc", "TestSirepSvc", "sirepsvc", "PerfXService", "WebManagement", "SshSvc", "IpOverUsbService", "NvManagerSvc", "bmr2monitorsvc", "bmrsvc"]
start = "disabled"
reason = "selfhost: debugging, measuring and control from a PC"

[[service]]
names = ["TrustedInstaller", "wuauserv", "UsoSvc", "DuSvc", "UpdateManagerSvc", "MapsBroker", "Sysmain"]
start = "disabled"
reason = "updates, which this system never gets; map downloads; prefetching from a disk that is not there"

[[service]]
names = ["LanmanServer", "LanmanWorkstation", "IKEEXT", "SharedAccess"]
start = "disabled"
reason = "file sharing, IPsec and connection sharing need network drivers: Android does the network"

[[service]]
names = ["vmicguestinterface", "vmicheartbeat", "vmickvpexchange", "vmicshutdown", "vmictimesync", "vmicvmsession"]
start = "disabled"
reason = "guest services of Hyper-V"
```

- **Do not disable `dmwappushservice`** (the name looks like telemetry, but it belongs to device management): when it is disabled,
  PhoneProvisioner sleeps again and again in `coredpus.dll` → `configmanager2.dll`, and `WNF_DEVM_PROVISIONING_COMPLETE` is never
  published, while the service table looks perfectly normal. Leaving it on demand is enough. [measured] After every change of the
  list of disabled services these gate states have to be checked, not only the service table.
- NetSetupSvc and WSearch are `disabled` already and stay so. MEDIADATASVC (ARM32) was too, until ARM32 programs ran, and is on
  demand now: `ZMediaLib_Client.dll` starts it when a program asks for the media library, and with the service disabled XNA's
  `Media_Initialize` fails with 80070422. Its package says 2, which would start it at every boot. The kernel changes 4 to 3 on
  drives of older images. [measured, virtual machine] It runs in the 32-bit `svchost.exe`, 35 MB (Pss), and uses no processor time
  while nobody asks (test `medialib32`).
- Audio (AudioEndpointBuilder, Audiosrv, PhoneAudioSvc), Dhcp, NlaSvc, CDPSvc and WLID2MSA stay on demand: Start or Settings may
  need them later, which was not judged here.
- PhoneSvc used to be in the list above too, which was wrong (see the table in "Startup and services"). It needs: its original
  start value 2, its dependency on AccountProvSvc, the account `.\WPCRITICAL` with its user folder, and a service group of its
  own, `WPCritical` (one more process); also a region (`Nation` in
  `Control\CommonGlobUserSettings\Control Panel\International\Geo`: without it PhoneUtil.dll writes through a null pointer at the
  first start). The image configuration has been changed accordingly.
- The task scheduler starts a few console programs (WinsockSec.exe, `C:\test\netlogctl.exe`, two DuMigrationProvisioner), which at
  that time all ended with C0000142. The cause is on our side (section 20); they do run on a real phone. They are tools for
  testing and upgrading and can still be removed from the image.

### ALPC: two places where services were misled

- **`NtAlpcQueryInformation` class 3** (AlpcConnectedSIDInformation): the caller gives a SID and asks whether that is who is at
  the other end of the port. If it is, the answer is 0; if not, C00002A0 (STATUS_SERVER_SID_MISMATCH); without a connection,
  C000000D. It used to be refused, with far-reaching consequences: the registration of an app with PSM (RegisterProcess) failed →
  PLM did not get the change to "Running" → the shell went on showing "Loading...". Since the correction Settings, Storage and
  File Explorer show their own content [measured].
  RequiredServerSid of `NtAlpcConnectPort` uses the same check. The server security requirement of `NtAlpcConnectPortEx` is not
  checked yet.
- **Sequence of a message** (context attribute +0x10): counts from 1 for each connection and each direction; requests, datagrams,
  replies, cancellations and close messages all count, connection requests do not. It used to be always 0. rpcrt4 uses the number
  of the close message to tell whether all messages before it have been handled; 0 made it release the connection too early, and
  DcomLaunch crashed once in about 13 starts. Verified with 8 forced ends [measured]. We number when a message is **received**,
  because the other side does not see messages that were withdrawn.
- **When the process of a server is ended, requests without an answer have to be returned** (the other half of row 45). Before, we
  only sent "port closed" (type 5), and the request itself was deleted; an asynchronous call of rpcrt4 ends only when it receives
  **the cancellation message of its own request**, so as soon as a service host died, the calls waiting for it waited for ever,
  sometimes holding a lock: when the host of WlanSvc was ended with a Wi-Fi adapter present, all web requests after that hung.
  When other services were ended (Dhcp, Dnscache, NlaSvc, nsi, Wcmsvc) there was no difference between before and after the
  correction [measured].
  What ntoskrnl does [static, 417B48, 4192B0, 418F00, 392B68, 419578]: when a port is closed or disconnected, every request of a
  client that has no answer yet is returned to its sender, whether the server had received it or not, with type 12 (LPC_CANCELED),
  data 0, total length 0x28 and the sender's own MessageContext; a thread waiting inside the call is simply woken, without a
  message; views, handles and security contexts are released before that; type 5 arrives last. Messages that did not want an
  answer in the first place (flag 0x200) are not returned.
  The same goes for clients that are not connected yet: the connection request is returned with type 12, and rpcrt4 ends this
  connection attempt with 1722 (server not available). Before, when a server had received a connection request and ended without
  an answer, a connection that waited did so for ever, and one that did not wait got no message [measured].
  When a request carries handles of files or pipes, the sender's process keeps a copy for the receiver; when the request is
  returned, the sender closes it itself (`let_go`). Before, it stayed open for ever, and the other end of the pipe never saw the
  end.
  All of this is in the test `port`: a server process is ended, with one client for each way of waiting, and numbers, contexts,
  number of notifications, memory and pipes are all checked [measured]. One thing was not compared: when a waiting connection
  fails, we answer C0000041; the real kernel answers that only when the server refuses, in other cases it is the result of the
  wait.
- **`ping` is another matter**: if the host of nsisvc is ended while it is running, it still waits for ever [measured, three
  times; it goes on when the host is not ended]. After iphlpapi has sent the request, it waits without limit for an event [static,
  IcmpSendEcho2Ex] that only a notification passed on by the NSI service sets. The host is restarted at once, and the kernel's
  answer is received by the new service, but the registration of `ping` is in the old one; it receives types 12 and 5, yet nsi.dll
  does not register again [trace]. A real phone is most likely the same [inferred], because both the wait without a time limit and
  the missing new registration are Microsoft's code.

### Product type bits

`KUSER_SHARED_DATA.SuiteMask` is now computed from `ProductOptions\ProductSuite` and is 0x10110, in which 0x10000 is PhoneNT.
mshtml chooses the phone's way of composition by this bit (dcompm.dll, without registering a window of its own); without it the
text of the licence page of oobe is empty. The other half of the cause was textures shared through global handles, which are now
implemented. [measured] The text is now displayed.

### Processor features

Programs ask with `IsProcessorFeaturePresent` what the processor can do; the answer is a table at 0x274 of `KUSER_SHARED_DATA`.
Before, this table was fixed and did not look at the actual processor. Now it is filled in as ntoskrnl of 15254 does (0x698ce4)
[static]:

| Number | When it is present |
|---|---|
| 2, 12, 18, 19, 23, 24, 25, 27, 29 | Always: every ARMv8 processor has them |
| 30 (AES, PMULL, SHA1, SHA2) | When all four are there, according to the HWCAP that Android gives |
| 31 (CRC32) | When it is there |
| 26 (external cache), 34, 43, 44, 45 | Not present: the kernel of 15254 does not set 26, the others exist only in later versions of Windows. 34 and 43 to 45 are given by HWCAP only on a Windows that is not the phone's |

Claiming too much is worse than claiming too little: bcryptprimitives.dll asks for 30, and on "yes" it uses the AES instructions
[static]; if the processor does not have them, the program ends with an illegal instruction. Release 0.6 still has the fixed table
and would do this on a phone without AES instructions [inferred, there is no such device to try].
The test `cpu` prints which of 0 to 63 are reported as present; in the virtual machine they are 2 12 18 19 23 24 25 27 29 30 31.

## 6. Disk

One GPT disk, whose layout is `kLayout` in `src/fs.cpp`; from it `nt/disk.cpp` answers all requests about geometry, layout,
extents and partition information, and `nt/pnp.cpp` lists the interfaces:

| Partition | GUID | Content |
|---|---|---|
| 1 DPP | `{504e5400-…-000000000001}` (made up by us) | `C:\DPP` |
| 2 EFIESP | `{8183040a-8b44-4592-92f7-c6d9ee0560f7}` | `C:\EFIESP` |
| 3 MainOS | `{a76b8ce2-0187-4c13-8fca-8651c9b0620a}` | `C:` |
| 4 MMOS | `{27a47557-8243-4c8e-9d30-846844c29c52}` | `C:\MMOS` |
| 5 Data | `{504e5400-…-000000000005}` (made up by us) | `C:\Data`, a mount point (with a reparse point) |

- Disk GUID `{ae420040-13dd-41f2-ae7f-0dc35854c8d7}`. The GUIDs of EFIESP, MainOS, MMOS and the disk come from the image's own
  files.
- `\\.\PhysicalDrive0`, `Harddisk0PartitionN`, `HarddiskVolumeN` and the interface paths can be opened; there are no sectors,
  reading and writing return INVALID_DEVICE_REQUEST.
- The earlier statement that "StorageSvc 80070FA0 is because there is no disk" was only half right: it was also because an empty
  interface list was answered in the wrong way (row 14 of the table).

### Paths do not lead out of the given drives

Up to 0.5 the kernel took the whole `/` of the host as drive Z:. In the app it was just not listed; by name it could be opened all
the same, so any program could bypass the file rights and read and write the app's private files: the registry journal, reached
from outside the drive, the copies of images, the kernel log, and the memory of other processes under `/proc`. Now this drive does
not exist by default, and only `--host-drive`, meant for development, brings it back; the app does not use it, and the tests use
it only for checking the option itself and for drives put together with links (`apps`).

Checked item by item [measured: test `outside`, one run each as ordinary user and as SYSTEM; reading, writing, creating files and
folders, querying attributes, opening folders, moving files of C: there]:

| Way | 0.5 | Now |
|---|---|---|
| Z:, through `\??\`, `\DosDevices\`, `\GLOBAL??\`, `GLOBALROOT`, and without a prefix | Works | There is no such volume |
| `\Device\HarddiskVolume9`, `Volume{504e5400-…-09}`, directly or through `GLOBALROOT` | Works | There is no such volume |
| `..`, `/`, from various folders and volumes, with folder handles as the starting point, up to 12 levels | Does not work: stops at the root of the volume | Same as left |
| Names with a character of value 0: `C:\..` followed by a 0, of which the host sees only `..` | **Works**: the folder that holds the drive can be opened and listed, but nothing further down | C0000033 |
| Reparse points, symbolic links and hard links made by the program itself | Cannot be made | Same as left |
| Drive letters made by the program itself (`\??\Q:` pointing elsewhere) | Can be made, but are not looked at when files are opened | Same as left |
| Symbolic links that the host has put on the drive | Work | Lead only to places inside the drives, otherwise C0000022 and a line `a link leads out of the drives` in the log |
| `\Device\PhysicalMemory` | Does not exist | Same as left |

- The host is asked for the real path only when a symbolic link is passed on the way; an ordinary open makes no additional system
  calls.
- `--drive D=folder` is as before: programs can get to whatever folder is given by the person who starts the kernel.
- What the kernel itself opens outside the drives (`security.bin`, `signed.tsv`, copies of images, logs, `/proc`) never goes
  through a path that a program could name.
- Programs no longer have any file path to the memory of another process. The ways that remain are calls such as
  `NtReadVirtualMemory`, for which the process has to be opened first, subject to its descriptor and protection level. The shared
  memory of the session is mapped into every process; that is not a path and is not changed by this: malicious code that bypasses
  the kernel's system calls still cannot be stopped (section 24).
- The files, the journal and the index of the registry are **inside** the drive (`C:\Windows\System32\config`), so this section
  does not cover them; the file rights do (section 24).

## 7. Tokens

- Token = a small state within the session + an unchanging **Identity** record (user, groups, capabilities, package SID, security
  attributes, integrity level); the latter is shared by content, and only its number is passed between processes.
- Done: `NtCreateLowBoxToken`, `NtFilterToken`, all query classes, security attributes (`WIN://SYSAPPID` and others), the rules of
  `NtAccessCheck` for containers and restricted tokens, AppContainer numbers that are stable within each session.
- `token.exe` creates one through the system call and one through `CreateAppContainerToken`, reads everything back, and then
  starts a process with each that examines itself.
- Access checks are **only in `NtAccessCheck*`**: the kernel does not check rights when it opens objects. PrincipalSelfSid of
  `NtAccessCheckByType*` replaces S-1-5-10.

## 8. Job objects

Lengths, flags and error codes follow the rules of ntoskrnl (the table in `nt/job.cpp`). Classes that are not implemented return
INVALID_INFO_CLASS and are logged; they no longer succeed silently.

- In effect: limit on active processes, ending on close, nesting, completion port messages with filter (default 0x3FFE) and
  counts, **freezing**, accounting (added up from /proc of the living members).
- Only stored and read back: CPU rate, I/O rate, notification limits, background flag, energy tracking; memory and time are
  limited by Android. The memory limit and the notification limits are likewise only stored, and nobody checks them; this is a
  decision, not an omission.
- Freezing: the threads of the member processes stop at the boundary of a call, the same as being suspended, without SIGSTOP
  (which would stop them while holding shared locks). A frozen process can still be ended.

**Messages of the completion port got lost** (corrected on 2026-12-26): for every job with a port, a thread of its own puts the
messages into the port's queue, and this place did not take the queue's lock. Several jobs of the same app (the resource manager's
jobs are nested) send messages at the same time when the app starts or ends, so there was one message too few, or an additional
one with key 0. [measured] PsmServiceExtHost uses the key as a pointer, and `svchost -k DcomLaunch` ended with C0000005; it is a
critical process, so the whole session started again. Seen once, at second 65 of the first start.
That the key was 0 is proven by the crash address; that this one case was caused by the race is an inference. The second half of
the test `job` has 6 jobs send messages to one port at the same time: two builds of the kernel without the lock failed all 5 times
each, two with the lock passed all 20 times in total.

## 9. How processes end and die

The kernel's state lies in shared memory and is changed there by each process directly, so a process that disappears halfway
leaves half-changed data behind (DESIGN.md 3.7a). What is done:

| Part | What it does |
|---|---|
| `calls.hpp` | Every thread has a record in the session's memory: the system call it is in, whether it is waiting, which session locks it holds. `Waiting` marks waits in which a thread can be ended safely; `Waiting::Return` is for code that has to give back references first (win32kbase) |
| Locks (win32k/session.cpp) | The lock word is itself the thread number of the owner, so there is no moment at which it is "locked, but nobody knows by whom" |
| `ke::end_process` | The only way to end another process: leave a request in the target's slot and wake it; it then stops all its threads at the edge of a call by itself and exits normally. NtTerminateProcess, the end of a job, closing a console and shutting down all go through here |
| `deaths.cpp` | A dedicated thread of the session host. Every process keeps a socket open to it; when that breaks, the process is dead, no polling is needed. It first releases the locks of the dead process, then cleans up objects and windows, and then calls whoever registered with `on_death`, telling them "whether it was in a call, which call, which locks it held" |
| Critical processes, critical threads | `NtSetInformationProcess` 0x1D, `NtSetInformationThread` 0x12; whoever sets it must have SeDebugPrivilege (otherwise C0000061). When such a process ends, in whatever way, the whole session ends with "start again", and the log has the line `WINDOWS HAS TO START AGAIN: the critical process N has ended with 0x… (…)`. An orderly shutdown does not trigger it. Those that are in fact set: wininit, services, DcomLaunch, WPTCBCritical, LocalServiceNoNetwork, sihost |
| Death while holding a session lock | The data may be only half changed: Windows also starts again, and the log says which locks. The "death inside a call" of DESIGN 3.7a is thereby narrowed to "holding a session lock when it dies, or inside the DirectComposition driver" |
| Normal end and locks | The last thread first declares "I am the last one" and then looks whether another thread has registered a lock; the other threads first register "about to take it", then look whether there is a last thread, and only then take it. Before, they looked after they had taken it, and the process could disappear before the lock was put back: nothing was damaged, yet the session started again. "About to take" and "holding" are registered separately, and only the latter counts. [measured] Test `leave` (60 programs end normally while four other threads keep setting the events they have open): with that moment artificially lengthened, all 30 sessions started again before the change and 0 of 30 after it. Without lengthening, the number depends on the load: before, 8/100 while apps were being installed, 1/50 in a control with the same load, 0/60 when idle; after the change always 0. It happened once while the preinstalled apps were being installed, and interrupted the installation |
| The host itself dies | One thread of every process watches it and exits at once; no process at all is left behind [measured] `app` |
| Still not ended after 5 seconds | SIGSTOP, look at the records; if no thread is in a call, SIGKILL, otherwise SIGCONT and try again later |
| Who ended it | In the log with `-v`, written by the side that did it: `[process] ends <process number> with 0x…`, `[job] ends every process in the job … with 0x…`; a process that ends itself with a status other than zero writes `[process] ends itself with 0x…`. After that come the callers (`module+offset`, nearest first); `tools/symbolize.py` gives the function names. A status of 0xC0000000 or above has another line, `terminating with`, which is written even without `-v`. Members that end because the last handle of the job was closed do not have this line, only their own `exit status 0x0` |

The SIGKILLs that remain: the one above, and three uses of `PR_SET_PDEATHSIG`, which only take effect when the launcher or the
host itself dies first; by then the whole session is over. Pressing Ctrl+C twice in a row in the console also exits directly (the
app has no console).

[measured] Random SIGKILLs during `ends keep` (before the rule "death while holding a lock means starting again"): 1,071 in 180
seconds, and every session survived; in 20 of them the dead process held a session lock (6 times the registry lock), which was
released by the host or by the next one waiting for it.
- Looking only at "in a call" means nothing: the test processes enter the kernel all the time and are nearly always in some call;
  only death while holding a lock says that data may be incomplete.
- Registry journal: a process can die in the middle of a `write` and leave half a record, and everything after it could then never
  be read again. Now `end` only points to the last complete record, the next writer first cuts off whatever follows it, and it is
  also checked once at the start of a session; readers no longer need the lock. `run.sh journal` checks both cases. [measured]
- The order in which a dead process is cleaned up: first record "has ended" and the exit code, then let go of its objects, and
  only at the end wake those who are waiting. Asking anything of a process that is ending (a mapping, a handle, the context of a
  thread) gives C000010A; before, someone would now and then still get an answer just before its last step and then find that it
  was gone. Test `remote`.
- The data structures themselves are not checked: death while holding a lock always means starting again, without trying to judge
  whether anything is damaged.
- If `TerminateThread` happens exactly while ntdll's loader is initialising that thread, the process will later wait forever in
  `LdrpDrainWorkQueue`; real Windows does the same.

## 10. Regression tests

```
kernel/tests/run.sh            # compares with tests/expected; you can name only some of the tests
BUILD=… DIR=… kernel/scripts/vm.sh push; DIR=… kernel/tests/run.sh   # another build, another folder on the device
```

boot (the table of services and the state of the gates), app (the way the app starts it: the kernel has only one process, programs
ended by a signal have a log, no process is left after the host dies, lsass does not spin, somebody looks after the registry
index), port (the release of ALPC data views, requests not yet received when the connection breaks, requests returned when the
server process is ended), remote (mapping into another process), link (registry links), full (disk full), net (section 15), wfp
(the device of the firewall rules: saving, committing, refusing requests it does not know, 06-provisioning.md section 8), trace
(ETW), critical (critical processes), protect (protected processes), jit (code generated at run time: memory with the "jump
targets" flag and function tables that grow, used by the script engine chakra.dll), m4, quota, torn, gpu (graphics), trap (exceptions,
APCs, callback frames), stack (growth and exhaustion of the stack), wait (an event releases everyone waiting), window (MinUser
windows), messages, queue, touch (08-input.md section 7), dwm (07-graphics.md), disk, cpu (the features of the processor, section
5), outside (paths do not lead out of the drive, section 6), position (several processes share one file position, section 3), path
(the environment variables of the first start), token (including raising the integrity level), hive, keys, regnotify (registry
notifications), cells (opening and closing objects of the same name again and again, see section 23), oplock (opportunistic
locks), states (WNF states kept across a restart, two sessions), phone (section 17, three sessions), nlm (the state of the
network, section 17), devquery, devices, devrace (section 19), camera (09-camera.md), consent (section 21, apps cannot answer for
the user), names (the answers when an object exists already), apps (the condition for `POCKETNT.APPS`), poplist (retries of the
lock-free list), quirk, transaction (registry transactions), journal (half a record, a transaction only half written), index and
regrace (section 22), job (including several jobs sending messages to one port at the same time), budget (the process budget,
section 5), com, console (section 20), security (section 21), rights (section 24), stranger (section 15, from the address of
another device; needs root, only on the test machine, skipped when there is none), ends (ending busy processes, threads and jobs
again and again), leave (a program ends normally while other threads are still setting its events, section 9), killed (random
SIGKILL). While they run, the registry journal is moved aside so that they start from the image as it is, and it is put back
afterwards.
`run.sh` does not push the kernel, run `vm.sh push` first; when the kernel on the device is not the same as the one in `BUILD`, it
writes a line with a note.
When a test fails, `run.sh` saves the log of its last session next to the output as `<name>.log` and prints the path.
`boot` starts again in one case only, at most twice, just as the app does: the session ended with 4, and the log says that it was
C0000409 of `WPTCBCritical` (the pacmanserver of section 5). The tests all end their sessions by force, so the next start may take
up an install request that was not finished [inferred: the two earlier failures that left no log were like this]. The logs are
saved as `boot.first.log` and `boot.second.log`, each with a line of explanation next to the result; "start again" for any other
reason counts as a failure.
`boot` waits until AntiTheftSvc runs, at most 100 seconds: only the last program of the first start, oobe.exe, asks for it, and 45
seconds are not enough when the host machine is busy [measured, 4 times out of 12]. So use a new drive; on a drive that has been
set up already nobody asks for it, the test waits until the very end, and the result is different too.
`boot` does not compare WinHttpAutoProxySvc and CDPSvc. CDPSvc is only asked for about 35 seconds after the start, so it may or
may not be there when they are counted (on one virtual machine it was there every time, on another never) [measured].
WinHttpAutoProxySvc runs only when a service in netsvcs sends an HTTP request during that time, which differs from start to start.
The one that sends the request is probably FlightSettings.dll [inferred, from the order of loading].
After a change to how the image starts its services, look at the result first and then update the expected values with
`run.sh --accept boot`. Things in the log such as a wait of 2 seconds for a lock, or threads still waiting in a call at the end,
also count as failures.

## 11. Debugging switches

All are environment variables or command-line options and **off by default**; only `POCKETNT_JOURNAL_LIMIT` pretends a state:

| Switch | Effect |
|---|---|
| `-v`, `-vv`, `-vvv` | How detailed the log is |
| `POCKETNT_TRACE=dwm.exe,…` | Raise the log to `-vv` for these programs only; a word from the command line will do as well, for example the name of a service group |
| `POCKETNT_HRTRACE=dll,…` | Record the failed HRESULTs returned inside these DLLs |
| `POCKETNT_BREAK=dll+rva,…`, `POCKETNT_BREAKMEM` | Record the registers (and memory) when execution reaches that place |
| `POCKETNT_BREAKTEXT=1` | At breakpoints also write out the text that registers point to. `POCKETNT_BREAK=kernelbase.dll+112d90` (OutputDebugStringW) together with this shows all the text that programs write to the debugger, including the failures, source files and HRESULTs that Microsoft's own code records [measured: 189 of them in one start of 25 seconds] |
| `POCKETNT_ETW=GUID,…` | Write the ETW events of these providers into the log; ZTrace is f0febce4-5f0a-4cd8-b14c-7f04b2f57f9e. Look up names with `tools/etwnames.py` |
| `POCKETNT_ALPCDUMP=text` | Record the contents of ALPC messages of ports whose name contains this text |
| `POCKETNT_STACK=NtXxx` | Record the call stack of this system call; resolve it with `tools/symbolize.py` |
| Send SIGUSR2 to a thread | Record its call stack in the kernel and in the program; for finding out where a program is stuck |
| `POCKETNT_LOGTIME=1` | Write the time before every line of the log |
| `POCKETNT_LOG_LIMIT=bytes` | With `-v`, stop writing details once the log has this size; errors are still written. The first time details are left out, the line `[log] THE LOG IS NOT COMPLETE from here on` is written. Refusals of file rights are not subject to it, they have a limit of their own (section 24) |
| `POCKETNT_GFLAGS=2`, `POCKETNT_GFLAGS=NAME.exe:2` | ntdll's global flags, for all programs or only for those whose path contains NAME.exe; 2 makes ntdll's loader say what it is doing (`NtQueryDebugFilterState` lets it through accordingly), 0x70 is heap checking |
| `POCKETNT_OFFLINE=1` | Send no data at all to other devices and look up no domain names; every attempt is written to the log (`[net]`, only visible with `-v`). Programs get "network unreachable", loopback addresses work as usual. For trying out programs one does not know |
| `POCKETNT_ZONE_LATE=milliseconds` | Only for the test `phone`: the first program of the session learns this much later that Android has changed its time zone (section 17) |
| `--host-drive` | The whole `/` of the host becomes drive Z:, bypassing all file rights (section 6) |
| `POCKETNT_NET_OPEN=1` | Remove the protection of section 15, sockets accept other devices |
| `POCKETNT_SECURITY=log` | The refusals of section 21 are only written to the log, the object is opened all the same |
| `POCKETNT_FILES=off`, `log`, `on` | The file rights of section 24. **When it is not set**: apps changing C:\Windows and C:\Programs are really refused, the rest is only logged; with `log` everything is only logged. `off` removes the mark of the drive, and that drive is not checked any more from then on |
| `POCKETNT_INDEX=0`, `check`, `every=bytes` | Section 22: do not use the index; every process compares the index with the whole journal (some seconds slower); make the index again whenever the journal has grown by this much. The last two can be combined with a comma |
| `POCKETNT_CHECKCALLS=1` | Compare before and after every system call whether the kernel has damaged the callee-saved registers, or the registers that the callers up to eight levels above have saved on the stack (`src/callcheck.cpp`, see 04-arm32.md); very slow |
| `POCKETNT_JOURNAL_LIMIT=bytes` | Only for the test `full`: treat the disk as full once the registry journal has this length |
| `POCKETNT_SOUND=file` | Only for tests: the host of the session takes the played sound away at the speed of a speaker and writes it to this file (16 bit, stereo, 48000 Hz, no file header). With neither this switch nor the app, the plug-in takes it away itself by the clock; nobody hears it, and programs play as usual |
| `POCKETNT_SUSPENDED=count` | Not for debugging, set by the app: section 5, how many suspended apps are kept at most; not set or 0 keeps them all until the phone is short of memory |
| `POCKETNT_MEMINFO=file` | Only for the test `budget`: read this file in place of `/proc/meminfo` |
| `POCKETNT_PROCESSES=count`, `POCKETNT_CANARY=PID,PID` | Not for debugging, set by the app: the process budget of section 5, default 28, 0 for no limit; the processes that the app starts first and leaves for Android to end first |
| `POCKETNT_SIGNED=file` | Use another list of protected processes, see 01-image.md |
| `POCKETNT_SCREEN`, `_SCREEN_SIZE`, `_INPUT`, `_GPU`, `_WATCH`, `_APISET` | For graphics: screenshots, size, input file, graphics card, pixel tracking, API set redirection |

`POCKETNT_ROOT` is the same as `--root`; `POCKETNT_ACCOUNTS`, `POCKETNT_SESSION`, `POCKETNT_SHARED_IMAGES` and
`POCKETNT_THEME_LOADER` are passed by the kernel itself to its child processes, do not set them by hand.

## 12. Open

1. Nothing in this note has been verified inside the app's sandbox. [not verified]
2. `Path` now and then has only the user part left (seen 2 times in 8): not reproduced since (24/24 correct at the first start,
   and every regression run checks it again). If it comes back, the log has "[boot] no environment in …".
3. When the clock is changed, timers already set to an absolute time are not computed again; programs in Windows cannot change the
   clock either (refused).
4. PSM suspends and resumes apps by freezing their job [inferred]; there is no real app yet to try it with.
5. The gaps of level B in section 4.
6. Auto-reset events: when one is reset immediately after being set, possibly not a single waiter is released (Windows would
   release one). No program has been seen to use them like this.
7. The registry journal only grows during a session and is compacted at the next start (writing without pause for 240 seconds in a
   test brought it to 1 GB). New processes no longer read it from the beginning, see section 22.
8. dwm ended twice with 0xE0464645, and the system started again because of it (while apps were being started over and over). What
   is certain: the main thread of the phone shell inside dwm received an answer from an ALPC port, then recorded a failure, and
   uixrender.dll's own `FailFastExceptionFilter` ended the process [static, from the call stack]. What failed is not known: the
   text went to the debugger and is not in the log. If it happens again, record it with the method of section 11.

## 13. Facts for the other parts

- C: needs the empty folders `EFIESP`, `DPP`, `MMOS` and `Data`; the BCD is in `EFIESP\efi\Microsoft\Boot\BCD` and is provided by
  the image.
- The device's file system is case-sensitive, that of macOS is not: what looks like one folder on the host machine may become two
  after unpacking, `MICROSOFT` and `Microsoft`.
- The product policy value `Kernel-OneCore-DeviceFamilyID` = 4 (phone); PocketNT reads the image's ProductPolicy directly, nothing
  has to be done.
- All changes to the registry are in `config\POCKETNT.JOURNAL`; the hive files are never rewritten. Hives loaded by programs are
  recorded there as well. `POCKETNT.INDEX` next to it is only its index and can be deleted at any time; leave it out when making
  images or backups (section 22).

## 14. Building and running

```
kernel/scripts/build.sh                      # the output is in work/build/kernel; OUT=folder puts it elsewhere
kernel/scripts/vm.sh root                    # installs work/rootfs/core/c to /data/local/tmp/kernel/core
kernel/scripts/vm.sh push
kernel/scripts/vm.sh run -v cmd.exe /c ver   # -vv records every system call; --system runs as LocalSystem
kernel/scripts/vm.sh log
kernel/tests/build.sh push                   # the test programs, installed to C:\t
VARS="POCKETNT_HRTRACE=storsvc.dll" kernel/scripts/vm.sh run -v --system cmd.exe /c 'C:\t\services.cmd StorageSvc'
```

Tools (`kernel/tools`): `syscalls.py` compares the coverage, `classes.py` scans the information classes, `ssdt.py` finds services
in an ntoskrnl without symbols, `layout.py` takes structures from a PDB, `disasm.py` disassembles with symbols, `symbolize.py`
resolves the addresses in a log, `journal.py` lists the registry journal, `apiset.py`, `fetch_symbols.py`.

## 15. The protection of sockets (nt/netguard.cpp)

Windows relies on its firewall to keep out the other devices on the network. Here the firewall service does run, but its rules
have no effect on sockets (the WFP device only stores them), so the socket layer protects by default:

- A listening TCP socket only accepts connections on the loopback interface, as if it were bound to 127.0.0.1; seen from another
  device, the port does not exist.
- A UDP socket only receives datagrams from this device, and answers from peers it has sent something to. Any device may answer
  queries to a multicast group (5353, 5355), but only "answers" are received, not questions from others.
- Programs cannot tell the difference: `getsockname` still gives the address they asked for. Outgoing connections are not
  affected. When a socket is handed to another process, the rules go with it.

The Linux kernel does this (binding to an interface, a packet filter program on the socket); we do not check packet by packet.
Before Linux 5.7, binding to an interface needs a privilege; there we fall back to refusing in accept, and the port is visible
[static, there is no such device to try it on].
Test `stranger` [measured]: two extra network namespaces are made on the test machine and connected with a pair of virtual network
cards; "the other device" is 192.0.2.2. TCP (IPv4, IPv6) is refused throughout, and UDP that was not asked for is not received;
answers from a peer that was asked, outgoing connections and the device's own connections to itself all work.
Done again with `POCKETNT_NET_OPEN=1`, everything gets through, which shows that the test really can see the difference. The test
machine's own network is not affected.

The `bind to 0.0.0.0:135: Permission denied` in the log of every start is rpcss: Android does not let apps use ports below 1024.
RPC within the device goes over ALPC, so this has no consequences.

## 16. When data reaches the disk

First, two things have to be kept apart. **A process is killed** (including Android killing all processes at once): data already
written is in Linux's page cache; it is not lost and its order does not change; a single very long write may be only partly
completed, broken off at a 4 KB boundary.
**The power fails or Linux restarts**: only data that has been synced is guaranteed.

| What programs rely on | What is done now |
|---|---|
| `FlushFileBuffers` (`NtFlushBuffersFile`, `Ex`) | Really syncs; failures are reported. Before, `Ex` only answered success |
| `FILE_WRITE_THROUGH` | Opened with O_DSYNC |
| `NtFlushKey` | Checks the handle first, then syncs the registry journal |
| Registry transactions | The journal first gets a record "the following N bytes only count together"; after an interruption either all of it is there or none; before, only half might be restored |
| A single registry record | Half a record is cut off at the next start |

The start has not become slower (oobe appears after 4.5 to 5.0 seconds, before after 4.5 to 5.6 seconds).

**The order of mapped views and `NtWriteFile`**: both use the same page cache and see each other's data at once; killing a process
does not change the order. When the power fails, the parts that were not synced have no order, and that is so on Windows too.
`FlushViewOfFile` (`NtFlushVirtualMemory`) really writes to disk with `msync` and reports every error (before, only EIO);
`FlushFileBuffers` also covers pages changed through views, which is more than Windows guarantees.
The exception is copy-on-write pages: ESE changes single pages of its database to PAGE_WRITECOPY, and these changes must not get
into the file. Before, they did, and after a kill the database was damaged for good; this has been corrected in vm.cpp (test
`view`).

**SQLite's `-shm` file** [static]: the locks are Linux's open-file-description locks, which disappear with the process, so no lock
is left behind without an owner. After the session has been killed, the next program to open the database gets the lock
exclusively, truncates `-shm` to 0 and rebuilds it from the WAL.
A file that has a section or a view can no longer be shortened (STATUS_USER_MAPPED_FILE, the same as Windows); before, this
succeeded, and another process that then read its view got SIGBUS.

### When the disk is full

The principle: **better an error than a silent loss.** [measured] `full`

| Case | Before | Now |
|---|---|---|
| No room for the registry journal | Half a record is cut off, so nothing is damaged; but **the program got success**, only the program itself could see this change, and at the next start it was gone | Space is asked for before the change; if there is none, the answer is STATUS_NO_LOG_SPACE (error 1019) and the change does not happen; a transaction is withdrawn as a whole. The journal always keeps 4 MB in reserve, so work can go on for a while after the disk is full; the log has a line `THE DISK IS FULL` |
| Only part of a write to a file fits | Success, with a smaller number of bytes | STATUS_DISK_FULL |
| Making a file longer (`SetEndOfFile`, `CreateFileMapping`, `NtExtendSection`) | Always succeeded and gave a hole; when the process later wrote into the view, it got SIGBUS | The space is taken at once, and if there is not enough, it is STATUS_DISK_FULL; except when the program has declared the file sparse with FSCTL_SET_SPARSE |
| A page in a view cannot be written | Access violation | STATUS_IN_PAGE_ERROR, which SQLite and ESE handle |

When `POCKETNT.SETUP` cannot be created, there is only a line in the log; the app will restore this drive next time.

**Known gap**: files with `FILE_DELETE_ON_CLOSE` are left behind when the whole session is killed; the same happens on Windows
when the power fails.

So the order that SQLite and ESE assume does hold. The problem after an interrupted app installation is not a damaged file, but
that pacman does not go on, see section 5.

## 17. States that Android provides: battery, network, time zone, Wi-Fi

The app tells the kernel with five kinds of lines, over the same channel as touches (08-input.md); the format is in
`src/phone.hpp`:

| Line | Contents |
|---|---|
| `B <percent> <plugged in 0/1> <charging 0/1>` | A percentage of -1 means that there is no battery |
| `N <kind> <metered 0/1> <validated 0/1> <interface name or -> <sequence number>` | The kind `none` means no network; any difference from the previous line means that the addresses may have changed |
| `Z <place>` | Android's time zone, such as `Europe/Berlin`; sent once more when the clock is changed |
| `W <on 0/1> {<in use> <security> <dBm> <MHz> <name, hexadecimal>}…` | The Wi-Fi networks around, the one in use first. The names are not written to the log |
| `C <cards> {<in service> <roaming> <bars 0–5> <radio> <MCC and MNC or -> <name, hexadecimal, or ->}…` | The SIM cards, see below. The operator is not written to the log |

One more line is a command: **`X`** (the single letter) makes Windows shut down in an orderly way without asking the user. The
kernel runs Microsoft's own `shutdown.exe /s /f /t 0` as SYSTEM: apps and services are all notified, each has its time, and the
databases are written and closed. The end is exactly the same as shutting down from within Windows: first `x 0` is sent, then the
session's process ends with **0** (a restart is `x 1`, also 0; 4 means that the app has to start once more after an error).
A second `X` has no effect. If the services have not started yet (there is nobody to notify), the session ends at once, also with
`x 0`.

**How long it takes (about 21 seconds in the virtual machine).** Of these, 20 seconds are the service manager waiting for
`UserDataSvc` (its `WaitToKillServiceTimeout`; do not shorten it: contacts and calendar are written to disk during this time). The
cause has been found and is not in the kernel:
- When it stops, this service wants a lock, and the thread that holds the lock (carrier messages, `RcsSettingsWatcher`) waits in
  `MessagingDataModel2.dll` without a limit for the modem to report its slots. The drive says that there is a modem
  (`Microsoft\Cellular\IhvRilProxy\NumberOfModems` = 1), and we have none. `UnistoreSvc`, which writes contacts and calendar, has
  itself stopped within half a second; only `UserDataSvc` is still there.
- Tried, and not usable [measured]: with `NumberOfModems` = 0, 8 times out of 18 it took only 1 to 4 seconds, the other 10 times
  still 21 seconds; with the COM classes of CellularAPI removed, a critical svchost (WPCritical) ends and the whole of Windows
  restarts with it.
- The real solution is for the kernel to answer in place of the modem "one slot, no card": `rilproxy.dll` waits for a device
  interface with `CM_Register_Notification`, and after opening it sends requests with `WriteFile` and receives answers and
  notifications with `ReadFile`. The message format is not publicly documented. Done since:
  the next paragraph.

**The SIM cards (`nt/ril.cpp`).** `\Device\PntRil` stands in for the modem. Its state is what Android tells every app without a
permission (`Cellular.kt`): which places have a card that is ready, whether it is in service or roaming, the level of the signal, the
radio, and the operator's name and number. Windows gets these, and is told of changes:

| Request | Answer |
|---|---|
| 12 slots, 13 card, 21 lock | A card with one USIM application in each slot of a card, without its number (ICCID) and without a lock |
| 44 registration, 45 signal | Status, radio, operator; the bars. No strength in dBm, no cell |
| 8 equipment state | 2. With 3 the status bar shows a crossed-out signal whatever the registration says [measured] |
| everything else: calls, messages, IMSI, service centre, PIN | Refused with 0x81000001. Android lets no app do these in Windows' place, and nothing is made up |

- The bars need `WwanSvc`: it is the one that asks 44 and 45 (without it, always "no SIM") [measured]. The image has it disabled, and
  `registry.cpp` lets it start, with `RpcSs` and `wcmsvc` as the only services before it; with Microsoft's list there are no bars
  [measured]. There is no mobile network card: mobile data goes through Android, and Windows sees it as Ethernet. Of the driver of such
  cards, `\Device\WwanProt`, there is only the answer that it has none: without the device the service ends with 4206 after its second
  try, and the bars then hang on threads of a stopped service [measured].
- With `WwanSvc`, `PhoneShellUI.dll` put a dialog over everything at each start of a phone without a card: "SIM error. The SIM card is missing
  or invalid" [measured]. Microsoft has a policy for it, `AllowSIMErrorDialogPromptWhenNoSIM` in `PolicyManager\current\device\Experience`, and
  `registry.cpp` sets it to 0: no dialog any more [measured]. It is asked for "no card" only; a card with a fault still gets its dialog [read
  in `_GetDialogTypeFromSimState`].
- Seen in the virtual machine with lines typed in: 0 to 5 bars, no service, roaming, no card, two cards, and each change between them while
  Windows runs. The app's side with a real card is not measured.
- Before Android 12 Windows hears of no card: the classes of Android that `Cellular.kt` listens with are not there. The bar says "No SIM" then.
- Windows asks once how many slots there are. A second card that comes later shows after the next start of Windows.
- A card that waits for its PIN counts as none. 5G alone is a radio that Windows does not know. Without one it shows a single bar whatever the
  signal is [measured], so it is told LTE then.

Without the app: there is no battery, and the time zone is taken from `TZ` or the system property when the session starts.

**Network cards.** The phone edition of Windows always sees two fixed network cards: Ethernet and Wi-Fi. When Android uses Wi-Fi,
the latter is connected; when it uses anything else (mobile data included), the former is (`nt/nsi.cpp`). `nt/ndis.cpp` answers
for the properties of the cards in place of ndis.sys, `nt/wifi.cpp` answers WlanSvc in place of the Wi-Fi driver
(`\\.\NativeWiFiP`, which only services and administrators can open), and our service `pntwifi.dll` (`driver/wifi`) asks WlanSvc
to join the network that Android is on.
When the drive has no WlanSvc or pntwifi, or when they are disabled, there is no Wi-Fi card and everything goes over Ethernet
(`wifi_init`); in tests, `POCKETNT_WIFI=1` or `0` replaces this decision. Tests: `wifi`, `join`. For details see 10-wifi.md.

### Battery and power settings (nt/power.cpp)

- `NtPowerInformation` 0x3A: {GUID, session} → the name of the WNF state of this setting; for settings that nobody has set yet,
  the answer is C0000225. 0x3B: {GUID} → the current value. The WNF state contains no data, it only means "changed"; the program
  then reads the value with 0x3B.
- The kernel's own settings: the power source, the charge, the number of batteries, the state of the screen and so on. The others
  belong to the power plan and are sent by the Power service through `\PowerPort`.
- The battery icon in the status bar does not read any of these; it waits for `WNF_OS_BATTERY_*`, which the **powernotif** service
  publishes. So this service has to start automatically in the image. [measured: the icon is half full at 57 %]

### Changes of the network (nt/nsi.cpp)

When a row of a table changes, the real kernel calls the ALPC port of nsisvc by RPC (interface 7ea70bcf-…). We make the same call
after a new `N` line has arrived, for three tables: interfaces, addresses, routes; with `none`, the gateway and the default route
are removed.
The port to take is the one whose name begins with `\RPC Control\LRPC-`; the same process also has FontCachePort and OLE's port.

The other, older way is a request that keeps waiting: 0x12003F completes at the next change, 0x120040 cancels it by its OVERLAPPED
(`NotifyAddrChange`, dhcpcsvc). It does not say which table it was; whoever waits goes and reads again.

### The state of the network: NlaSvc and ncsi.dll

NlaSvc determines which network it is connected to, and ncsi.dll inside it determines whether the internet can be reached;
netprofm passes the result on to programs (`INetworkListManager`; Action Center and many apps ask it). Before, NlaSvc ended with
C000003E as soon as it started. Four things in all were missing for this to work [measured, each found with breakpoints]:

| Missing | Now |
|---|---|
| `\\.\WMIDataDevice`: NlaSvc wants to register for the two NDIS events "cable plugged in" and "cable unplugged", and gives up if it cannot | `nt/wmi.cpp`: these two events exist but never happen (changes are announced by NSI); other GUIDs are answered with C0000295. Requests that wait for an event wait forever |
| The neighbour table (IPv4 table 20): as long as the hardware address of the gateway is unknown, ncsi.dll does not begin its check | Android does not let apps read the neighbour table (`nlmsg_getneigh`), so an address is made up from the address of the gateway (02-00-gateway address); asking "how do I get to a certain address" (`nlmsg_read`) is allowed for apps [static: plat_sepolicy.cil of Android 16; not tried in the app], so the address of the gateway can be had. **To Windows, two networks whose gateways have the same address are the same one** |
| A reason to look again: when it starts, ncsi.dll has a thread ask for the hardware address, and only about 60 milliseconds later registers "tell me when it has been found". We answer on the spot, so it misses the answer and never looks again | 3 seconds after a process has first seen the hardware address of the gateway, one more change of the default route is reported |
| Another address format of `ConnectEx` (AFD 0x120C7): WinHTTP inside services uses TRANSPORT_ADDRESS, which was answered with C0000207 before | Both are accepted. Other WinHTTP connections in services probably failed for this reason as well [inferred]: the log of 0.3's first start does not have a single successful connection |

[measured] Right after the start it is "connected, no traffic" (3), about 3 seconds later "IPv4 reaches the internet" (42); after
`N none` it turns to not connected within 0.15 seconds, and it changes back when the network returns. Test `nlm` (does not depend
on an external network); `nlm.exe ?` shows the degree of connectivity.
When the gateway is unknown (an experimental build that forces it to zero), the result is the same: 3, then 42 about 3 seconds
later, all three times [measured]. So the app does not have to tell the kernel the gateway separately. Mobile data (rmnet) and
VPNs (tun) have other interface types and have not been tried.
The check of ncsi.dll is Microsoft's original behaviour: it sends an HTTP request to `www.msftconnecttest.com`, and again after
every change of the network. `EnableActiveProbing` in the registry can turn it off.

**Without asking Microsoft's server** (27 December; an image whose `EnableActiveProbing` is 0). ncsi.dll then only looks at two
things: whether the interface has received data (table 18), and how many routers away the farthest source is (table 24, must be no
fewer than 8). Android shows neither to apps, but it has already done its own check, and the result is in the "internet reachable"
field of the `N` line. So as long as there is a network the counters keep growing, and the distance is given as 16 or 1 according
to that field; a default route out of a particular interface is likewise only given when the internet can be reached. When only
this field changes, a change of the default route is reported too. A query that names no interface gets its route as before; the
page for signing in to a network needs it.

`N none` is now the same as unplugging the cable: the interface is no longer connected, and it has no address. Before, only the
gateway was removed, and Windows still believed that it was connected to a local network.

### The time zone: whose word counts (timezone.cpp)

The phone has a switch of its own: `NetworkTime TimeZone Sync` in `HKLM\SYSTEM\State\DateTime`; Settings writes it, tzautoupdate
reads it. The rule follows it:

| Switch | Time zone |
|---|---|
| 1 (the image's initial value) | Follows Android |
| 0 | What the user has chosen in Windows; a change of Android's time zone does not affect it, and it still holds after a restart |

- Choosing a time zone in Windows (`NtSetSystemInformation` 0x2C, 0x66, needs SeTimeZonePrivilege) turns the switch off at the
  same time; writing 1 back returns to Android's time zone at once.
- After a change, `WNF_TZ_TIMEZONE_CHANGED` and `WNF_SEB_TIME_ZONE_CHANGE` are published, only once for every time zone and every
  daylight saving transition.
- The offset in the shared page is written by each process. **A race that used to exist**: a process that had not yet heard of the
  new time zone would write the old offset back; this was seen once in a regression run. Now the sequence number is compared
  inside the user lock before writing, and a process that is behind does not write.
- oobe's time zone page: choosing works, but the field "What time zone are you in" on the page is always empty; the reason is
  unknown, and there is no refused call in the log. [measured]

**Notification and answer** [0.5 has this error, corrected]: every process remembers the time zone for itself, and the first
process to wake up notifies the whole session. When a program heard the notification and asked at once, its own process might not
have been updated yet, and it got the old time zone; test `phone` failed now and then because of this. Now the classes 0x03, 0x2C
and 0x66 of `NtQuerySystemInformation` update first and then answer.
Test `phone` uses `POCKETNT_ZONE_LATE=300` to make the process of the test program always 0.3 seconds late: the kernel without the
correction was run once and answered wrongly for two of three changes of the time zone; with the correction, five runs were all
right [measured].

## 18. Starting an app a second time

When a tile was tapped again after its app had been ended, the process would not start (error 800700B7). For an app container,
CreateProcess creates the object directory and the three links `Global`, `Local` and `Session` every time, with the attributes
0x82 (OBJ_INHERIT, OBJ_OPENIF); `NtCreateSymbolicLinkObject` did not know OBJ_OPENIF and answered "exists already" the second
time, so the whole start failed. Now it follows Windows' rule: with this attribute, it returns the existing link and
STATUS_OBJECT_NAME_EXISTS. `names` tests the various combinations.

- Cortana: 6 crashes, 2 times TerminateProcess, SIGKILL once each in the foreground and in the background; it could be started
  again all 10 times within one session. Settings and File Explorer: all 12 times. [measured]
- The same error also made `hubtilerestorehost.exe` start only once: for every app it installs, pacman starts it once in the same
  container `HubTileRestoreHost`, and from the second time on it failed when the links were created (kernelbase creates the links
  before it creates the token, and the old logs have only one token too). After the correction it is started 37 times during a
  complete installation, and that number is right. At that time it ended with C0000142 every time, which was another error
  (section 20); now it always ends with 0.

**Start itself is killed** [measured] (Android may pick any child process): `StartHost.exe` was ended with SIGKILL 5 times; each
time the system started a new one after about 0.2 seconds, and the session went on without starting again. The new Start works:
tap its entry, and Cortana opens and is shown.

## 19. Devices: queries, lists, notifications, and devices made by programs (nt/pnp.cpp, nt/devices.cpp)

The requests of cfgmgr32 and devobj all go to `\Device\DeviceApi\…`. For disks, displays and the touch screen only interfaces are
listed; the rest is in a **device store**: devices that programs make themselves with `SwDeviceCreate`, and the session's own
devices (`announce()`, for example sound). **We have not told Windows about Android's other devices.**

- The **device store** is in the session's memory (SLOT_DEVICES), protected by the session's lock; when the session ends, it is
  gone. A device disappears with its handle or its process (`on_death`), unless the program has set its lifetime to "with the
  parent device"; then it stays until the end of the session, and later processes can go on using it.
- **Who may change it**: only someone who is not a user and whose token does not merely "identify" (section 21) can make devices,
  change properties and get the memory of the sound (`may_change_devices`). Administrators and the service accounts all can, which
  is wider than real Windows: there it takes an administrator.
- **Queries** (`\Dev\Query`): 0x470000 begins, 0x470004 fetches further results. The output is a 16-byte header {request number to
  use next, buffer size for the next time, 0}, followed by `DEV_QUERY_RESULT_ACTION_DATA` in NDR encoding. Conditions are compared
  by DEVPROP_OPERATOR, with brackets for and, or and not. A query that asks to be "continuous" hears of additions, changes and
  disappearances.
- **Notifications** (`\CMNotify`): 0x470800 registers and gives the name of a temporary WNF state; 0x470804 fetches notifications,
  0x47080C ends it. When there are notifications, the state contains **the total number of bytes waiting**; it is always published
  after the session's lock has been let go. When the registration ends, the state is deleted too; `publish_wnf` answers
  OBJECT_NAME_NOT_FOUND for temporary names that do not exist, otherwise a publication in progress would create the state anew.
- [static] cfgmgr32 only notes that it is registered (object +0x3c) after `RtlSubscribeWnfStateChangeNotification` has returned,
  and throws away everything it hears before that. The session's own devices (`late`) already exist at the time of the
  registration, so the state is published again every 100 milliseconds until the notification has been fetched, for at most 30
  seconds.
- **Limits**: 256 objects; 64 registrations per process, 512 per session; 64 waiting notifications per registration, further ones
  are dropped with a line in the log; 64 KB, 256 names, 128 conditions and 128 properties per query, anything beyond is refused:
  while a query is running, the whole session waits.
- [static] When the list of properties 0x47080F does not fit, the answer is SUCCESS together with the length needed: cfgmgr32
  compares the lengths itself and arrives at CR_BUFFER_SMALL; it turns BUFFER_TOO_SMALL into the same value.
- A program that closes a query waits until its request has ended. Hence a general rule: **when a file that has no socket is
  closed, the requests still waiting on it end with STATUS_CANCELLED**, and `NtCancelIoFile(Ex)` works for them too. Performance
  counters and the waits of lsass go the same way.
- Unknown request codes are written to the log with `PN_REFUSED`.
- Tests: `devquery`; `devices` (step by step: devices, interfaces, properties, queries, notifications, limits, lifetimes);
  `devrace` (four processes make, switch on and off and close devices without pause and are killed at random 40 times, while
  others listen, query and register; at the end nothing at all may be left over). Control (27 December): without that line in
  wnf.cpp, three runs of `devrace` left 2769, 2796 and 2622 WNF states; with it, 0.

## 20. A console without conhost.exe (console.cpp, nt/condrv.cpp)

There is no `conhost.exe` in the image, yet the phone can run console programs. [static]

- On the phone, the command line of csrss (`Session Manager\SubSystems\Windows`) has
  `ServerDll=conkbd:ConServerDllInitialization,2`; on the desktop edition winsrv is in this place. `conkbd.dll` opens
  `\Device\ConDrv\Broker`, and condrv.sys then sets bit 6 (0x40) in SharedDataFlags of the shared page (0x7FFE02F0).
- When kernelbase sees this bit, it opens `\Device\ConDrv\Connect` with the extended attribute `broker`, then `\Reference`,
  `\Input` and `\Output`. Only when it gets 0xC0000080 does it look for conhost.exe.
- `Headless` in `Control\ConKbd` is 1: no window, no input, nobody sees it.

So the fact that console programs started by services and apps ended with C0000142 was our error and not the phone's behaviour. It
concerned hubtilerestorehost, ByteCodeGenerator, WinsockSec, netlogctl, DuMigrationProvisioner and others.

What is done: when the command line in the registry has conkbd, the bit is set at the start, and an open with `broker` is given a
console that nobody sees (the kind that used to be given to the first program). `attach` to a process without a console is still
refused.
Two more things were corrected at the same time: attribute 10 of creating a process (0x2000a, the standard handles) was ignored
before, so programs that took over their parent's console had no standard output; and a process that ended with the exit code
0x103 was never regarded as ended, because 0x103 is STATUS_PENDING.

Test `console`: a program without a console starts console programs with various flags (no flag, CREATE_NEW_CONSOLE,
CREATE_NO_WINDOW, DETACHED_PROCESS), as well as child programs that take over the console and programs that call AllocConsole
themselves.

**Effect on the first start** [measured] (a new drive each time, from the start to POCKETNT.APPS; this way of testing has
processes such as cmd and svctable that the app does not have, so the figures can only be compared with each other):

| | Before | Now |
|---|---|---|
| To POCKETNT.APPS | 85 s, 88 s | 115 s, 103 s |
| of which AppPreInstaller | 60 s, 61 s | 88 s, 75 s |
| Peak number of processes | 32, 32 | 32, 32 |
| hubtilerestorehost (37 times), ByteCodeGenerator (11 times) and another program used in the installation (52 times) | all C0000142 | all 0 |

The three programs' own time adds up to about 9 to 12 seconds.

## 21. The security descriptors of objects (nt/security.cpp, nt/token.cpp)

Events, mutexes, semaphores, sections, jobs, keyed events, processes, threads, directories, ALPC ports and tokens now keep their
own descriptor (owner, group, DACL, integrity label); it decides when something is opened by name or by number, and when a
duplicated handle asks for more rights. Before, anybody could open anything.
The rules are taken from ntoskrnl of 15254 (`SeAccessCheckWithHint` and others):

- An object that is given no descriptor gets the default DACL of its creator's token; an object with neither name nor descriptor
  is not protected. When the creator's level is below "medium", the object carries a label of that level.
- An object without a label counts as "medium", and lower levels may not write to it. A token of an app container (AppContainer)
  can only open something when the DACL names its package, one of its capabilities or "ALL APPLICATION PACKAGES".
  `NtCreateLowBoxToken` therefore adds an entry for the package itself to the default DACL.
- The owner can always read and change the DACL, unless OWNER RIGHTS (S-1-3-4) is written in the DACL.
- Privileges: SeDebug can open any process, SeTakeOwnership can change the owner, SeSecurity can see the auditing part.
- A thread uses the descriptor of the process it is in. [simplified]
- Directories: checked when they are opened; creating an object in one needs the right "create object" (4) or "create
  subdirectory" (8), otherwise C0000022. A new object that is given no descriptor first takes the DACL that the directory lets it
  inherit, and only without one the token's default DACL. The right to "traverse" is not checked level by level along the path:
  ordinary tokens all have SeChangeNotify and are not checked for it anyway.
- Ports: connecting needs PORT_CONNECT (1).
- Tokens: checked when another process opens the token of a process; the descriptor goes with the process (`Cell::token_security`)
  and begins as the default DACL of the token itself, not of its creator (when ntoskrnl inserts a token, it does so with the
  identity of the new process [static]; when the creator's was taken, the token of the user's PhoneProvisioner could only be
  opened by SYSTEM, RuntimeBroker was refused when it queried it, and AntiTheftSvc no longer started because of that [measured]).
  A process opening its own token and a thread opening the token it impersonates itself are not checked [simplified].

Not done: the descriptors of keys are kept but not checked (for files see section 24), with the only exception of the few keys
under "The user's answers to apps" below; those of symbolic links are not kept; when the handle of a token is passed to another
process, the descriptor does not go with it. The directories that the kernel creates itself (`\BaseNamedObjects`, `\Sessions\…`
and so on, which smss and csrss create on Windows) and the first few processes have no descriptor and are open to everyone; when
someone queries such a directory, port or token, the answer is `default_descriptor`: the owner is the user, and Everyone has all
rights, inheritable; it never answers one without a DACL.
- `\RPC Control` is an exception, it has the descriptor that smss.exe gives it: read, write and execute for Everyone and for
  restricted, everything for Administrators, inherited by the new objects inside. rpcrt4 reads it and derives the descriptors of
  ports from it: when the answer was empty, the ports of services only admitted the anonymous user and RPCSS did not come up; when
  there were no inheritable entries, the `audit` port of lsass took the token's default DACL, and BFE, Dhcp and MpsSvc, running as
  LocalService, could not connect to it [measured].
- Entries that are only there to be inherited (INHERIT_ONLY) keep their generic rights (GENERIC_ALL and so on), and the object
  that inherits them converts them for its own type. Converting them for the directory first made the mutexes in
  AppContainerNamedObjects lack SYNCHRONIZE, and dwm ended with C0000409 [measured].

**Who can be an owner**: when the descriptor that a program gives names an owner, this can only be its own user, a group marked in
its token as "can be an owner" (Administrators for SYSTEM and for administrator accounts), or it must have SeRestore enabled; when
the thread may only be asked for its identity, not a single one is allowed. Otherwise C000005A, and nothing is created.
This is checked when objects, directories, private namespaces, ports, sections, files, keys and processes are created and when
tokens are duplicated, and also when NtSetSecurityObject changes an owner. For files this follows `POCKETNT_FILES` (with `log` it
is only logged), for the rest it is always checked. In the log: `[security] … names X as the owner of Y: refused`.
Whoever asks for ACCESS_SYSTEM_SECURITY without having SeSecurity gets C0000061 before the DACL is looked at, not C0000022
[static, 1400a9a54]. 0.6 and earlier do not check the owner, and answer the latter case with C0000022.

Refusals are written to the log:
`[security] <who> gets no handle to the <type> <name>: asked <rights>, allowed <rights>; owner …`, followed by the DACL; every
process writes the same refusal only once.

**What is refused during the first start** [measured] (`POCKETNT_SECURITY=log`, a new drive, up to POCKETNT.APPS). All these
descriptors are written by Microsoft's own programs, and the tokens too are set according to the services in the registry, so the
same should be refused on the phone [inferred]:

| Who | Opens what | Times | Why |
|---|---|---|---|
| wsappx (SYSTEM) | The RuntimeBroker process, to query | 52 | Its DACL only allows SYSTEM to wait; SeDebug is not in the RequiredPrivileges of AppXSvc |
| The user | `RestrictedErrorObject-{…}` of services, to read | 34 | Uses the default DACL of the service, which does not contain the user |
| Apps | `RestrictedErrorObject-{…}` of user programs, to read | 17 | Uses the user's default DACL, which does not contain the app's package |
| Apps | `windows_shell_global_counters` | 5 | In session 0, shcore always writes "SYSTEM and the logged-on user", without app containers [static]. The app then creates one in its own container with the same DACL, so it cannot open that either; it tries again for every count (more than 800 times when Start opens Cortana four times) and finally uses counters inside the process |
| LocalService | `SM0:…WilError` created by the user (one mutex, two semaphores) | 3 | It is not in the default DACL |
| Apps | A thread of dwm | 1 | The app's package is not in the default DACL |
| The user | An svchost process, to query | 1 | Only the service's own logon session and administrators are given it |
| The user (sihost) | The token of svchost, to query | 1 | The token's own default DACL contains only SYSTEM and this group of services |

After the checks of directories, ports and tokens had been added, two first starts with enforcement (the same image,
`POCKETNT_GPU=0`) had only the token row more than before; everything from POCKETNT.SETUP (18, 16 seconds) to POCKETNT.APPS (99,
86 seconds) was normal, with at most 32 processes.

With enforcement the same program tries again, so the numbers are higher: opening the `SM0:…WilError` created by SYSTEM with the
user's identity inside wsappx alone happens dozens of times.
In the same run there were another 40 cases of apps opening their own objects; that was our error (the package was not in the
default DACL) and has been corrected.

### Impersonation levels

When a client connects, it says how far at most the service may act with its identity: only find out who it is
(SecurityIdentification, 1), or also open things in its place (SecurityImpersonation, 2). The kernels up to 0.5 gave 2 every time,
whatever the client had said. Now it follows ntoskrnl of 15254:

- Where the level comes from: the security context in an ALPC message carries its own level; without one, the port's SecurityQos
  is used; a named pipe uses the SecurityQualityOfService with which the client opened it, and 2 if none was given. When a thread
  is itself impersonating someone, it does not give a level higher than its own.
- When a token's level is 1, opening objects by name or by number always gives C00000A5, without even a look at the DACL
  (`SeAccessCheckWithHint`); new objects without a name can be created. Duplicating such a token does not give a higher level, and
  no program can be started with it (`NtDuplicateToken`).
- When a program has no SeImpersonate, and the other side is not the same user, or has a higher integrity level or a different app
  package, the token it sets on a thread is lowered to 1 (`PsImpersonateClient`).
- A pipe is a socket, and the service only sees the other side's process. So the client writes "who I am, and up to which level"
  into the address of its own end of the socket.

[simplified] EffectiveOnly of SecurityQos is ignored; a port without the flag "impersonation allowed" (0x10000) can be
impersonated all the same; a named pipe does not require that data has been read first; a thread at level 1 is not yet refused
when it opens keys, and opening files is only logged (section 24).

[measured] In one start with `POCKETNT_SECURITY=log`, 94 of about 305 connections gave only 1; not a single object was opened with
such an identity, only one file (LocalService loading IPHLPAPI.DLL). Those lowered were UnistackSvcGroup, sihost, WPCritical and
wsappx.
With enforcement, all tests (65) passed twice in a row; two first starts took 17 and 15 seconds to SETUP and 95 and 85 seconds to
APPS, with at most 32 processes, and what was refused was exactly the same as in 0.5. Test `acting`; the kernel of 0.5 answers
differently in 8 places (when this was compared, the test did not yet have its two parts for pipes and duplicated tokens).

**Why even the process that created `SM0:…WilError_01` cannot open it**: a thread of `svchost -k LocalService` created it while
impersonating a client that runs as NetworkService, and the owner and the default DACL of a new object are taken from the token
that the thread impersonates, not from that of the process (`SeAssignSecurity`); that DACL contains only SYSTEM and four services.
Threads of the same process that are no longer impersonating cannot open it afterwards.
The rules on the phone are the same [static]; whether that same thread happens to create it first there cannot be checked. WIL
works as usual when it cannot open it.

Test `security`: events with and without a descriptor, adding rights to a handle, changing a DACL, programs of low level and app
containers, other processes and SeDebug, the tokens of other processes, directories and the objects created in them, ports.

### The user's answers to apps: apps cannot change them (27 December)

**A known gap: the kernel does not check the rights of keys.** Any program can change any key. The camera check gave this a direct
consequence: the user's answers about camera, microphone, location and so on are stored in
`HKCU\Software\Microsoft\Windows\CurrentVersion\DeviceAccess`, and a program in an app container could write Allow there itself
and then get the picture (on an earlier kernel, test `consent` succeeded in writing it [measured]).

What is closed now is only this one place (`may_change_key`, nt/security.cpp). Programs in an app container, and threads that work
on their behalf, cannot change these keys and anything below them:

- `Software\Microsoft\Windows\CurrentVersion\DeviceAccess` of every user, and the same one in HKLM;
- `HKLM\SOFTWARE\Microsoft\PolicyManager\current\device\Camera` (the policy `AllowCamera`).

What they cannot do: write values, delete values, create, delete, rename, change rights; they get C0000022. The check is made **at
the time of the change**, not of the opening, and by the real location of the key, so it does not matter where the handle comes
from: through a link, opened from another key, inside a transaction, a writable handle given by someone else, all the same. The
keys above them cannot be renamed either (otherwise another tree could be put in their place), and apps cannot load or unload
hives other than `\REGISTRY\A` (C0000061; on Windows this needs SeRestore, which apps do not have). Reading is not restricted.

It was first measured with recording only, without refusing [measured]: a first start, registering two packages in developer mode,
the first switch on five pages of Settings > Privacy, the question of "Camera+", several system apps. Of about 190 different
changes, not one came from an app container, and no app opened these keys with rights to write. The writers were svchost.exe
(SYSTEM, a few times for the user), SystemSettingsBroker.exe (the switches in Settings) and RuntimeBroker.exe (the answers to
questions), none of them in an app container.
The DACL of these keys themselves contains the user, SYSTEM, LocalService, S-1-5-21-…-503 and one capability
(S-1-15-3-1024-3167453650-…). No app with this capability was seen to write; we refuse it as well, which is stricter than Windows.

With `POCKETNT_SECURITY=log` it is still allowed and only logged: `[security] the app <SID> may not <do what> <key>: allowed`.

Until then, apps can still change settings that are stored elsewhere. Programs that go around the kernel and change the shared
memory directly are not stopped here either (section 25).

### All touches and keys: only for the window manager (27 December)

Whoever has registered with `NtRIMRegisterForInput` gets every touch on the screen and every key, no matter in which app. Windows
does not care who registers; only the window manager has additional privileges. Here it is stricter than Windows
(`may_read_input`, nt/security.cpp):

- The window manager itself may. It is dwm.exe, and it **runs in an app container** (ISM.dll registers touch, pen, keyboard and so
  on for it, 8 times) [measured], so a rule "never for apps" would keep Windows from starting; this was tried.
- Once there is a window manager, no other program may, C0000022; as long as there is none, those in an app container may not.
- **Who is the window manager**: the first program in a session that registers the session port as the compositor, decided with
  one compare-and-swap and never changed afterwards. When dwm.exe ends, the whole of Windows starts again, so there is no gap in
  which "it has ended and the new one has not come yet". [static, plus tests]
- Other ways of reading input: the other services of RIM all need the handle that the registration gives; the phone's win32u.dll
  has no GetAsyncKeyState, GetKeyState or hooks [static]; win32k's service numbers are only accepted from
  `C:\Windows\System32\win32u.dll`, so an app cannot bring its own copy.

Measured [measured, one first start and 10 apps opened after it]: Settings (with the on-screen keyboard), Contact Support,
Cortana, our three apps for text, photos and the camera, two 64-bit and two 32-bit demo programs; the only one to register was
dwm.exe. The last few lines of test `consent`.

### Which privileges a token can turn on (27 December)

Before that, `NtAdjustPrivilegesToken` let any program turn on any privilege that its token had. The token of an app container is
made from the user's token, with all the privileges still there, only turned off; so an app could turn on SeDebug, SeRestore and
SeTakeOwnership by itself and then change files in C:\Windows, and the refusals of section 24 were of no use against it [measured,
test `programs`].

The rule is taken from ntoskrnl 1403a77a8: a privilege that the token does not have cannot be turned on; for one that it has, the
token's level is looked at as well. What cannot be turned on is not an error: the call succeeds and answers
STATUS_NOT_ALL_ASSIGNED (0x106).

| Token | Can turn on |
|---|---|
| High (0x3000) and above | Everything it has |
| Medium | All except the ten that belong to administrators: 2, 7, 9, 10, 17, 18, 20, 29, 32, 36 |
| Low, app container | The list that the phone gives this app; without a list only 23 (SeChangeNotify) and 33 (SeIncreaseWorkingSet) |
| Low, others | 23, 25, 33 |

**The list** exists only in the phone edition: ntoskrnl asks KSecExt.sys (`AppContainerPrivilegesEnabledExt`), which asks
`\Device\SecMgr` (request 0x226054, the SID of the package), and the answers of SecMgr.sys come from
`HKLM\SOFTWARE\Microsoft\SecurityManager\Applications`: a value named after the SID of the package (REG_MULTI_SZ) gives names, and
`<name>\RequiredPrivileges` is {count, {attributes, LUID}…} [disassembly, registry]. We read these two places directly
(`chamber_privileges`, nt/secmgr.cpp). Only fifteen have additional privileges:

- The shell (DWM): 19 (shutdown) and 14; Settings, date and time: 12 (system time) and 34 (time zone); OOBE: 12, 34, 19; five such
  as phone and region: 19; two such as Internet Explorer: 30; WPTOOLS: 11, 13.

Without the list, dwm.exe asks for SeShutdown, does not get it, and ends itself with e0464645 about one second after the start,
whereupon Windows starts again: without the list this happened in three starts out of three, with the list not once in five starts
[measured]. The shell also asks for 30, which is not in the list; it does not get it on the phone either.

**One thing deliberately differs from Windows, please do not "correct" it:** the ten privileges that belong to administrators are
removed from the list. The reason: registry keys are not yet checked for the rights of apps (point 1 below), so an app could write
itself a list; without this rule, the door just closed would be open again. None of Microsoft's lists contains any of these ten,
so nothing is lost. Once the rights of keys are turned on, this rule can go.

Measured [measured]: in a start, WPTCB and the various groups of services, 11 pages and one first start, no program was refused a
privilege that it **has**; the log only shows requests for privileges that are not there (LocalService asks for 15, the user's
services for 15 and 28, the shell for 30), and these were answered in the same way before. In the log:
`[token] <SID> may not turn on the privilege N` (has it, but may not) and `does not have the privilege N`. Tests `token` and
`programs`.
Not done: SE_PRIVILEGE_REMOVED (4, removing it from the token), after 0.7.

### Later (after 0.7), in this order

1. Check the rights of all keys for app containers, as with files: first record, then turn it on.
2. The session's shared memory is writable in every process (section 25): as long as that is so, the checks above are only half a
   wall.

## 22. The index of the registry journal (registry_index.cpp)

**The problem**: every process has a copy of the registry in its own memory and replays the journal from the beginning when it
starts. After the apps have been installed the journal has 56,000 records, which costs every new process another 130 to 170
milliseconds; even after the compaction at the next start there are still about 30,000 records and about 85 milliseconds.
Compacting the journal does not by itself remove this share.

**What is done**: the journal is left as it is, and an index `config\POCKETNT.INDEX` is put next to it: what the records in the
first N bytes finally result in, arranged by the tree of the registry (for every key: which values were set and which deleted,
which subkeys were created, deleted and renamed, the descriptor).
When a process starts it maps this file, adds the changes of a key only when it reads that key, and then replays only the records
after N. The file is mapped read-only and shared by all processes.

| Time that a process spends on the registry when it starts [measured, VM, 56,000 records, 27 MB] | Before | Now |
|---|---|---|
| A process within the session | 165 to 168 ms | 1.5 ms, of which 1.1 ms for opening the hives |
| The first process of the session | 186 ms | 15 ms (checking the journal) |

The index is 3.8 MB and takes 0.1 to 0.3 seconds to make, in one thread of one process (a line in the log:
`this process looks after the index`): when `POCKETNT.APPS` is written, and whenever the journal has 1/16 more than the index (at
least 256 KB). When there is no usable index at the start of a session, it is made first, before other processes are started.

**Why a kill does no harm**: the journal is still the only authority; making an index does not touch it and takes no lock. The
index is first written to `.new` and renamed when it is complete. Whatever the moment of a kill, there is either still the old
index, or the new one, or none; without one, the journal is read from the beginning. After a power failure the file may be
incomplete; the first process of the next session finds that out by a checksum, and it also checks that the part of the journal
that the index was made from is the same to the last byte.
So the tools that rewrite the journal (the update of `w10m-pack`, `w10m-image`) need not know about it: when the journal has
changed, the index becomes invalid and is made again.

Who does it: the first process of a session does not live long (with `--boot` it ends after one millisecond), so the process that
looks after the index is recorded; a later process that finds it gone takes over. On the phone this is wininit.exe, which lives as
long as the session.
During the first start, the user's `NTUSER.DAT` only appears after the session has begun, so which hives there are is looked at
once more before the index is made. Both of these used to be wrong, and the first start did not use the index from beginning to
end.
[measured] Now all 157 processes of the first start use the index, and a comparison key by key is identical for all of them
(`POCKETNT_INDEX=check`, up to POCKETNT.APPS).

The index contains two trees: one that holds for any session, and one that includes the volatile keys and holds only for this
session.

**Checking**: `POCKETNT_INDEX=check` makes every process replay the whole journal in addition to the index and compare key by key
the name, class, links, volatility, descriptor, values and their order; if there is a difference, it writes `THE INDEX IS WRONG`.
[measured]

- Test `index`: random creating, deleting, renaming, setting values, transactions, links and descriptors, loading, unloading and
  replacing hives, over several sessions in a row. In addition, 14 consecutive sessions with 14 seeds: all 95 comparisons were
  identical, about half of them with a tail in the journal.
- A real drive (125,000 keys): identical.
- Killing over and over: before, during and after the making of the index, and while the whole system was starting, all processes
  were killed at random moments, 102 rounds. The session after each round was compared key by key, and all were identical; what
  was left behind included old indexes, new indexes, no index, and a half-written `.new`.

### Old errors that the random tests found

None of them is in the index, and the kernel of release 0.3 has them too. The first has happened on a real drive; the others were
only seen in tests:

| Error | Consequence | Correction |
|---|---|---|
| A hive that was still loaded when the session was killed (the settings of an app) is loaded under another GUID by the next session. When the journal was replayed, the first load was still there, so the second was regarded as a conflict and all changes under its name were skipped | **Settings that an app saved from the second session on were gone at the start after that**. On a drive that had been started many times, 107 loads and 4822 records were skipped. The records are still in the journal and come back when the drive is started with the new kernel | `load_hive`: when the journal is replayed, a later load replaces the earlier one. Test `hive` |
| Two processes change the registry at the same time: each first looks for itself, changes for itself, and then writes the journal | When the same key is deleted or created at the same time, a process crashes in the kernel (0xC0000005); when the same value is set at the same time, the slower one keeps the other's old value in its own memory | The writer holds the session's registry lock from looking until the journal has been written (`RegistryWriter`). Test `regrace`: the kernel of 0.3 crashed all 3 times, now all 43 runs are right |
| Replaying "create key" followed a link that already existed | When the same link was recorded twice, a second link that leads nowhere appeared next to it. Only seen in test starts with `--boot program` (which then have two initial processes); the three journals of 0.3 that were pulled do not have it | What is recorded is the key itself, links are not followed |
| A key is created through a link that has no target, or whose target does not exist yet | A key of the same name appeared next to it | No target: C0000034; the target does not exist: the target is created (the same as Windows [inferred]) |
| The root of a hive could be deleted and renamed | Unloading it later corrupted memory | Deleting: C0000121 (ntoskrnl checks the NO_DELETE flag of the nk [static]); renaming: C0000022 [inferred] |

## 23. The release of shared objects (ke.cpp), and mixed builds

Inside a process, an object that the session shares is represented by a proxy; when the last proxy is gone, the process lets go of
the object.
Before, only the latest proxy was remembered. When two threads let go of an earlier and a later proxy of the same object at the
same time, both believed that they were the last, the object was released twice, and from then on the session's shared memory was
damaged; the error only showed later, in other processes.
Now the number of proxies is remembered. Two more places: after a process has left the session, it no longer touches objects; and
when a dead process is cleaned up, letting go of one object may also delete the next one in the list (messages not yet taken from
a port carry handles), so that one is now held on to first.

[measured] Test `cells` (two processes with 6 threads each create, open and close jobs, events and semaphores of the same names
again and again): the kernel of release 0.3 crashed all 6 times, Windows had to start again, and the host process crashed with it;
now all 12 runs are right.
Damage of this kind does not always look the same; some of the occasional crashes for which no cause had been found may have come
from here [inferred].

**Ports that no process holds**: the other end of lsass's `\SeLsaCommandPort` is held by the kernel itself and belongs to no
process. Because of the change above, "held on to first", cleaning up a dead process also let go of such ports: after the first
program had ended, every NtReplyWaitReceivePort of one thread of lsass immediately got C0000037, and it tried again without pause,
taking 72% of a core. Some development builds of 2026-12-26 have this error, 0.3 does not.
Now such a port carries a reference (`in_flight`). Test `app` looks at the processor time of lsass. [measured]

**Mixed builds**: Ninja decides by date whether something has to be compiled again. A header copied in with an old date looks
unchanged, and object files with different ideas of the same structure are then linked together.
That is what a development build of 2026-12-26 was like (`Cell::job` was at 0x1F8 in one file and at 0x200 in another), and it
crashed 20 seconds into the first start. Releases are built from scratch in a new folder and do not have this problem.
`build.sh` now compares the contents of the source files (`sources.built`) and gives those that have changed today's date; when
the folder does not have this list yet, everything is compiled again.

## 24. The rights of files (nt/rights.cpp, nt/descriptor.cpp)

Up to 0.5 the descriptors of files and directories were only kept and not checked; for files without a descriptor of their own,
the answer was always "Everyone, all rights". Now there is a list of the descriptor that every file of the image should have, and
the kernel can answer with the real contents and check by them.

**`POCKETNT_FILES=off|log|on`**: do not look; only write to the log what would be refused, and open it all the same; really
refuse. **When it is not set** (from 0.7 on): apps changing C:\Windows and C:\Programs are really refused, the rest is the same as
`log`, see "Apps cannot change" in this section.

### Where a descriptor comes from

In this order, until one is found:

1. The file's own: set by a program, kept in the extended attribute `user.nt.security` of the host's file system (the same as
   before).
2. The image's: `security.bin` next to the drive, looked up by path.
3. What the directory it is in lets it inherit; the directory's own is found by the same three steps.

`security.bin` is generated by `crates/w10m-image` (packed.rs) from `security.tsv`: the header has the version number and the
SHA-256 of `security.tsv`, followed by sorted path hashes and offsets; every kind of descriptor is stored only once (6528 paths,
731 kinds, 522 KB). Every process maps it read-only and searches it by bisection, no text has to be parsed. `w10m-image verify`
checks that the two agree.

The image has two kinds of descriptors:

- "Protected" ones (6354) are complete as they are.
- To the others (169), what the directory lets them inherit has to be added. 50 of them have an empty list (for example `hosts`,
  `SystemApps`), which taken literally means that nobody can open them; UnistoreSvc, which runs as the user, can also only write
  its own `Unistore\data` through inheritance [measured].

Five directories have no descriptor in Microsoft's packages, and their values were chosen by us (`UNSAID` in packed.rs): the root
of C:, readable for everyone, not inherited by new files; `Data` and `Data\Users`, everyone can list and traverse them, not
inherited, app containers can only query attributes (0x80); `Data\Users\Default` and `DefApps`, all rights for SYSTEM,
administrators and the user, inheritable. The 0x80 for app containers is added by Windows itself: during the first start, the
profile service adds one such entry, not inherited, to each of `Data`, `Data\Users` and `DefApps` [measured].

### The rules

Taken from ntoskrnl and ntfs.sys of 15254 [static], sharing `allowed_access` with section 21:

- When the file's list is not enough, "delete child" (0x40) on the directory it is in gives DELETE, and "list directory" (1) gives
  reading attributes; not when the file's integrity label forbids it.
- SeTakeOwnership, SeSecurity, and, when backup intent is declared, SeBackup and SeRestore each give their rights.
- New files: what the creator says, plus what the directory lets them inherit; without either, the creator's default DACL.
  Creating something in a directory needs "create files" (2) or "create subdirectories" (4) on it.
- A token that may only be asked for its identity (level 1 of section 21) cannot open anything, C00000A5.
- Conditional entries (`XA`): the image has only one kind of condition, `!(WIN://ISMULTISESSIONSKU)`, which is true on the phone;
  any other condition is taken as not true. The same applies to registry keys.
- Renaming, deleting, changing attributes and times, and changing the descriptor go by the rights of the handle itself, the list
  is not looked at again (except for apps in C:\Windows and C:\Programs, see below).
- Loading an app's own hive (`\REGISTRY\A`) needs the rights to read and write that file; when the file does not exist, the right
  to create it there.

[simplified] "Traverse" is not checked for each directory on the way: ordinary tokens all have SeChangeNotify.

What does not go through these checks are the files that we open ourselves: the programs that Windows starts, the files of the
registry and the journal. **The checks only govern opens that go through the kernel's system calls**; they are not a wall against
malicious code: all Windows processes are the same Android user, and code that goes around our kernel and uses Linux system calls
directly can open every file.

### Apps cannot change C:\Windows and C:\Programs (0.7, 27 December)

**Why this part comes first.** Windows and our own services (`C:\Programs\W10M`) run the programs there. When things are only
recorded and not refused, an app can replace `System32\win32u.dll`, and the checks of section 21 all lose their meaning.

When `POCKETNT_FILES` is not set, programs in an app container, and threads that work on their behalf, cannot do the following in
these two directories and below them: write, append, truncate, create, delete (including "delete on close"), rename (moving out,
moving in, replacing an existing file), change attributes and times, change rights and owner, create or load a hive there. They
get C0000022. Reading is not affected and is still only logged.

- **It goes by the real location**: when something is opened, the path is first resolved to the real path on the host, with
  symbolic links on the host resolved too (`leads_out`); upper and lower case, `\\?\`, `GLOBALROOT`, `\SystemRoot`, the device
  names of partitions and `..` all end up at the same place. There are no 8.3 short names and no data streams here:
  `one.txt::$DATA` is a different name, and creating it in that directory is refused as well.
- **Handles given by someone else do not help either** (stricter than Windows, which only looks at the handle): when a file or
  section is handed into the process of an app, it is replaced by a read-only one (`as_given`, ke.cpp); deleting, renaming,
  changing attributes and changing rights are asked about once more when they are done (`closed_to_apps`).
- **The only exceptions are those that the drive's own descriptors allow.** The image has only one kind: 98 program directories
  under `C:\Programs` are open for writing to the capability `ID_CAP_CHAMBER_PROFILE_CODE_RW` [static, security.tsv]. Ordinary
  apps do not have this capability.
- dwm.exe and other Windows programs that run in an app container are under the same rule.

**Measured (virtual machine, 27 December).** First looked at with recording only: programs in app containers, including dwm.exe,
did not ask for a single change in these two directories. After refusing had been turned on, a new drive went from the first start
until all apps were installed, each demo app was opened once, and there were more than twenty further ordinary starts and
shutdowns: the log has not one line about something refused for this reason, and the lines that are only recorded were the same as
before. Test `programs` goes through the ways above one by one (links, other spellings, handles handed over, delete on close,
mapping), and the whole regression suite of 99 passed. All of this ran in adb's shell; it has not been tried in the app's own
sandbox.

In the log: `[files] <user SID> in an app container gets no handle to the file <path>: asked <rights>, allowed <rights>; …`; when
only recorded, it is `gets a handle`. The same line is written when a handle given by someone else is refused.

[not prevented]

- Drives without the mark (made by 0.4 and 0.5, see "Existing drives are not checked"): nothing is checked, this rule is missing
  too. They only have it after they have been reset to their original state.
- The rest of drive C: is still only recorded: an app can change the programs (`Data\PROGRAMS\WINDOWSAPPS`) and data of other
  apps, and the user's `NTUSER.DAT`. This has to wait until refusing is turned on as a whole.
- Programs that change the session's shared memory directly, or use Linux system calls directly (section 25).

Test `programs`: a real process in an app container tries each of the ways above once, plus file and section handles given by
others, and a directory that it is allowed to write to; then it runs once more with `log`, and everything is allowed.

### Files handed to Android programs

`\Device\PntAndroid` (`nt/android.cpp`) gives the host path of a file to Android, so that an Android program can open or share it.
Before, nobody asked whether the caller may read it. Now:

- The rule is the same as for opening this file for reading (`may_open_file`, GENERIC_READ, by the token that the thread has at
  that time); with `log` it is likewise only logged.
- Only ordinary files on the given drives are accepted; directories, devices, paths that are not on a drive and files that do not
  exist are all refused, also with `log`.
- After the check, Android opens the file by its path. A program that could put another file at that path in the meantime must
  have the right to delete or rename, so this is not regarded as a hole. [inferred]
- The present app ignores this request (`Link.kt` does not handle lines that begin with `s`), and not one of the image's 8943
  files mentions this device. Web addresses (http, https) are not checked and are passed on as before.

The test is in `rights`: item by item against "reading", plus one for an app container reading a registry file.

### Whether a new file gets the attribute

The host has to allocate a disk block (4 KB) for every attribute, and the time to create a file goes from 4.0 to between 9 and 17
microseconds [measured]. So the descriptor of a new file is not written when it is the same as "what would be found without
writing it". The price is that before the descriptor of a directory changes, those in the directory that have not been written
down yet must be written down first (`settle`), otherwise they would change along with it; existing files on NTFS do not change.
Those that are "protected" in the image are not affected by the directory and need not be written, and only so do later updates of
the image still take effect for them.
A descriptor is also written down before its file is renamed. When a directory is renamed, the descriptors that the image gives to
the paths below it can only be found under the old paths, so these are written down first too (`write_down_below`).

On a drive with the mark, when a descriptor cannot be written (the disk is full, or it is larger than 3000 bytes; the largest seen
is 1236 bytes), the program gets C000007F, and the newly created file or directory is deleted, without pretending success. Drives
without the mark only log it, the same as before.

### Existing drives are not checked

The kernels up to 0.5 told programs "Everyone, all rights"; a program read that, added its own and wrote it back. A drive on which
0.5 has just completed the first start has 3037 descriptors, 2699 of them contain this entry, and only 3 (EFIESP, DPP, MMOS) are
exactly the same as our answer, to the last byte. Microsoft's own 6523 lines contain no such entry, and neither do drives made by
the new kernel.

Removing this entry and putting the image's or the directory's in its place was built and tried: what was lost in writing before
cannot be recovered. On a new drive, the list of `AppData\some app` contains the container of this app; on an old drive it does
not, and neither does the image. As a result, apps could not write to their own directories, and oobe of the first setup could not
write to its own Temp and could not even unpack the text of the licence terms [measured].

Therefore:

- When the new kernel starts a drive for the first time (there is no `POCKETNT.JOURNAL` and no `POCKETNT.INDEX` yet) and
  `security.bin` is usable, it writes a mark on the root of C: (the extended attribute `user.nt.rights`). Only drives with the
  mark are looked up and checked.
- A drive without the mark is exactly as in 0.5. To get file rights, the drive has to be reset to its original state.
- When a drive with the mark is once started without `security.bin` or with `POCKETNT_FILES=off`, the mark is removed: that time
  the programs were again given made-up answers. After measuring the cost of `off`, that drive is therefore no longer checked.

| Where the drive comes from [measured, with the APK of 0.5, its own unpacker and two newly made packs] | Mark | Result |
|---|---|---|
| A new drive unpacked from the new pack | yes | The first start is normal, SETUP after 15 seconds |
| A drive of 0.5, with POCKETNT.SETUP deleted so that it counts as interrupted during the first start, `--update --repair` | yes | Not a single descriptor is left after the repair; after the first start the made-up entry is not there either |
| Killed 7 seconds into the first start of the new kernel, `--update --repair` | yes | As above |
| A drive on which 0.5 has completed the first start, `--update` | no | No mark in two starts, there are still 2374 descriptors, nothing is refused |
| A drive with the mark, `--update` to a `security.bin` with two changed lines | yes | `IPHLPAPI.DLL`, which nobody had touched, uses the new line; the directory `WindowsAIK`, which Windows itself had set, keeps its own |
| A drive with the mark, copied without extended attributes | no | The fixed line, no checks |
| Killed between 0 and 315 milliseconds into the first start, 273 times | | Not once "a journal, but no mark"; the other three states are all normal |
| A drive with the mark, without `security.bin`, killed between 0 and 195 milliseconds, 160 times, the mark written back before each | | Not once "the mark is still there, but programs have already started" |

[not prevented] Starting a drive with the mark with the kernel of 0.5 or earlier: the old kernel does not know the mark and will
write made-up answers as before. The app cannot be downgraded; this only comes up in development.

**The fixed line in the log**, by which the app decides, do not change it: `[files] THE RIGHTS OF FILES ARE NOT KNOWN: reason`. It
appears at most three times in one start (once for each of the first three processes). When the rights can be used, it is
`[files] the rights of 6528 files of the image are known, refusals are only logged` (or `count`).

### The cost

`opencost.exe`, 20,000 times for each item, three passes each [measured, virtual machine]:

| | Before (microseconds) | `log` or `on` |
|---|---|---|
| Opening a DLL | 6.7 | 7.9 |
| Opening a registry file | 7.4 | 9.4 |
| Opening a directory | 5.9 | 7.1 |
| Querying attributes | 4.7 | 5.8 |
| A file that does not exist | 3.8 | 3.8 |
| Creating and deleting, with the same descriptor as would be inherited (the user's Temp) | 17.8 | 22.3 |
| Creating and deleting, with a descriptor that has to be kept separately | 14.3 | 29 |

A complete start opens files about 15,000 times and queries attributes about 4,000 times; by the table above, that is about 25
milliseconds more in total, spread over all processes. The limit was 2 microseconds per open, so no further cache was added.

### When the list of refusals is complete

The plan is to decide from one day's log whether the rights can be enforced, so the refusals of `[files]` cannot stop at
`POCKETNT_LOG_LIMIT` as details do (4 MB in the app; a first start writes about 1.3 MB):

- They are not subject to that limit and have their own: 1 MB for all processes of the session together (about 5,000 lines), so
  that a program that opens thousands of names cannot fill the phone's storage. Each process writes the same line only once.
- When this limit is reached, the line `[log] THE LIST OF WHO IS REFUSED A FILE IS NOT COMPLETE: at 1000000 bytes it ends here` is
  written, once in the whole session. **Without this line, the list is complete.** The counter is in the session's shared memory
  (`LogShare`), so it begins at zero with every start; the app only keeps the logs of this start and the previous one.
- This is for files only; the refusals of objects in section 21 still count as details.

Test `loglimit`: when the log is full from the beginning, the 100 refusals of each of two processes are all in the log; 16,000
refusals of four processes together (3.4 MB without a limit) stop at 1 MB; each of the two explaining lines appears once.
[measured]

### What is refused during the first start

[measured] A new drive, up to POCKETNT.APPS, the same with `log` and `on`; in the whole first start there are only these:

| Who | Opens what | Explanation |
|---|---|---|
| oobe.exe (app) | `Data`, `Data\Users`, `Data\Users\DefApps`, to list the directory | App containers may only query attributes (see above); it works as usual |
| netsvcs (LocalService) | `Data\SharedData`, `Data\SharedData\ServiceProfiles`, to query attributes and wait | It is not in Microsoft's descriptor |
| DataMigrationManager (app) | `Data\ProgramData`, to query attributes | As above |
| lsass, wsappx (impersonating the user) | `Data\SystemData\Temp`, to query attributes; to create a subdirectory | Only given to SYSTEM, administrators and services |

One more appears once in every start: when netprofmsvc.dll (the network list service) in LocalService handles its first COM
request, it first impersonates the client (identity query only) and then calls `GetSessionCompartmentId`, and only then is
IPHLPAPI.DLL loaded, which gets C00000A5.

- The same should be refused on the phone [inferred]: the rule is in `SeAccessCheckWithHint`, and neither ntdll's loader nor
  `LdrpMapDllNtFileName` stops impersonating first [static]. Unless another thread of the same process has already loaded it
  there, which cannot be checked.
- Consequence [measured]: when it cannot be loaded, the substitute function of delayed loading answers, and this once gives
  compartment 0 (unspecified) instead of 1; less than 1 millisecond after the service has stopped impersonating, it loads this DLL
  normally, and from then on it is 1 every time. With `log` and with `on`, this service returned the same failed HRESULTs in 25
  seconds (14 each, all 80070490, from the same places and the same number of times); in four starts with `on` no program ended
  abnormally, and the number of programs started was the same as with `log` (27).

With `on`: all 66 tests passed (every session enforcing); the first start is normal; the files and descriptors on the drive are
the same as in the run with `log`, except for one temporary file (what was compared is the build that did not have the mark yet).
With `log`: 66 passed.

Enforcing does not make the first start slower. Two runs with `on` took 102 and 106 seconds, because other work was going on on
the same machine at the time; done in turn while there were no other programs in the virtual machine, each time with a new drive
[measured]:

| | SETUP (s) | APPS (s) | Processor time (s, whole virtual machine) |
|---|---|---|---|
| `on` | 18, 15 | 89, 85 | 73.7, 71.8 |
| `log` | 15, 16 | 85, 85 | 73.5, 72.6 |
| Kernel of 0.5 | 16 | 84 | 72.5 |

### What is refused in daily use

0.6 was run ten times with `log`: Start, Settings, search, Cortana, files, contacts and so on, all on the debugging drive. This
gave 23 lines, and the cause of each was looked up: whether the same would be refused on the phone, and what the program does
next.

| Who | Opens what | Cause | On the phone | What the program does next |
|---|---|---|---|---|
| RuntimeBroker (user) | `Data\PROGRAMS`, `…\WINDOWSAPPS`, to list the directory (100001) | Going down from C:, it looks up the next level in the directory of each level, which is what `GetLongPathNameW` does [static] | The same for WINDOWSAPPS: the user is not in Microsoft's descriptor. PROGRAMS has no descriptor in Microsoft's packages and gets the value that we gave `Data` | It only wants this right for the lookup; opening the apps inside is not affected: "traverse" is not checked |
| FileExplorer, SearchUI, backgroundTaskHost (apps) | `ProgramData\Microsoft\Windows\Caches`, to read the descriptor (20000) | When propsys.dll wants to be the writer of this cache, it first looks whether the directory's descriptor is right [static] | The same: propsys itself defines this descriptor (everything for SYSTEM and administrators, reading for users and Everyone), without app containers [static] | It does not become the writer and reads through a section; when the section cannot be opened either, it uses the one in `Local\`, and failing that its own [static] |
| RuntimeBroker (user) | Creating a directory (4) in `ProgramData\Microsoft\Windows`, creating a file (2) in `Caches` | propsys again, the user has no right to write | The same; when a program of SYSTEM has created it first, the user only reads | See below: looking up this line showed that we left out a check |
| RuntimeBroker (user) | `DPP`, `EFIESP`, `MMOS` (100080, got 80) | wpcoreutil and storageusage count the storage and open every item in C: once; only SYNCHRONIZE is missing | The rule is the same: from the parent directory ntfs.sys only gives "delete" and "read attributes", and SYNCHRONIZE is checked all the same [static, af030]. But on the phone these three are partitions mounted separately, and their lists may differ [inferred] | Leaves these few directories out of the count |
| RuntimeBroker (impersonating an app, level 1) | `profext.dll` | A token that may only be asked for its identity cannot open anything (the same as IPHLPAPI.DLL below) | The same [static] | Loads it after it has stopped impersonating |
| Cortana's backgroundTaskHost (app) | Its own `DeviceSearchCache` and the `AppCache….txt` in it, with ACCESS_SYSTEM_SECURITY (1000000) | `ReplaceFileW` first wants the right to read and write the auditing part, and apps have no SeSecurity [static] | The same, C0000061 | The same function tries again without this bit [static]; the file was replaced by the new one [measured, `log`] |
| DataMigrationManager, mdilbinder (apps) | `ProgramData` and the directories of every level down to `AppRepository\PACKAGES`, to query attributes (80) | There is no app container in Microsoft's descriptor | The same | mdilbinder goes down level by level to its own output directory. It appeared only once in ten runs, because binding is postponed: as long as a WNF state of the shell (418a063ea3bc3875, apparently "the first setup is complete" [inferred]) has no value, apps that are not pinned to Start in advance are only marked "bind later" (CheckDeferMdilBind of AppInstallCSP.dll) [static] |
| netsvcs (LocalService) | `Data\SharedData`, `…\ServiceProfiles` (100080) | It is not in Microsoft's descriptor | The same | See above |
| LocalService | `IPHLPAPI.DLL` | Level 1 | The same | See below |

**A check that was left out: the owner.** The descriptor that propsys gives when it creates `Caches` says that the owner is
SYSTEM. A program of the user is not entitled to declare that something new belongs to somebody else: Windows answers C000005A
(STATUS_INVALID_OWNER), our kernel used to accept it all, the directory became "SYSTEM's", and it was up to whichever program came
first. Now it is the same as ntoskrnl [static, 14048a160], see "Who can be an owner" in section 21.

**Refusing everywhere (`on`), what has been tried up to 0.7** [measured, virtual machine]:

| What was tried | Result |
|---|---|
| The first start of a new drive | 121 seconds to POCKETNT.APPS, no crash; 4 kinds of refusals, all of them in the table above (the two `SharedData`, `ProgramData`, `IPHLPAPI.DLL`) |
| The whole test suite, every session with `on` | 100 of 102 are the same. The other two are meant to differ: `loglimit` counts files that are opened all the same; in `programs` the app creates its own file in `C:\t`, a directory that apps may not write to |
| Start and apps, three rounds | No failure with an earlier kernel; not done yet with the kernel of 0.7 |

The last item needs a drive that has been through the first setup and was made by a kernel with file rights from the very
beginning. Drives made earlier will not do, and neither will one that was copied and then had only C:\Windows and C:\Programs put
in order: the descriptors that Windows had set for the directories of every app are lost there, and opening 11 pages in the
default way shows 136 kinds of files that would be refused, for example the `ActivationStore.dat` of Settings itself.

Test `rights` (with `POCKETNT_FILES=on`). Enforcing has not been tried in the app's sandbox.

## 25. The session's shared memory: what a program that goes around the kernel can do

This is only an explanation, nothing has been changed yet. The conclusions first:

- This memory is writable for every Windows process, app containers included. A program can change it without any system call, so
  the checks of sections 7, 21 and 24 and of the protection levels can all be bypassed.
- Merely making it read-only **does not stop malicious code**: there are two other ways, see below. What can be gained is
  something else: a program that writes to a wrong address no longer damages the whole session.
- The real wall is Android's app sandbox. The most that a Windows program can do is what the app itself can do.

### What it is

A memfd of 1.5 GB that every process maps at the same fixed address 0x3000000000, readable and writable (`win32k/session.cpp`).
Only what is used takes memory: 64 MB after a start, with this size and with the 768 MB it had before; 145 to 198 MB with 14 apps
open, drawn by WARP [measured]. It is larger because suspended apps are kept until memory is short, and the textures of their
windows are in it: with the GPU driver a window has three, 42 MB together, so about 15 open apps would have filled 768 MB
[inferred; not tried, the virtual machine's GPU cannot draw the apps].
Things inside refer to each other with pointers, which are valid in all processes. `VirtualQuery` answers PAGE_READWRITE for it,
and a test program wrote the values it had read back unchanged [measured]. At the end of the first start 108 MB were in use, more
than 80 MB of them for graphics and windows [inferred: it grew from 24 MB to 107 MB when dwm started, between 15 and 30 seconds].

user32 only needs to read part of it: the handle table, windows, menus, server information (on Windows too, the desktop heap is
read-only for user mode). For 32-bit programs it is already like this: `wow::shared_view` makes a separate read-only mapping, and
a difference is subtracted from the pointers.

### What happens when it is changed

[static, derived from reading the code; not built and tried item by item]

| Contents | Where | Consequence of changing it |
|---|---|---|
| The protection level of a process | `ke::Cell::kept.protection` | The check is made by the **requester's own kernel**, which reads its own cell, so once that is changed this limit is gone |
| The descriptors of objects | `Cell::security`, `token_security`, `State::directories` | Remove the DACL and anybody can open it; all of section 21 is void |
| The identity records | `Records` (`nt/identity.cpp`) | By agreement they never change, and all tokens refer to them by number. Change one, and all processes that use this identity change: the user becomes SYSTEM, an app leaves its container |
| The critical flag of a process, the end status | `Cell::kept.critical`, `end_status` | Make the whole phone start again, or make another process look as if it had ended |
| The name table | `State::names`, `shadows` | The events, sections and ports that other programs open by name become different ones |
| ALPC messages and ports | `AlpcMessage`, `Port` | Read and change what others exchange with services (including the password at logon [inferred]); the item `token` decides whom a service impersonates |
| Windows, classes, hooks, message queues, input | `SLOT_WINDOWS` and others | Forge touches and keys, tap "Accept" for the user; read the text of other programs and the clipboard; the addresses of window procedures and hooks are called by **other processes**, which amounts to executing code there |
| The pixels of windows | `Window::surf`, the session's bitmaps | See and change the picture of other programs |
| Microsoft's composition driver | `dcomp/`: the data of the image, the import table, objects (with virtual function tables) | Every process that uses it jumps to the addresses inside, dwm too: executing code there |
| The allocator and locks | `Root::bins`, `ShmLock` | Free blocks are a linked list: change one pointer, and the next allocation of another process writes to any address. Hold a lock, and all processes stop |
| State notifications, power, network, time zone | `SLOT_WNF`, `SLOT_POWER`, `SLOT_PHONE` | False messages |
| The position of the registry journal | `SharedRegistry::end` | Other processes miss changes or read half a record: the registry is damaged, and still is at the next start |
| Words to the app | `Display::message`, `ending` | Say a line to the app; shut down or restart |
| The counters of the log | `LogShare` | The list of refusals stops without saying so: "without this line, the list is complete" in section 24 only holds for programs that mean no harm |

Not in there: the handle table, the token of a process, the contents of the registry, the table of file rights (mapped read-only
by every process). But the first two are in the process's own memory, see below.

### Two other ways

1. **The kernel in one's own process.** Our kernel and the program are in the same address space, and its private memory is just
   as writable for the program: the handle table, the token, the state of `POCKETNT_FILES`. Checks are made in the requester's own
   process, so changing one's own token is enough, and the shared memory need not be touched. [static]
2. **The host's system call instructions.** seccomp distinguishes by address: the `svc` in our program and in libc are let
   through, those elsewhere are caught. A program can jump to such an instruction and use Linux's system calls directly [static].
   It can then open all files of the app, and also read and write other processes: under the same user, both `process_vm_readv`
   and `/proc/<pid>/mem` work [measured, adb shell; not tried in the app's sandbox]. The socket between processes (`RpcOp`) also
   only checks the user, not the rights.

All three ways have to be written specifically against our kernel. Ordinary programs written for the phone will not run into them,
but a program with an error may write into the shared memory.

### What making it read-only would cost

[measured, virtual machine, opened with `mprotect` and closed again once, with 0 to 4 other threads reading]

| Range opened | Microseconds |
|---|---|
| 4 KB | 1.4 to 2.4 |
| 1 MB | 3.7 to 9.2 |
| 32 MB, all in use | 77 to 154 |
| Asking another process and waiting for the answer (socket, 64 bytes) | 21 |

In one first start up to POCKETNT.APPS (83 seconds, about 73 seconds of processor time for the whole virtual machine) [measured, a
kernel with counters added]: 6.5 million system calls, 4.6 million times the `ke` lock, 1.07 million times the heap lock, 70,000
times the registry lock, 70,000 times the composition lock, 5,000 times the user lock. Every system call has to write to the
shared memory (`ThreadRecord::doing`, by which other processes know whether this thread can be ended).

| Approach | What it gives | Cost [calculated from the figures above] |
|---|---|---|
| A. The kernel uses a writable mapping at another address, user32 sees only a read-only one, converted with a difference as for 32-bit programs | A program that writes to a wrong address cannot damage the session; nor can a simple program that knows the fixed address. The writable mapping is still in the process, it only has to be found: **not a wall** | No additional time per call; one more mapping per process. To be changed: the session's address becomes random each time, all pointers of windows, menus and the handle table carry the difference for user32, and pointers that user32 follows directly, such as `text_buf`, are checked one by one |
| B. Normally read-only, opened with `mprotect` when a lock is taken | The same as A; while it is open, other threads of the same process can write as well | Opening 1 MB at most: 3.7 to 9.2 microseconds more each time the `ke` lock is taken, 17 to 42 seconds more processor time for the first start. Opening everything: over a hundred microseconds each time, not feasible. The thread records have to be moved out first |
| C. Put protection levels, identities, descriptors and names into the session host and ask it each time | These few cannot be changed; as long as the other two ways are not blocked, it is still pointless | 21 microseconds each time; doing this for everything that the `ke` lock protects is 95 seconds, asking only when objects are opened and identities looked up would be far less, the number of times has not been measured |
| D. C, plus blocking the other two ways | Close to a real wall | A program's process keeps only one socket, and files, memory and registry are all done for it by another process: that is a kernel of another structure, the opposite of PocketNT's approach |

A small step was tried too: after a process declares itself not dumpable (`PR_SET_DUMPABLE` set to 0), the same user can no longer
read and write its memory [measured]. But `NtReadVirtualMemory` and lsass's `ksecvm` use exactly this way; they would have to be
changed so that the target process does the copying itself, 21 microseconds more each time; and it does nothing about the shared
memory and the first way.

**Recommendation**: do not change it for security in 0.7. A is worth doing, for stability and not for security; there is no hurry
until a program has really damaged the shared memory. Enforcing the rights of files is not affected: its purpose is that Windows'
own programs get the same answers as on the phone, not to stop malicious code.

## 26. Sound (nt/sound.cpp, driver/speaker, crates/w10m-sound)

Microsoft's whole audio stack runs as it is: program → AudioSes → Audiosrv → audiodg (mixing, sample rate conversion, volume) →
our endpoint plug-in `pntspeaker.dll` → shared memory → phone. Recording goes the other way (below, "Recording").

- **The device**: when the host starts and the drive has `System32\pntspeaker.dll` and `POCKETNT.APPS`, it reports
  `ROOT\PNTSPEAKER\0000`, interface class `9f2f7b66-…` (DEVINTERFACE_AUDIOENDPOINTPLUGIN). From this Windows creates the endpoint
  "Digital Output (Phone)", 48000 Hz, 16 bit, stereo. The first start (no APPS yet) has no sound device, so the peak number of
  processes does not change.
- **How other processes learn of an endpoint that arrives late**: MMDevAPI tells other processes "the state has changed to ACTIVE"
  with `EtwSendNotification` (type 6); AudioSrvPolicyManager in Audiosrv only takes in new endpoints in `OnDeviceStateChanged`,
  its `OnDeviceAdded` is empty [disassembly]. This way had never worked before: the kernel left the "registration number" at 0x18
  in the packet at the sender's 0, and when ntdll's `EtwDeliverDataBlock` could not find this registration, it dropped the packet
  silently; now -1 is written (all registrations of the same GUID). Consequence [observed]: in the start in which the endpoint is
  created for the first time, every program got 88890008 (format not supported) when Audiosrv was more than 85 milliseconds
  earlier than the endpoint, 4 times out of 9; after the correction, starts in which it was 93, 112 and 120 milliseconds earlier
  could all play. Test `trace` has a few lines of "one program talks to another".
- **Services**: the image sets the three audio services to start on demand; when there is a device, the kernel changes Start back
  to Microsoft's 2 and the Type of Audiosrv from 0x10 to 0x20, so that it shares a host with the services of its group. Only the
  values 3 and 0x10 are changed, other values written by others are left alone. PhoneAudioSvc has its own account `.\WPAUDIO` and
  therefore a process of its own; it takes about 7 MB (PSS 2.1 MB, another 5 MB in swap) and 8 threads [observed, app].
- **audiodg** exists only while there is sound and ends by itself 30 seconds after the last sound [observed].
  `EnableProtectedAudioDG` is not set: programs that require a protected audio path get Windows' own refusal.
- **Processes** [measured]: normally one more, `svchost -k WPAudio`; during playback another one, audiodg; looked at 47 seconds
  after the last sound, it was gone and the number was the same as before playback. The test script counts 27 normally and 28
  during playback (four more than the app: the launcher, zygote, cmd.exe and the test program). Audiosrv and AudioEndpointBuilder
  are in hosts that existed anyway, and pntsound is gone.
- **First start** [measured, the same kernel, new drives, no other session on the virtual machine, four runs in turn]: from the
  start to `POCKETNT.APPS`, 192 and 181 seconds with pntspeaker.dll, 189 and 199 seconds without; the largest number of processes
  at one time was 28 in all four (as the app counts), and nothing started again. Since no sound device is reported during the
  first start, this is the result it should have. An earlier run took 252 seconds: it did just as much, every part was slower to
  the same degree, and there was no place where it stood still, so it was [inferred] the load at that time, but the load was not
  recorded in that run.
- **The shared memory** (kSoundFd, driver/common/sound.hpp): a ring of 16384 frames. Its size is sealed with F_SEAL_SHRINK/GROW,
  otherwise the reading side could get SIGBUS. The plug-in writes, the phone reads; when nobody reads, the plug-in takes the sound
  away itself by the clock, and programs play as usual. The time is CLOCK_BOOTTIME, that is, Windows' performance counter.
- **A line for the app**: `a 1` means that Windows begins to play, `a 0` that it stops. The first line of every connection carries
  the descriptor of the shared memory, always after `f`. `a +` means that the user pressed "volume up" while Windows itself is
  already at its maximum: the app raises Android's media volume by one step. Windows' volume lies within Android's volume; without
  this line, the user could not reach the phone's maximum volume from within Windows.
- **No Android process is needed**: a thread in the app's process does the playing; pntsound is gone.

A known WAV sent through the whole software stack and compared with the original sample by sample [observed, virtual machine,
`POCKETNT_SOUND`]:

| Item | Result |
|---|---|
| 60 seconds of noise, 2880000 frames | 0 frames lost, 0 frames repeated; also 0 in four runs of 3 seconds |
| Deviation of the samples | At most 2, root mean square 0.5: rounding to 16 bits and Windows' dither noise |
| Beginning | Windows fades in the first 10 ms |
| 44100 Hz mono, 997 Hz, converted by Windows | 997.0000 Hz, no phase jumps, the other components are 60.5 dB below the tone |
| From Start() until the first frame is taken | 10 to 33 ms |
| Difference between the player's clock and what has really been taken | 0 to 10 ms (one period) |
| Volume | -22.50 dB at 100 %; another 16.8 dB lower at 33 %; all 0 when muted |
| Processor (percentage of one core) | audiodg 1.4 %, Audiosrv and PhoneAudioSvc below 0.1 % |

- **Volume**: -22.5 dB is the initial volume of a Windows phone, step 15 of the 30 steps of "Media + Apps", 1.5 dB each
  [observed]. Using the volume keys in the app: the first press only shows Microsoft's own volume bar ("Ringer + Notifications"
  when there is no sound), after that every press is 1.5 dB, and after 15 presses it is 0 dB; after force-stopping the app and
  starting it again it is still 0 dB; when muted, the samples are all 0, and another press brings the sound back. So Windows'
  initial value is not changed. [inferred] The initial value comes from AudioSrvPolicyManager.dll: `…\Audio\VolumeSettings` in the
  image's registry is empty, and the endpoint volume is 0 dB. After a change, Audiosrv writes
  `VolumeSettings\Speaker\MediaPlusVolume` at every step, a 32-bit fraction of full scale in which 0 dB is 0xFFFFFFFF [measured,
  the app's registry journal]; when the kernel sees this value, it notes in the shared memory "whether it is the maximum", and by
  that the host decides whether to send `a +`.
- **Ending the hosts of the sound services** (SIGKILL) [observed]: first that of Audiosrv (the LocalService group), then that of
  AudioEndpointBuilder (the WPTCBNoNetwork group); the session went on both times, and when playing again about 80 seconds after
  each, a sound of 3 seconds was complete. In between there was no sound for about one minute: Microsoft's settings for these two
  services are to start again after 60 seconds the first time, after 120 seconds the second time, and not again the third time
  within 24 hours [registry]; what happens after the third time has not been tested.
- **End of the session** [observed, virtual machine, a test program playing on the phone's side]: 11 milliseconds after SIGTERM
  and 1 millisecond after SIGKILL, the playing thread closed the stream; neither left any process behind. When Android changes the
  output device, the stream is opened again, which succeeded all four times.
- **32-bit programs** [observed]: none of our files has to be put into SysArm32. Playing 3 seconds and 60 seconds lost 0 frames
  and repeated 0 frames. They record as 64-bit ones do.
- Registrations for device notifications: 7 in the busiest process (limit 64), 20 in the whole session (limit 512).
- **Through Android** [observed, virtual machine, played by the app, recorded after Android's mixer with REMOTE_SUBMIX]: 60
  seconds, 2880000 frames, 0 frames lost, 0 frames repeated (the first 10 milliseconds are Windows' fade-in and are not compared);
  compared with the original samples scaled down to the recording level, the largest difference is 0.52, that is, only rounding.
  While other sessions kept the same virtual machine fully loaded, losses of 2880 and 6048 frames within 12 seconds have been
  seen.
- **Events in the app** [observed, virtual machine]:
  - Another app asks for the volume to be lowered: the sound goes on, lowered to 25 % (19.1 against 76.4 measured after the
    mixer), and comes back afterwards; focus lost for a short time: the stream is closed and later comes back by itself; focus
    lost for good: it stays stopped until a volume key is pressed or a new sound begins; no sound during a call, it comes back
    afterwards.
  - Home key pressed: goes on playing, 0 frames lost. Android's media volume is 0: the app says nothing about it (until
    0.7.10-beta2 once for each start), and the volume keys go to Android first.
  - Ending the host of Windows during playback (SIGKILL and SIGTERM): the stream is closed within 0.3 seconds, the app goes on and
    shows "Try again"; after trying again there is sound once more and no process is left over; after three starts and ends, the
    number of the app's descriptors is unchanged (172).
  - When playback is closed, Android's callback may still come once more (this is explained in Oboe's source code), so after
    closing, an empty piece of memory is put at the address of the memory, and the player's structure is kept; each start of
    Windows uses less than 1 KB more, and 70 KB of address space.
  - Unplugging headphones (ACTION_AUDIO_BECOMING_NOISY): this broadcast cannot be sent in the virtual machine, **not tested**.
- Test `sound`: in one whole session, a 64-bit and a 32-bit program (`play`, `play32`) each play 3 seconds of sound that they
  generate themselves, and `tests/sound.py` compares what `POCKETNT_SOUND` has written frame by frame; `speaker` says which
  devices there are. Skipped when the drive has no pntspeaker.dll. The test ends its session by force and leaves unfinished
  install requests behind, so when it meets the pacmanserver of section 5 (`WPTCBCritical`, C0000409) it starts again, at most
  twice, and the logs are kept as `sound.first.log` and `sound.second.log`; any other reason counts as a failure.

### Recording (nt/microphone.cpp, driver/microphone, crates/w10m-sound, since 0.7.10)

Android's AAudio input → shared memory → our endpoint plug-in `pntmic.dll` in audiodg → Audiosrv → the program.

- **The endpoint** is written into the registry before Windows starts (`recording_endpoint` in registry.cpp): 48000 Hz, stereo. The service
  creates only endpoints of loudspeakers by itself from what we report. `MMDevices\DataVersion` has to be there as well: without it, the service
  deletes all endpoints for recording at its first start and then writes the value. The formats are
  16 bit in `{f19f064d…},0` and float in the others; anything else ends with `88890008` or `887c001e`. [measured]
- **The clock**: the engine comes every 10 ms and takes a pass without a packet for a fault in the recording. Android brings the sound in bursts, so
  `pntmic.dll` first gathers 40 ms and then gives one packet of 480 frames a pass, silence if there is nothing.
- **The microphone is open only while a program records**, Windows' screen is in front and Android's permission is granted. The app is told with the
  line `R <1|0>`; the first line of a connection carries the memory. Android's question comes with the first recording, once per start of
  the app. Without a yes, programs record silence, and a video is still saved.
- **The buffer of Media Foundation** is 1 s instead of 10 ms, see 09-camera.md, section 14.
- **The tests** `record.exe` and `record32.exe` (in `sound`): with `POCKETNT_MICROPHONE=steps` the kernel makes numbered frames in bursts of 1024, every
  second one 5 ms late; no frame is lost, repeated or silent. [measured]
- **Not tested**: whether Audiosrv refuses an app without the capability `microphone`, or after the user's no in Windows' settings.

## 27. Vibration (nt/haptics.cpp)

Program → `\\?\ROOT#PNTVIB#0000#{825e8fd3-6467-4a5b-abfb-bb010734ff4d}` → a word in the session's memory → a line for the app →
Android's motor. The class and the request are Microsoft's, undocumented, and the same for everybody who vibrates [disassembly]:
ShellChrome (the navigation bar), eventsnd (ringing, notifications), Windows.Phone.Devices and Windows.Devices.Haptics (apps),
AudioSes, MobileUI, PlatformInterop, UIXAvatar.

- **The request**: code 0x228000, 48 bytes, twelve numbers of 32 bits, so no other form for 32-bit programs: 48, 1, 1, 0, 2, the
  strength in percent, five zeros, and 1 for "on" or 0 for "off". **It has no time.** Each of the eight programs counts the time
  itself and sends a 0 at the end [disassembly]: `VibrationDevice.Vibrate(1000 ms)` sends the two 1.000 s apart, from 64-bit and from
  32-bit programs [measured]. So the last number must not be taken for milliseconds, and an "off" must not be left out: the motor
  would run for a time of our own, whatever the program wanted.
- **One motor, many programs**: who has started it last can stop it. The shell's "off" 35 ms after a touch of the navigation bar
  does not end what an app has begun in between. It also stops when the handle with which it was started is closed, and when the process
  dies. Other requests, and other numbers in these places, are refused and named in the log.
- **To the app**: `V <strength>`, and `V 0` at the end. The state is one word that is changed without a lock, and the host tells what is
  new when it looks. So a program never waits for the app; a start and its end always arrive both, however close they are; and of
  20000 requests in a row, which take 0.1 s, the app hears a few hundred [measured]. A message for each (`tell_display`) took 29 s for them, for
  there is one place for messages, and everybody waits until it is free [measured].
- **The app** (`Motor.kt`) lets the motor run for 30 ms at least, for a shorter pulse is hardly felt, and for 10 s at most; Windows' API
  has a limit of 5 s [disassembly]. It counts as media for Android, like the sound. If Windows ends while the motor runs, it stops
  [measured]. A phone without a motor is passed on (`POCKETNT_MOTOR=0`): there is no device then.
- **The navigation bar**: ShellChrome reads `HKLM\SYSTEM\TOUCH\BUTTONS` when it starts: `Vibrate`, `Intensity` (percent), `Duration` (ms).
  On a real phone they come from its maker; the image has the empty key, and nothing vibrates without `Vibrate`. The kernel writes 1, 80
  and 35 where a value is missing. What is there stays, for Settings → Personalization writes `Vibrate` [disassembly].
  The app received the end 35 to 38 ms after the start in ten touches [measured, app].
- **What needs nothing**: `HapticFeedbackSupported` counts as "yes" if it is missing. `RingerVibrateState` is 3 in the image: 0 is
  neither ringing nor vibrating, 1 only vibrating, 2 only ringing, 3 both [disassembly]. It belongs to the user.
  It does not silence `VibrationDevice`: a program vibrates with 0 and 2 as with 3 [measured]. The app's own switch, "Allow Windows vibration", stops everything.
- Test `haptics`: the answers of the device to a 64-bit and a 32-bit program, the values for the shell, and what a display is told
  of vibrations of several lengths, of two programs at once, of a handle that is closed and a process that is killed.
  The virtual machines have no motor: what it feels like can only be tried on a phone.
