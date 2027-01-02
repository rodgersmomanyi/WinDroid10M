# 02 PocketNT（26100）与 15254 的差异，以及内核试运行

[English](02-kernel.md) · **简体中文**

代码在 `kernel/`（从 PocketNT 的 `kernel/`、`driver/`、`setup/` 复制后修改），PocketNT 原文件的行号指 PocketNT 仓库的 `kernel/src/`。
标记：【实测】在 VM 里运行过；【静态】由反汇编、PDB 类型或扫描得出，没有运行验证；【推断】没有直接证据。

**范围**：所有运行都在 VM 的 adb shell 下（SELinux 关闭，权限高于 App），**没有在 App 沙盒内验证过任何一项**。
这里没有 26100 的系统文件，所以改动对 26100 是否有回归也**没有验证**。

## 1. 结论

- **M1 达到**：`vm.sh boot` 一条命令按 smss（由内核代做）→ 真正的 `wininit.exe` → services.exe、lsass.exe → 自动服务的顺序启动，
  约 6 秒后稳定；`LSA_SUBSYSTEM_INITIALIZED`、`SC_AutoStartPhase1Done`、`SC_AutoStartComplete` 都由系统自己设置，没有任何强制的事件或状态。【实测】
- StorageSvc 自己发布 `WNF_OS_CRITICAL_BOOT_SERVICES_READY`；SystemEventsBroker、LaunchAppSvc、execmanservice 都能 RUNNING；
  按第 5 节建议的启动方式，系统自己发布 `WNF_DEVM_PROVISIONING_COMPLETE`。【实测】
- AppContainer 令牌可以建立、读回，并用它启动进程；容器内的程序能找到系统的 RPC 端点。作业对象的信息类按 ntoskrnl 的规则实现，包括冻结。【实测】
- 会话是一个整体：关键进程死亡、持锁死亡、驱动状态损坏时，整个 Windows 重新启动，如同手机重启（第 9 节）。【实测】
- App 里内核自己只占 **1 个** Linux 进程（会话宿主），其余都是 Windows 的进程；结束的进程 13 毫秒内消失，不留僵尸（第 5 节）。【实测】
- 服务的网络端口对外不可见（第 15 节）；写入的数据在进程被杀时不丢失、不乱序（第 16 节）。【实测】
- 进程只在内核调用的边界结束；被 Android 杀死的进程由会话宿主检查并清理（第 9 节）。【实测】
- `WNF_UMGR_SIHOST_READY` 也由系统自己发布，sihost.exe 一直运行（原因与改正见 08-input.md 第 5 节）。【实测】
- 窗口系统：15254 手机版没有经典 win32k，窗口由用户态的 `MinUser.dll` 管理，画面靠 DirectComposition（`src/dcomp/`，见 07-graphics.md）。

## 2. 符号

msdl.microsoft.com 上有这个版本的 PDB（在 `work/symbols/`，`kernel/tools/fetch_symbols.py` 下载）：

- 有：ntdll（**带完整类型**）、win32u、kernel32legacy、rpcrt4、sechost、services、lsass、svchost、csrss、csrsrv、basesrv、win32k.sys、
  win32kmin.sys、smss、wininit、winlogon、dwm、sihost、gdi32、dxgi、d3d10warp、ucrtbase、sspicli、forwarders/user32、wntdll、wow64、wow64win、
  wx86cpu、wowarmhw。除 ntdll 外只有公共符号。
- 没有（404）：ntoskrnl、KernelBase、win32kbase、combase、rpcss、MinUser、lsasrv、dwmcore、CoreUIComponents、CoreMessaging、d3d11、
  twinapi.appcore、Windows.UI.Xaml。

## 3. 差异表

| # | 项目 | PocketNT（26100） | 15254 | 处理 | 依据 |
|---|---|---|---|---|---|
| 1 | 异常帧 `KiUserExceptionDispatcher` | trap.cpp:134-136：CONTEXT、机器帧、+0x3B0 处 EXCEPTION_RECORD | 记录紧跟 CONTEXT，在 +0x390，没有机器帧 | 已改 | 【实测】 |
| 2 | APC 帧 `KiUserApcDispatcher` | trap.cpp:160-161：CONTEXT 在 +0x30，+0x20 是 KCONTINUE_ARGUMENT | CONTEXT 在 +0x20，用 `NtContinue` | 已改 | 【实测】 |
| 3 | `brk #0xF001 / 0xF002` | trap.cpp：F002 当作断言 | F001 是断言（C0000420），F002 是调试服务，x16=1 为打印 | 已改 | F001【实测】，F002【静态】 |
| 4 | 版本号 | boot.hpp:17 写死 26100 | 从 ntdll 版本资源读取 | 已改 | 【实测】 |
| 5 | CSR 静态数据 `BASE_STATIC_SERVER_DATA` 尾部 | nt/csr.cpp:120-123：0x9C8、自指针 0x9E8 | 0xB30、自指针 0xB50 | 已改 | 【实测】 |
| 6 | LPC | 没有 | lsass、lsasrv、csrsrv、smss、wininit、dwm、wow64 仍用经典 LPC | 新增 nt/lpc.cpp，建在 ALPC 端口上 | lsass【实测】，其余【静态】 |
| 7 | 引导密钥 | 不需要 | lsass 经 `\Security\WxApiPort` 向 wininit 要 | nt/alpc.cpp 里代替 wininit | 【实测】 |
| 8 | KsecDD 0x39006A | 立即成功 | 必须挂起，否则 lsass 访问违例 | 带输出缓冲时挂起 | 【实测】 |
| 9 | AFD 请求 44（地址列表） | 没有 | rpcss 启动时用，失败即崩溃 | 已加 | 【实测】 |
| 10 | 用户连接 USERCONNECT | 0x248 字节 | 0x240 字节；MinUser 另用 `NtModerncoreProcessConnect` | 已加 win32k/minuser.cpp | 【实测】 |
| 11 | SERVERINFO 度量表 | internal.hpp:39-40：0x768、0x8EC | 0x758、0x8DC、0xA60 三张，各 97 个 i32 | 已改 | 屏幕尺寸【实测】，其余【静态】 |
| 12 | `KernelCallbackTable` | internal.hpp:176：user32 的编号 2、73、75、84… | MinUser 只有 16 项，编号含义全不同 | 手机版不做这些回调 | 【实测】不再崩溃 |
| 13 | SecMgr 驱动 | 没有 | 手机版安全管理器，5 个请求码，`SecRuntime.dll` 被 System32 中 124 个文件导入 | 新增 nt/secmgr.cpp：0x22E028 真正设置权限，0x226054 回答应用容器的特权清单（第 21 节），其余只应答；0x226004 未处理 | 0x22E028【实测】 |
| 14 | PnP 接口列表 0x470807 | 一律失败 | 用来枚举磁盘、卷；**没有接口时也必须返回一个空字符串**，只回答长度 0 会让 cfgmgr32 的调用者失败 | 新增 nt/pnp.cpp | 【实测】 |
| 15 | 磁盘与卷 | 每卷一块虚构的磁盘 | storsvc 要一块 GPT 磁盘 | 新增 fs.cpp、nt/disk.cpp（第 6 节） | 【实测】 |
| 16 | 机器与用户 | 写死 POCKETNT、`…-2380912836-1000`、`C:\Users\user`、会话 1 | SID `…-444038987-2781`（DefApps）、`C:\Data\…`、会话 0、独立的 DRIVERS hive | 新增 owner.hpp/.cpp | 【实测】 |
| 17 | 服务改写 `fix_service` | registry.cpp 在内存里改服务 | 由镜像配置完成（01-image.md 第 7 节） | **已删除**，内核不再改任何服务 | 【实测】 |
| 18 | 用户态回调帧 `KiUserCallbackDispatcher` | 输入缓冲在 +0x20 | 展开信息要求 +0x18 是返回地址、+0x20 是机器帧 {Sp, Pc} | 已改，缓冲移到 +0x30 | 布局【实测】（`trap.exe` 用 ntdll 的展开器检查）；手机版目前没有内核发起的回调 |
| 19 | 令牌 | 一个固定的管理员或 SYSTEM | AppContainer、能力、安全属性、受限令牌 | 重写 nt/token.cpp、nt/identity.cpp（第 7 节） | 【实测】 |
| 20 | hive 装载 | `NtLoadKey` 不支持 | AccountProvSvc、ProfSvc、AppX 设置都用 | registry.cpp，日志操作 7、8 | 【实测】 |
| 21 | 目录对象的影子目录 `NtCreateDirectoryObjectEx` | 忽略该参数 | 容器的 `RPC Control` 后面是公共的 `\RPC Control`，rpcrt4 自己不会回退 | nt/sync.cpp `find_behind`：只有打开时才查影子，新建不查 | 【实测】 |
| 22 | 管道的 `PIPE_NOWAIT` | 当作阻塞 | pacmanserver 靠 ERROR_PIPE_LISTENING 立即返回 | 已改 nt/pipe.cpp | 【实测】 |
| 23 | pdc.sys（电源依赖协调器）端口 `\PdcPort` | 没有 | 约 50 个组件使用；没有它 execmanservice 80004005 | 新增 nt/pdc.cpp：任何请求立即批准，从不收回，不通知阶段变化 | 【实测】 |
| 24 | 内存分区、CPU 集合 | 没有 | execmanservice 的资源策略要用 | 新增 nt/partition.cpp（类 0、5）；系统信息类 0xAF | 【实测】 |
| 25 | 启动配置（BCD） | 没有 | bcd.dll、storsvc 读 `HKLM\BCD00000000` | 镜像里的 BCD 挂在该处 | 【实测】 |
| 26 | 事件的唤醒 | 被唤醒的线程只再看一次状态；`SetEvent` 后立刻 `ResetEvent`，其余等待者就漏掉信号 | services.exe 有多个线程等同一个事件并各自重置它，漏掉后要等 30 秒：手机启动约五次有一次卡住 | 手动重置事件记下设置次数，等待者比较次数（`Object::releases`）；线程池等待同样处理 | 【实测】修改前 300 个等待者只放行 112 个，之后 300 个 |
| 27 | 线程栈 | 保护页只在程序自己碰到时扩展 | 内核调用入口和内核代写缓冲时同样扩展；用尽报 C00000FD；纤程栈由 `NtSetInformationProcess` 0x29 保留 | trap.cpp `grow_stack`、nt/process.cpp `reserve_stack` | 【实测】`stack.exe` |
| 28 | 其它 | | 固件变量调用、`NtTraceControl` 0x11、`\Driver` 与 `\FileSystem` 目录、`\Device\DeviceApi\SwDevice`、空句柄的 keyed event、`NtUserCallTwoParam` 3/4/5（wininit）、系统信息类 0x62/0x63/0x9E/0xB6 | 已加 | 【实测】相应的服务不再报错 |
| 29 | “设置某一类信息”的调用 | 不认识的类回答成功 | 见下面的表 | 不认识的类写日志并回答 C0000003，长度不对 C0000004；`syscall.hpp` `refuse_class` | 【实测】`setting.exe`；一次启动加整套测试不再遇到被拒绝的类 |
| 30 | ALPC 句柄属性，类型为 0 | 当作一个句柄去查，回答 INVALID_HANDLE | rpcrt4 收到带句柄的回复后用它表示“其余的不要了”，此时其它字段没有填写 | nt/alpc.cpp `gather` | 【实测】每次启动 10 次，靠类 0x36 的日志发现 |
| 31 | 显示器的信息 | `NtGdiGetCurrentDpiInfo` 没有，等于“成功、全零” | 外壳按其中的标志选内置屏，全零就没有屏幕（mobiledisplaymanager.cpp:302） | win32k/panel.cpp，见下 | 【实测】外壳继续装载 |
| 32 | 终端管理器（TTM），`NtPowerInformation` 0x57 的请求 9 到 0x11 | 没有 | 只有手机版有；外壳等它的事件句柄 | 新增 nt/ttm.cpp | 【实测】“terminal 0 is switched on” |
| 33 | `NtImpersonateThread`、`NtImpersonateAnonymousToken` | 回答成功，什么也不做 | rpcrt4 在每个进程里取一份匿名令牌，以前得到的是空的 | nt/token.cpp；匿名令牌没有任何组。跨进程设置令牌回答 NOT_SUPPORTED | 【实测】`token` |
| 34 | 没有处理函数的 win32k 服务 | 一律返回 0，对 NTSTATUS 类的服务等于成功 | 见第 4 节 | win32k/returns.cpp | 【实测】`setting` |
| 35 | 注册表事务 | 立即生效；回滚回答 NOT_SUPPORTED | wpncore 在事务里建键，发现是新键就回滚；键留了下来，第二次启动起推送平台报 80070002，dwm 以 E0464645 结束 | registry.cpp `RegTransaction`，见下 | 【实测】`transaction` |
| 36 | 进程结束时唤醒等待 | 只唤醒登记过的 | dwm 每次结束都要等满 2 秒 | trap.cpp `stop_others` 总是唤醒全部 | 【实测】2 秒变为 2 毫秒 |
| 37 | 系统信息类 0x7、0x9、0x15、0x73、0x9D | 没有 | 长度和内容按 ntoskrnl 的分支表；0x9D 是“是否处于工厂模式” | nt/system.cpp | 【实测】启动日志里不再出现 |
| 38 | 令牌的完整性级别（`NtSetInformationToken` 25） | 只改数字 | 见下；VaultSvc 用它把容器的令牌变回普通令牌，以前保险箱打不开，许可页的浏览器控件随之停住 | nt/token.cpp `change_integrity` | 规则【静态】，效果【实测】`token raise` |
| 39 | ALPC 数据视图的标志 | 没有处理 | 0x20000：发出后发送者不再需要；0x10000：收到的已用完。rpcrt4 的每个大回复都靠这两个标志释放内存 | nt/alpc.cpp：记下谁还在用一个视图（制造者、在途的消息、读者），没有人用就释放 | 【实测】`port`；以前每个大回复都留下一块会话内存，768 MB 用完时会话会结束【静态】 |
| 40 | ETW（`NtTraceControl`、`NtTraceEvent`） | 只回答成功 | DcomLaunch 里的 dab.dll 靠会话 “UBPM” 得知有人要一个还没有启动的 RPC 接口，由此按触发器启动服务 | 新增 nt/trace.cpp：会话、提供者、实时读取。不写文件；没有内核自己的事件和旧接口 | 【实测】`trace`；AntiTheftSvc 由 RPC 触发启动 |
| 41 | `NtCreateIRTimer`、`NtSetIRTimer` | 没有 | 能唤醒待机手机的定时器，各 broker 和 Power 使用 | nt/iocp.cpp：与普通定时器相同，待机由 Android 决定 | 【实测】不再报错 |
| 42 | `NtFlushKey`、`NtFlushBuffersFile(Ex)`、`FILE_WRITE_THROUGH` | 回答成功 | SQLite、ESE 依靠它们的次序 | 第 16 节 | 【实测】 |
| 43 | `NtMapViewOfSection(Ex)`、`NtUnmapViewOfSection(Ex)` 用在别的进程上 | 前者 NOT_SUPPORTED；后者**不看进程句柄**，会拆掉调用者自己的映射 | CreateProcess 启动每个带包的应用时，ProcThreadExtHost.dll 把应用兼容性数据映射进还没有运行的子进程；被拒绝时 DcomLaunch 以 0xC00000BB 结束子进程（SearchUI.exe）【静态】 | nt/file.cpp：节对象随 `RpcOp::MapView` 交给目标进程，由它自己映射 | 【实测】`remote` |
| 44 | 注册表链接键 | 只有创建它的进程知道它是链接，日志里没有这一项 | 用户的 `Software\Classes` 是指向 UsrClass.dat 的链接。别的进程写进“链接里”的键留在原地，而且是易失的，第二次启动就没有了；AppPreInstaller.exe 因此以 0x86000005 结束 | registry.cpp：`kCreateKey` 记录的类型字段带上 `OPTION_CREATE_LINK`，旧日志仍可读 | 【实测】`link`；第二次启动处理完全部应用 |
| 45 | ALPC：连接断开时还没有被接收的同步请求 | 客户端放弃时释放消息，服务器的队列里仍然留着它 | 服务器随后取到已释放的内存，整个会话随之结束；一个服务停止时出现过 | nt/alpc.cpp：消息记住自己在哪个队列，释放时离开 | 【实测】`port` 的最后一项，旧内核在这里崩溃 |
| 46 | 对刚刚结束的进程的跨进程调用 | 接收出错时循环不结束，调用线程一直占用一个 CPU | | spawn.cpp `recv_fds` | 【实测】`remote`，回答 STATUS_PROCESS_IS_TERMINATING |

第 38 行的补充。令牌的“强制策略”（`NtSetInformationToken` 27）以前不支持。微软账户服务把应用的令牌设成 0（可以写级别更高的对象），再以它的名义写。次序和 ntoskrnl 一样：没有 SeTcbPrivilege 就是 C0000061，进程自己正在用的令牌是 C000012B；被拒绝时写一行 `[token] the policy … is refused`。
首次启动和我们的应用里没有谁被拒绝【实测】。测试 `token`。

第 40 行的细节。程序之间的消息（`EtwSendNotification` / `EtwNotificationRegister`）以前从来没有到过收信的一方：内核把包里 0x18 处的“登记号”留成发送方的 0，ntdll 的 `EtwDeliverDataBlock` 找不到这个登记，就不声不响地丢掉【反汇编】。
现在写 -1，也就是同一 GUID 的所有登记。映像里只有 MMDevAPI.dll 和 WinRtTracing.dll 登记这种消息；MMDevAPI 用它告诉别的进程声音设备的来去。测试 `trace`：子进程登记，父进程发送；没有这一行时测试说 “NO MESSAGE CAME”【实测】。

第 45 行的补充。服务器停止监听时，线程池的回调把回答留给线程池去发（`TpCallbackSendAlpcMessageOnCompletion`，rpcrt4 这样做），关端口之前由 `TpWaitForAlpcCompletion` 问内核（`NtAlpcQueryInformation` 第 11 类）是否都发完了。
以前内核不认识这一类，线程池不等就继续，最后几个回答就发给了已经关闭的句柄。现在等到数目够了为止；ntoskrnl 无限期地等，我们最多等 30 秒并写日志（`without the last answers`）。测试 `promise`、`promise32`【实测】。

第 31 行的细节。DisplayManager.dll **不**从 PnP 属性得知显示器：它用 `EnumDisplayMonitors`、`GetCurrentDpiInfo`、`QueryDisplayConfig`、`DisplayConfigGetDeviceInfo`
（1、2、3、6、−7）和 `EnumDisplayDevices`；`CM_Register_Notification` 只让它再看一遍，`DevGetObjectProperties` 只用于无线显示器【静态】。
所以没有伪造设备属性，只让 GUID_DEVINTERFACE_MONITOR 能枚举到 `\\?\DISPLAY#Default_Monitor#1&0&0&UID0#{…}`，各处回答同一个名字。
**到来通知没有实现**：显示器一直都在，没有东西需要通知。触摸屏同样列在 HID 接口类里（nt/pnp.cpp `kClasses`）。

尺寸取 Lumia 950 的 5.2 英寸（65 × 115 毫米），镜像自己没有写明。按 win32kmin 的算法（视距 18 英寸，算出 377%，表里取下一档）得到缩放 **400%**，即 384 DPI。

**DPI：15254 自己就有 384 和 96 两个答案**，我们按下表回答：

| 问法 | 手机上的答案 | 依据 |
|---|---|---|
| `NtUserGetDpiForMonitor` | 声明过了解 DPI 的进程 384，其余 96 | win32kbase，进程字段初值 0x10【静态】 |
| `LOGPIXELSX/Y`、`dmLogPixels` | 96 | win32kmin 的 `GetDpiSetting` 固定回答 96，`GetDpiSettingWithNoDefault` 和 `GetWin8StyleDpiSettingFromRegistry` 固定回答 0；模式里没有值时用前者，设备报告 0 时 win32kbase 也填 96【静态】。cdd.dll 实际填什么没有查明【推断】 |
| `GetDpiForSystem` | 没有这个函数：user32、MinUser、gdi32 都不导出 | 导出表 |
| 窗口的 DPI | MinUser 的 `GetWindowDpiAwarenessContext`、`GetThreadDpiAwarenessContext` 固定回答 −3（按显示器），不问内核；内核里的字段只用于声明了 GDI 缩放的进程 | 【静态】 |

**已知缺口**：Windows 会给不了解 DPI 的进程一个缩小了的屏幕，连坐标一起换算；我们没有这样做。

第 35 行的细节。每个进程内存里各有一份注册表，日志文件是进程之间的通道，所以事务的记录先留在事务里，提交时一次写进日志；回滚或最后一个句柄关闭时，按相反顺序撤销本进程内存里的改动。
提交前别的进程看不到，进程中途死亡也不留下任何东西。**与 Windows 不同**：本进程的其它线程在提交前就能看到。事务结束后，再通过它打开的键写入得到 C0190003。
用旧内核启动过的 C: 盘里，`…\PushNotifications\CurrentMirroringAccount` 会留有一个没有值的键，要删掉一次。

第 32 行的细节。设备两个：1 号显示器，2 号触摸屏（种类 2，说明 0x10，即 RIM 的类型）。`NtPowerInformation` 0x57 的其它内部请求：4 回答“否”，7 回答 0x20 个零字节，
5、6、0x1B 是可以忽略的命令（理由写在代码旁边）；其余写日志并回答 NOT_SUPPORTED。这里不能用 INVALID_INFO_CLASS：BrokerInfrastructure 和 Power 会因此停止启动。

第 38 行的细节（ntoskrnl `NtSetInformationToken` 的第 25 类）【静态】：级别最高 0x4000，否则 C0000446；**提高**需要 SeTcbPrivilege（C0000061），而且令牌不能正在被使用（C000012B）；
低于 0x3000 时去掉十种管理员特权；**从 0x2000 起，容器的令牌不再属于容器**，这正是 VaultSvc 需要的。

第 29 行的细节。长度和取值范围来自 ntoskrnl 的分支表【静态】，出现次数来自一次启动的记录【实测】。每一类的理由也写在代码旁边。

| 调用 | 保存并能读回 | 接受但没有效果，理由 | 其余 |
|---|---|---|---|
| 进程 | 0x5 基本优先级、0x12 优先级类、0xC 错误模式（子进程继承，`CREATE_DEFAULT_ERROR_MODE` 除外）、0x1D 关键进程（意外结束时写日志，Windows 会停机）、0x31 控制台宿主、0x34 缓解策略（只禁止被攻破的程序才做的事） | 0x47 关闭无效句柄时是否抛异常：`CloseHandle` 每个进程关掉一次，我们从不抛；要求打开时拒绝。0x52 电量统计用的名字：没有人统计。0x36 无效句柄抛异常：改为逐条写日志，否则会替我们的错误惩罚服务 | 拒绝；0x23、0x29 有实现 |
| 线程 | 3、0x19 优先级，0x16 I/O 优先级，0x18 页优先级，0x12 关键线程，0x26 名字 | 0x11 对调试器隐藏：没有调试器 | 拒绝；5、0xA 有实现，5 不接受主令牌（C00000A8） |
| 令牌 | 原有的加 0x1B 强制策略 | 0xE 登录会话计数、0x10 审核策略：lsass 的记账，没有对应物；0x11 来源只接受系统会话 0x3E7（我们固定回答它） | 拒绝 |
| 系统 | | 0xA8 允许使用的 CPU：由 Android 统一安排 | 拒绝 |
| 注册表键 | 5 句柄标记（kernelbase 存放 `KEY_WOW64_*`，一次启动约 4700 次，以前读回总是 0） | | 拒绝 |
| 虚拟内存 | | 0 预读、1 页优先级：只是建议 | 拒绝 |
| 文件 | | 0x27 有效长度（我们那里是零）、0x2B I/O 优先级 | 拒绝 |
| 工作者工厂 | 0xA 栈大小 | 2、3、9、0xB、0xD、0xE：线程数量和去留，我们按“有工作且无空闲线程就加一个”处理 | 拒绝 |
| 作业 | 以前就拒绝 | | |

优先级只保存，不传给 Linux：普通应用不能提高优先级，谁先运行由 Android 决定。
`NtQueryInformationProcess` 0x18（会话号）以前固定回答 1，手机只有会话 0，已改正。类 1 是配额，类 2 是读写计数，以前把读写计数放在类 1 里；原来的 0x58、0x5C 是编出来的，已删除。
后来加上的：进程 0x21、0x27（I/O 和页优先级，保存并读回，资源管理器给每个应用设置）、0x45（所在作业的内存）；系统 0x7B（可用、已提交的页数）。
对别的进程里的线程，这些仍然拒绝（NOT_SUPPORTED）：结束线程、读写线程上下文、设为关键线程、排入 APC。挂起、恢复可以。
排入 APC 以前回答成功而从不执行，现在拒绝并写日志（`[thread] an APC at …`）。

与 15254 一致，不用改【静态，且上述程序都经过它们】：PEB（0x7A0）、TEB（0x1838）、KUSER_SHARED_DATA（0x708）中 PocketNT 写入的全部偏移；
RTL_USER_PROCESS_PARAMETERS 到 0x3F0 为止（总长 0x410，26100 为 0x448）；API set v6；NLS；HANDLEENTRY；SHAREDINFO 前 0x28 字节。
`LdrSystemDllInitBlock`（长 0xD0）PocketNT 只取地址、从不填写，因此 CFG 关闭；ARM32 的 WOW64 会需要它。

**文件的当前位置**属于文件对象，不属于句柄：几个进程继承或复制了同一个句柄，就从同一个位置接着读写。以前内核先问位置、读写、再把位置移过去，分成几步，两个进程同时做就互相覆盖
（测试 `position`：三个进程一起往一个文件写，发布版 0.4 丢掉 16% 到 48% 的数据，一起读时同一段读到两次）。现在用不带位置的 read/write，由 Linux 一步完成【实测】。
同类的一处：几个程序各自打开同一个文件、只要求追加的权利（FILE_APPEND_DATA），写入也分“看末尾在哪”和“写”两步，会互相覆盖（同一测试，丢 15% 到 35%）。现在这样打开的文件带 O_APPEND。写入偏移 −1（“写到末尾”）的仍是两步。
0.4 做的盘有没有因此损坏【实测】：首次启动到装完应用再加 20 秒，进程之间只传过 11 个可写的文件，都是 AppXSvc 交给 ByteCodeGenerator.exe 的 `JSByteCodeCache_*`，写入都指明位置；没有一次写在“当前位置”，也没有追加。第二次启动没有共享的文件。所以启动和安装不受影响，会遇到的是命令行里几个程序一起写同一个重定向文件。

没有审计：ALPC 各属性的布局（lsass、RPC、COM、CoreMessaging 能用；安全属性按 ntoskrnl 核对过，包括上下文句柄 −2）；激活上下文只确认程序能启动。
超时：很远的绝对时间会溢出 `steady_clock`，`deadline_of()` 把它截到 100 年。

## 4. 系统调用覆盖

`python3 kernel/tools/syscalls.py work/rootfs/core/c/Windows/System32 kernel/src` 给出完整名单。

| | 服务数 | 已有 | 缺 |
|---|---|---|---|
| ntdll | 456 | 314 | 142 |
| win32u | 411 | 187（含 `src/dcomp/`，仍在增加） | 224 |

“已有”只表示有处理函数，**不表示行为正确**。反过来，PocketNT 有约 395 个处理函数在 15254 没有对应服务（经典 NtUser/NtGdi）。

### 没有实现的服务怎样回答

失败要让调用者看得出来。ntdll 的服务都返回 NTSTATUS，得到 C0000002；win32u 的服务分两种：返回 NTSTATUS 的同样得到 C0000002，返回 BOOL、句柄、数量的得到 0 和错误码 120。
每个进程对每个服务只写一次日志，内容是名字、参数和回答的种类。

类型没有现成的来源：win32k.sys 只是一层转发，公开符号不带类型。`kernel/tools/returns.py` 从两处推断：系统 DLL 里调用者怎样检查返回值（看第 31 位的是 NTSTATUS），
以及 win32kbase/win32kmin 里服务自己怎样失败（返回状态，还是设置错误码；对结果做符号扩展的不是 NTSTATUS，56 个由调用者确定的 NTSTATUS 服务里没有一个这样做）。
结果写在 `win32k/returns.cpp`：四个家族（`NtDComposition*`、`NtDxgk*`、`NtGdiDdDDI*`、`NtRIM*`）加单独的名字；工具最后会列出表与证据不一致的服务，现在没有。
没有证据、按第二种处理的有 8 个，列在表后。

### 启动到外壳的过程中真正被拒绝的【实测】

按第一次使用的先后，1440×2560 屏幕，直到 oobe 的页面出现：

| 秒 | 服务 | 谁 | 结论 |
|---|---|---|---|
| 0.2 | `NtMapCMFModule` | 每个进程一次 | 语言资源的缓存。镜像里 `C:\Windows\rescache` 是空的，现在明确回答 C0000098（没有有效的缓存）；ntdll 对任何错误都改用文件，结果与以前相同 |
| 0.5 | `NtTranslateFilePath` | storsvc | 有退路 |
| — | `NtCreateIRTimer` | broker、Power | 已实现（第 41 行） |
| — | `NtGdiDdDDIGetDisplayModeList` | dwm | 已实现 |
| — | `NtGdiDdDDIQueryProcessOfferInfo` | dxgi | 有意拒绝 |
| — | dxgk escape 1034 | d3d | 见 07-graphics.md |
| — | `NtCompositorNotifyForegroundChanged` | dwm | 见 07-graphics.md |
| 关机时 | `NtSetThreadExecutionState` | wininit | 没有后果 |

信息类和请求码：系统信息类 0x49（mshtml）、0x86（与商店应用的许可证有关，内核不提供，回答“不支持”）、0x8F；
网络 98000012、98000022；磁盘 455610D4；SecMgr 22E014。都不在“到画面”的路上。

### 会让调用者误以为成功的实现

2026-12-26 把 nt/ 里“回答成功或等待、实际什么也没做”的服务查了一遍。

已改正：

| 服务 | 以前 | 现在 |
|---|---|---|
| `NtNotifyChangeKey`、`NtNotifyChangeMultipleKeys` | 回答“等待中”，永远不通知 | 见下一节 |
| `NtFlushProcessWriteBuffers` | 只有调用线程自己过了内存屏障 | `membarrier`，进程的所有线程都过。.NET 的垃圾回收依赖它。Android 8、9 不许应用调用它，Linux 4.14 之前也没有它：这时用信号打断每个正在运行程序的线程，让它在信号处理函数里过屏障（`barrier_in_all`）。测试 `barrier`（一把锁，其中一个线程拿锁时自己不过屏障）：3,000,000 轮里，用信号时一次也没有出错，不调用时出错 57 到 111 次【实测，Android 9】 |
| `NtSetDefaultLocale`、`NtSetDefaultUILanguage` | 忘掉 | 写进注册表，查询从那里读（nt/locale.cpp）；0 使“待定”的显示语言生效。镜像里只有英语的界面资源，其它 15 种语言只有输入法文件 |
| WNF 状态 | 重启后全部为空；名字从 1 重新编号，经纪服务保存的名字可能再发给别人 | 名字里第 10 位表示内容要保留（镜像自带 80 个），生存期 1 的名字本身也保留；都在 `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Notifications`，键 `Data` 里是 {序号, 内容} |
| `FSCTL_REQUEST_OPLOCK`（0x90240） | 拒绝 | 见“机会锁” |

还没有做，按重要性排列：

1. `NtSetSecurityObject` 用于目录、端口、令牌：接受，不保存，会话里谁都能打开，日志里有一行。事件、内存段、进程等已经做完，见第 21 节。
2. `FileAllocationInformation` 不预留空间；`NtQueryOpenSubKeys` 总是 0。

以前列在这里、现在已经做完的：`NtPowerInformation` 的电池和电源设置、NSI 0x12001F 的网络变化通知，见第 17 节。

没有后果的（没有谁会去做这件事）：审核消息、`NtNotifyChangeSession`、`NtSetUuidSeed`、`NtLockVirtualMemory`、`NtResetWriteWatch`（总是回答“全部写过”，这是安全的答案）、定时器精度、
0xA8 处理器集合、磁盘优先级、`NtAlpcDeletePortSection` 与 `NtAlpcDeleteResourceReserve`（我们没有为它们保留任何东西）。

### 注册表通知（nt/keywatch.cpp）

规则来自 ntoskrnl 15254【静态】，每一条都在测试 `regnotify` 里【实测】：

- 只能给一个**事件**；键没有完成端口，也不能同时给 APC 和“与线程无关”的标志。多键形式最多再加一个键。过滤位以外的位、多于一个的附加键都是 C000000D。
- 过滤和“包括子树”由一个打开的键的**第一次**调用决定，以后的调用不能改。
- 每次调用通知一次。两次调用之间的变化会留下来：下一次异步调用立即回答 **0**（不是 0x103），事件已设置，状态为 0x10C。同步调用直接回答 0x10C，等待可以被 APC 打断。
- 关闭最后一个句柄、删除键、线程结束：状态 0x10B。标志 0x10000000（RegNotifyChangeKeyValue 的 THREAD_AGNOSTIC）使它在线程结束后继续有效，这时不写状态块。已删除的键：C000017C。
- 值的写入和删除是 4；子键的建立、删除、改名和配置单元的装卸是父键上的 1；安全描述符是 2 或 8。**把值设成原来的内容不算变化**：没有通知，也不写日志。
- 事务里的变化在提交时才通知。

做法：所有进程本来就共用一份日志。每个进程在自己的槽里放一个 8192 位的过滤器，记录它在看哪些键；写的一方只看这些位，命中才唤醒那个进程，由它读日志后逐个判断。
没有轮询，没有每个监视一个线程；进程被杀时，它的槽一起消失。

### 机会锁（nt/oplock.cpp）

AppXDeploymentServer 在删除旧包的文件之前申请 RWH 锁：得到（等待中）说明没有别人打开，才删除。被拒绝时文件留在盘上，以后每次安装都再试一遍（一次运行 3266 次）【静态，次数实测】。
锁是主机文件上的一个标记，与共享方式的标记放在一起，持有者无论怎样结束都会消失。别的进程要打开时先在文件上留下标记并唤醒持有者，然后等它回答、关闭或死亡。
与 Windows 不同：一次就降到“没有”，不先降到较低级别；写者在打开时、而不是写入时打破 RH 锁。旧式请求（LEVEL_1、BATCH 等）没有见到有人用，拒绝。测试 `oplock`。

**关闭句柄时的一处竞争**（2026-12-26 改正）：查看机会锁的线程在查看期间持有所有带锁文件的引用。程序恰好在这时关闭最后一个句柄，文件的删除和请求的结束就推迟到那个线程上，可能删掉刚刚重新建立的同名文件。
现在 `NtClose` 等它看完，自己结束文件。测试 `oplock` 的最后一项：别的进程不停地打开另一个文件，3000 次“关闭即删除”，以前每次有 240 到 290 个请求没有结束、160 到 210 个文件还在，现在 5 遍都是 0。

### 出现次数多的拒绝

| 请求 | 谁 | 结论 |
|---|---|---|
| 系统信息类 0x86 | 应用安装、防火墙规则 | 与商店应用的许可证有关，内核不提供，回答“不支持” |
| FSCTL 0x900A4（SET_REPARSE_POINT） | profext.dll，建立新用户目录时的旧式链接（“Application Data”等），一次 72 个 | 卷的属性说明不支持，拒绝一致 |
| 系统信息类 0x8F、0x91 | cdpusersvc 等 | 没有安全启动策略：80430006；0x91 回答 {0, 0} |
| 磁盘 0x70224、子进程的信息类 0x41 | psmsrv.dll：磁盘统计、应用能让出多少已提交内存 | 只是记账 |
| 系统信息类 0x6D，查询和设置 | psmserviceexthost.dll（DcomLaunch）：内存压缩进程用了多少、能否收回【静态】；运行 900 秒时见过一次 | 我们没有内存压缩，拒绝是实话 |
| 设置系统信息 0x82、0x38 | services.exe 合并服务的相同页；sysmain 的预取 | 我们没有这两样 |

同一句“不支持”每个进程只写一次，第 10、100、1000 次时再写一次并带上次数（`PN_REFUSED`）。

### 缺口优先级

| 级 | 内容 | 谁需要 |
|---|---|---|
| A | `NtMIT*`、`NtRIM*`、`NtMITCoreMsgK*`、合成表面余下的部分 | dwm、Start 出画面和输入 |
| B | 进程信息类 0x20、0x40；系统信息类 0x71、0x9F、0x49（都在运行中见过） | 多个服务，目前失败但不致命 |
| B | `NtCreateProcessEx`（WER 快照）、`NtGetNextProcess/Thread`、`NtQueryInformationByName`、`NtSuspend/ResumeProcess`、`NtCancelSynchronousIoFile` | 崩溃报告、shell、文件 |
| B | `NtPowerInformation` 其它级别、`NtSetThreadExecutionState`、`NtPlugPlayControl`、`NtSaveKeyEx`（bisrv 导入）、`NtQuerySecurityPolicy`、签名级别 4 个 | 电源、媒体、代码完整性 |
| C | `NtRestoreKey`、`NtReplaceKey`、`NtOpenRegistryTransaction` 与 KTM、邮槽、调试对象、`NtCreatePartition` | 少数服务 |

有意不实现：`NtFilterTokenEx` 返回 NOT_IMPLEMENTED、`NtRevertContainerImpersonation` 返回 UNSUCCESSFUL，与 15254 的 ntoskrnl 相同【静态】。
已知行为差异：有名定时器和 I/O 完成端口只在本进程内可见；NPFS 对容器的 `LOCAL\` 别名没有做。

## 5. 启动与服务

```
kernel/scripts/vm.sh boot [SERVICE...]     # 启动手机，稳定后列出所有服务、三个门状态和 Linux 进程数
pocketnt --root DIR --session NAME --boot  # App 用：同样的启动，不需要任何程序
```

`--boot` 时会话宿主先运行一次 lsass（只为补上缺的 SAM/LSA 数据库，已有就立即退出），然后启动镜像里的 `wininit.exe`，其余由它完成。
稳定后运行的服务见 `tests/expected/boot.txt`。镜像从未启动过时首次启动的服务更多，名单以 01-image.md 为准。

### Linux 进程数

Android 对一个设备上所有 App 的子进程总数限制是 32。【实测，`tests` 的 `app`，以及每 5 毫秒取样一次的测量】
超过时按父进程的重要性排序，再按年龄，**先结束最早的**【静态，PhantomProcessList.java，android16-release】。我们的进程只有一个父进程，所以先被结束的是会话宿主和最早的服务，整个 Windows 随之结束。

| | App（`--session`） | `vm.sh boot` |
|---|---|---|
| 内核自己的 | 1：会话宿主；它的一个线程负责启动进程 | 3：启动器、zygote、宿主 |
| 只为观察 | 0 | 2：cmd.exe、svctable.exe |
| 播放声音时 | +1 `audiodg.exe`，最后一个声音之后 30 秒左右结束；播放的线程在 App 自己的进程里（第 26 节） | 同左 |
| 使用 Direct3D 的程序 | 只有 StartHost.exe，且 `POCKETNT_GPU=1` 时：+1 `pntgpu`（这个变量里写程序名或 `apps` 时，只用于测试：每个这样的程序 +1）。默认关闭，用 WARP，没有这个进程（见 07-graphics.md 第 13.13 节） | 同左 |

其余全是 Windows 的进程（旧镜像加 PhoneSvc 时最多 25 个，稳定后 24 个；新镜像的数字见 01-image.md）。所以要减少进程只能合并或去掉 Windows 的服务组。
首次启动最多同时有 **28 个**（App 的算法：宿主、wininit.exe 和它们启动的 26 个），在安装第一个应用时，约 27 秒处：AppPreInstaller.exe、hubtilerestorehost.exe（或另一个安装用的辅助程序）、oobe.exe、RuntimeBroker.exe、dwm.exe、sihost.exe、20 个服务和系统进程。
0.5 与 0.6 的候选、`POCKETNT_FILES` 为 `log` 与 `on`，五次首次启动的名单都相同【实测：由日志里每个进程的开始和结束算出，不靠取样】。加上声音（和显卡）的进程还可能多 1（或 2）个，离 32 还有 2 个。
首次启动的测量脚本数出的是 32：多出启动器、zygote、cmd.exe、svctable.exe 四个，App 里没有。

由宿主的线程启动进程，不比单独的 zygote 慢。启动前后要用的东西在 fork 之前全部准备好，子进程里只有系统调用，因为宿主有很多线程。

### 进程预算（budget.cpp）

用户在 Android 里关掉“限制子进程”时，App 传 `POCKETNT_PROCESSES=0`：内核不结束、也不拒绝任何进程。没有关掉时（App 传 28，这也是默认值）：

- **数什么**：宿主、它（或 zygote）启动的全部子进程（含声音、显卡），加上正在启动的；和 App 里一样。从 shell 启动时多出的启动器、zygote 和第一个程序不算。
- **新进程会超过预算时**，先结束**挂起最久的应用**：作业被 Windows 自己冻结（JobObjectFreezeInformation）至少 1 秒的。整个作业以状态 1 结束，和 psmsrv.dll 的 PsmpTerminateJobObject 相同；PSM 从作业的“没有进程了”这条普通消息得知，应用再打开时正常启动。
- **不会被选中的**：没有被挂起的（前台的应用、刚恢复的）；同一个包还有没被冻结的进程在运行的（后台任务）；有关键进程的作业。
- **刚才还在前台的那个应用排在最后**：只有不结束它，这次启动就会被拒绝时才结束它（见下）。
- **没有可以结束的应用时**，由要启动的程序是谁决定：

| 要启动的 | 可以结束什么 | 到第几个 | 没有位置时 |
|---|---|---|---|
| Windows 自己的任务，按名字：backgroundTaskHost、Groveler、SecTask、SpeechRuntime、UpdateUEFIDb、wermgr | 挂起的应用（刚才在前台的除外） | 27，最后一个位置留给别人 | 0.5 秒后拒绝 |
| 其他一切：应用、它的辅助进程、服务 | 同上，再加空闲 10 秒的 smartscreen、backgroundTaskHost | 不等待到 29；等 1.2 秒后用最后一个，30 | 最多等 5 秒，然后结束刚才在前台的应用；还是没有才拒绝 |
| 我们的服务 `C:\Programs\W10M\setup.exe` | 同上，但从不结束刚才在前台的应用 | 29 | 最多等 60 秒：没有人在看，但它要写进盘里的会丢 |

- 数字按默认的 28 算；多出的最多 3 个，不等待时总数不超过 29。正在结束的进程还没有走完时再多等 3 秒。拒绝是 STATUS_INSUFFICIENT_RESOURCES（1450），不留下交给子进程的引用。
- **为什么按名字认任务**：它们和用户点的程序由同一个服务启动（LaunchApplicationSvc、rpcss），调用者的栈里看不出是谁要的【实测】。StorageSense.exe 不在里面，它是用户自己打开的“存储”。
- **为什么是 1.2 秒**：刚离开前台的应用挂起满 1 秒才算数。以前 0.5 秒后就拒绝，所以正在切换应用时，新的那个会被拒绝。
- **每秒一次**，宿主检查：现在超过预算、而且有应用挂起了，就结束它，没有应用时结束一个空闲的辅助进程；`POCKETNT_CANARY` 里的替身少了一个，预算在这次会话里减 3。
- 日志：`[process] BUDGET: ended <名字> (suspended for n s), m left`、`… ended <名字> (idle for n s), m left`、`… <名字> waits for a place, m run`、`… no app to end, <名字> starts all the same, m run`、`… refused <名字>, m run`、`… Android has begun to end processes of the app, from now on n`。

**上限到底是多少**【静态，AOSP 的 `services/core/java/com/android/server/am/PhantomProcessList.java`，`trimPhantomProcessesIfNecessary`；12、14、16 三个版本的规则相同】：

- 比较是 `MAX_PHANTOM_PROCESSES < 个数`，默认值 32（`ActivityManagerConstants.java`）：**32 个还可以，33 个才多**。算的是所有应用合起来的数，手机厂商可以改默认值。
- 结束的只是多出来的那几个。先按父应用的 oom adj 排，对系统越不重要的应用，它的子进程越先走；同一个应用里，**最早知道的先走**。源码注释里的“younger one first”说的是排序，结束是从队尾开始的。
- 所以我们在前台时，后台应用的子进程先走；我们在后台、别的应用在前台时，我们的先走。我们自己的里面先走的是两个替身（`cat`），它们最早启动。同一毫秒里一起被发现的，进程号小的先走，平常也是它们。
- 替身也算在里面：平常 28 + 2 = 30，不等待的最多 29 + 2 = 31，最后一个位置 30 + 2 = 32。那时别的应用只要还有一个子进程就多了：走一个，内核随后把预算减 3。所以 30 只作最后一个位置。

同一个文件里还有第二条路（`checkExcessivePowerUsage`，每 5 分钟一次）：应用在后台、又没有前台服务时，它的一个子进程占用处理器超过 25%（15 分钟以后只有 2%），Android 就结束**全部**子进程和应用自己。有前台服务时不检查【静态】。

**用满时的样子**【实测，旧镜像的调试盘，预算 28，另有三个不相干的程序占着位置】：

| 场景 | 结果 |
|---|---|
| Cortana、获取帮助、设置、存储、draw64、page64，各 14 秒，两遍 | 全部打开，“设置”没有崩溃；SystemSettingsBroker.exe 等了 2.0 秒和 0.8 秒（那时最后一个位置还要等 2 秒）；被拒绝的只有任务 |
| 同样六个，每个只停 3 秒，三遍 | 全部打开，最多 30 个 |
| 30 个都占满时启动服务 W10MApps | setup.exe 等 6.2 秒后运行；这段时间里 services.exe 照样启动了别的服务 |

**平常有多少个**【实测，调试盘加上 0.7 配置里的服务分组和 Wi-Fi，不用显卡进程；按 App 的算法】。声音和相机两行是单独测得的增量：

| 场景 | 个数 | 多出的 |
|---|---|---|
| 只有开始屏幕（20 秒和 150 秒后） | 22，有声音 23 | 声音常驻一个：svchost -k WPAudio |
| 正在播放声音，以及之后 30 秒 | 再加 1 | audiodg.exe |
| “设置”的 Wi-Fi 页 | 24，有声音 25 | SystemSettings.Phone.exe、SystemSettingsBroker.exe；Wi-Fi 本身不多出进程，WlanSvc 和 pntwifi 在 netsvcs 里 |
| 记事本+ | 23，有声音 24 | 应用自己 |
| 它的文件选择器 | 24，有声音 25 | FileExplorer.exe；“选择一个应用”的列表不多出进程 |
| 相机+ 打开 | 再加 2 | 09-camera.md：打开前 26，打开后 28，旧的服务分组 |
| 打开过几个应用以后 | 到 28 为止 | 挂起的应用留着，满了才结束 |

**正在等结果的应用**（12 月 27 日）。应用打开文件选择器、相机界面或另一个应用（LaunchUriForResults）并等它的结果时，PSM 在约 0.35 秒后就把它挂起，和用户离开它没有两样。
以前进程数到了预算，它可能正好是“挂起最久的”（常常是唯一的）那一个：它一结束，选择器也随之关闭，用户刚点的就丢了。
Windows 自己知道谁在等：资源管理器对它们用 `UiFrozenDNK`、`UiPausedDNK` 等策略（DNK：不要结束），由 modernexecserver.dll 选，不经过内核【静态】。内核看得见的只有**谁刚才在前台**：

- PSM 给前台应用的作业 90% 的处理器（作业信息 15 类，值 {1, 9000}，来自 `SYSTEM\ResourcePolicyStore` 的策略 SoftCapHigh）；离开前台时先取消，再给 1%（开始屏幕）或一个权重 {3, 5}，0.06 到 0.1 秒后挂起【实测】。
- 打开选择器时：FileExplorer.exe 先得到 90%，0.25 秒后 Notes+ 失去它，再过 0.09 秒被挂起【实测】。“选择一个应用”的列表由 sihost.exe 画，这时应用不挂起。
- 所以规则很简单：最后一个失去 90% 的应用排在最后。平常回到开始屏幕时它也是用户最可能再打开的那个。选择器再打开一个应用时，规则只保护中间的那个【推断】。

win32k 的前台窗口在手机外壳里用不上，不能拿来判断。

**手机内存不足时**（不设 `POCKETNT_SUSPENDED` 或设为 0；App 传的就是 0）。不限进程数时，Windows 把打开过的每个应用都挂起留着，内存小的手机上 Android 会因此结束整个 App。所以宿主每秒看一次 `/proc/meminfo`。两种情况算内存不足：

- `MemAvailable` 不到手机内存的十分之一（这条线最低 512 MB，最高 1.5 GB）；
- 交换区剩余不到五分之一，而且 `MemAvailable` 不到手机内存的三分之一。

这时结束挂起最久的应用。下一个最早在 3 秒以后，要等没有进程正在结束，而且内存仍然不够：应用占的内存在它结束后过一会儿才空出来。

- 选谁、怎么结束、哪些例外，都和上面的预算是同一段代码。所以这些会留下：刚才在前台的应用；在后台播放的，因为 Windows 不挂起它；挂起不到 1 秒的。它从不拒绝启动，和 `POCKETNT_PROCESSES` 互不影响。
- 别的 Android 应用也会让 `MemAvailable` 下降。这时我们挂起的应用就像 Android 自己的缓存进程一样结束，每 3 秒一个；留下的是 Windows 本身、前台的应用和它之前的那一个。
- App 可以读 `/proc/meminfo`：SELinux 允许每个应用读（`allow appdomain proc_meminfo:file r_file_perms`）【读了 AOSP 12、14、16 的策略】。读不到时什么也不结束。
- **为什么要看交换区**【实测；Android 16、6 GB 内存、3 GB zram 的虚拟机，打开了 14 个应用，另有一个程序在占内存】：交换区只剩十分之一时，仍有 900 到 1800 MB“可用”，其中大部分是文件，用到时得重新读；第一条线在这里是 598 MB。到了这十分之一，Android 的回收（lmkd）就不再只结束缓存的应用。内存占得很快时，它结束了正在前台的 App 本身（“min watermark is breached and swap is low”），整个 Windows 也跟着没了，而这时一个挂起的应用都还没有结束。
- 有了第二条线，每秒占 64 MB 时【实测，同一台机器】：交换区剩 18% 时结束了“设置”，3 秒后结束了计算器，之后剩 23%，没有再结束别的。应用占的内存在它结束后约一秒空出来。
- 这几条线只是按这一台机器定的。真机的交换区常常更满，在那里会怎样还没有测过。内存在一两秒内用完时，不管线定在哪里，每 3 秒一个都太慢。
- 日志：`[process] MEMORY: ended <名字> (suspended for n s), a of t MB were available, f of s MB of swap`。

**最多留几个（`POCKETNT_SUSPENDED=n`）**，代替上面的做法。挂起满 1 秒的应用多于 n 个，就结束挂起最久的，直到剩 n 个。App 现在不再设它（0.7.9 之前：4 GB 为 3，6 GB 为 5，8 GB 以上为 8）。
按作业计数：Cortana 占两个（SearchUI.exe 和 RemindersServer.exe 各是一个挂起的作业），所以上限是 3 时，它开着就只剩一个别的应用【实测】。
后台任务的宿主 backgroundTaskHost.exe 不算在内：它小（约 26 MB），PSM 在 90 到 150 秒后自己结束它；算进去就会为它结束一个真正的应用。
日志：`[process] SUSPENDED: ended <名字> (suspended for n s), m kept`。

**为什么不让 PSM 自己做**【静态】：PsmServiceExtHost 的内存监视器（RmpMemoryMonitor…）只看内存的数量，由分区信息（NtManagePartition 0 类）和一个事件 HighCommitCondition 得来（NtManagePartition 5 类给它三个，它关掉另外两个）；它按优先级和占用选应用，不按最后使用的时间，还有一条重启手机的路。注册表里唯一的个数 `MaxResidentCCTApplications` 读进来以后没有找到使用它的地方。要它按进程数行动，就得给它假的内存数字。
内存真的不足时，这才是 Windows 自己的路：把手机的 MemAvailable 如实变成那些事件，由 Windows 自己选。还没有做：现在由内核自己选（见上），它建立这些事件，但从不触发。
那条“重启手机”的路（RmpMemoryMonitorRebootIfAble）其实不重启手机，它让自己所在的关键进程 svchost -k DcomLaunch 以 fastfail 结束，会话因此重新开始。走到那里要几个条件同时成立：提交量到了“危急”一级；**已经没有任何应用可以结束**；分区的 CustomizationFlags 第 0 位是 1（我们的注册表里是 0x2F，成立）；注册表 `HKLM\System\ResourceManager\RebootOnLowCommit` 不是 0（没有这个值也算成立，我们没有）；最多再等 5 秒后提交量仍不低于上限的 89%。微软自己的开关就是把 `RebootOnLowCommit` 写成 0。

**没有人用了却还在的辅助进程**【实测，不限个数的 20 分钟会话；预算 26 的会话】。没有找到一个是被我们的内核留住的（没有不归还的引用，也没有不响的定时器）：

| 进程 | 谁结束它，多久以后 |
|---|---|
| smartscreen.exe | 自己：最后一次有事做之后正好 300 秒 |
| SystemSettingsBroker.exe | 自己：最后一个客户**结束**后约 10 秒。“设置”只是挂起时它一直在（15 分钟后还在，14 MB） |
| backgroundTaskHost.exe | PSM：任务做完后约 0.4 秒冻结，90 到 150 秒后以状态 1 结束整个作业 |
| RemindersServer.exe | 只有 PSM：它在 wWinMain 里给自己加一个引用，从不归还，这是微软的写法。随 Cortana 一起冻结、恢复，Cortana 还在它就在（11 到 21 MB） |
| svchost -k wsappx（两个） | 自己：300 秒和 600 秒 |
| svchost -k LocalSystemNetworkRestricted、DllHost.exe | 自己：约 123 秒，6 到 8 秒 |
| SpeechRuntime.exe | Cortana 打开时要它（等“你好小娜”），预算用满时被拒绝；它自己多久后结束，没有测过 |
| 第二个 RuntimeBroker.exe | 从没有见过 |

**不限个数时的内存**【实测，虚拟机，WARP】。八个地址（“设置”两次、获取帮助、Cortana、四个演示应用）轮流打开三遍，然后放着不动：

| 时刻 | Windows 的进程 | PSS 合计 | 其中私有 | 手机的 MemAvailable |
|---|---|---|---|---|
| 开始屏幕，20 秒后 | 25 | 629 MB | 360 MB | 4061 MB |
| 最后一个应用之后 | 35（最多 36） | 1325 MB | 925 MB | 3412 MB |
| 5 分钟后 | 32 | 1076 MB | 897 MB | 3314 MB |
| 10 分钟后 | 31 | 1059 MB | 891 MB | 3523 MB |
| 15 分钟后 | 32 | 809 MB，另有 232 MB 换出 | 658 MB | 3023 MB |

没有崩溃，也没有应用被结束。挂起的应用一直留着（每个 32 到 200 MB，最大的是获取帮助，32 位应用各约 100 MB），因为 Windows 只在内存不足时结束它们。它们不再增长：第三遍以后没有新的进程，dwm.exe 的私有内存是 60、65、65、65、63 MB。

**直接画图的程序留下的画面**（已修复）。用自己的交换链的程序（draw64、draw32，也就是每个游戏）每次被结束，会话里都留下它的两张画面，29.5 MB，dwm.exe 一直占着：开关 32 次应用后它从 60 MB 涨到 260 MB。
原因：程序送出一帧时，win32kbase 先为窗口管理器打开一个合成表面的句柄，写进令牌；谁取走令牌谁关句柄。令牌要等这一帧画完才进队列，程序在这之间被冻结、结束（几乎每次都是），令牌没了，句柄留在 dwm.exe 里，表面和两张画面也就留着。
现在内核记下“已经给了、令牌还没进队列”的句柄（`early_handles`），程序死后由 dwm.exe 自己关掉（`dcomp/graphics.cpp`）。再测：每次结束后都只剩开始屏幕的三张画面，dwm.exe 60 → 62 MB。查找用 `POCKETNT_TEXTURESTATS=1`。没有覆盖的情况：程序还活着、只是丢掉设备时，那个表面留到程序结束。

测试 `budget`：结束的顺序、有两个进程的作业、有后台任务的、刚恢复的、多出的、最后一个位置、拒绝、拒绝后引用已归还，替身被结束，挂起的应用只留两个；内存不足（用假的数字）：何时开始、间隔、何时停止、谁留下；任务先被拒绝，别的启动等到有位置为止，空闲的辅助进程被结束。

被信号结束的进程自己写不了日志，由宿主（或 zygote）回收时写一行 `ended by signal N without a word`；内核自己的线程不再屏蔽表示出错的信号，所以它们出错时也有 `[crash]` 一行。它在 Windows 里的退出码固定为 C0000005，这个数字不说明真实原因。

### 首次启动中断

PhoneProvisioner 在请求安装应用**之后、装完之前**就写下 `ColdBootDone`；此时整个会话被杀，下次启动 pacman 不再继续，oobe 和 Start 永远不出现（在约 12 秒中的第 4、7、11 秒中断都如此）【实测】。
内核在 `WNF_DEVM_PROVISIONING_COMPLETE` 发布时建立文件 `config\POCKETNT.SETUP`，意思是**“这个盘可以使用了”**。
**约定**：App 发现 `POCKETNT.JOURNAL` 存在而 `POCKETNT.SETUP` 不存在，就把盘恢复到解包后的状态（App 里测得 0.6 秒，不用重新解包）。

这个时刻**不要后移**到 AppPreInstaller.exe 结束。它由 oobe 在区域页之后启动，在 App 里要工作几分钟，那时用户可能已经在 oobe 里作了选择，恢复会把这些选择删掉。
如果需要知道“预装应用全部装完”，那是第二个文件 `POCKETNT.APPS`，App 只用它决定唤醒锁和通知，不用来恢复。
规则：AppPreInstaller.exe **自己**结束（被信号结束的不算），而且 `AppRepository\Packages` 里有名单上最后一个应用（设置，2a4e62d8-…）的目录。
它按固定次序安装，遇到第一个失败就停，所以最后一个在，前面的都处理过了。退出码没有用：正常结束是 0x80070002。它不保证每个包都在：名单里某一项内部被拒绝的包（6 个，有意的）不会使它停下。

**我们的服务说了算（0.7 起）。** 还有一种情况会少一个应用：登记一个自带磁贴的应用（例如设置）时被中断，下一次登记碰到旧磁贴，会失败一次（0x80070127），再下一次才成功；AppPreInstaller.exe 之后不再运行【实测】。
所以服务 W10MApps（`C:\Programs\W10M\setup.exe`，11-apps.md）检查缺什么并补上，内核等它的话。约定是服务自己的键 `Services\W10MApps` 里的两个值：

| 值 | 谁写 | 意思 |
|---|---|---|
| `ChecksApps` = 1 | 镜像 | 这个盘上的服务会检查 |
| `AppsComplete` = 1 | setup.exe，在结束之前；检查之前先清掉 | 名单上的应用都在，或者试了三次启动还不行 |

有 `ChecksApps` 时只有服务说了算：内核在 setup.exe 自己结束时看一次，`AppsComplete` 是 1 就写标记；不看“设置”的文件夹（装不上的可能正是它），AppPreInstaller.exe 的结束也不算（那时的 `AppsComplete` 可能是以前留下的）。没有 `ChecksApps` 的盘和以前一样，在 AppPreInstaller.exe 结束时看“设置”在不在。
setup.exe 被杀、崩溃或者会话中断，就没有 `POCKETNT.APPS`；服务下次运行时再看。它有三个触发：安装程序结束了、开始屏幕好了、有应用被卸载。
所以在用户还没有做完首次设置时中断了补装，下一次启动里安装程序不再运行（oobe 已经写下 `AppInstallerCompleted`），服务要等到首次设置做完、开始屏幕出现才运行；在那之前，每次启动 App 的“正在设置”会一直到它自己的上限（10 分钟）【按触发器推断】。
测试 `apps` 用 cmd.exe 代替 setup.exe，包括写下 `AppsComplete` 之前和之后各中断一次。真正的 setup.exe（1.3.0-rc1）在丢了“设置”的盘上：约 2 秒补好，随后就有 `POCKETNT.APPS`【实测，一次】。
在三次完整安装里见到它写出：一次在 App 里（114 秒，91 个应用），两次在 adb shell 里。【实测】

**被中断的安装在下一次启动时可能使系统再重启一次**（`WPTCBCritical` 的 svchost 以 C0000409 结束）。这是微软自己的错误，不是内核的【实测】：
- pacmanserver 把每个安装请求的进度存在 StateRepository 和 `pacman.edb` 里；下次启动时把没做完的请求取回来（`DefaultActivityContextStore::GetActivityContextFromStore`），并记下“这是恢复的”。
- 对恢复的请求，它把当时的那一步先回滚再执行，两次用**同一个** DatabaseInserter 对象。若中断发生在“把应用写进磁贴数据库”这一步（事件 0x23），回滚在对象里留下一个独占的指针；
  接着执行时这个对象被按位复制两次，每个副本的析构函数都释放这个指针。平常的安装里每一步用新的对象，指针是空的，所以从不出错（54 个包、216 步都是这样）。
- 断点看到的次序：取回请求 → 回滚 0x23 → 执行 0x23，指针 30C8AD0 → 第一个副本释放它 → 第二个副本再释放一次 → ntdll 的堆检查结束进程。专门在这一步中杀掉整个会话 26 次，3 次如此；没有回滚的那些都正常。
  **同一个错误也会以 C0000005 出现**：如果第一次释放之后那块内存已经被别人用了，第二个副本的析构函数（pacmanserver+166740）读虚表时就失败，在 +166778；平常的 C0000409 是同一个析构函数里后面七条指令（+166794）的那次释放【比较了两种日志的调用栈】。
  见过两次，在测试 `net` 和 `nlm` 里。这两次有没有取回请求，日志里看不出【推断】。App 按退出码 4 重新启动，两种都一样；测试的重试规则目前只认 C0000409。
- 那么手机怎样承受它【推断】：用的是同样的 pacmanserver 和 ntdll，这里没有内核的参与，手机也会重启。只有在安装内置应用期间、在每个包约 0.2 秒里的那 0.05～0.1 秒断电才会遇到。重启后的下一次启动通常不再取回那个请求，安装继续进行（这里 1 次，另外的中断测试 5 次），但不总是这样，见下一条。没有见过循环，也没有见过一块盘一直坏着。
  **存在连续两次**：12 月 27 日，同一块盘上连续两次启动都在同一处结束（WPTCBCritical，C0000409，pc 相同）；第二次之后复制的盘连续启动 5 次，5 次都正常【实测；复制时那块盘上还有测试在写，不是干净的快照】。原因只是推测：此前这块盘上约有六个会话在启动约 20 秒后被强行结束，可能每个被中断的请求各耗去一次启动【推断】；App 的重启次数上限要留出余地。
  **什么时候回滚**【证】：只有产品已经登记过（也就是更新）时，没做完的请求才会被取回，否则它被删除；取回后只有第 20、21、23、25～28 步先回滚。第一次安装的请求因此不会走到这里，这就是以前 61 次落在这一步的强杀都没有引出崩溃的原因。
  **崩溃之后会恢复**【实测】：从一块崩溃过的盘在那次启动之前的数据库开始，保留注册表，重放 6 轮，6 轮都是恰好崩溃一次（UtkUXPackMan.xml，第 0x23 步），其后两次启动都没有崩溃，PhoneProvisioner 正常结束，那个请求不再被取回。没有看 Start 的样子。日志丢失、每次都重新开始预配的最坏情况只看到一轮，没有做完。
  被中断的更新留下的应用状态停在 3（“正在更新”），不只是崩溃的那一个：那块盘上有 38 个。能不能打开还没有试过。
  **App 的盘上没有见过它**【实测】：完整的第一次启动里 754 步全部在 `POCKETNT.SETUP` 之前，之后只有 Skype 的 16 步，没有 0x23；正常完成的盘以后的两次启动各是 0 步、0 次回滚。出现过崩溃的测试盘是因为启动前删掉了注册表日志，Windows 又从头开始预配；有一次崩溃没有删日志，那次为什么又开始预配还不知道。
- App 要做的就是现有的规则：没有 `POCKETNT.SETUP` 时把盘恢复原状，就不会有要恢复的请求；`POCKETNT.SETUP` 之后、`POCKETNT.APPS` 之前被中断的安装，遇到“重新启动”时再启动一次会话。

更早的一次完整安装没有写出它：内核按 `AppRepository\Packages` 找目录，而盘上的大小写是另一种。
内核自己要用的 C: 上的路径，现在一律经过 `path_on_c()`（fs.cpp），与程序打开文件用同一套不分大小写的查找；找不到时写日志。测试 `apps` 用两种写法各试一次。
可用的标志【静态】：不带参数启动的 AppPreInstaller.exe 在结束前总会发布 WNF 状态 0x11900B29A3BC5875，数据是 4 字节 HRESULT（oobeeng.dll 等着它）。
**单凭它不够**【实测】：完整的一遍在这个镜像上给出 0x80070002（最后去找不存在的键 `HKLM\Software\Microsoft\ADC`）；中途被杀过一次、少装了一个应用的盘，第二遍也给出 0x80070002。

| 观察 | 说明 |
|---|---|
| execmanservice | 需要 BrokerInfrastructure 先运行：后者装入 psmserviceexthost.dll → resourcepolicyserver.dll，execman 调用它的 RPC 接口；否则 800706D9 |
| BITS | 有任务时自己改成自动启动；`com.exe` 跑过之后表里会出现 “auto 1077” |
| 任务计划起来后 | 自动启动 PhoneProvisioner.exe、DataMigrationManager.exe、`C:\test\netlogctl.exe`、WinsockSec.exe、SecTask.exe |
| lsass 对会话 1 要令牌 | 没有处理，目前没有后果 |
| PhoneSvc | 没有调制解调器也能运行，而且**必须运行**：PhoneOm.dll 无限期等待它发布的 WNF 状态 1188063DA3BC3875，禁用时 oobe 的许可页卡死、按钮是灰的【实测】。电话功能本身没有检查 |
| AudioEndpointBuilder、Wcmsvc、CDPSvc、WLID2MSA | 不能运行，没有分析（不在 Start 的路径上） |

RUNNING 只表示服务报告已启动。

触发启动：表中按需的服务靠触发器启动，RPC 接口一类经过 ETW（第 3 节第 40 行）和 BrokerInfrastructure。镜像保留类型 6 的触发器 76 个。

### 建议的启动方式（已写入 `crates/w10m-image/profiles`）

已在 VM 里用注册表日志设成下面的值，从首次启动状态启动 3 次：约 7 秒后稳定，27 个服务运行，没有自动服务缺席，最多 20 个 Linux 进程，
`WNF_DEVM_PROVISIONING_COMPLETE` 由系统自己发布；PhoneProvisioner 写入注册表的内容与不禁用任何服务时相比没有缺少。【实测】

改回自动（从 `full.toml` 第 150 行起的那条规则里去掉）：AccountProvSvc、ProfSvc、UserManager、StorageSvc、LaunchAppSvc、BrokerInfrastructure、
CoreMessagingRegistrar、TaskSchedulerSvc、pacmanservice、execmanservice、InputService、CryptSvc、FontCache。Schedule 保持按需。

禁用（保留的服务都不依赖它们，按 `DependOnService` 检查过；只有 KeepWiFiOnSvc 和 Netlogon 依赖其中的服务，前者也在表中，后者按需且用不到）：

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

- **不要禁用 `dmwappushservice`**（名字像遥测，其实属于设备管理）：禁用后 PhoneProvisioner 在 `coredpus.dll` → `configmanager2.dll` 里反复 Sleep，
  `WNF_DEVM_PROVISIONING_COMPLETE` 一直不发布，而服务表看起来一切正常。保持按需即可。【实测】改动禁用名单后都要看这几个门状态，不能只看服务表。
- NetSetupSvc、WSearch 已经是 `disabled`，不变。MEDIADATASVC（ARM32）在 ARM32 程序能运行之前也是禁用，现在改为按需：程序要用媒体库时由 `ZMediaLib_Client.dll` 启动它；服务被禁用时
  XNA 的 `Media_Initialize` 以 80070422 失败。它的包里写的是 2，那样每次启动都会运行。旧镜像的盘由内核把 4 改成 3。【虚拟机实测】它在 32 位的 `svchost.exe` 里运行，占 35 MB（Pss），
  没有程序询问时不用处理器时间（测试 `medialib32`）。
- 音频（AudioEndpointBuilder、Audiosrv、PhoneAudioSvc）、Dhcp、NlaSvc、CDPSvc、WLID2MSA 保持按需：Start 或设置以后可能要用，这里没有判断。
- PhoneSvc 原先也在上面的名单里，这是错的（见“启动与服务”的表）。它要：原来的启动值 2、依赖 AccountProvSvc、账户 `.\WPCRITICAL` 及其用户目录、单独的服务组 `WPCritical`（多一个进程）；还要有一个地区（`Control\CommonGlobUserSettings\Control Panel\International\Geo` 的 `Nation`：没有时 PhoneUtil.dll 在首次启动写空指针）。镜像配置已照此修改。
- 任务计划会启动几个控制台程序（WinsockSec.exe、`C:\test\netlogctl.exe`、两个 DuMigrationProvisioner），当时都以 C0000142 结束。
  原因在我们这边（第 20 节），真机上能运行。它们是测试和升级工具，仍可以从镜像去掉。

### ALPC：两处让服务误判的地方

- **`NtAlpcQueryInformation` 第 3 类**（AlpcConnectedSIDInformation）：调用者给出一个 SID，问端口另一端是不是它。是，回答 0；不是，C00002A0（STATUS_SERVER_SID_MISMATCH）；没有连接，C000000D。
  以前拒绝，后果很远：应用向 PSM 登记（RegisterProcess）失败 → PLM 得不到“Running”的变化 → 外壳一直显示 “Loading…”。改正后设置、存储、文件资源管理器显示出自己的内容【实测】。
  `NtAlpcConnectPort` 的 RequiredServerSid 用同一个判断。`NtAlpcConnectPortEx` 的服务器安全要求还没有检查。
- **消息的 Sequence**（上下文属性 +0x10）：每个连接、每个方向从 1 开始数，请求、数据报、答复、取消和关闭消息都算，连接请求不算。以前总是 0。rpcrt4 用关闭消息的号码判断前面的消息是否都处理完；
  0 使它过早释放连接，DcomLaunch 大约 13 次启动里崩溃一次。用 8 次强制结束验证【实测】。我们在**接收**时编号，因为撤回的消息对方看不到。
- **服务器的进程被结束时，没有回答的请求要退回去**（第 45 行的另一半）。以前我们只发“端口已关闭”（类型 5），请求本身被删掉；rpcrt4 的异步调用只在收到**自己那条请求的取消消息**时才结束，所以服务宿主一死，等它的调用永远等下去，有时还拿着锁：有 Wi-Fi 网卡时结束 WlanSvc 的宿主，以后所有网页请求都停住。结束别的服务（Dhcp、Dnscache、NlaSvc、nsi、Wcmsvc）时，改正前后没有区别【实测】。
  ntoskrnl 的做法【静态，417B48、4192B0、418F00、392B68、419578】：端口关闭或断开时，客户端每一条还没有回答的请求，服务器收到了的和没有收到的都一样，退回给发送者，类型 12（LPC_CANCELED）、数据 0、总长 0x28、带发送者自己的 MessageContext；在调用里等的线程直接被叫醒，没有消息；视图、句柄、安全上下文在这之前释放；类型 5 最后到。本来就不要回答的消息（标志 0x200）不退回。
  还没有连上的客户也一样：连接请求以类型 12 退回，rpcrt4 用 1722（服务器不可用）结束这次连接。以前服务器收到连接请求、没有回答就结束时，等着的连接永远等下去，不等的得不到消息【实测】。
  请求里带着文件或管道的句柄时，发送者的进程替接收者保留一份；退回时由发送者自己关掉（`let_go`），以前永远开着，管道的另一头等不到结束。
  全部在测试 `port` 里：一个服务器进程被结束，每种等法各一个客户，编号、上下文、通知次数、内存和管道都检查【实测】。没有比较的一处：等着的连接失败时我们回答 C0000041；真内核只在服务器拒绝时回答它，其它情形是等待的结果。
- **`ping` 是另一回事**：正在运行时结束 nsisvc 的宿主，它还是永远等下去【实测，三次；不结束宿主时继续】。iphlpapi 发出请求后无限期地等一个事件【静态，IcmpSendEcho2Ex】，只有 NSI 服务转来的通知会设置它；宿主立即重新启动，内核的回答也被新的服务收下，但 `ping` 的登记在旧的里面；它收到类型 12 和 5，nsi.dll 却不重新登记【跟踪】。真手机很可能一样【推断】，因为没有时限的等待和不重新登记都是微软的代码。

### 产品类型位

`KUSER_SHARED_DATA.SuiteMask` 现在从 `ProductOptions\ProductSuite` 计算，是 0x10110，其中 0x10000 是 PhoneNT。mshtml 靠这一位选择手机的合成方式（dcompm.dll，不登记自己的窗口）；
缺了它，oobe 许可页的正文是空的。另一半原因是用全局句柄共享的纹理，现在已实现。【实测】正文现在能显示。

### 处理器的功能

程序用 `IsProcessorFeaturePresent` 问处理器会什么，答案是 `KUSER_SHARED_DATA` 0x274 处的一张表。以前这张表是固定的，不看实际的处理器。现在按 15254 的 ntoskrnl 填（0x698ce4）【静态】：

| 编号 | 什么时候有 |
|---|---|
| 2、12、18、19、23、24、25、27、29 | 总是：每个 ARMv8 处理器都有 |
| 30（AES、PMULL、SHA1、SHA2） | 四样都有时，看 Android 给的 HWCAP |
| 31（CRC32） | 有时 |
| 26（外部缓存）、34、43、44、45 | 没有：15254 的内核不设 26，其余是以后的 Windows 才有的。34、43 到 45 只在不是手机的 Windows 上按 HWCAP 给 |

说多了比说少了坏：bcryptprimitives.dll 问 30，得到“有”就用 AES 指令【静态】，处理器没有时程序以非法指令结束。发布版 0.6 还是固定的表，在没有 AES 指令的手机上会这样【推断，没有这样的设备可试】。
测试 `cpu` 打印 0 到 63 里说“有”的；虚拟机上是 2 12 18 19 23 24 25 27 29 30 31。

## 6. 磁盘

一块 GPT 磁盘，布局在 `src/fs.cpp` 的 `kLayout`，`nt/disk.cpp` 由它回答所有几何、布局、区段、分区信息请求，`nt/pnp.cpp` 由它列出接口：

| 分区 | GUID | 内容 |
|---|---|---|
| 1 DPP | `{504e5400-…-000000000001}`（自编） | `C:\DPP` |
| 2 EFIESP | `{8183040a-8b44-4592-92f7-c6d9ee0560f7}` | `C:\EFIESP` |
| 3 MainOS | `{a76b8ce2-0187-4c13-8fca-8651c9b0620a}` | `C:` |
| 4 MMOS | `{27a47557-8243-4c8e-9d30-846844c29c52}` | `C:\MMOS` |
| 5 Data | `{504e5400-…-000000000005}`（自编） | `C:\Data`，挂载点（有重解析点） |

- 磁盘 GUID `{ae420040-13dd-41f2-ae7f-0dc35854c8d7}`。EFIESP、MainOS、MMOS 和磁盘的 GUID 来自镜像自己的文件。
- 可以打开 `\\.\PhysicalDrive0`、`Harddisk0PartitionN`、`HarddiskVolumeN` 和接口路径；没有扇区，读写返回 INVALID_DEVICE_REQUEST。
- 先前写的“StorageSvc 80070FA0 是因为没有磁盘”只对了一半：还因为空接口列表的回答方式不对（表中第 14 行）。

### 路径走不出给定的盘

到 0.5 为止，内核把宿主的整个 `/` 当作 Z: 盘。App 里它只是不列出，按名字照样能打开，于是任何程序都能绕过文件权限读写 App 的私有文件：从盘外面进去的注册表日志、映像副本、内核日志，以及 `/proc` 下其他进程的内存。现在默认没有这个盘，只有开发用的 `--host-drive` 才把它加回来；App 不用，测试也只在检查它本身和用链接拼成的盘（`apps`）时用。

逐项查过【实测：测试 `outside`，普通用户和 SYSTEM 各一遍，读、写、新建文件和目录、查询属性、打开目录、把 C: 的文件移过去】：

| 途径 | 0.5 | 现在 |
|---|---|---|
| Z:，经 `\??\`、`\DosDevices\`、`\GLOBAL??\`、`GLOBALROOT`、不带前缀 | 通 | 没有这个卷 |
| `\Device\HarddiskVolume9`、`Volume{504e5400-…-09}`，直接或经 `GLOBALROOT` | 通 | 没有这个卷 |
| `..`、`/`，从各个目录、各个卷、用目录句柄做起点，最多 12 层 | 不通：到卷的根为止 | 同左 |
| 名字里有值为 0 的字符：`C:\..` 后面跟一个 0，宿主只看到 `..` | **通**：能打开和列出盘所在的目录，再往下不行 | C0000033 |
| 程序自己建的重解析点、符号链接、硬链接 | 建不了 | 同左 |
| 程序自己建的盘符（`\??\Q:` 指向别处） | 能建，但打开文件时不看它 | 同左 |
| 宿主放在盘上的符号链接 | 通 | 只能通到盘内的地方，否则 C0000022，日志一行 `a link leads out of the drives` |
| `\Device\PhysicalMemory` | 没有 | 同左 |

- 只在路过符号链接时才向宿主查真实路径，平常的打开没有多出系统调用。
- `--drive D=目录` 照旧：启动内核的人给什么目录，程序就能到那里。
- 内核自己从盘外打开的（`security.bin`、`signed.tsv`、映像副本、日志、`/proc`）都不经过程序能说出的路径。
- 程序再没有文件路径能到另一个进程的内存。剩下的途径是 `NtReadVirtualMemory` 一类，要先打开进程，受描述符和保护级别管。会话的共享内存映射在每个进程里，这不是路径，也不因此改变：绕过内核系统调用的恶意代码仍然挡不住（第 24 节）。
- 注册表的文件、日志和索引在盘**里面**（`C:\Windows\System32\config`），所以这一节管不到它们，管它们的是文件权限（第 24 节）。

## 7. 令牌

- 令牌 = 会话内的小状态 + 不变的 **Identity** 记录（用户、组、能力、包 SID、安全属性、完整性级别），后者按内容共享，进程间只传编号。
- 做了：`NtCreateLowBoxToken`、`NtFilterToken`、全部查询类、安全属性（`WIN://SYSAPPID` 等）、`NtAccessCheck` 对容器与受限令牌的规则、每个会话内稳定的 AppContainer 编号。
- `token.exe` 用系统调用和 `CreateAppContainerToken` 各建一个，读回全部内容，再各启动一个进程自查。
- 访问检查**只在 `NtAccessCheck*` 里**：内核打开对象时不检查权限。`NtAccessCheckByType*` 的 PrincipalSelfSid 代替 S-1-5-10。

## 8. 作业对象

长度、标志和错误码按 ntoskrnl 的规则（`nt/job.cpp` 的表）。没有实现的类返回 INVALID_INFO_CLASS 并写日志，不再默默成功。

- 生效的：活动进程数限制、关闭时结束、嵌套、完成端口消息及过滤（默认 0x3FFE）与计数、**冻结**、记账（由存活成员的 /proc 相加）。
- 只保存并读回的：CPU 占用率、I/O 占用率、通知上限、后台标志、能耗跟踪；内存和时间由 Android 限制。内存上限和通知上限同样只是保存，没有人检查；这是决定，不是遗漏。
- 冻结：成员进程的线程停在调用边界，等同挂起，不用 SIGSTOP（会带着共享锁停住）。被冻结的进程仍能被结束。

**完成端口的消息会丢**（2026-12-26 改正）：每个有端口的作业由自己的一个线程把消息放进端口的队列，这一处没有拿队列的锁。同一个应用的几个作业（资源管理器的作业套在一起）在应用启动或结束时同时发消息，
于是少一条，或者多一条键为 0 的。【实测】PsmServiceExtHost 把键当指针用，`svchost -k DcomLaunch` 以 C0000005 结束；它是关键进程，整个会话重新启动。看到一次，在首次启动的第 65 秒。
键为 0 由崩溃地址证明；这一次就是由竞争造成的，是推断。测试 `job` 的后半段让 6 个作业同时向一个端口发消息：没有锁的两份内核各 5 次全部失败，有锁的两份共 20 次全部通过。

## 9. 进程结束与死亡

内核状态在共享内存里由各进程直接修改，中途消失会留下改了一半的数据（DESIGN.md 3.7a）。做法：

| 部分 | 内容 |
|---|---|
| `calls.hpp` | 每个线程在会话内存里有记录：所在的系统调用、是否在等待、持有哪些会话锁。`Waiting` 标出可以安全结束的等待；`Waiting::Return` 供必须先归还引用的代码（win32kbase）使用 |
| 锁（win32k/session.cpp） | 锁字本身就是持有者的线程号，不存在“已锁但不知道是谁”的时刻 |
| `ke::end_process` | 结束别的进程的唯一途径：在目标的槽里留下请求并唤醒它，由它自己在调用边界停下所有线程、正常退出。NtTerminateProcess、作业结束、控制台关闭、关机都走这里 |
| `deaths.cpp` | 会话宿主的专用线程。每个进程与它保持一条套接字，断开即死亡，不用轮询。先释放死者的锁，再清理对象和窗口，然后调用 `on_death` 的登记者，带上“是否在调用中、哪个调用、持有哪些锁” |
| 关键进程、关键线程 | `NtSetInformationProcess` 0x1D、`NtSetInformationThread` 0x12，设置者要有 SeDebugPrivilege（否则 C0000061）。它结束时，不论怎样结束，整个会话以“重新启动”结束，日志一行 `WINDOWS HAS TO START AGAIN: the critical process N has ended with 0x… (…)`。有秩序的关机不触发。实际设置的有 wininit、services、DcomLaunch、WPTCBCritical、LocalServiceNoNetwork、sihost |
| 持着会话锁死亡 | 数据可能只改了一半：同样重新启动，日志写明是哪些锁。DESIGN 3.7a 的“死在调用中”由此收窄为“死时持着会话锁，或在 DirectComposition 驱动里” |
| 正常结束与锁 | 最后一个线程先声明“我是最后一个”，再看别人有没有登记锁；别的线程先登记“正要拿”，再看有没有最后一个线程，然后才拿。原来是拿到之后才看，进程可能在它还没放回时消失：什么都没改坏，会话却重新启动。“正要拿”与“持有”分开登记，只有后者算数。【实测】测试 `leave`（60 个程序正常结束，同时另有四个线程不停地触发它们打开着的事件）：把那一刻人为延长后，原来 30 个会话全部重新启动，改后 30 个中 0 个。不延长时次数取决于负载：原来同时安装应用时 8/100，负载相同的对照中 1/50，空闲时 0/60；改后都是 0。安装预装应用时碰到过一次，安装因此中断 |
| 宿主自己死亡 | 每个进程的一个线程看着它，立即退出；不留下任何进程【实测】`app` |
| 5 秒仍不结束 | SIGSTOP，看记录；没有线程在调用中就 SIGKILL，否则 SIGCONT 后再试 |
| 谁结束了它 | `-v` 的日志里，由动手的一方写：`[process] ends <进程号> with 0x…`、`[job] ends every process in the job … with 0x…`；自己以非零状态结束的写 `[process] ends itself with 0x…`。后面都是调用者（`模块+偏移`，由近到远），用 `tools/symbolize.py` 得到函数名。0xC0000000 以上的状态另有一行 `terminating with`，不用 `-v` 也写。作业的最后一个句柄关闭而结束的成员没有这一行，只有它自己的 `exit status 0x0` |

剩下的 SIGKILL：上面这一处；以及三处 `PR_SET_PDEATHSIG`，只在启动器或宿主自己先死时起作用，那时整个会话已经结束。控制台里连按两次 Ctrl+C 也直接退出（App 没有控制台）。

【实测】`ends keep` 期间随机 SIGKILL（在“持锁死亡就重新启动”的规则之前）：180 秒内 1,071 次，会话全部存活；其中 20 次死者正持有会话锁（6 次是注册表锁），由宿主或下一个等待者释放。
- 只看“在调用中”没有意义：测试进程不停地进内核，几乎总在某个调用里；持锁死亡才说明数据可能不完整。
- 注册表日志：进程可能死在 `write` 中间，留下半条记录，它后面的内容从此都读不出来。现在 `end` 只指向最后一条完整记录，下一个写入者先截掉其后的内容，
  会话开始时也检查一次；读取者不再需要锁。`run.sh journal` 检查这两种情况。【实测】
- 清理死者的次序：先记下“已结束”和退出码，再放开它的对象，最后唤醒等待者。向一个正在结束的进程要求什么（映射、句柄、线程的上下文），得到 C000010A；以前偶尔有人在它最后一步之前还得到回答，随后发现它不在了。测试 `remote`。
- 不检查数据结构本身：持锁死亡一律重新启动，不去判断损坏了没有。
- `TerminateThread` 若恰好发生在 ntdll 装载器初始化该线程时，进程以后会在 `LdrpDrainWorkQueue` 里永远等待；真的 Windows 也一样。

## 10. 回归测试

```
kernel/tests/run.sh            # 与 tests/expected 比较；可以只写其中几项的名字
BUILD=… DIR=… kernel/scripts/vm.sh push; DIR=… kernel/tests/run.sh   # 另一份构建、另一个设备目录
```

boot（服务表与门状态）、app（App 的启动方式：内核只有一个进程，被信号结束的程序有日志，宿主死后不留进程，lsass 不空转，注册表索引有人看管）、port（ALPC 数据视图的释放、断开时未接收的请求、服务器进程被结束时退回的请求）、remote（映射到别的进程）、link（注册表链接）、full（磁盘满）、
net（第 15 节）、wfp（防火墙规则的设备：保存、提交、拒绝不认识的请求，06-provisioning.md 第 8 节）、trace（ETW）、critical（关键进程）、protect（受保护进程）、jit（运行时生成的代码：带“跳转目标”标志的内存和会增长的函数表，脚本引擎 chakra.dll 用）、m4、quota、torn、gpu（图形）、trap（异常、APC、回调帧）、stack（栈的扩展和用尽）、wait（事件放行所有等待者）、window（MinUser 窗口）、
messages、queue、touch（08-input.md 第 7 节）、dwm（07-graphics.md）、disk、cpu（处理器的功能，第 5 节）、outside（路径走不出盘，第 6 节）、position（几个进程共用一个文件位置，第 3 节）、path（首次启动的环境变量）、token（含提高级别）、hive、keys、regnotify（注册表通知）、cells（反复打开、关闭同名的对象，见第 23 节）、oplock（机会锁）、states（重启后保留的 WNF 状态，两个会话）、phone（第 17 节，三个会话）、nlm（网络状态，第 17 节）、devquery、devices、devrace（第 19 节）、camera（09-camera.md）、consent（第 21 节，应用不能替用户回答）、names（对象已存在时的回答）、apps（`POCKETNT.APPS` 的条件）、poplist（无锁链表的重试）、quirk、transaction（注册表事务）、journal（半条记录、只写了一半的事务）、index 和 regrace（第 22 节）、job（含几个作业同时向一个端口发消息）、budget（进程预算，第 5 节）、com、console（第 20 节）、security（第 21 节）、rights（第 24 节）、
stranger（第 15 节，从另一台设备的地址；要 root，只在测试机上，没有时跳过）、
ends（反复结束忙碌的进程、线程、作业）、leave（程序正常结束而别的线程还在触发它的事件，第 9 节）、killed（随机 SIGKILL）。运行期间把注册表日志移开，从镜像原样开始，之后放回。
`run.sh` 不推送内核，要先 `vm.sh push`；设备上的内核与 `BUILD` 里的不是同一个时，它会写一行 note。
一项失败时，`run.sh` 把它最后一个会话的日志存到输出旁边的 `<名字>.log`，并写出路径。
`boot` 只在一种情况下再启动，最多两次，和 App 的做法相同：会话以 4 结束，而且日志说是 `WPTCBCritical` 的 C0000409（第 5 节的 pacmanserver）。测试都是强行结束会话的，下一次启动可能取回一个没做完的安装请求【推断：以前两次没有留下日志的失败就是这样】。日志存为 `boot.first.log`、`boot.second.log`，结果旁边各有一行说明；其它任何原因的“重新启动”都算失败。
`boot` 等到 AntiTheftSvc 运行为止，最多 100 秒：首次启动的最后一个程序 oobe.exe 才会要它，宿主机忙的时候 45 秒不够【实测，12 次里 4 次】。所以要用新盘；已经设置过的盘上没有谁要它，测试会一直等到头，结果也不同。
`boot` 不比较 WinHttpAutoProxySvc 和 CDPSvc。CDPSvc 在启动约 35 秒后才有人要它，数的时候在不在不一定（一台虚拟机上每次都在，另一台上从不在）【实测】。WinHttpAutoProxySvc：netsvcs 里有服务在这段时间发出 HTTP 请求时它才运行，每次启动不一定。发请求的多半是 FlightSettings.dll【推断，按装入次序】。
镜像的服务启动方式改变后，要看过结果再用 `run.sh --accept boot` 更新期望值。日志中出现等锁 2 秒、结束时仍有线程在调用中等内容也算失败。

## 11. 调试开关

都用环境变量或命令行，**默认关闭**；只有 `POCKETNT_JOURNAL_LIMIT` 会假装一个状态：

| 开关 | 作用 |
|---|---|
| `-v`、`-vv`、`-vvv` | 日志详细程度 |
| `POCKETNT_TRACE=dwm.exe,…` | 只把这些程序的日志提到 `-vv`；写命令行里的一个词也行，例如服务组的名字 |
| `POCKETNT_HRTRACE=dll,…` | 记录这些 DLL 里返回的失败 HRESULT |
| `POCKETNT_BREAK=dll+rva,…`、`POCKETNT_BREAKMEM` | 执行到该处时记录寄存器（和内存） |
| `POCKETNT_BREAKTEXT=1` | 断点处把寄存器指向的文字也写出来。`POCKETNT_BREAK=kernelbase.dll+112d90`（OutputDebugStringW）加上它，就能看到程序写给调试器的全部文字，包括微软代码自己记录的失败、源文件和 HRESULT【实测：一次 25 秒的启动里 189 条】 |
| `POCKETNT_ETW=GUID,…` | 把这些提供者的 ETW 事件写进日志；ZTrace 是 f0febce4-5f0a-4cd8-b14c-7f04b2f57f9e。名字用 `tools/etwnames.py` 查 |
| `POCKETNT_ALPCDUMP=文字` | 记录端口名含这段文字的 ALPC 消息内容 |
| `POCKETNT_STACK=NtXxx` | 记录该系统调用的调用栈，用 `tools/symbolize.py` 解析 |
| 向线程发 SIGUSR2 | 记录它在内核和程序里的调用栈；查程序卡在哪里时用 |
| `POCKETNT_LOGTIME=1` | 每行日志前写时间 |
| `POCKETNT_LOG_LIMIT=字节数` | `-v` 时日志到这个大小就不再写细节，错误照写；第一次省略细节时写一行 `[log] THE LOG IS NOT COMPLETE from here on`。文件权限的拒绝不受它限制，另有自己的上限（第 24 节） |
| `POCKETNT_GFLAGS=2`、`POCKETNT_GFLAGS=NAME.exe:2` | ntdll 全局标志，对所有程序，或只对路径里含 NAME.exe 的；2 让 ntdll 的装载器说明它在做什么（`NtQueryDebugFilterState` 随之放行），0x70 是堆检查 |
| `POCKETNT_OFFLINE=1` | 不向其他设备发送任何数据，也不查询域名；每次尝试都写进日志（`[net]`，要用 `-v` 才看得到）。程序得到“网络不可达”，回环地址照常可用。用来试运行不熟悉的程序 |
| `POCKETNT_ZONE_LATE=毫秒` | 只用于测试 `phone`：会话的第一个程序晚这么久才知道 Android 换了时区（第 17 节） |
| `--host-drive` | 宿主的整个 `/` 成为 Z: 盘，绕过一切文件权限（第 6 节） |
| `POCKETNT_NET_OPEN=1` | 去掉第 15 节的保护，套接字接受其它设备 |
| `POCKETNT_SECURITY=log` | 第 21 节的拒绝只写日志，照样打开 |
| `POCKETNT_FILES=off`、`log`、`on` | 第 24 节的文件权限。**不设时**：应用改 C:\Windows 和 C:\Programs 真的拒绝，其余只写日志；`log` 时全部只写日志。`off` 会去掉盘的标记，这个盘以后不再检查 |
| `POCKETNT_INDEX=0`、`check`、`every=字节数` | 第 22 节：不用索引；每个进程把索引和整个日志比较一遍（慢几秒）；日志每增加这么多就重做索引。后两个可以用逗号连写 |
| `POCKETNT_CHECKCALLS=1` | 每次系统调用前后比较：保留寄存器，以及往上八层调用者存在栈上的寄存器有没有被内核写坏（`src/callcheck.cpp`，见 04-arm32.md）；很慢 |
| `POCKETNT_JOURNAL_LIMIT=字节数` | 只用于测试 `full`：注册表日志到这个长度就当作磁盘已满 |
| `POCKETNT_SOUND=文件` | 只用于测试：会话的宿主按扬声器的速度取走播放的声音，写进这个文件（16 位、立体声、48000 Hz，没有文件头）。没有这个开关也没有 App 时，插件自己按时钟取走，没有人听到，程序照常播放 |
| `POCKETNT_SUSPENDED=个数` | 不是调试用的，由 App 设置：第 5 节，最多留几个挂起的应用，不设或 0 为全部留着，直到手机内存不足 |
| `POCKETNT_MEMINFO=文件` | 只供测试 `budget` 使用：读这个文件，不读 `/proc/meminfo` |
| `POCKETNT_PROCESSES=个数`、`POCKETNT_CANARY=PID,PID` | 不是调试用的，由 App 设置：第 5 节的进程预算，默认 28，0 为不限；App 先启动、留给 Android 先结束的进程 |
| `POCKETNT_SIGNED=文件` | 换一份受保护进程的名单，见 01-image.md |
| `POCKETNT_SCREEN`、`_SCREEN_SIZE`、`_INPUT`、`_GPU`、`_WATCH`、`_APISET` | 图形用的：截图、尺寸、输入文件、显卡、像素跟踪、API set 重定向 |

`POCKETNT_ROOT` 等同 `--root`；`POCKETNT_ACCOUNTS`、`POCKETNT_SESSION`、`POCKETNT_SHARED_IMAGES`、`POCKETNT_THEME_LOADER` 是内核自己传给子进程的，不要手工设置。

## 12. 未解决

1. 在 App 沙盒内没有验证过本文的任何一项。【未验证】
2. `Path` 偶尔只剩用户部分（见过 8 次中 2 次）：没有再复现（首次启动 24/24 正确，回归每次再查一次）。再出现时日志有 “[boot] no environment in …”。
3. 时钟被改动后，已经设好的绝对时间定时器不重新计算；Windows 里的程序也不能改时钟（拒绝）。
4. PSM 对应用的挂起、恢复通过作业冻结进行【推断】，还没有真的应用可试。
5. 第 4 节 B 级缺口。
6. 自动重置的事件：设置后立刻重置，仍可能一个等待者也不放行（Windows 会放行一个）。没有见到有程序这样用。
7. 注册表日志在会话期间只增不减，下次启动才压缩（测试中不停写 240 秒达到 1 GB）。新进程不再从头读它，见第 22 节。
8. dwm 两次以 0xE0464645 结束，系统因此重新启动（反复启动应用时）。能确定的：dwm 里手机外壳的主线程从一个 ALPC 端口收到回答，接着记录了一次失败，uixrender.dll 自己的 `FailFastExceptionFilter` 结束进程【静态，按调用栈】。是什么失败不知道：文字写给了调试器，日志里没有。再出现时用第 11 节的方法把它记下来。

## 13. 给其它部分的事实

- C: 下需要空目录 `EFIESP`、`DPP`、`MMOS`、`Data`；BCD 在 `EFIESP\efi\Microsoft\Boot\BCD`，由镜像提供。
- 设备文件系统区分大小写，macOS 不区分：在宿主机上看着是一个目录，解包后可能变成 `MICROSOFT` 和 `Microsoft` 两个。
- 产品策略值 `Kernel-OneCore-DeviceFamilyID` = 4（手机），PocketNT 直接读镜像的 ProductPolicy，无需处理。
- 注册表的改动都在 `config\POCKETNT.JOURNAL`；hive 文件从不改写。程序装载的 hive 也记在里面。
  旁边的 `POCKETNT.INDEX` 只是它的索引，随时可以删除；做镜像、备份时不要带上（第 22 节）。

## 14. 构建与运行

```
kernel/scripts/build.sh                      # 产物在 work/build/kernel；OUT=目录 换到别处
kernel/scripts/vm.sh root                    # 把 work/rootfs/core/c 装到 /data/local/tmp/kernel/core
kernel/scripts/vm.sh push
kernel/scripts/vm.sh run -v cmd.exe /c ver   # -vv 记录每个系统调用；--system 以 LocalSystem 运行
kernel/scripts/vm.sh log
kernel/tests/build.sh push                   # 测试程序，装到 C:\t
VARS="POCKETNT_HRTRACE=storsvc.dll" kernel/scripts/vm.sh run -v --system cmd.exe /c 'C:\t\services.cmd StorageSvc'
```

工具（`kernel/tools`）：`syscalls.py` 覆盖对比，`classes.py` 信息类扫描，`ssdt.py` 在没有符号的 ntoskrnl 里找服务，`layout.py` 从 PDB 取结构，
`disasm.py` 带符号反汇编，`symbolize.py` 解析日志里的地址，`journal.py` 列出注册表日志，`apiset.py`，`fetch_symbols.py`。

## 15. 套接字的保护（nt/netguard.cpp）

Windows 靠防火墙挡住网络上的其它设备。这里防火墙服务能运行，但它的规则不作用于套接字（WFP 设备只保存规则），所以由套接字层默认保护：

- 监听的 TCP 套接字只接受回环接口上的连接，如同绑定在 127.0.0.1；从别的设备看，这个端口不存在。
- UDP 套接字只收本机来的数据报，以及它发送过的对方的回答。对组播组（5353、5355）的查询，任何设备都可以回答，但只收“回答”，不收别人的提问。
- 程序看不出差别：`getsockname` 仍是它要求的地址。向外的连接不受影响。套接字交给别的进程时，规则随之过去。

由 Linux 内核完成（绑定到接口、套接字上的包过滤程序），我们不逐包检查。Linux 5.7 之前绑定接口需要特权，那时退为在 accept 时拒绝，端口可见【静态，没有这样的设备可试】。
测试 `stranger`【实测】：在测试机上另建两个网络命名空间，用一对虚拟网卡相连，“另一台设备”是 192.0.2.2。TCP（IPv4、IPv6）全部被拒绝，没有请求过的 UDP 收不到；问过的对方的回答、向外的连接、本机自己的连接都正常。
用 `POCKETNT_NET_OPEN=1` 再做一遍，全部能到达，说明测试确实看得见差别。测试机自己的网络不受影响。

每次启动日志里的 `bind to 0.0.0.0:135: Permission denied` 是 rpcss：Android 不允许应用使用 1024 以下的端口，本机的 RPC 走 ALPC，没有后果。

## 16. 数据何时落盘

先分清两件事。**进程被杀**（包括 Android 同时杀掉全部进程）：已经写入的数据在 Linux 的页缓存里，不丢失，先后次序不变；一次很长的写入可能只完成一部分，在 4 KB 边界断开。
**断电或 Linux 重启**：只有同步过的数据有保证。

| 程序依靠的 | 现在的做法 |
|---|---|
| `FlushFileBuffers`（`NtFlushBuffersFile`、`Ex`） | 真正同步；失败会报告。以前 `Ex` 只回答成功 |
| `FILE_WRITE_THROUGH` | 以 O_DSYNC 打开 |
| `NtFlushKey` | 先检查句柄，再同步注册表日志 |
| 注册表事务 | 日志里先写一条“以下 N 字节只能一起算数”，中断后要么全有，要么全无；以前可能只恢复一半 |
| 单条注册表记录 | 半条在下次启动时截掉 |

启动没有变慢（oobe 出现 4.5 到 5.0 秒，以前 4.5 到 5.6 秒）。

**映射视图和 `NtWriteFile` 的次序**：两者用同一份页缓存，立即互相可见；进程被杀不改变次序。断电时，没有同步过的部分没有次序，在 Windows 上也是这样。
`FlushViewOfFile`（`NtFlushVirtualMemory`）用 `msync` 真正写盘，任何错误都会报告（以前只报告 EIO）；`FlushFileBuffers` 也包括通过视图改动的页，比 Windows 的保证更强。
例外是写时复制的页：ESE 把数据库里的单个页改成 PAGE_WRITECOPY，这些改动不能进入文件。以前会进入，被杀后数据库永久损坏；已在 vm.cpp 里修正（测试 `view`）。

**SQLite 的 `-shm` 文件**【静态】：锁是 Linux 的 open-file-description 锁，随进程消失，不会留下没有主人的锁。会话被杀后，下一个打开数据库的程序独占得到锁，把 `-shm` 截成 0 再从 WAL 重建。
有节或视图的文件现在不能缩短（STATUS_USER_MAPPED_FILE，与 Windows 相同）；以前会成功，别的进程再读视图就得到 SIGBUS。

### 磁盘满了

原则：**宁可报错，不能悄悄丢失。**【实测】`full`

| 情形 | 以前 | 现在 |
|---|---|---|
| 注册表日志写不下 | 半条记录会截掉，不会损坏；但**程序得到成功**，只有它自己看得见这项改动，下次启动就没有了 | 改动之前先要空间，没有就回答 STATUS_NO_LOG_SPACE（错误 1019），改动不发生；事务整个撤回。日志总是预留 4 MB，所以磁盘满后还能继续工作一段时间；日志里有一行 `THE DISK IS FULL` |
| 写文件只写下一部分 | 成功，字节数较少 | STATUS_DISK_FULL |
| 加长文件（`SetEndOfFile`、`CreateFileMapping`、`NtExtendSection`） | 总是成功，得到一个空洞；以后往视图里写时进程得到 SIGBUS | 立即占用空间，不够就是 STATUS_DISK_FULL；程序用 FSCTL_SET_SPARSE 声明过的除外 |
| 视图里的页写不下 | 访问违例 | STATUS_IN_PAGE_ERROR，SQLite 和 ESE 会处理它 |

`POCKETNT.SETUP` 建不出来时只有一行日志，App 下次会恢复这个盘。

**已知缺口**：`FILE_DELETE_ON_CLOSE` 的文件在整个会话被杀时留下，Windows 断电时也是这样。

SQLite、ESE 假设的次序因此成立。应用安装中断后的问题不是文件损坏，而是 pacman 不再继续，见第 5 节。

## 17. Android 提供的状态：电池、网络、时区、Wi-Fi

App 用五种行告诉内核，经过与触摸相同的通道（08-input.md）；格式在 `src/phone.hpp`：

| 行 | 内容 |
|---|---|
| `B <百分比> <接电源 0/1> <充电 0/1>` | 百分比为 -1 表示没有电池 |
| `N <种类> <计费 0/1> <已验证 0/1> <接口名或 -> <序号>` | 种类 `none` 表示没有网络；与上一行不同就表示地址可能变了 |
| `Z <地点>` | Android 的时区，如 `Europe/Berlin`；时钟被改动时再发一次 |
| `W <开 0/1> {<正在用> <安全> <dBm> <MHz> <名字，十六进制>}…` | 周围的 Wi-Fi，正在用的在最前。名字不写进日志 |
| `C <卡数> {<有服务> <漫游> <信号格 0–5> <制式> <MCC 和 MNC 或 -> <名字，十六进制，或 ->}…` | SIM 卡，见下文。运营商不写进日志 |

另有一行是命令：**`X`**（单独一个字母），让 Windows 有次序地关机，不问用户。内核以 SYSTEM 运行微软自己的 `shutdown.exe /s /f /t 0`：
应用和服务都得到通知，各有各的时间，数据库写好并关闭。最后和从 Windows 里关机完全一样：先发 `x 0`，会话的进程以 **0** 结束（重新启动是 `x 1`，也是 0；4 是出错后要 App 再启动一次）。
第二个 `X` 不起作用。服务还没有启动时（没有谁可以通知），会话立即结束，也是 `x 0`。

**要多久（虚拟机里约 21 秒）。** 其中 20 秒是服务管理器在等 `UserDataSvc`（它的 `WaitToKillServiceTimeout`，不要改短：联系人和日历在这段时间里写盘）。原因已经查清，不在内核：
- 这个服务停止时要一把锁，拿着锁的线程（运营商短信，`RcsSettingsWatcher`）在 `MessagingDataModel2.dll` 里无限期地等调制解调器报告卡槽。盘里写着有一个调制解调器（`Microsoft\Cellular\IhvRilProxy\NumberOfModems` = 1），而我们没有。写联系人和日历的 `UnistoreSvc` 自己在半秒内就停好了，只有 `UserDataSvc` 还在。
- 试过、不能用的办法【测】：`NumberOfModems` = 0 时 18 次里 8 次只要 1 到 4 秒，另外 10 次还是 21 秒；去掉 CellularAPI 的 COM 类，关键的 svchost（WPCritical）会结束，整个 Windows 跟着重启。
- 真正的办法是内核里替调制解调器回答“一个卡槽，没有卡”：`rilproxy.dll` 用 `CM_Register_Notification` 等一个设备接口，打开后用 `WriteFile` 发请求、`ReadFile` 收回答和通知。消息格式没有公开的说明。后来已经做了，见下一段。

**SIM 卡（`nt/ril.cpp`）。** `\Device\PntRil` 代替调制解调器。它的状态就是 Android 不要权限就告诉每个 App 的那些（`Cellular.kt`）：哪些卡位有可用的卡，有没有服务、是否漫游，信号的级别，制式，运营商的名字和号码。Windows 得到这些，有变化时也会被告知：

| 请求 | 回答 |
|---|---|
| 12 卡槽，13 卡，21 锁 | 每张卡占一个卡槽，卡上有一个 USIM 应用，不给卡号（ICCID），没有锁 |
| 44 注册，45 信号 | 状态、制式、运营商；信号格。没有 dBm，没有基站 |
| 8 设备状态 | 2。回答 3 时，不管注册状态是什么，状态栏都显示打叉的信号【测】 |
| 其他全部：电话、短信、IMSI、短信中心、PIN | 用 0x81000001 拒绝。Android 不让任何 App 替 Windows 做这些，也不编造 |

- 信号格要靠 `WwanSvc`：问 44 和 45 的是它（没有它，总是“无 SIM 卡”）【测】。映像里它是禁用的，`registry.cpp` 让它启动，在它之前只等 `RpcSs` 和 `wcmsvc`；用微软原来的列表就没有信号格【测】。没有移动网卡：移动数据走 Android，Windows 看到的是以太网。这类网卡的驱动 `\Device\WwanProt` 只会回答“一张也没有”：没有这个设备时，服务第二次尝试后以 4206 结束，信号格就只靠一个已停止的服务的线程【测】。
- 有了 `WwanSvc`，没插卡的手机每次启动，`PhoneShellUI.dll` 都会弹出一个盖住一切的对话框：“SIM error. The SIM card is missing or invalid”【测】。微软为它准备了策略：`PolicyManager\current\device\Experience` 里的 `AllowSIMErrorDialogPromptWhenNoSIM`，`registry.cpp` 把它设为 0，对话框就不再出现【测】。这个策略只管“没有卡”；卡有故障时照样提示【读自 `_GetDialogTypeFromSimState`】。
- 在虚拟机里用手写的行看到过：0 到 5 格，无服务，漫游，无卡，两张卡，以及 Windows 运行时它们之间的每种变化。App 这一边用真卡的情况没有测过。
- Android 12 之前，Windows 得不到卡的信息：`Cellular.kt` 用来监听的那些类，旧版 Android 里没有。状态栏显示“无 SIM 卡”。
- Windows 只问一次有几个卡槽。后来才插的第二张卡，要到 Windows 下次启动才显示。
- 等着输 PIN 的卡算作没有。只有 5G 时，Windows 不认识这个制式。不给制式时，不管信号多强它都只显示一格【测】，所以这时告诉它是 LTE。

没有 App 时：没有电池，时区取会话开始时的 `TZ` 或系统属性。

**网卡。** 手机形态的 Windows 总是看到两块固定的网卡：以太网和 Wi-Fi。Android 用 Wi-Fi 时后者接通，用别的（移动数据也算）时前者接通（`nt/nsi.cpp`）。`nt/ndis.cpp` 代替 ndis.sys 回答网卡的属性，`nt/wifi.cpp` 代替 Wi-Fi 驱动回答 WlanSvc（`\\.\NativeWiFiP`，只有服务和管理员能打开），我们的服务 `pntwifi.dll`（`driver/wifi`）请 WlanSvc 加入 Android 所在的网络。
盘上没有 WlanSvc 或 pntwifi，或者它们被禁用时，没有 Wi-Fi 网卡，一切走以太网（`wifi_init`）；`POCKETNT_WIFI=1` 或 `0` 在测试里代替这个判断。测试：`wifi`、`join`。细节见 10-wifi.md。

### 电池和电源设置（nt/power.cpp）

- `NtPowerInformation` 0x3A：{GUID, 会话} → 该设置的 WNF 状态名；还没有人设过的设置回答 C0000225。0x3B：{GUID} → 当前值。
  WNF 状态里没有数据，只表示“变了”，程序再用 0x3B 去读。
- 内核自己的设置：电源种类、电量、电池个数、屏幕状态等。其余属于电源方案，由 Power 服务经 `\PowerPort` 送来。
- 状态栏的电池图标不读这些，而是等 **powernotif** 服务发布的 `WNF_OS_BATTERY_*`。所以这个服务在镜像里必须自动启动。【实测：57 % 时图标半满】

### 网络变化（nt/nsi.cpp）

真内核在表的行改变时，用 RPC 调用 nsisvc 的 ALPC 端口（接口 7ea70bcf-…）。我们在收到新的 `N` 行后同样去调用，涉及三个表：接口、地址、路由；`none` 时去掉网关和默认路由。
端口取名字以 `\RPC Control\LRPC-` 开头的那个，同一进程里还有 FontCachePort 和 OLE 的端口。

另一条较旧的路是一个一直等着的请求：0x12003F 到下一次变化时完成，0x120040 按 OVERLAPPED 取消它（`NotifyAddrChange`、dhcpcsvc）。不分是哪张表，等的人自己再去读。

### 网络状态：NlaSvc 与 ncsi.dll

NlaSvc 判断接的是哪个网络，它里面的 ncsi.dll 判断能不能上互联网；netprofm 把结果告诉程序（`INetworkListManager`，操作中心和很多应用都问它）。以前 NlaSvc 一启动就以 C000003E 结束。要让它走通，一共缺四样【实测，逐个用断点找到】：

| 缺的 | 现在 |
|---|---|
| `\\.\WMIDataDevice`：NlaSvc 要登记 NDIS 的“网线插上、拔出”两个事件，登记不了就放弃 | `nt/wmi.cpp`：这两个事件存在，但从不发生（变化由 NSI 通知）；其它 GUID 回答 C0000295。等待事件的请求一直等 |
| 邻居表（IPv4 表 20）：网关的硬件地址未知时，ncsi.dll 不开始检查 | Android 不让应用读邻居表（`nlmsg_getneigh`），于是由网关的地址编出一个（02-00-网关地址）；问“去某个地址怎么走”（`nlmsg_read`）对应用是允许的【静态：Android 16 的 plat_sepolicy.cil；没有在 App 里试过】，所以网关的地址能得到。**两个网关地址相同的网络，在 Windows 看来是同一个** |
| 再看一次的理由：ncsi.dll 启动时让一个线程去问硬件地址，自己约 60 毫秒以后才登记“问到了叫我”。我们当场就回答，它便错过了，以后也不再看 | 某个进程第一次看到网关的硬件地址 3 秒以后，再报告一次默认路由有变化 |
| `ConnectEx`（AFD 0x120C7）的另一种地址格式：服务里的 WinHTTP 用 TRANSPORT_ADDRESS，以前回答 C0000207 | 两种都认。以前服务里别的 WinHTTP 连接大概也因此不成功【推断】：0.3 首次启动的日志里一次成功的连接都没有 |

【实测】启动后马上是“已连接、没有流量”（3），约 3 秒后是“IPv4 能上互联网”（42）；`N none` 以后 0.15 秒内变成未连接，网络回来后又变回来。测试 `nlm`（不依赖外部网络）；`nlm.exe ?` 显示连通程度。
网关未知时（把它强行清零的试验构建）结果相同：3，约 3 秒后 42，三次都是【实测】。所以 App 不用另外把网关告诉内核。移动数据（rmnet）和 VPN（tun）的接口类型不同，没有试过。
ncsi.dll 的检查是微软原有的行为：向 `www.msftconnecttest.com` 发一个 HTTP 请求，网络每次变化后再来一次。注册表里的 `EnableActiveProbing` 可以关掉它。

**不问微软的服务器**（12 月 27 日；`EnableActiveProbing` 为 0 的镜像）。这时 ncsi.dll 只看两样：接口收到过数据（表 18），以及最远的来源隔着几个路由器（表 24，要不少于 8 个）。Android 两样都不给应用看，但它自己已经检查过，结果在 `N` 行的“能上网”一栏。所以有网络时计数一直增加，距离按那一栏填 16 或 1；从某个接口出去的默认路由也只在能上网时给出。只有这一栏变化时，也报告一次默认路由有变化。没有指明接口的查询照旧得到路由，登录网络的页面要用它。

`N none` 现在等于拔掉网线：接口不再是连通的，也没有地址。以前只去掉网关，Windows 仍当作接着一个局域网。

### 时区：谁说了算（timezone.cpp）

手机自己有一个开关：`HKLM\SYSTEM\State\DateTime` 的 `NetworkTime TimeZone Sync`，“设置”写它，tzautoupdate 读它。规则按它来：

| 开关 | 时区 |
|---|---|
| 1（镜像的初值） | 跟随 Android |
| 0 | 用户在 Windows 里选的；Android 换时区不影响它，重启后仍然有效 |

- 在 Windows 里选时区（`NtSetSystemInformation` 0x2C、0x66，要有 SeTimeZonePrivilege）同时把开关关掉；写回 1 就立刻回到 Android 的时区。
- 改变后发布 `WNF_TZ_TIMEZONE_CHANGED` 和 `WNF_SEB_TIME_ZONE_CHANGE`，每个时区、每次夏令时转换只发一次。
- 共享页里的偏移由各进程写。**曾有的竞争**：还没听说新时区的进程会把旧的偏移写回去，在回归中见过一次。现在写之前在用户锁内比较序号，落后的进程不写。
- oobe 的时区页：选择有效，但页面上“你在哪个时区”一栏一直是空的，原因不明，日志里没有被拒绝的调用。【实测】

**通知和回答**【0.5 有这个错误，已改正】：每个进程各自记着时区，最先醒来的进程通知整个会话。程序听到通知马上去问时，它自己的进程可能还没有更新，得到的是旧时区；测试 `phone` 因此偶尔失败。现在 `NtQuerySystemInformation` 的 0x03、0x2C、0x66 类回答前先更新。
测试 `phone` 用 `POCKETNT_ZONE_LATE=300` 让测试程序的进程总是晚 0.3 秒：没有改正的内核做了一次，三次换时区里答错两次；改正以后五次全对【实测】。

## 18. 应用第二次启动

应用被结束后再点磁贴，进程起不来（错误 800700B7）。CreateProcess 每次都为应用容器建立对象目录和 `Global`、`Local`、`Session` 三个链接，属性是 0x82（OBJ_INHERIT、OBJ_OPENIF）；
`NtCreateSymbolicLinkObject` 不认识 OBJ_OPENIF，第二次就回答“已存在”，整个启动失败。现在按 Windows 的规则：带这个属性时返回已有的链接和 STATUS_OBJECT_NAME_EXISTS。`names` 测试各种组合。

- Cortana：崩溃 6 次、TerminateProcess 2 次、前台和后台被 SIGKILL 各 1 次，同一会话里 10 次都能再启动。设置和文件资源管理器：12 次都能。【实测】
- 同一个错误还使 `hubtilerestorehost.exe` 只启动了一次：pacman 每装一个应用就在同一个容器 `HubTileRestoreHost` 里启动它一次，第二次起在建立链接时失败（kernelbase 在建立令牌之前建立链接，旧日志里令牌也只有一个）。
  改正后完整安装中启动 37 次，这个次数是对的。当时每次都以 C0000142 结束，那是另一个错误（第 20 节），现在都以 0 结束。

**开始屏幕自己被杀**【实测】（Android 可能选中任何一个子进程）：用 SIGKILL 结束 `StartHost.exe` 5 次，每次约 0.2 秒后系统启动新的一个，会话继续，没有重新启动。新的开始屏幕能用：点按它的条目，Cortana 打开并显示。

## 19. 设备：查询、清单、通知和程序自己的设备（nt/pnp.cpp、nt/devices.cpp）

cfgmgr32 和 devobj 的请求都到 `\Device\DeviceApi\…`。磁盘、显示器和触摸屏只列出接口；其余的在一个**设备库**里：程序用 `SwDeviceCreate` 自己做的设备，和会话自己的设备（`announce()`，例如声音）。**我们没有把 Android 的其它设备告诉 Windows。**

- **设备库**在会话内存里（SLOT_DEVICES），由会话的锁保护；会话结束就没有了。设备随句柄或进程消失（`on_death`），除非程序把寿命设为“随父设备”，那就到会话结束，以后的进程可以接着用它。
- **谁可以改**：不是用户、令牌也不只是“说明身份”（第 21 节）的，才能做设备、改属性、取得声音的内存（`may_change_devices`）。管理员和各服务账户都可以，比真的 Windows 宽：那里要管理员。
- **查询**（`\Dev\Query`）：0x470000 开始，0x470004 取后续结果。输出是 16 字节的头 {下一次用的请求号, 下一次的缓冲区大小, 0}，后面是 NDR 编码的 `DEV_QUERY_RESULT_ACTION_DATA`。条件按 DEVPROP_OPERATOR 比较，有与、或、非的括号。要求“持续”的查询会听到新增、改变和消失。
- **通知**（`\CMNotify`）：0x470800 登记，得到一个临时 WNF 状态的名字；0x470804 取通知，0x47080C 结束。有通知时状态里是**等待的总字节数**，每次都在放开会话的锁之后发布。登记结束，状态也删除；`publish_wnf` 对不存在的临时名字回答 OBJECT_NAME_NOT_FOUND，否则一个正在进行的发布会把它重新造出来。
- 【静态】cfgmgr32 在 `RtlSubscribeWnfStateChangeNotification` 返回之后才记下自己已经登记（对象 +0x3c），在那之前听到的都丢掉。会话自己的设备（`late`）在登记时就已经存在，所以每 100 毫秒重新发布一次，直到通知被取走，最多 30 秒。
- **上限**：对象 256 个；登记每个进程 64 个、会话 512 个；每个登记等待的通知 64 条，再多就丢掉并写日志；一次查询 64 KB、256 个名字、128 个条件、128 个属性，超过就拒绝：查询进行时整个会话都在等。
- 【静态】属性清单 0x47080F 装不下时回答 SUCCESS 加上所需的长度：cfgmgr32 自己比较长度，得出 CR_BUFFER_SMALL；BUFFER_TOO_SMALL 也被它换成同一个值。
- 关闭查询的程序会等它的请求结束。因此有一条通用规则：**没有套接字的文件关闭时，还在等待的请求以 STATUS_CANCELLED 结束**，`NtCancelIoFile(Ex)` 也对它们有效。性能计数器、lsass 的等待走同一条路。
- 不认识的请求码以 `PN_REFUSED` 写进日志。
- 测试：`devquery`；`devices`（一步一步：设备、接口、属性、查询、通知、上限、寿命）；`devrace`（四个进程不停地做、开关、关闭设备，并随机被杀 40 次，同时有人听、有人查、有人登记；最后什么都不能留下）。对照（12 月 27 日）：去掉 wnf.cpp 那一行，`devrace` 三次分别剩下 2769、2796、2622 个 WNF 状态；有那一行是 0。

## 20. 没有 conhost.exe 的控制台（console.cpp、nt/condrv.cpp）

镜像里没有 `conhost.exe`，但手机能运行控制台程序。【静态】

- 手机上 csrss 的命令行（`Session Manager\SubSystems\Windows`）写着 `ServerDll=conkbd:ConServerDllInitialization,2`，桌面版在这个位置是 winsrv。`conkbd.dll` 打开 `\Device\ConDrv\Broker`，
  condrv.sys 随后在共享页的 SharedDataFlags（0x7FFE02F0）里置第 6 位（0x40）。
- kernelbase 看到这一位，就用扩展属性 `broker` 打开 `\Device\ConDrv\Connect`，再打开 `\Reference`、`\Input`、`\Output`。只有得到 0xC0000080 时才去找 conhost.exe。
- `Control\ConKbd` 的 `Headless` 是 1：没有窗口，没有输入，没有人看见。

所以服务和应用启动的控制台程序以 C0000142 结束是我们的错误，不是手机的行为。涉及 hubtilerestorehost、ByteCodeGenerator、WinsockSec、netlogctl 和 DuMigrationProvisioner 等。

做法：注册表里的命令行有 conkbd 时，启动时置那一位，对带 `broker` 的打开给一个没有人看见的控制台（原来给第一个程序用的那一种）。`attach` 到没有控制台的进程仍然拒绝。
同时改正两处：创建进程的属性 10（0x2000a，标准句柄）以前被忽略，接过父进程控制台的程序因此没有标准输出；以退出码 0x103 结束的进程永远不被当作已结束，因为 0x103 就是 STATUS_PENDING。

测试 `console`：一个没有控制台的程序用各种标志启动控制台程序（无标志、CREATE_NEW_CONSOLE、CREATE_NO_WINDOW、DETACHED_PROCESS），以及接过控制台的子程序和自己调用 AllocConsole 的程序。

**对首次启动的影响**【实测】（每次都是新盘，从启动到 POCKETNT.APPS；测试方式比 App 多 cmd 和 svctable 等进程，只能互相比较）：

| | 以前 | 现在 |
|---|---|---|
| 到 POCKETNT.APPS | 85 秒、88 秒 | 115 秒、103 秒 |
| 其中 AppPreInstaller | 60 秒、61 秒 | 88 秒、75 秒 |
| 进程峰值 | 32、32 | 32、32 |
| hubtilerestorehost（37 次）、ByteCodeGenerator（11 次）和安装时的另一个程序（52 次） | 全部 C0000142 | 全部 0 |

三种程序自己的时间合计约 9 到 12 秒。

## 21. 对象的安全描述符（nt/security.cpp、nt/token.cpp）

事件、互斥体、信号量、内存段、作业、键控事件、进程、线程、目录、ALPC 端口和令牌现在保存自己的描述符（所有者、组、DACL、完整性标签）；按名字或编号打开时，以及复制句柄要求更多权限时，由它决定。以前谁都能打开。
规则取自 15254 的 ntoskrnl（`SeAccessCheckWithHint` 等）：

- 没有给描述符的，用创建者令牌的默认 DACL；没有名字也没有描述符的对象不保护。创建者的级别低于“中”时，对象带上这一级别的标签。
- 没有标签的对象算“中”，不许更低的级别写。应用容器（AppContainer）的令牌只有在 DACL 里点名了它的包、它的能力或“所有应用程序包”时才能打开。`NtCreateLowBoxToken` 因此给默认 DACL 加上包自己的一条。
- 所有者总能读、改 DACL，除非 DACL 里写了 OWNER RIGHTS（S-1-3-4）。
- 特权：SeDebug 能打开任何进程，SeTakeOwnership 能改所有者，SeSecurity 能看审核部分。
- 线程用它所在进程的描述符。【简化】
- 目录：打开时检查；在里面新建对象要有“建对象”（4）或“建子目录”（8）的权利，否则 C0000022。没有给描述符的新对象先取目录让它继承的 DACL，没有才用令牌的默认 DACL。按路径逐级检查“穿越”权利不做：普通令牌都有 SeChangeNotify，本来就不检查。
- 端口：连接要有 PORT_CONNECT（1）。
- 令牌：别的进程打开一个进程的令牌时检查；描述符跟着进程（`Cell::token_security`），开始时是令牌自己的默认 DACL，不是创建者的（ntoskrnl 插入令牌时以新进程的身份取【静态】；取创建者的时，用户的 PhoneProvisioner 的令牌只有 SYSTEM 能打开，RuntimeBroker 查询它被拒绝，AntiTheftSvc 因此不再启动【实测】）。进程打开自己的令牌、线程打开自己模仿的令牌不检查【简化】。

不做的：键的描述符保存但不检查（文件见第 24 节），只有下面“用户对应用的回答”那几个键例外；符号链接的不保存；令牌的句柄传给别的进程时不带描述符。内核自己建的目录（`\BaseNamedObjects`、`\Sessions\…` 等，Windows 里由 smss 和 csrss 建）和最初几个进程没有描述符，对所有人开放；有人查询这样的目录、端口或令牌时，回答 `default_descriptor`：所有者是用户，Everyone 全部权利并可继承；不回答没有 DACL 的。
- `\RPC Control` 是例外，它有 smss.exe 给的描述符：Everyone 和受限的读、写、执行，Administrators 全部，并让其中的新对象继承。rpcrt4 会读它，用来推出端口的描述符：回答空的时候，服务的端口只允许匿名用户，RPCSS 起不来；没有可继承的条目时，lsass 的 `audit` 端口取了令牌的默认 DACL，LocalService 的 BFE、Dhcp、MpsSvc 连不上它【实测】。
- 只供继承的条目（INHERIT_ONLY）保留通用权利（GENERIC_ALL 等），由继承的对象按自己的类型换算。先按目录换算会让 AppContainerNamedObjects 里的互斥体缺少 SYNCHRONIZE，dwm 以 C0000409 结束【实测】。

**谁能是所有者**：程序给出的描述符里写着所有者时，只能是它自己的用户、令牌里标着“可以当所有者”的组（SYSTEM 和管理员账户的 Administrators），或者它启用了 SeRestore；线程只能被查询身份时一个也不行。否则 C000005A，什么也不建。
建对象、目录、私有命名空间、端口、内存段、文件、键、进程和复制令牌时都检查，用 NtSetSecurityObject 改所有者时也检查。文件的这一项跟着 `POCKETNT_FILES`（`log` 时只写日志），其余的一直检查。日志：`[security] … names X as the owner of Y: refused`。
要求 ACCESS_SYSTEM_SECURITY 而没有 SeSecurity 的，在看 DACL 以前就回答 C0000061，不是 C0000022【静态，1400a9a54】。0.6 和以前不检查所有者，后一项回答 C0000022。

拒绝写进日志：`[security] 谁 gets no handle to the 类型 名字: asked 要求, allowed 允许; owner …`，后面是 DACL；同样的拒绝每个进程只写一次。

**首次启动中会被拒绝的**【实测】（`POCKETNT_SECURITY=log`，新盘，到 POCKETNT.APPS）。描述符都是微软的程序自己写的，令牌也按注册表里的服务设置，所以手机上应当同样被拒绝【推断】：

| 谁 | 打开什么 | 次数 | 为什么 |
|---|---|---|---|
| wsappx（SYSTEM） | RuntimeBroker 进程，查询 | 52 | 它的 DACL 只许 SYSTEM 等待；AppXSvc 的 RequiredPrivileges 里没有 SeDebug |
| 用户 | 服务的 `RestrictedErrorObject-{…}`，读 | 34 | 用服务的默认 DACL，里面没有用户 |
| 应用 | 用户程序的 `RestrictedErrorObject-{…}`，读 | 17 | 用用户的默认 DACL，里面没有应用的包 |
| 应用 | `windows_shell_global_counters` | 5 | shcore 在会话 0 里固定写“SYSTEM 和已登录用户”，没有应用容器【静态】。应用在自己的容器里再建一个，用同样的 DACL，所以也打不开；每次计数都重试（开始屏幕打开 Cortana 四次，800 多次），最后用进程内的计数器 |
| LocalService | 用户创建的 `SM0:…WilError`（一个互斥体、两个信号量） | 3 | 默认 DACL 里没有它 |
| 应用 | dwm 的一个线程 | 1 | 默认 DACL 里没有应用的包 |
| 用户 | svchost 进程，查询 | 1 | 只给了服务自己的登录会话和管理员 |
| 用户（sihost） | svchost 的令牌，查询 | 1 | 令牌自己的默认 DACL 里只有 SYSTEM 和这一组服务 |

目录、端口和令牌的检查加上以后，强制执行的两次首次启动（同一个镜像，`POCKETNT_GPU=0`）里，比以前多的只有令牌这一行；从 POCKETNT.SETUP（18、16 秒）到 POCKETNT.APPS（99、86 秒）都正常，最多 32 个进程。

强制执行时，同一个程序会再试，次数更多：wsappx 里以用户身份打开 SYSTEM 创建的 `SM0:…WilError` 就有几十次。
同一次运行里还有 40 次是应用打开自己的对象，那是我们的错误（默认 DACL 里没有包），已改正。

### 模仿的级别

客户端连接时说明服务最多能以它的身份做什么：只能查它是谁（SecurityIdentification，1），还是能替它打开东西（SecurityImpersonation，2）。0.5 和以前的内核不管客户端说了什么，一律给 2。现在照 15254 的 ntoskrnl：

- 级别从哪里来：ALPC 消息里的安全上下文带自己的级别；没有的，用端口的 SecurityQos；命名管道用客户端打开它时的 SecurityQualityOfService，没有给的是 2。线程自己在模仿别人时，不会给出比它自己更高的级别。
- 令牌的级别是 1 时，按名字或编号打开对象一律 C00000A5，连 DACL 都不看（`SeAccessCheckWithHint`）；没有名字的新对象可以建。复制这样的令牌得不到更高的级别，也不能拿它启动程序（`NtDuplicateToken`）。
- 一个程序没有 SeImpersonate，对方又不是同一个用户，或级别更高、应用包不同，那么它设到线程上的令牌降为 1（`PsImpersonateClient`）。
- 管道是套接字，服务只看得到对方的进程。所以客户端把“我是谁、给到几级”写在自己那一端套接字的地址里。

【简化】SecurityQos 的 EffectiveOnly 不管；端口没有“允许模仿”的标志（0x10000）也可以模仿；命名管道不要求先读过数据；级别 1 的线程打开键还不拒绝，打开文件只写日志（第 24 节）。

【实测】`POCKETNT_SECURITY=log` 的一次启动里，约 305 个连接中有 94 个只给 1；没有一个对象是以这样的身份打开的，只有一个文件（LocalService 装入 IPHLPAPI.DLL）。被降级的有 UnistackSvcGroup、sihost、WPCritical、wsappx。
强制执行后，全部测试（65 个）连续两遍通过；两次首次启动到 SETUP 17、15 秒，到 APPS 95、85 秒，最多 32 个进程，被拒绝的与 0.5 完全相同。测试 `acting`；0.5 的内核有 8 处答得不同（比较时测试里还没有管道和复制令牌两部分）。

**`SM0:…WilError_01` 为什么连创建它的进程都打不开**：`svchost -k LocalService` 的一个线程在模仿 NetworkService 的客户端时创建了它，新对象的所有者和默认 DACL 取自线程模仿的令牌，不是进程的（`SeAssignSecurity`）；那份 DACL 里只有 SYSTEM 和四个服务。以后同一进程里不再模仿的线程就打不开它。
手机上的规则相同【静态】，是否也恰好由那个线程先创建没有办法核对。WIL 打不开它时照常工作。

测试 `security`：带描述符和不带的事件、句柄增加权限、改 DACL、低级别的程序和应用容器、别的进程和 SeDebug、别的进程的令牌、目录和其中新建的对象、端口。

### 用户对应用的回答：应用不能改（12 月 27 日）

**已知的缺口：内核不检查键的权限。** 任何程序可以改任何键。相机的检查让它有了直接的后果：用户对相机、麦克风、位置等的回答存在 `HKCU\Software\Microsoft\Windows\CurrentVersion\DeviceAccess`，应用容器里的程序可以自己写上 Allow，然后得到画面（测试 `consent` 在更早的内核上写成功了【实测】）。

现在补上的只是这一处（`may_change_key`，nt/security.cpp）。应用容器里的程序，以及替它做事的线程，不能改这几个键和它们下面的一切：

- 每个用户的 `Software\Microsoft\Windows\CurrentVersion\DeviceAccess`，HKLM 里的同一个；
- `HKLM\SOFTWARE\Microsoft\PolicyManager\current\device\Camera`（策略 `AllowCamera`）。

不能做的是：写值、删值、新建、删除、改名、改权限，得到 C0000022。检查在**改的时候**，不在打开的时候，按键真正的位置，所以与句柄怎么来的无关：经过链接、从别的键打开、在事务里、别人给的可写句柄，都一样。上面的键也不能改名（否则可以把另一棵树换过来），另外应用不能装载或卸下 `\REGISTRY\A` 以外的配置单元（C0000061；Windows 里这需要 SeRestore，应用没有）。读不受限制。

先只记录、不拒绝地量过【实测】：首次启动、开发者模式登记两个包、设置 > 隐私里五页的第一个开关、“相机+”的询问、几个系统应用。约 190 种不同的改动，没有一次来自应用容器，也没有应用以可写的权利打开这些键。写的是 svchost.exe（SYSTEM，有几次替用户）、SystemSettingsBroker.exe（设置里的开关）和 RuntimeBroker.exe（询问的回答），都不在应用容器里。
这些键自己的 DACL 里有用户、SYSTEM、LocalService、S-1-5-21-…-503 和一个能力（S-1-15-3-1024-3167453650-…）。没有看到有这个能力的应用来写；我们对它也拒绝，比 Windows 严。

`POCKETNT_SECURITY=log` 时照样允许，只写日志：`[security] the app <SID> may not <做什么> <键>: allowed`。

在那以前，存在别处的设置应用仍然能改。绕过内核直接改共享内存的程序，这里也挡不住（第 25 节）。

### 所有的触摸和按键：只有窗口管理器（12 月 27 日）

`NtRIMRegisterForInput` 登记以后，得到的是屏幕上的一切触摸和所有按键，不论在哪个应用里。Windows 不管谁来登记，只有窗口管理器另有特权。这里比 Windows 严（`may_read_input`，nt/security.cpp）：

- 窗口管理器自己可以。它是 dwm.exe，而且**在应用容器里运行**（ISM.dll 替它登记触摸、笔、键盘等 8 次）【实测】，所以“应用一律不行”的规则会让 Windows 起不来，试过。
- 有了窗口管理器以后，别的程序都不行，C0000022；还没有时，应用容器里的不行。
- **谁是窗口管理器**：一个会话里第一个以合成者身份登记会话端口的程序，用一次比较交换决定，以后不再换人。dwm.exe 结束时 Windows 整个重新启动，所以没有“它结束以后、新的还没来”的空当。【静态，加上测试】
- 其它读输入的途径：RIM 的其它服务都要登记时得到的句柄；手机的 win32u.dll 没有 GetAsyncKeyState、GetKeyState 和钩子【静态】；win32k 的服务号只认 `C:\Windows\System32\win32u.dll`，应用不能带一份自己的来。

量过【实测，一次首次启动，和之后打开的 10 个应用】：设置（带屏幕键盘）、联系支持、Cortana、文本、照片和相机三个我们的应用、两个 64 位和两个 32 位的演示程序，登记的只有 dwm.exe。测试 `consent` 的最后几行。

### 令牌能打开哪些特权（12 月 27 日）

在那以前，`NtAdjustPrivilegesToken` 让任何程序打开令牌里有的任何特权。应用容器的令牌由用户的令牌做成，特权全都还在，只是关着；所以一个应用可以自己打开 SeDebug、SeRestore、SeTakeOwnership，然后改 C:\Windows 里的文件，第 24 节的拒绝对它没有用【实测，测试 `programs`】。

规则取自 ntoskrnl 1403a77a8：令牌里没有的特权不能打开；有的，再看令牌的级别。打不开的不算错误，调用成功，回答 STATUS_NOT_ALL_ASSIGNED（0x106）。

| 令牌 | 能打开的 |
|---|---|
| 高（0x3000）以上 | 有的全部 |
| 中 | 除去管理员的十种：2、7、9、10、17、18、20、29、32、36 |
| 低，应用容器 | 手机给这个应用的清单；没有清单时只有 23（SeChangeNotify）和 33（SeIncreaseWorkingSet） |
| 低，其它 | 23、25、33 |

**清单**是手机版才有的：ntoskrnl 问 KSecExt.sys（`AppContainerPrivilegesEnabledExt`），它问 `\Device\SecMgr`（请求 0x226054，包的 SID），SecMgr.sys 的答案来自 `HKLM\SOFTWARE\Microsoft\SecurityManager\Applications`：以包的 SID 为名的值（REG_MULTI_SZ）给出名字，`<名字>\RequiredPrivileges` 是 {个数, {属性, LUID}…}【反汇编，注册表】。我们直接读这两处（`chamber_privileges`，nt/secmgr.cpp）。有额外特权的只有十五个：

- 外壳（DWM）：19（关机）和 14；设置、日期时间：12（系统时间）和 34（时区）；OOBE：12、34、19；电话、区域等五个：19；Internet Explorer 等两个：30；WPTOOLS：11、13。

少了清单，dwm.exe 要 SeShutdown 而得不到，启动后约一秒以 e0464645 结束自己，Windows 随之重新启动：没有清单时三次启动三次如此，有清单时五次启动一次也没有【实测】。外壳还要 30，清单里没有，手机上也得不到。

**有一处故意和 Windows 不同，请不要“改正”：** 从清单里去掉管理员的十种特权。原因：注册表的键还没有对应用检查权限（下面第 1 点），应用可以给自己写一份清单；没有这一条，刚关上的门又开了。微软的清单里没有一份含有这十种，所以什么也没有少。键的权限打开以后，这一条就可以去掉。

量过【实测】：启动、WPTCB 和各组服务、11 个页面、一次首次启动里，没有程序被拒绝它**有**的特权；日志里只有要没有的特权的（LocalService 要 15，用户的服务要 15 和 28，外壳要 30），以前也是这样回答的。日志：`[token] <SID> may not turn on the privilege N`（有，但不许）和 `does not have the privilege N`。测试 `token` 和 `programs`。
没有做的：SE_PRIVILEGE_REMOVED（4，从令牌里去掉），0.7 之后。

### 以后（0.7 之后），按这个次序

1. 对应用容器检查所有键的权限，和文件一样，先记录再打开。
2. 会话的共享内存在每个进程里都可写（第 25 节）：有了它，上面的检查都只是半堵墙。

## 22. 注册表日志的索引（registry_index.cpp）

**问题**：每个进程在自己的内存里有一份注册表，启动时把日志从头做一遍。装完应用后日志有 5.6 万条，每个新进程因此多花 130 到 170 毫秒；下次启动压缩以后仍有约 3 万条、约 85 毫秒。压缩日志本身去不掉这一份。

**做法**：日志不动，旁边放一个索引 `config\POCKETNT.INDEX`：前 N 字节的记录最后得到什么，按注册表的树排好（每个键：设了哪些值、删了哪些值，建了、删了、改名了哪些子键，描述符）。
进程启动时映射这个文件，读到某个键时才把它的改动加上去，然后只做 N 以后的记录。文件只读映射，所有进程共用。

| 一个进程启动时花在注册表上的时间【实测，VM，5.6 万条、27 MB】 | 以前 | 现在 |
|---|---|---|
| 会话里的进程 | 165 到 168 毫秒 | 1.5 毫秒，其中 1.1 毫秒是打开 hive |
| 会话的第一个进程 | 186 毫秒 | 15 毫秒（核对日志） |

索引 3.8 MB，做一次 0.1 到 0.3 秒，在一个进程的一个线程里做（日志一行 `this process looks after the index`）：写出 `POCKETNT.APPS` 时，以及日志比索引多出 1/16（至少 256 KB）时。会话开始时没有可用的索引，就先做好再启动别的进程。

**为什么不怕被杀**：日志仍是唯一的依据，做索引时不碰它，也不拿锁。索引先写到 `.new`，写完再改名。任何时刻被杀，要么还是旧索引，要么是新的，要么没有；没有就从头读日志。断电后文件可能不完整，下一个会话的第一个进程用校验和发现它，并核对索引所用的那一段日志是否一字不差。
所以改写日志的工具（`w10m-pack` 的更新、`w10m-image`）不需要知道它：日志变了，索引就作废重做。

由谁来做：会话的第一个进程活不久（`--boot` 时它一毫秒后就结束），所以记下看管索引的进程；后来的进程发现它不在了就接手，手机上是 wininit.exe，它与会话同寿。
首次启动时，用户的 `NTUSER.DAT` 在会话开始之后才出现，做索引前因此重新看一次有哪些 hive。这两处原来都错了，首次启动从头到尾没有用上索引。
【实测】现在首次启动 157 个进程全部用上索引，逐键比较都相同（`POCKETNT_INDEX=check`，到 POCKETNT.APPS）。

索引里有两棵树：对任何会话都成立的，和包括易失键、只对这个会话成立的。

**检查**：`POCKETNT_INDEX=check` 让每个进程在索引之外把整个日志再做一遍，逐键比较名字、类、链接、易失、描述符、值及其次序；不同就写 `THE INDEX IS WRONG`。【实测】

- 测试 `index`：随机建、删、改名、设值、事务、链接、描述符，装卸和更换 hive，几个会话接连进行。另外用 14 个种子连续 14 个会话，95 次比较全部相同，约一半带有日志里的尾巴。
- 真实的盘（12.5 万个键）：相同。
- 反复杀：在做索引之前、期间、之后，以及整个系统启动时，随机时刻杀掉全部进程，102 轮。每轮之后的会话都逐键比较，全部相同；留下的有旧索引、新索引、没有索引和写了一半的 `.new`。

### 随机测试找到的旧错误

都不在索引里，发布版 0.3 的内核也有。第一个在真实的盘上发生过；其余的只在测试里见到：

| 错误 | 后果 | 改法 |
|---|---|---|
| 会话被杀时还装着的 hive（应用的设置），下一个会话把它装到别的 GUID 下。重做日志时第一次装载还在，第二次就被当作冲突，它名下的改动全部跳过 | **应用从第二个会话起保存的设置，再下次启动时就没有了**。一个启动过多次的盘上，107 次装载、4822 条记录被跳过。记录仍在日志里，用新内核启动就回来 | `load_hive`：重做日志时，后来的装载取代先前的。测试 `hive` |
| 两个进程同时改注册表：先各自看、各自改，再写日志 | 同时删除或新建同一个键，进程在内核里崩溃（0xC0000005）；同时设同一个值，慢的一个在自己内存里留下对方的旧值 | 写的一方从查看到写完日志都拿着会话的注册表锁（`RegistryWriter`）。测试 `regrace`：0.3 的内核 3 次都崩溃，现在 43 次都对 |
| 重做“建键”时跟随已有的链接 | 同一个链接记了两次时，旁边出现第二个、不通向任何地方的链接。只在 `--boot 程序` 的测试启动里见过（那时有两个最初的进程）；取下来的三份 0.3 日志里没有 | 记录的是键本身，不跟随链接 |
| 链接没有目标，或目标还不存在时，通过它建键 | 旁边多出一个同名的键 | 没有目标：C0000034；目标不存在：建目标（与 Windows 相同【推断】） |
| 可以删除、改名 hive 的根 | 以后卸载它时破坏内存 | 删除：C0000121（ntoskrnl 检查 nk 的 NO_DELETE 标志【静态】）；改名：C0000022【推断】 |

## 23. 共享对象的释放（ke.cpp）与混合的构建

一个进程里，会话共享的对象由一个代理（proxy）代表；最后一个代理没有了，进程就放开这个对象。
以前只记住最新的代理。两个线程同时放开同一个对象的前后两个代理时，两边都以为自己是最后一个，对象被释放两次，会话的共享内存从此损坏，在别的进程里、过后才出错。
现在记住代理的个数。另外两处：进程脱离会话以后不再碰对象；清理死去的进程时，放开一个对象可能连带删除链表里的下一个（端口里未取走的消息带着句柄），现在先保住它。

【实测】测试 `cells`（两个进程各 6 个线程反复建、开、关同名的作业、事件、信号量）：发布版 0.3 的内核 6 次都崩溃，Windows 要重新启动，宿主进程也跟着崩溃；现在 12 次都对。
这类损坏的表现不固定，以前偶尔出现、没有找到原因的崩溃可能有一部分来自这里【推断】。

**没有进程持有的端口**：lsass 的 `\SeLsaCommandPort` 另一端由内核自己持有，不属于任何进程。上面“先保住它”的改动让清理死去的进程时把这样的端口也放开：第一个程序结束后，
lsass 的一个线程每次 NtReplyWaitReceivePort 都立即得到 C0000037，不停地重试，占一个核的 72%。2026-12-26 的几份开发版有这个错误，0.3 没有。
现在这种端口带着一个引用（`in_flight`）。测试 `app` 看 lsass 的处理器时间。【实测】

**混合的构建**：Ninja 按日期判断要不要重新编译。带着旧日期复制进来的头文件看上去没有变，于是对同一个结构有不同看法的目标文件被连在一起。
2026-12-26 的一份开发版就是这样（`Cell::job` 在一个文件里是 0x1F8，在另一个里是 0x200），首次启动到 20 秒时崩溃。发布版在新目录里从头构建，没有这个问题。
`build.sh` 现在比较源文件的内容（`sources.built`），有变化的给上今天的日期；目录里还没有这份清单时全部重新编译。

## 24. 文件的权限（nt/rights.cpp、nt/descriptor.cpp）

到 0.5 为止，文件和目录的描述符只保存，不检查；没有自己描述符的文件，回答一律是“Everyone 全部权利”。现在有一份镜像里每个文件应有的描述符，内核能回答真实的内容，并按它检查。

**`POCKETNT_FILES=off|log|on`**：不看；只把会被拒绝的写进日志，照样打开；真的拒绝。**不设时**（0.7 起）：应用改 C:\Windows 和 C:\Programs 时真的拒绝，其余和 `log` 相同，见本节“应用不能改”。

### 描述符从哪里来

按这个顺序，找到为止：

1. 文件自己的：程序设置过的，保存在宿主文件系统的扩展属性 `user.nt.security` 里（与以前相同）。
2. 镜像的：盘旁边的 `security.bin`，按路径查。
3. 所在目录让它继承的；目录自己的又按这三步找。

`security.bin` 由 `crates/w10m-image`（packed.rs）从 `security.tsv` 生成：文件头里有版本号和 `security.tsv` 的 SHA-256，后面是排好序的路径散列、偏移，每种描述符只存一次（6528 个路径，731 种，522 KB）。每个进程只读映射它，二分查找，不需要解析文字。`w10m-image verify` 核对两者一致。

镜像的描述符有两种：

- “受保护”的（6354 个）就是全部内容。
- 其余的（169 个）还要加上目录让它继承的。其中 50 个的列表是空的（例如 `hosts`、`SystemApps`），照字面理解就是谁也打不开；以用户身份运行的 UnistoreSvc 也只有靠继承才能写自己的 `Unistore\data`【实测】。

有五个目录在微软的包里没有描述符，值是我们定的（packed.rs 的 `UNSAID`）：C: 的根，所有人可读，不让新文件继承；`Data`、`Data\Users`，所有人可以列出和穿过，不继承，应用容器只能查询属性（0x80）；`Data\Users\Default`、`DefApps`，SYSTEM、管理员和用户自己全部权利并可继承。应用容器的 0x80 是 Windows 自己加的：首次启动中，配置文件服务给 `Data`、`Data\Users` 和 `DefApps` 各加一条这样的、不继承的条目【实测】。

### 规则

取自 15254 的 ntoskrnl 和 ntfs.sys【静态】，与第 21 节共用 `allowed_access`：

- 文件的列表不够时，所在目录的“删除子项”（0x40）给出 DELETE，“列出目录”（1）给出读属性；文件的完整性标签不许时不给。
- SeTakeOwnership、SeSecurity，以及声明了备份意图时的 SeBackup、SeRestore，各给相应的权利。
- 新文件：创建者说的，加上目录让它继承的；都没有时用创建者的默认 DACL。在目录里新建要有它的“建文件”（2）或“建子目录”（4）。
- 只能被查询身份的令牌（第 21 节的级别 1）什么也打不开，C00000A5。
- 带条件的条目（`XA`）：镜像里只有一种条件，`!(WIN://ISMULTISESSIONSKU)`，在手机上成立；别的条件一律当作不成立。注册表的键同样适用。
- 改名、删除、改属性和时间、改描述符看句柄自己的权利，不再看列表（应用在 C:\Windows 和 C:\Programs 里例外，见下）。
- 装载应用自己的配置单元（`\REGISTRY\A`）要有读写那个文件的权利；没有这个文件时，要有在那里新建的权利。

【简化】逐级目录的“穿越”不检查：普通令牌都有 SeChangeNotify。

不经过这些检查的是我们自己打开的文件：Windows 启动的程序、注册表的文件和日志。**检查只管经过内核系统调用的打开**；它不是对付恶意代码的墙：所有 Windows 进程都是同一个 Android 用户，绕过我们的内核直接用 Linux 系统调用的代码能打开所有文件。

### 应用不能改 C:\Windows 和 C:\Programs（0.7，12 月 27 日）

**为什么先做这一处。** Windows 和我们自己的服务（`C:\Programs\W10M`）运行那里的程序。只记录不拒绝时，应用可以换掉 `System32\win32u.dll`，第 21 节的检查就都没有意义了。

不设 `POCKETNT_FILES` 时，应用容器里的程序，以及替它做事的线程，在这两个目录和它们下面不能：写、追加、清空、新建、删除（包括“关闭时删除”）、改名（移出、移入、盖住已有的）、改属性和时间、改权限和所有者、在那里新建或装载配置单元。得到 C0000022。读不受影响，仍然只写日志。

- **看真正的位置**：打开时先把路径解析成宿主上的真实路径，宿主上的符号链接也解开（`leads_out`）；大小写、`\\?\`、`GLOBALROOT`、`\SystemRoot`、分区的设备名、`..` 都落到同一个位置。8.3 短名和数据流这里都没有：`one.txt::$DATA` 是另一个名字，在那个目录里新建它同样被拒绝。
- **别人给的句柄也不行**（比 Windows 严；Windows 只看句柄）：文件或内存段交到应用的进程里时，换成只读的（`as_given`，ke.cpp）；删除、改名、改属性、改权限在做的时候再问一次（`closed_to_apps`）。
- **例外只有盘自己的描述符允许的。** 镜像里只有一种：98 个 `C:\Programs` 下的程序目录，对能力 `ID_CAP_CHAMBER_PROFILE_CODE_RW` 开放写【静态，security.tsv】。普通应用没有这个能力。
- dwm.exe 和别的在应用容器里运行的 Windows 程序，用同一条规则。

**实测（虚拟机，12 月 27 日）。** 先只记录看过：应用容器里的程序，包括 dwm.exe，在这两个目录里没有要过任何改动。打开拒绝以后，一个新盘从首次启动到应用全部装好，演示应用各开一次，再加二十多次普通启动和关机，日志里没有一条因此被拒绝的；只记录的那些和以前一样。测试 `programs` 逐条走上面的办法（链接、别的写法、交来的句柄、关闭时删除、映射），整套回归 99 个全过。这些都在 adb 的 shell 里跑，没有在应用自己的沙盒里试过。

日志：`[files] <用户 SID> in an app container gets no handle to the file <路径>: asked <权利>, allowed <权利>; …`；只记录的是 `gets a handle`。别人给的句柄被拒绝时也是这一行。

【没有防住】

- 没有标记的盘（0.4、0.5 做的，见“已有的盘不检查”）：什么也不检查，这一条也没有。恢复原样以后才有。
- C 盘的其余部分仍然只记录：应用能改别的应用的程序（`Data\PROGRAMS\WINDOWSAPPS`）和数据、用户的 `NTUSER.DAT`。要等整套拒绝打开。
- 直接改会话共享内存、或直接用 Linux 系统调用的程序（第 25 节）。

测试 `programs`：应用容器里的一个真正的进程，上面的每一种办法各试一次，另有别人给的文件和内存段句柄，和一个允许它写的目录；再用 `log` 跑一次，都允许。

### 交给 Android 程序的文件

`\Device\PntAndroid`（`nt/android.cpp`）把一个文件的宿主路径交给 Android，由 Android 的程序打开或分享。以前不问调用者能不能读它。现在：

- 与以读方式打开这个文件的规则相同（`may_open_file`，GENERIC_READ，看线程当时的令牌）；`log` 时同样只写日志。
- 只有给定的盘上的普通文件可以；目录、设备、不在盘上的路径、不存在的都被拒绝，`log` 时也一样。
- 检查之后 Android 按路径打开它。这期间能给那个路径换上另一个文件的程序，必须有权删除或改名，所以不当作漏洞。【推断】
- 现在的 App 不理会这个请求（`Link.kt` 没有处理 `s` 开头的行），镜像的 8943 个文件里也没有一个提到这个设备。网址（http、https）不检查，照样交过去。

测试在 `rights` 里：和“读”逐项对照，另有应用容器读注册表文件的一项。

### 新文件写不写属性

宿主要为每个属性分配一个磁盘块（4 KB），建文件的时间从 4.0 变成 9 到 17 微秒【实测】。所以新文件的描述符若与“不写时会查到的”相同，就不写。代价是目录的描述符改变以前，要先把目录里还没有写下来的写下来（`settle`），否则它们会跟着变；NTFS 里已有的文件不会变。镜像里“受保护”的那些不受目录影响，不用写，以后的镜像更新才对它们仍然有效。
文件改名以前也写下来。目录改名时，镜像给它下面各个路径的描述符只在原来的路径下查得到，所以也先写下来（`write_down_below`）。

带标记的盘上，描述符写不进去（磁盘满了，或超过 3000 字节；见过的最大是 1236 字节）时，程序得到 C000007F，新建的文件或目录删掉，不假装成功。没有标记的盘只写日志，与以前相同。

### 已有的盘不检查

0.5 和以前的内核告诉程序“Everyone 全部权利”，程序读到它，加上自己的，再写回去。0.5 刚做完首次启动的盘有 3037 个描述符，2699 个里有这一条，与我们的回答完全相同、一个字节不差的只有 3 个（EFIESP、DPP、MMOS）。微软自己的 6523 行里没有这样的条目，新内核做的盘上也没有。

去掉这一条、换成镜像或目录的，做出来试过：以前写丢的已经找不回来。新盘上 `AppData\某应用` 的列表里有这个应用的容器，旧盘上没有，镜像里也没有。结果是应用写不了自己的目录；首次设置的 oobe 写不了自己的 Temp，连许可条款的文字都解不出来【实测】。

所以：

- 新内核第一次启动一个盘（还没有 `POCKETNT.JOURNAL` 和 `POCKETNT.INDEX`）、并且 `security.bin` 可用时，在 C: 的根上写一个标记（扩展属性 `user.nt.rights`）。只有带标记的盘才查、才检查。
- 没有标记的盘和 0.5 完全一样。要得到文件权限，得把盘恢复成原样。
- 带标记的盘有一次在没有 `security.bin` 或 `POCKETNT_FILES=off` 时启动，标记就去掉：那一次程序得到的又是编出来的回答。测量 `off` 的开销以后，这个盘就不再检查了。

| 盘是怎么来的【实测，用 0.5 的 APK、它自己的解包器和两个新做的包】 | 标记 | 结果 |
|---|---|---|
| 新包解出来的新盘 | 有 | 首次启动正常，SETUP 15 秒 |
| 0.5 的盘，删去 POCKETNT.SETUP 当作首次启动被中断，`--update --repair` | 有 | 修复后没有一个描述符留下；首次启动后也没有编出来的那一条 |
| 新内核首次启动 7 秒时杀掉，`--update --repair` | 有 | 同上 |
| 0.5 做完首次启动的盘，`--update` | 没有 | 两次启动都没有标记，描述符仍是 2374 个，没有拒绝 |
| 带标记的盘，`--update` 到改了两行的 `security.bin` | 有 | 没人动过的 `IPHLPAPI.DLL` 用新的一行；Windows 自己设置过的 `WindowsAIK` 目录保持它的 |
| 带标记的盘，不带扩展属性复制 | 没有 | 固定的那一行，不检查 |
| 首次启动 0 到 315 毫秒之间杀掉，273 次 | | 没有一次“有日志、没有标记”；其余三种状态都正常 |
| 带标记的盘，没有 `security.bin`，0 到 195 毫秒之间杀掉，160 次，每次先写回标记 | | 没有一次“标记还在，而程序已经启动” |

【没有防住】用 0.5 或更早的内核启动带标记的盘：旧内核不认识标记，会照旧写进编出来的回答。App 不能降级安装，只有开发时会遇到。

**日志里固定的一行**，应用按它判断，不要改动：`[files] THE RIGHTS OF FILES ARE NOT KNOWN: 原因`。一次启动最多出现三次（最初的三个进程各一次）。能用时是 `[files] the rights of 6528 files of the image are known, refusals are only logged`（或 `count`）。

### 开销

`opencost.exe` 每项 2 万次，各三遍【实测，虚拟机】：

| | 以前（微秒） | `log` 或 `on` |
|---|---|---|
| 打开 DLL | 6.7 | 7.9 |
| 打开注册表文件 | 7.4 | 9.4 |
| 打开目录 | 5.9 | 7.1 |
| 查询属性 | 4.7 | 5.8 |
| 不存在的文件 | 3.8 | 3.8 |
| 新建并删除，描述符与会继承的相同（用户的 Temp） | 17.8 | 22.3 |
| 新建并删除，描述符要另外保存 | 14.3 | 29 |

一次完整的启动打开约 1.5 万次、查询属性约 4 千次，按上表算合计多约 25 毫秒，分在所有进程里。限度是每次打开 2 微秒，所以没有再加缓存。

### 拒绝的清单什么时候是完整的

打算用一天的日志决定能不能强制执行，所以 `[files]` 的拒绝不能像细节那样，到 `POCKETNT_LOG_LIMIT`（App 里是 4 MB，一次首次启动写约 1.3 MB）就停下：

- 它们不受那个上限限制，另有自己的：整个会话所有进程合计 1 MB（约 5 千行），防止一个打开几千个名字的程序写满手机的存储。每个进程对同一行只写一次。
- 到了这个上限写一行 `[log] THE LIST OF WHO IS REFUSED A FILE IS NOT COMPLETE: at 1000000 bytes it ends here`，整个会话只有一次。**没有这一行，清单就是完整的。** 计数在会话的共享内存里（`LogShare`），所以每次启动从零开始；App 只留着这一次和上一次启动的日志。
- 只管文件；第 21 节的对象的拒绝仍算细节。

测试 `loglimit`：日志一开始就满时，两个进程各 100 次拒绝都在日志里；四个进程共 1.6 万次拒绝（不限制是 3.4 MB）停在 1 MB；两行说明各出现一次。【实测】

### 首次启动中会被拒绝的

【实测】新盘，到 POCKETNT.APPS，`log` 和 `on` 相同；整个首次启动只有这些：

| 谁 | 打开什么 | 说明 |
|---|---|---|
| oobe.exe（应用） | `Data`、`Data\Users`、`Data\Users\DefApps`，列目录 | 只许应用容器查询属性（见上）；它照常工作 |
| netsvcs（LocalService） | `Data\SharedData`、`Data\SharedData\ServiceProfiles`，查询属性并等待 | 微软的描述符里没有它 |
| DataMigrationManager（应用） | `Data\ProgramData`，查询属性 | 同上 |
| lsass、wsappx（模仿用户） | `Data\SystemData\Temp`，查询属性；建子目录 | 只给 SYSTEM、管理员和服务 |

还有一个每次启动出现一次：LocalService 里的 netprofmsvc.dll（网络列表服务）处理第一个 COM 请求时，先模仿客户端（只许查询身份），再调用 `GetSessionCompartmentId`，这时才去装入 IPHLPAPI.DLL，得到 C00000A5。

- 手机上应当同样被拒绝【推断】：规则在 `SeAccessCheckWithHint` 里，ntdll 的装载器和 `LdrpMapDllNtFileName` 都不会先停止模仿【静态】。除非那里同一个进程的别的线程已经装入了它，这一点无法核对。
- 后果【实测】：装不进来时由延迟装入的替代函数回答，这一次得到分区 0（未指定）而不是 1；服务停止模仿后不到 1 毫秒就正常装入了这个 DLL，以后每次都是 1。`log` 和 `on` 时，这个服务 25 秒里返回的失败 HRESULT 相同（各 14 个，都是 80070490，出处和次数一样），`on` 的四次启动里没有程序异常结束，启动的程序数与 `log` 相同（27）。

`on` 时：全部测试 66 个通过（每个会话都强制执行）；首次启动正常；盘上的文件和描述符与 `log` 的那次相同，只差一个临时文件（比较的是还没有标记的那个构建）。`log` 时：66 个通过。

强制执行不使首次启动变慢。有两次 `on` 用了 102 和 106 秒，是因为同时有别的工作在同一台机器上；虚拟机里没有别的程序时轮流做，每次用新盘【实测】：

| | SETUP（秒） | APPS（秒） | 处理器时间（秒，整个虚拟机） |
|---|---|---|---|
| `on` | 18、15 | 89、85 | 73.7、71.8 |
| `log` | 15、16 | 85、85 | 73.5、72.6 |
| 0.5 的内核 | 16 | 84 | 72.5 |

### 日常使用中会被拒绝的

0.6 用 `log` 运行十次：开始屏幕、设置、搜索、Cortana、文件、联系人等，都在调试盘上。得到 23 行，逐行查了原因：手机上会不会同样被拒绝，程序接着怎么做。

| 谁 | 打开什么 | 原因 | 手机上 | 程序接着做什么 |
|---|---|---|---|---|
| RuntimeBroker（用户） | `Data\PROGRAMS`、`…\WINDOWSAPPS`，列目录（100001） | 从 C: 往下，在每一级目录里查找下一级，`GetLongPathNameW` 就是这样做的【静态】 | WINDOWSAPPS 同样：微软的描述符里没有用户。PROGRAMS 在微软的包里没有描述符，按我们给 `Data` 的值 | 只在查找时要这个权利，打开里面的应用不受影响：不检查“穿越” |
| FileExplorer、SearchUI、backgroundTaskHost（应用） | `ProgramData\Microsoft\Windows\Caches`，读描述符（20000） | propsys.dll 想当这个缓存的写入者时，先看目录的描述符是否正确【静态】 | 同样：这份描述符是 propsys 自己定的（SYSTEM、管理员全部，用户和 Everyone 读），没有应用容器【静态】 | 不当写入者，用内存段读；内存段也打不开时用 `Local\` 的，再不行用自己的【静态】 |
| RuntimeBroker（用户） | `ProgramData\Microsoft\Windows` 里建目录（4），`Caches` 里建文件（2） | 也是 propsys，用户没有写的权利 | 同样；SYSTEM 的程序先建好时，用户只读 | 见下：查这一行时发现我们少做一项检查 |
| RuntimeBroker（用户） | `DPP`、`EFIESP`、`MMOS`（100080，得到 80） | wpcoreutil 和 storageusage 统计存储，把 C: 里的每一项打开一遍；只缺 SYNCHRONIZE | 规则相同：ntfs.sys 从上级目录只给“删除”和“读属性”，SYNCHRONIZE 照样检查【静态，af030】。但手机上这三个是另外挂接的分区，列表可能不同【推断】 | 少统计这几个目录 |
| RuntimeBroker（模仿应用，级别 1） | `profext.dll` | 只能被查询身份的令牌什么也打不开（同下面的 IPHLPAPI.DLL） | 同样【静态】 | 停止模仿以后再装入 |
| Cortana 的 backgroundTaskHost（应用） | 自己的 `DeviceSearchCache` 和里面的 `AppCache….txt`，带 ACCESS_SYSTEM_SECURITY（1000000） | `ReplaceFileW` 先要读写审核部分的权利，应用没有 SeSecurity【静态】 | 同样，C0000061 | 同一个函数不带这一位再试一次【静态】；文件换成了新的【实测，`log`】 |
| DataMigrationManager、mdilbinder（应用） | `ProgramData` 和往下到 `AppRepository\PACKAGES` 的各级目录，查询属性（80） | 微软的描述符里没有应用容器 | 同样 | mdilbinder 逐级走到自己的输出目录。十次里只出现一次，因为绑定会推迟：外壳的一个 WNF 状态（418a063ea3bc3875，看来是“首次设置已完成”【推断】）还没有值时，没有预先固定在开始屏幕上的应用只打上“以后再绑定”的标记（AppInstallCSP.dll 的 CheckDeferMdilBind）【静态】 |
| netsvcs（LocalService） | `Data\SharedData`、`…\ServiceProfiles`（100080） | 微软的描述符里没有它 | 同样 | 见上 |
| LocalService | `IPHLPAPI.DLL` | 级别 1 | 同样 | 见下 |

**少做的一项检查：所有者。** propsys 建 `Caches` 时给的描述符写着所有者是 SYSTEM。用户的程序没有资格把新东西说成是别人的：Windows 回答 C000005A（STATUS_INVALID_OWNER），我们的内核以前照单全收，目录就成了“SYSTEM 的”，谁先到就由谁的程序决定。现在与 ntoskrnl 相同【静态，14048a160】，见第 21 节“谁能是所有者”。

**到处都拒绝（`on`），到 0.7 为止试过的**【实测，虚拟机】：

| 试了什么 | 结果 |
|---|---|
| 新盘的首次启动 | 121 秒到 POCKETNT.APPS，没有崩溃；4 种拒绝，都在上面的表里（两个 `SharedData`、`ProgramData`、`IPHLPAPI.DLL`） |
| 整套测试，每个会话都用 `on` | 102 个里 100 个相同。另外两个本来就该不同：`loglimit` 数的是照样打开的文件；`programs` 里应用在 `C:\t` 建自己的文件，这个目录不许应用写 |
| 开始屏幕和应用，三轮 | 更早的内核上没有失败；0.7 的内核上还没有做 |

最后一项要一个已经过了首次设置、而且从头就由带文件权限的内核做出来的盘。以前做的盘不行，复制以后只整理好 C:\Windows 和 C:\Programs 的也不行：Windows 给每个应用的目录设过的描述符在那里已经丢了，按默认方式打开 11 个页面就有 136 种文件会被拒绝，例如“设置”自己的 `ActivationStore.dat`。

测试 `rights`（用 `POCKETNT_FILES=on`）。App 的沙箱里没有试过强制执行。

## 25. 会话的共享内存：绕过内核的程序能做什么

只是说明，还没有改动。先说结论：

- 这块内存对每个 Windows 进程都可写，应用容器也一样。程序不用任何系统调用就能改它，第 7、21、24 节和保护级别的检查因此都可以绕过。
- 只把它改成只读，**挡不住恶意代码**：还有另外两条路，见下。能得到的是另一样东西：一个写错地方的程序不再弄坏整个会话。
- 真正的墙是 Android 的应用沙箱。Windows 程序能做到的，最多是 App 自己能做的。

### 它是什么

一个 1.5 GB 的 memfd，每个进程映射在同一个固定地址 0x3000000000，可读可写（`win32k/session.cpp`）。只有用到的部分才占内存：启动后 64 MB，和以前 768 MB 时一样；打开 14 个应用、由 WARP 绘制时 145 到 198 MB【实测】。加大是因为挂起的应用现在一直留到内存不足，而它们窗口的纹理就在这里：用 GPU 驱动时一个窗口有三张，共 42 MB，大约 15 个打开的应用就会用完 768 MB【推断；没有试过，虚拟机的 GPU 画不了这些应用】。里面用指针互相引用，指针在所有进程里都有效。`VirtualQuery` 对它的回答是 PAGE_READWRITE，测试程序把读到的值原样写了回去【实测】。首次启动结束时用了 108 MB，其中 80 MB 以上是图形和窗口的【推断：在 15 到 30 秒 dwm 启动时从 24 MB 增加到 107 MB】。

user32 只需要读其中一部分：句柄表、窗口、菜单、服务器信息（Windows 里桌面堆对用户态也是只读的）。32 位程序已经是这样：`wow::shared_view` 另做一份只读的映射，指针减去一个差值。

### 改了会怎样

【静态，读代码得出；没有逐项做出来试】

| 内容 | 在哪里 | 改它的后果 |
|---|---|---|
| 进程的保护级别 | `ke::Cell::kept.protection` | 检查由**请求方自己的内核**做，读自己这一格，所以改了它就没有这一层限制 |
| 对象的描述符 | `Cell::security`、`token_security`，`State::directories` | 去掉 DACL，谁都能打开；第 21 节全部失效 |
| 身份记录 | `Records`（`nt/identity.cpp`） | 约定从不改变，所有令牌按编号引用。改一条，用这个身份的所有进程都变：用户变成 SYSTEM，应用离开容器 |
| 关键进程的标志、结束状态 | `Cell::kept.critical`、`end_status` | 让整个手机重新启动，或让别的进程显得已经结束 |
| 名字表 | `State::names`、`shadows` | 别的程序按名字打开的事件、内存段、端口换成另一个 |
| ALPC 的消息和端口 | `AlpcMessage`、`Port` | 读到和改掉别人与服务之间的内容（登录时的密码在内【推断】）；`token` 一项决定服务模仿谁 |
| 窗口、类、钩子、消息队列、输入 | `SLOT_WINDOWS` 等 | 伪造触摸和按键，替用户点“接受”；读别的程序的文字和剪贴板；窗口过程和钩子的地址由**别的进程**调用，等于在那里执行代码 |
| 窗口的像素 | `Window::surf`、会话的位图 | 看到和改掉别的程序的画面 |
| 微软的合成驱动 | `dcomp/`：映像的数据、导入表、对象（带虚函数表） | 每个用它的进程都按里面的地址跳转，dwm 也是：在那里执行代码 |
| 分配器和锁 | `Root::bins`、`ShmLock` | 空闲块是链表：改一个指针，别的进程下一次分配就写到任意地址。占住锁，所有进程停下 |
| 状态通知、电源、网络、时区 | `SLOT_WNF`、`SLOT_POWER`、`SLOT_PHONE` | 假消息 |
| 注册表日志的位置 | `SharedRegistry::end` | 别的进程漏掉改动或读到半条记录：注册表损坏，下次启动仍在 |
| 给 App 的话 | `Display::message`、`ending` | 向 App 说一行话；关机或重新启动 |
| 日志的计数 | `LogShare` | 拒绝的清单停下而没有说明：第 24 节“没有这一行就是完整的”只对不作恶的程序成立 |

不在里面的：句柄表、进程的令牌、注册表的内容、文件权限表（每个进程只读映射）。但前两样在进程自己的内存里，见下。

### 另外两条路

1. **自己进程里的内核。** 我们的内核和程序在同一个地址空间，它的私有内存对程序同样可写：句柄表、令牌、`POCKETNT_FILES` 的状态。检查在请求方自己的进程里进行，所以改自己的令牌就够了，不必碰共享内存。【静态】
2. **宿主的系统调用指令。** seccomp 按地址区分：我们的程序和 libc 里的 `svc` 放行，别处的被截住。程序可以跳到那条指令上，直接用 Linux 的系统调用【静态】。于是能打开 App 的所有文件，也能读写别的进程：同一用户下 `process_vm_readv` 和 `/proc/<pid>/mem` 都能用【实测，adb shell；App 的沙箱里没有试过】。进程之间的套接字（`RpcOp`）也只核对用户，不核对权利。

三条路都要专门针对我们的内核去写。为手机写的普通程序不会碰到，但一个有错误的程序可能写到共享内存里去。

### 改成只读要花多少

【实测，虚拟机，`mprotect` 打开再关上一次，另有 0 到 4 个线程在读】

| 打开的范围 | 微秒 |
|---|---|
| 4 KB | 1.4 到 2.4 |
| 1 MB | 3.7 到 9.2 |
| 32 MB，都用着 | 77 到 154 |
| 问另一个进程并等到回答（套接字，64 字节） | 21 |

一次首次启动到 POCKETNT.APPS（83 秒，整个虚拟机约 73 秒处理器时间）里【实测，加了计数的内核】：系统调用 650 万次，`ke` 锁 460 万次，堆锁 107 万次，注册表锁 7 万次，合成锁 7 万次，用户锁 5 千次。每次系统调用都要写共享内存（`ThreadRecord::doing`，别的进程靠它知道这个线程能不能结束）。

| 做法 | 得到什么 | 代价【按上面的数推算】 |
|---|---|---|
| A. 内核用另一个地址的可写映射，user32 只看到一份只读的，用差值换算，像 32 位程序那样 | 写错地方的程序弄不坏会话；知道固定地址的简单程序也不行。可写的映射仍在进程里，只是要去找，**不是墙** | 每次调用不增加时间；每个进程多一个映射。要改：会话的地址每次随机，窗口、菜单、句柄表的指针对 user32 全部带差值，`text_buf` 一类由 user32 直接跟随的指针逐个核对 |
| B. 平时只读，拿到锁时用 `mprotect` 打开 | 同 A；打开的时候，同一进程的别的线程也能写 | 只开 1 MB 以内：每次拿 `ke` 锁多 3.7 到 9.2 微秒，首次启动多 17 到 42 秒处理器时间。全部打开：每次上百微秒，不可行。线程记录要先搬走 |
| C. 保护级别、身份、描述符、名字放到会话宿主里，每次去问 | 这几样改不了；另外两条路不堵上，仍然没有意义 | 每次 21 微秒；`ke` 锁保护的都这样做是 95 秒，只有打开对象和查身份时才问会少得多，次数没有量过 |
| D. C，再加上堵住另外两条路 | 接近真的墙 | 程序的进程只留一个套接字，文件、内存、注册表全由别的进程代做：等于另一种结构的内核，与 PocketNT 的做法相反 |

小的一步也试过：进程说自己不可转储（`PR_SET_DUMPABLE` 为 0）以后，同一用户就不能再读写它的内存【实测】。但 `NtReadVirtualMemory` 和 lsass 的 `ksecvm` 用的正是同一条路，要改成由目标进程自己复制，每次多 21 微秒；对共享内存和第 1 条路没有作用。

**建议**：0.7 不为安全改动它。值得做的是 A，理由是稳定，不是安全；在有程序真的写坏过共享内存以前，不着急。文件权限的强制执行不受影响：它要的是 Windows 自己的程序得到与手机上相同的回答，不是挡住恶意代码。

## 26. 声音（nt/sound.cpp、driver/speaker、crates/w10m-sound）

微软的整套音频原样运行：程序 → AudioSes → Audiosrv → audiodg（混音、换算采样率、音量）→ 我们的端点插件 `pntspeaker.dll` → 共享内存 → 手机。录音走相反的方向（见下面的“录音”）。

- **设备**：宿主启动时，如果盘上有 `System32\pntspeaker.dll` 和 `POCKETNT.APPS`，就报告 `ROOT\PNTSPEAKER\0000`，接口类 `9f2f7b66-…`（DEVINTERFACE_AUDIOENDPOINTPLUGIN）。Windows 由此建立端点 “Digital Output (Phone)”，48000 Hz、16 位、立体声。首次启动（还没有 APPS）没有声音设备，进程峰值因此不变。
- **端点晚到时，别的进程怎样知道**：MMDevAPI 用 `EtwSendNotification`（类型 6）把“状态变为 ACTIVE”告诉其他进程；Audiosrv 里的 AudioSrvPolicyManager 只在 `OnDeviceStateChanged` 里收下新端点，它的 `OnDeviceAdded` 是空的【反汇编】。这条路以前从来没有通过：内核把包里 0x18 处的“登记号”留成发送方的 0，ntdll 的 `EtwDeliverDataBlock` 找不到这个登记，就不声不响地丢掉；现在写 -1（同一 GUID 的所有登记）。后果【观察】：端点第一次建立的那次启动里，Audiosrv 比端点早 85 毫秒以上时，每个程序都得到 88890008（格式不支持），9 次里有 4 次；改正之后，早 93、112、120 毫秒的都能播放。测试 `trace` 里有“程序对程序说话”的几行。
- **服务**：映像把三个音频服务设为按需启动；有设备时内核把 Start 改回微软的 2，并把 Audiosrv 的 Type 从 0x10 改为 0x20，让它和同组的服务共用宿主。只改值为 3 和 0x10 的，别人写的别的值不动。PhoneAudioSvc 有自己的账户 `.\WPAUDIO`，所以单独一个进程；它占大约 7 MB（PSS 2.1 MB，另有 5 MB 在交换区），8 个线程【观察，App】。
- **audiodg** 只在有声音时存在，最后一个声音之后 30 秒自己结束【观察】。`EnableProtectedAudioDG` 没有设置：要求受保护音频路径的程序得到 Windows 自己的拒绝。
- **进程**【实测】：平时多一个 `svchost -k WPAudio`；播放时再多一个 audiodg，最后一个声音之后 47 秒去看，它已经不在，数目和播放之前一样。测试脚本数出平时 27、播放时 28（比 App 多启动器、zygote、cmd.exe、测试程序四个）。Audiosrv 和 AudioEndpointBuilder 在本来就有的宿主里，pntsound 没有了。
- **首次启动**【实测，同一个内核，新的盘，虚拟机上没有别的会话，交替四次】：从启动到 `POCKETNT.APPS`，有 pntspeaker.dll 时 192、181 秒，没有时 189、199 秒；同时最多的进程四次都是 28 个（App 的算法），没有重新启动。因为首次启动时不报告声音设备，这正是应有的结果。此前有一次 252 秒：做的事一样多，每一段都同样地慢，没有停住的地方，所以【推断】是当时的负载，但那次没有记录负载。
- **共享内存**（kSoundFd，driver/common/sound.hpp）：16384 帧的环。大小用 F_SEAL_SHRINK/GROW 封住，否则读的一方会收到 SIGBUS。插件写，手机读；没有人读时插件按时钟自己取走，程序照常播放。时间用 CLOCK_BOOTTIME，也就是 Windows 的性能计数器。
- **给 App 的一行**：`a 1` 表示 Windows 开始播放，`a 0` 表示停止。每个连接的第一行带着共享内存的描述符，总在 `f` 之后。`a +` 表示用户按了“增大音量”，而 Windows 自己已经是最大：App 把 Android 的媒体音量加一级。Windows 的音量在 Android 的音量之内，没有这一行，用户就不能在 Windows 里得到手机的最大音量。
- **不需要 Android 进程**：播放的是 App 进程里的一个线程；pntsound 没有了。

已知的 WAV 经过整套软件，和原来的逐个采样比较【观察，虚拟机，`POCKETNT_SOUND`】：

| 项目 | 结果 |
|---|---|
| 60 秒噪声，2880000 帧 | 丢 0 帧，重复 0 帧；3 秒的四次也是 0 |
| 采样的偏差 | 最大 2，均方根 0.5：16 位的舍入和 Windows 的抖动噪声 |
| 开头 | 前 10 毫秒由 Windows 渐强 |
| 44100 Hz 单声道，997 Hz，由 Windows 换算 | 997.0000 Hz，没有相位跳变，其余成分比音调低 60.5 dB |
| 从 Start() 到取走第一帧 | 10 至 33 毫秒 |
| 播放器时钟与实际取走的差 | 0 至 10 毫秒（一个周期） |
| 音量 | 100 % 时 -22.50 dB；33 % 再低 16.8 dB；静音时全是 0 |
| 处理器（一个核的百分比） | audiodg 1.4 %，Audiosrv 和 PhoneAudioSvc 低于 0.1 % |

- **音量**：-22.5 dB 是 Windows 手机的起始音量，“Media + Apps” 30 级中的第 15 级，每级 1.5 dB【观察】。在 App 里用音量键：第一次按只显示微软自己的音量条（没有声音时是 “Ringer + Notifications”），以后每按一次 1.5 dB，15 次之后是 0 dB；强制停止 App 再启动，仍然是 0 dB；静音时采样全是 0，再按一次恢复。所以不改 Windows 的起始值。【推断】起始值来自 AudioSrvPolicyManager.dll：映像的注册表里 `…\Audio\VolumeSettings` 是空的，端点音量是 0 dB。改变之后，Audiosrv 每一级都写 `VolumeSettings\Speaker\MediaPlusVolume`，是满幅的 32 位分数，0 dB 是 0xFFFFFFFF【实测，App 的注册表日志】；内核看到这个值，在共享内存里记下“是不是最大”，宿主靠它决定要不要发 `a +`。
- **结束声音服务所在的宿主**（SIGKILL）【观察】：先结束 Audiosrv 的（LocalService 组），再结束 AudioEndpointBuilder 的（WPTCBNoNetwork 组），会话都继续；各约 80 秒之后再播放，3 秒的声音完整。其间大约一分钟没有声音：微软给这两个服务的设置是第一次 60 秒后、第二次 120 秒后重新启动，24 小时内第三次就不再启动【注册表】；第三次之后的情形没有测试过。
- **会话结束**【观察，虚拟机，手机一侧由测试程序播放】：SIGTERM 之后 11 毫秒，SIGKILL 之后 1 毫秒，播放线程关闭了流；两次都没有留下任何进程。Android 更换输出设备时，流重新打开，四次都成功。
- **32 位程序**【观察】：不需要在 SysArm32 里放任何我们的文件。播放 3 秒和 60 秒，丢 0 帧，重复 0 帧。录音和 64 位程序一样。
- 设备通知的登记：最忙的进程 7 个（上限 64），整个会话 20 个（上限 512）。
- **经过 Android**【观察，虚拟机，App 播放，在 Android 混音器之后用 REMOTE_SUBMIX 录音】：60 秒，2880000 帧，丢 0 帧，重复 0 帧（开头 10 毫秒是 Windows 的渐强，不比较）；和按录音电平缩小后的原采样相比，最大差 0.52，也就是只有舍入。同一台虚拟机上有别的会话满载时，12 秒里丢过 2880 和 6048 帧。
- **App 里的事件**【观察，虚拟机】：
  - 别的 App 要求“降低音量”：声音继续，降到 25 %（混音器之后测得 19.1 对 76.4），结束后恢复；短暂失去焦点：流关闭，之后自己回来；永久失去：停着，直到按音量键或开始新的声音；通话中没有声音，之后恢复。
  - 按主页键：继续播放，丢 0 帧。Android 的媒体音量是 0：App 不作提示（0.7.10-beta2 及以前每次启动提示一次），音量键先交给 Android。
  - 播放时结束 Windows 的宿主（SIGKILL 和 SIGTERM）：0.3 秒内流关闭，App 继续，显示“重试”，重试之后又有声音，没有残留的进程；三次启动和结束之后，App 的描述符数目不变（172）。
  - 关闭播放时 Android 的回调可能还来一次（Oboe 的源码里有说明），所以关闭之后内存的地址上换成一块空的内存，播放器的结构留着，每次启动 Windows 多用不到 1 KB 和 70 KB 地址空间。
  - 拔出耳机（ACTION_AUDIO_BECOMING_NOISY）：虚拟机里发不出这个广播，**没有测试过**。
- 测试 `sound`：整个会话里，64 位和 32 位程序（`play`、`play32`）各播放 3 秒由程序自己生成的声音，`tests/sound.py` 逐帧比较 `POCKETNT_SOUND` 写下的内容；`speaker` 说有什么设备。盘上没有 pntspeaker.dll 时跳过。测试强行结束会话，会留下没做完的安装请求，所以遇到第 5 节的 pacmanserver（`WPTCBCritical`，C0000409）时再启动，最多两次，日志留在 `sound.first.log`、`sound.second.log`；其它任何原因都算失败。

### 录音（nt/microphone.cpp、driver/microphone、crates/w10m-sound，0.7.10 起）

Android 的 AAudio 输入 → 共享内存 → audiodg 里我们的端点插件 `pntmic.dll` → Audiosrv → 程序。

- **端点**在 Windows 启动之前写进注册表（registry.cpp 的 `recording_endpoint`）：48000 Hz，立体声。按我们报告的设备，服务自己只会建立扬声器的端点。还必须有 `MMDevices\DataVersion`：没有它，
  服务第一次启动时会删掉所有录音端点，再写上这个值。格式在 `{f19f064d…},0` 里是 16 位，其他地方是浮点；不这样就得到 `88890008` 或 `887c001e`。【实测】
- **时钟**：引擎每 10 毫秒来一次，有一次拿不到数据就当作录音出错。Android 的声音是一批一批来的，所以 `pntmic.dll` 先攒 40 毫秒，再每次给一包 480 帧，没有数据时给静音。
- **麦克风只在有程序录音时打开**，并且 Windows 的画面在前台、Android 的权限已经给了。内核用 `R <1|0>` 这一行告诉 App；每个连接的第一行带着共享内存。第一次录音时 Android 会询问，App 每次启动只问一次。
  没有同意时程序录到的是静音，视频仍然能存下来。
- **Media Foundation 的缓冲**从 10 毫秒改为 1 秒，见 09-camera.md 第 14 节。
- **测试** `record.exe` 和 `record32.exe`（在 `sound` 里）：设了 `POCKETNT_MICROPHONE=steps` 时，内核产生带编号的帧，每批 1024 帧，每隔一批晚 5 毫秒；没有一帧丢失、重复或变成静音。【实测】
- **没有测试**：没有 `microphone` 能力的应用，或者用户在 Windows 设置里说了不之后，Audiosrv 会不会拒绝。

## 27. 振动（nt/haptics.cpp）

程序 → `\\?\ROOT#PNTVIB#0000#{825e8fd3-6467-4a5b-abfb-bb010734ff4d}` → 会话内存里的一个字 → 给 App 的一行 → Android 的马达。接口类和请求都是微软的，没有公开文档，凡是会振动的程序用的都一样【反汇编】：ShellChrome（导航栏）、eventsnd（响铃、通知）、Windows.Phone.Devices 和 Windows.Devices.Haptics（应用）、AudioSes、MobileUI、PlatformInterop、UIXAvatar。

- **请求**：代码 0x228000，48 字节，十二个 32 位的数，所以 32 位程序没有另一种形式：48、1、1、0、2、强度（百分比）、五个 0，最后 1 是“开”，0 是“关”。**里面没有时间。** 这八个程序都自己计时，到时候发 0【反汇编】：`VibrationDevice.Vibrate(1000 ms)` 的“开”和“关”相隔 1.000 秒，64 位和 32 位程序都是这样【实测】。所以最后一个数不能当作毫秒，“关”也不能略去，否则不管程序要多久，马达都只转我们自己定的时间。
- **一个马达，许多程序**：最后启动它的才能停下它。碰导航栏 35 毫秒之后外壳发来的“关”，不会结束某个应用在这期间开始的振动。启动它的句柄关闭时、进程死去时，马达也停下。别的请求，或者这些位置上别的数，都拒绝并记进日志。
- **给 App 的行**：`V <强度>`，结束时 `V 0`。状态是一个不用锁来改的字，宿主看到有新的就告诉 App。所以程序从不等待 App；开始和结束离得再近，两行也都会到；连续 20000 个请求用 0.1 秒，App 只听到几百个【实测】。每次发一条消息（`tell_display`）时，这些请求用了 29 秒，因为放消息的地方只有一个，谁都要等它空出来【实测】。
- **App**（`Motor.kt`）让马达至少转 30 毫秒，更短的几乎感觉不到；最多 10 秒，Windows 的接口自己的上限是 5 秒【反汇编】。对 Android 来说它和声音一样算媒体。马达转着时 Windows 结束了，它就停下【实测】。手机没有马达时会告诉内核（`POCKETNT_MOTOR=0`），那时就没有这个设备。
- **导航栏**：ShellChrome 启动时读 `HKLM\SYSTEM\TOUCH\BUTTONS`：`Vibrate`、`Intensity`（百分比）、`Duration`（毫秒）。真手机上这些值来自厂商；映像里这个键是空的，没有 `Vibrate` 就什么也不振动。缺哪个值，内核就写上哪个：1、80、35。已有的不动，因为“设置 → 个性化”会写 `Vibrate`【反汇编】。碰十次，App 都在开始之后 35 至 38 毫秒收到结束【实测，App】。
- **不需要写的**：`HapticFeedbackSupported` 没有时就当作“支持”。`RingerVibrateState` 在映像里是 3：0 是既不响铃也不振动，1 只振动，2 只响铃，3 两样都有【反汇编】。它属于用户。它管不住 `VibrationDevice`：值为 0 或 2 时，程序照样振动，和 3 一样【实测】。App 自己的开关“允许 Windows 振动”能关掉全部振动。
- 测试 `haptics`：设备怎样回答 64 位和 32 位程序，给外壳的那几个值，以及显示端听到什么：几种长度的振动、两个程序同时振动、句柄关闭、进程被结束。虚拟机没有马达：手感只能在手机上试。
