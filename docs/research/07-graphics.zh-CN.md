# 07 图形：从 dwm.exe 到帧缓冲

[English](07-graphics.md) · **简体中文**

状态（2026-12-26）：M3、M4 通过。正常开机时，未修改的外壳（dwm.exe、MobileUI）和第一个应用 oobe.exe 显示在屏幕上：
首次开机的 “Welcome” 页，触摸 “Next” 后进入第二页（第 12 节）。
在调试盘上（跳过了 oobe，第 13 节），Start、设置、存储和文件资源管理器也能从触摸启动并显示自己的画面。
画面都由 dwmcore、dxgi、d3d11 和 d3d10warp.dll 在我们的内核上画出。没有修改任何微软文件，也没有内存补丁。

标注：**【观察】** 来自运行日志、反汇编或公开符号；**【推断】** 由观察推出，没有单独验证。

## 1. 结果与证据

| 项 | 结果 |
|---|---|
| 测试 | `kernel/tests/run.sh dwm`，连续运行 62 秒，通过 |
| 进程 | 第 8 秒和第 63 秒是同一进程（启动时间相同），23–25 个线程，约 96–121 MB（两次运行） |
| 空闲耗电 | 这 55 秒内共用 3–5 个时钟滴答的 CPU |
| 画面 | 1440x2560，每行一种颜色；顶部 (0,255,0)，底部 (170,170,170)，与请求一致（线性 0.4 = sRGB 170） |
| 回归 | 当时 29 项，画面的各项都通过 |

**与计划不同的一点**：计划写的是“不带外壳的 mDWM.dll”。mDWM.dll 能启动合成器，但从不创建显示目标，
因此永远不会画出任何东西【观察】。所以测试用的是我们自己的 `dwmhost.dll`（`kernel/tests/gfx/dwmhost.c`）：
导出与 mDWM 相同，另外创建一个桌面目标和一个渐变背景。它只在调试选项 `POCKETNT_APISET` 指定时加载，默认关闭，
系统文件没有改动。M6 换成真正的 MobileUI 后不再需要它。

**没有验证的**：
- 只在测试 VM 的 shell 用户下运行过，没有在 App 里运行；VM 关闭了 SELinux，驱动代码在共享内存中的可执行映射在真机上是否允许仍未知。
- 帧率和 WARP 的开销见第 10.2 节，图形进程死亡的处理见第 10.4 节。

## 2. 桌面画面怎样到达显示器（原未决问题 2）

【观察】一帧的顺序：

1. `NtDCompositionBeginFrame` → `GetConnectionBatch` → `GetFrameLegacyTokens` → `GetFrameSurfaceUpdates`
2. 首帧：`D3DKMTCreateDevice`，创建 BGRA8（格式 87）1440x2560 的主表面，`SetVidPnSourceOwner1`，`SetDisplayMode`
3. WARP 用自己的线程绘制，`D3DKMTRender` 只提交同步命令
4. `D3DKMTPresent`：窗口为 0，标志 `0x401004`（Flip、PresentCountValid、PresentRegionsValid），令牌模型 0
5. `ConfirmFrame` → `SetSyncRefreshCountWaitTarget` → 等垂直消隐事件 → `DiscardFrame`
6. `D3DKMTGetDeviceState` 类型 4，读取呈现统计

结论：dwmcore 不经过合成表面，也不用呈现令牌，而是**直接翻转显示源的主表面**。

我们的实现（`win32k/scanout.cpp`）：翻转时把新的部分复制到共享帧缓冲并通知会话宿主；宿主从此不再自己合成窗口，
只转发“这一部分变了”。到 App 的协议没有变化。因为复制在 Present 返回前完成，缓冲区立即可以重用。

### 2.1 显示目标为什么一开始是空的

【观察】dwmcore 把没有显示目标的情况当作“被遮挡”（`0x087A0001`），整帧丢弃。目标还要满足两个条件：

- 目标上要设置**显示器列表**（目标方法 +0x28；显示器对象来自设备方法 +0x1A8 和 +0x1B0）。只设置标志不够。
- `NtUserDisplayConfigGetDeviceInfo` 类型 -2/-11 的 0x7EC 处标志必须有位 1 和位 2（主显示器）；否则返回 `0x8898009D`。

## 3. WARP 与它的内核一半（15254）

【观察】d3d10warp.dll 的对端是 BasicRender.sys，微软公开了它的符号，协议可以完整读出。它与 PocketNT 支持的 26100 版不同。

Escape（类型 0），第一个 u32 是编号：

| 编号 | 大小 | 作用 | 我们的回答 |
|---|---|---|---|
| 0 | 0x38 | 设备开始：设备指针、4 KB 状态页 | +0x1C = 1，+0x20 = 0 |
| 1 | 0x10 | 询问放在哪个节点 | 节点 0，引擎 1 |
| 3 | 8 | 协议版本 | 2 |
| 4–7 | | 虚拟寻址模式 | 不支持；适配器私有数据 +8 位 0 为 0 时 WARP 不使用 |

命令 `SYNC {0x18, 开始事件, 完成事件}`，回答为原处的 `SYAK`：

- **开始事件**：轮到这些命令时由内核置位，WARP 的线程等它（`AcquireSharedSurfaceAccess`）。
- **完成事件**：WARP 画完时置位，内核在此之前不继续该上下文（`WaitForUMD`，每次呈现前都用）。

实现：每个上下文一个有序队列，一个宿主线程等所有完成事件，相当于 BasicRender 的工作线程。
“置位后立即复位”也算完成（按 `releases()` 计数）。

围栏：类型 3 的值直接写在结构里，类型 5（受监视）才是指向数组的指针。

## 4. 显示时钟

刷新按性能计数器计算，每秒 60 次，除非 `POCKETNT_REFRESH_RATE` 给出 30 到 240 之间的另一个数（别的值不起作用），第 n 次在
`n * 10^7 / rate`。App 传的是设置“屏幕刷新率”的值；“自动”是手机屏幕在当前分辨率下最快的模式。dwmcore 用
`SetSyncRefreshCountWaitTarget` 说明等哪一次刷新，时钟线程只在那一刻醒来，所以空闲时没有定时唤醒。一次翻转从下一次刷新起才算“已显示”，
统计按此回答。

这是我们自己的时钟：频率和手机屏幕相同，相位不同；Android 改变屏幕的刷新率时（省电模式），它仍按自己的频率走。

谁来问刷新率，得到的都是这一个：`NtGdiGetDeviceCaps`（`VREFRESH`）、`NtUserEnumDisplaySettings`、`NtUserQueryDisplayConfig`、
`NtUserDisplayConfigGetDeviceInfo` 和 `NtGdiDdDDIGetDisplayModeList`。dwmcore 会转告：另一个进程的
`IDCompositionDevice::GetFrameStatistics` 回答 60 和 120【观察】。`NtGdiDdDDIGetScanLine` 读同一个时钟；垂直消隐是一次刷新的开头，
所以被消隐唤醒的程序看到扫描线正在那里。测试是 `refresh`。

翻转时，整行的部分尽量一次复制：整个屏幕在 dwm.exe 里要 0.4 至 0.7 ms，逐行复制 0.75 至 1.0 ms【观察，m4client 的“full”，虚拟机，1440x2560】。

时钟更快要多少处理器时间：第 13.11 节。

## 5. 驱动代码（win32kbase.sys）

- 只调用其中的 DirectComposition 部分。初始化：`DCompositionSessionInitialize(1)`，令牌管理器（0x167328），SFM 令牌事件（0x5A648）。
- 地址只对时间戳 `0xE71B774D` 的文件有效，加载时检查；不符则没有 DirectComposition。
- dxgkrnl 函数表 0x167C40–0x168400 填满“调用即停止并报出名字”的占位；已实现 0x167DB8（呈现历史，回答 0 条）和 0x167EB8（呈现队列事件）。
- 没有实现的导入同样停止并报名字，不会静默返回。

**对微软代码的内存补丁：无。**

| 模块 | 位置 | 原字节 | 原因 |
|---|---|---|---|
| – | – | – | 目前没有 |

（函数表和令牌管理器是驱动自己的数据，在真机上由 dxgkrnl 和 `InitializeGre` 填写，不算补丁。）

## 6. 产品需要的改动

1. 产品必须保留 `Windows\System32\win32kbase.sys`（core 已保留）。文件缺少或时间戳不同时，内核在日志中写明
   `[dcomp] NO DIRECTCOMPOSITION: …`，说明是哪个文件、哪个时间戳。
2. core 还需要 HWRPanel.dll（已加回），以及至少一个打开的键盘（第 11 节第 5 项，镜像数据）。
3. 在 App 中检查共享内存（memfd）的可执行映射。
4. 服务的触发器：起初镜像去掉了全部 `TriggerInfo`，oobe 因此停在黑屏（第 12.4 节）。现在保留 RPC 接口的触发器（`01-image.md` 第 7 节）。

## 7. 对其他部分有影响的发现

- 【观察】ALPC：端口可等待（属性位 0x40000）且不是 LPC 模式，或绑定了完成端口时，空队列上的接收立即返回
  `STATUS_UNSUCCESSFUL`，与超时无关（ntoskrnl 0x4210A4–0x421220）。CoreMessaging 依赖这一点，否则 dwm 的渲染线程挂起。
- 【观察】等待必须记住对象的置位次数：先置位再复位的事件也要放行已在等待的线程。
- 【观察】`0x8898008D` 在日志里大量出现，但它是 dwmcore 一个结果变量的初始值，正常帧也有，本身不是错误。

## 8. 未完成

| 项 | 状态 |
|---|---|
| 合成表面的呈现 | 已实现，见第 12 节 |
| 跨进程共享的 D3D 资源 | 已实现纹理和围栏，经 NT 句柄或全局句柄（第 13.8 节）。键控互斥体，以及纹理、互斥体、围栏共用一个 NT 句柄，见第 13.14 节 |
| 输入槽查找窗口 | 驱动自己的句柄表是空的（第 12.3 节），种类 3 的输入槽因此不带窗口。触摸由 `win32k/` 分发，目前没有看到影响 |
| dxgk Escape 类型 1034（40 字节） | dwm 调用，未知，拒绝 |
| dxgk Escape 类型 1032（头戴显示器） | 已实现：0 个 |
| `NtGdiDdDDIGetDisplayModeList` | 已实现：面板唯一的模式（屏幕大小，A8R8G8B8，第 4 节的刷新率，逐行）；结构按公开文档，未与 15254 的 dxgkrnl 核对 |
| `NtGdiDdDDIQueryProcessOfferInfo`、`TrimProcessCommitment` | 已实现，回答 0 字节（`OfferAllocations` 没有实现，所以没有提供出去的内存）。结构从调用方 PsmServiceExtHost.dll 的反汇编读出 |
| `NtGdiDdDDIGetYieldPercentage` | 已实现：有效设备回答 0 %（结构布局 `{hDevice, 百分比@4}` 凭记忆，未核对，也没有测试调用过） |
| `NtMapCMFModule` | 未实现，目前无影响 |
| `NtHWCursorUpdatePointer` | 已接受并丢弃（手机没有指针） |
| 其他屏幕尺寸 | UIX 只有 1440x2560 的资源（见第 11 节）；App 总是给内核 1440x2560，自己缩放 |
| SELinux、App 内运行 | M4、配额、`torn` 和 oobe 只在测试 VM 的 shell 用户下验证过 |

## 9. 测试和调试选项

回归（`kernel/tests/run.sh`）中的图形测试：`dwm`（M3）、`m4`、`quota`、`torn`（图形进程死亡，第 10.4 节），后三个在
`kernel/tests/gfx/test.sh`；还有 `gpu`（第 13.19 节）。本文的测量（反复启动应用、量帧率和 CPU、随机杀死会话、逐点比较画面）用一次性的脚本做，没有放进仓库。

调试选项（只影响测试）：`POCKETNT_FLIPSTATS=1` 每 2 秒记录帧数和 CPU；`POCKETNT_POOLSTATS=1` 每 2 秒记录各进程的池用量；
`POCKETNT_DIE_IN=服务名:N` 让第 N 次调用该服务的进程用 SIGKILL 杀死自己（驱动在这次调用中分配内存时在驱动里、持有驱动的锁，
否则在驱动返回时）。

## 10. M4 与之后

### 10.1 M4：第二个进程的视觉对象

【观察】`m4` 测试（`kernel/tests/gfx/test.sh`）两次通过。dwm.exe（带测试用的 `m4host.dll`）启动 `C:\t\m4client.exe`；客户端用 dcomp.dll
创建设备、一个 400x300 的蓝色视觉对象和它的共享句柄，通过管道把句柄交给 dwm；dwm 复制句柄，打开为视觉对象，放到根下面。
六秒后客户端把它从 (200,300) 移到 (800,1800)。两张截图里蓝色像素恰好是这个矩形，其余是 dwm 自己的画面，结束时两个进程都在。

【观察】15254 的 `D3DKMT_PRESENT` 在 +0x5A0 有脏区域的指针（这时 +0x40 的子矩形覆盖整个画面）。`scanout.cpp` 只把这些矩形
复制到帧缓冲并通知宿主。

### 10.2 WARP 的开销（1440x2560）

【观察】测试 VM 有 6 个核，宿主是 Apple M4；m4client 每帧改变一些内容：

| 情况 | 帧率 | dwm 每帧 CPU | 其他 |
|---|---|---|---|
| 小的变化（一个矩形） | 60 | 0.6–1.5 ms | |
| 全屏变化 | 60（翻转之间最长 18–22 ms） | 16–24 ms，即一个核的 98–143 % | 复制到帧缓冲 0.7–1.05 ms |

【推断】启动和调试够用。全屏变化时一帧的 CPU 已接近 16.7 ms 的帧间隔，而手机的核比 M4 慢，所以手机上流畅的全屏动画需要 GPU
（Vulkan 驱动）。

### 10.3 每进程配额

实现（`dcomp/memory.cpp`、`dcomp/state.hpp`）：

- 池的每个块头记录 `{magic, tag, size, account, prev, next}`，按进程记账（`Account`，含按标签的统计）。
- 一个进程的池用量超过 64 MB 时 `pool_alloc` 返回空（窗口管理器除外）。
- 超过 32 MB 时，`CommitChannel` 和 `ProcessChannelBatchBuffer` 要等待：上一次提交没有用新的内存，或窗口管理器在那之后开始了
  新的一帧，就放行；否则等到新的一帧。只有没有窗口管理器时才返回 `STATUS_QUOTA_EXCEEDED`。

【观察】两个失败的早期版本：

1. 等 1 秒后返回 `STATUS_QUOTA_EXCEEDED`：dcomp.dll 把它当作致命错误，应用以 0xC0000602 结束。所以只要有窗口管理器就只等待。
2. 超限后每次提交都等：永远停住，因为驱动从不把批处理的内存（标签 `DCba`，0x90 字节）还给池，而是留着重用。所以只阻止增长。

【观察】测试 `quota`：dwm.exe 被 SIGSTOP 12 秒，客户端不等待地提交，用量到 32 MB 后等待了 7.3 秒；dwm 继续后，提交恢复全速
（约每 2 秒 65,000 次），没有失败，两个进程都在。

### 10.4 图形进程死亡（DESIGN 3.7a）

早先的做法（只重启图形会话、重新加载驱动）已经去掉。现在与真机一致：会话以“需要重新开机”结束（协议的 `x` 行，退出码 4），
App 重新启动 Windows，内核不重建 dwm。结束之前日志里有一行 `WINDOWS HAS TO START AGAIN: 原因`。三种情况：

| 情况 | 判断 |
|---|---|
| 进程在驱动里被杀死 | 它有线程登记在驱动中，并且持锁，或不是在单纯等待。驱动在会话内存里的状态可能只改了一半，无法知道是哪一部分 |
| 进程在驱动里出错而自己结束 | 持有驱动的锁时同上。没有锁时只有这个进程结束 |
| dwm.exe 以任何方式结束 | 除非整个会话正在结束（0x40010004） |

【观察】为什么 dwm 结束就够了：在正常运行的开机中只杀死 dwm.exe，之后 40 秒内没有任何程序重新启动它，sihost 等
照常运行；LaunchApplicationSvc 的进程只是得知子进程退出。没有 dwm 就没有画面。
【观察】测试 `torn`：客户端在 `CommitChannel` 中死、dwm 在 `ProcessChannelBatchBuffer` 中持锁死、dwm 在调用之外被杀，
三种都以退出码 4 和一行原因结束，没有进程留下，下一次启动画面正确。
【观察】修正过两个错误：原因行曾随机写成别的线程的系统调用；进程在驱动里出错时，退出代码又在同一线程上请驱动清理，
等待自己持有的锁，永远不结束。

## 11. 真正的 MobileUI（通往 M6）

【观察】正常开机时 LaunchAppSvc 用镜像的 API 集启动 dwm.exe，加载 MobileUI.dll，按顺序停在：

| # | 现象 | 原因 | 处理 |
|---|---|---|---|
| 1 | dwm 以 0x88980003 退出 | 我们的 `NtUserRegisterSessionPort` 只允许 System 账户。win32kbase 0x71320/0x71668：只有缺少 API 集 `ext-ms-win-mobilecore-boot-l1-1-0` 时才检查 Window Manager 组（S-1-5-90-0）；手机上任何调用者都可以，第一个得到这个角色 | 已改（`win32k/dwm.cpp`） |
| 2 | UIX 0xE0554958 "Resource not found: res://HwrPanel!WritingPanel.uix" | core 中没有 HWRPanel.dll | 已加回 core |
| 3 | MobileShellComponents 快速失败，mobiledisplaymanager.cpp:302 | 没有显示器 | 已实现（QueryDisplayConfig、DPI 信息、显示器，`win32k/panel.cpp`） |
| 4 | 终端管理器 | 未实现 | 已实现（`nt/ttm.cpp`） |
| 5 | fingerkb.dll+0x3062d4 写地址 0 | 没有打开的键盘，见下 | 镜像数据（见下） |
| 6 | 快速失败 0xE0464645，HRESULT 0x80070002 | 推送通知平台起不来，见下 | 已实现注册表事务 |
| 7 | 快速失败 0xE0464645，HRESULT 0x80070005 | 创建 Immersive Shell Broker 被拒绝，见下 | 新盘上没有再出现 |

【观察】屏幕为 1080x2400 时，UIX 即使有 HWRPanel.dll 也抛 0xE0554958；1440x2560 时继续。镜像只有 1440x2560 的资源。
【观察，2026-12-30】启用原生分辨率开关（当时默认关闭，0.8.1 起默认打开）并在 `kernel/src/fs.cpp`（`resolve_nt_path`）中加入回退，将缺失的 `<Name><W>x<H>.dll` 和
`<W>x<H>/` 目录映射到 `1440x2560`（不修改磁盘上的系统文件）后，Galaxy S25 Edge（`SM-S937B`，Android 17）可以 `1440x3120` 原生分辨率正常进入开始屏幕（“关于”页显示 `1440x3120`）。

**5（FingerKB）**【观察】：`sub_305f60` 遍历“已打开的语言”列表 `{个数, id[]}`（id 低 16 位是语言，位 20–23 是序号），
读 `HKLM\Software\Microsoft\Input\Locales\loc_%04x\InputMethods\%d` 的 Image、StackId、StackIndex、Label；结果为空时故意写地址 0
（行号 299）。列表来自 `System\RemoteInputLocaleManager`（InputLocaleManager.dll）。镜像注册表里 162 个键盘的 `Enabled`
全部为 0；`MCSF\Settings\TextInput/PreEnabledKeyboard` 指向的 `HKLM\Software\Microsoft\Input\BootRequest` 是空的。
开机时先执行 `reg add HKLM\Software\Microsoft\Input\Locales\loc_0409\InputMethods\1 /v Enabled /t REG_DWORD /d 1`
后，这个停止不再出现，dwm 走到第 6 项。`HKLM\Software\Microsoft\Input\BootRequest`
中 `"en-US.1" = 1` 会让 InputLocaleManager 自己打开键盘，镜像里已有这个改动。
【推断】真机上由厂商定制包或第一次开机（OOBE）打开至少一个键盘；产品镜像要做同样的事（这是数据，不是代码补丁）。

**0xE0464645 是什么**【观察】：外壳的许多模块（uixmobile、ShellChrome、FingerKB、MobileUI、CoreMessaging 等 19 个）有同一个函数：
参数是一个 HRESULT，内存不足一类走另一条路，其他的 `RaiseException(0xE0464645, 1, 1, {hr})`。它发生在 uixn 通过 `SpInvokeMethod`
或 `SpGetPropertyValue` 调用的方法里，被 uixrender 的 `__except(FailFastExceptionFilter)` 变成快速失败。NtRaiseHardError 看到的
0xF0464645 是同一个码加上 0x10000000（HARDERROR_OVERRIDE_ERRORMODE）。找原因的办法：在 `kernelbase.dll+112ee0`
（RaiseException 内）设断点，`POCKETNT_BREAKDUMP=3,16` 显示 HRESULT 和调用者；在 `kernelbase.dll+112d9c`（OutputDebugStringW 内）
设断点，`POCKETNT_BREAKDUMP=0,400` 显示 wil 的失败文字。

**6（0x80070002）**【观察】：ShellChrome `sub_1ce840` 调用 `CoCreateInstance(CLSID_NotificationController
{31143611-AC65-4568-AE76-8A9DAD50EA88}, CLSCTX_ALL, INotificationController)`。服务端 NotificationController.dll 在
`svchost -k UnistackSvcGroup` 中，它依赖的推送平台 wpncore.dll 启动失败：`mirroringaccount.cpp(128)` 抛出 80070002。
wpncore `sub_18008e908` 先 `NtCreateRegistryTransaction`，再在事务中 `NtCreateKeyTransacted`
`HKCU\Software\Microsoft\Windows\CurrentVersion\PushNotifications\CurrentMirroringAccount`：新建（处置 1）时关闭并
`NtRollbackRegistryTransaction`，键随之消失；已存在（处置 2）时读值 `CurrentMirroingAccountId`（原文如此），没有就抛出。
我们的内核忽略事务，日志（`POCKETNT.JOURNAL`）留下了这个键，所以只有日志干净的第一次开机能过，之后每次都失败。
从日志中删掉这个键后，这一项不再出现（`dwm` 走到第 7 项）。内核随后实现了注册表事务（提交前不进日志，回滚或关闭最后一个句柄时撤销；
测试 `transaction`）。旧内核用过的盘仍留着这个键，要删一次或换盘。

**目前**【观察】：实现注册表事务、换成新的镜像（含 HWRPanel.dll 和 BootRequest）之后，正常开机时 dwm.exe 整个开机期间都在，
真正的 MobileUI 画出开机画面（黑底、Windows 标志、“Not For Resale”）。外壳随后启动了
第一个应用 `\PROGRAMS\OOBE\oobe.exe`。oobe.exe 每秒多次发 dxgk Escape 类型 1032（76 字节）：这是 dxgi 的 `SAdapterDesc`
在描述适配器时发的（hAdapter 为 0），布局 `{适配器 LUID, 个数@8, id@0xC[16]}` 来自 dxgi 的代码；【推断】按记忆中 d3dkmthk 的
编号它是 WIN32K_HMD_ENUM（头戴显示器），1034 是 WIN32K_LPMDISPLAY_CONTROL。现在 1032 回答 0 个。oobe 渲染线程的栈说明真正的循环是
UIXRender `Device::OnRender → InitializeDx → GetFirstMatchingMode → CDXGIOutput::GetDisplayModeList`，因为
`NtGdiDdDDIGetDisplayModeList` 被拒绝，dxgi 抛出 C++ 异常，下一帧重来（新 D3D11 设备、描述适配器，于是有 1032）。
【观察】静态分析：GetFirstMatchingMode 用 `DXGI_ENUM_MODES_SCALING` 先找 B8G8R8A8_UNORM（87），没有就找 R8G8B8A8_UNORM（28）。
现在内核回答面板唯一的模式。

oobe 之后的停止和处理见第 12 节。

**7（0x80070005）**【观察】（在旧盘上；新盘上没有重现，记录在此备查）：ShellChrome 的剪贴板辅助（`clipboardlegacyhelper.cpp(12)`，`sub_1f0038`）调用
`CoCreateInstance(Immersive Shell Broker {228826AF-02E1-4226-A9E0-99A855E455A6}, CLSCTX_LOCAL_SERVER, IImmersiveShellBroker)`，
得到 E_ACCESSDENIED。服务端 ImmersiveShellServiceProvider.dll 在 sihost.exe 中，已经在回答别的调用。紧挨着之前 DcomLaunch
记录了一次被拒绝的访问检查（要 0x20006，允许 0x20019）。AppID `{2FD08A73-…}` 是 RunAs Interactive User，带 Launch/Access 权限。
【推断】COM 激活的权限检查（调用者 dwm 的令牌与 AppID 的安全描述符）在我们这里不通过；还没有确认是哪一方的检查。

## 12. 应用的画面：从交换链到屏幕

### 12.1 结果

| 项 | 结果 |
|---|---|
| 画面 | “Welcome” 和语言列表，开始后不到 22 秒。全新的盘三次开机都一样 |
| 触摸 | 触摸 “Next”（1065,2271），进入 “Let's get going”（两次试，两次成功） |
| 没有做的 | 走完 oobe：许可条款只能由用户自己接受，所以没有从这里走下去 |
| 已知问题 | 第二页的 “home country or region” 框起初是空的，过一会儿才填上。许可页的正文已经显示（第 13.8 节） |

【观察】开机标志的横条：早先一张截图里的标志比完整的多两处空行
（1134–1241、1350–1403）：dwm 正在结束，WARP 的线程停在画到一半的地方，等待 500 毫秒后未画完的画面被复制到了屏幕。
现在呈现会等到画完（`wait_until_finished`）。同一次开机连续三张图（约 1 秒一张）以及另一次开机的标志都是完整的。

### 12.2 一帧怎样走（15254，来自 dxgkrnl.sys 与 win32kbase.sys 的反汇编）【观察】

1. 应用的 dxgi 建 3 个可共享的纹理（分配标志低两位都为 1）和一个共享围栏，`ShareObjects` 得到 NT 句柄，再用
   `NtBindCompositionSurface` 绑定。参数：+0x10 属性（0x78 字节），+0x88 绑定 {+8 信号量句柄，+0x10 共享围栏句柄，+0x18 种类，
   +0x1C 个数，+0x20 起每个缓冲 0x18 字节，首项是共享纹理句柄}。
2. `IDCompositionDevice::CreateTargetForHwnd` 调用 `NtUserCreateDCompositionHwndTarget`。手机上只有应用自己的导航窗口可以，
   结果是该窗口系统视觉对象的句柄（win32kmin 0x12560）。没有它时 oobe 每一帧都重建一切，不断循环。
3. 应用呈现（`D3DKMT_PRESENT`，令牌在 +0x168）：等待信号量 → win32kbase 的回调（RVA 0xB0B8）找到表面、在 dwm 中打开它的句柄并
   写入令牌 → 令牌排在上下文已有的 GPU 工作之后 → 设置队列事件。
4. dwm 的令牌线程用 `GetPresentHistory` 取走令牌，在自己的上下文上等待应用的围栏（表项 0x168318），画完后发信号、释放信号量。
   这个等待的参数 +0x10 是联合：监视型围栏是指向值的指针，其他围栏直接是值。这里是后者。

dxgkrnl 填给 win32kbase 的表（基址 0x167C20）中与此有关的项：0x167DB8 GetPresentHistory，0x167EB8 队列事件，0x1680C8 立即发信号，
**0x1680D0 共享纹理的对象类型，0x1680D8 共享围栏的对象类型**，0x168310、0x168318 由 GPU 发信号和等待。
（以前写的“0x1680D8 是共享资源类型”是错的。）

令牌：{模型，大小，绑定 id@8，内容@0x10}。模型 2（交换链）：围栏值@0x10，逻辑表面@0x18，标志@0x3C，表面句柄@0x40，LUID@0x48，
脏矩形个数@0x334、矩形@0x338。

### 12.3 我们这边（`dcomp/`、`win32k/dxgk_share.cpp`）

- 共享纹理和围栏的内存在会话内存中，句柄指向会话对象，所以 dwm 不用复制就能读。
- 开会话时补上 win32kmin.sys 会做、而我们漏掉的事：`CInputManager::CreateSessionGlobal`（win32kmin 0x11A80）。没有它，输入槽中
  没有用到的项为空，dwm 在 win32kbase+0x1CAC0 出错。
- 驱动自己的窗口句柄表是一张只有一个空项的表。以前没有表，dwm 在 +0xC2C58 出错。找不到窗口对驱动不是错误。
- `dcomp/answers.inc`（由 `kernel/tools/phone_answers.py` 从两个系统文件生成）：win32kbase 有 531 个导入函数在手机的
  win32kmin.sys 里只有“返回一个常数”，现在给出同样的常数。其余没有写的函数仍然停止并说明名字。

### 12.4 触发器：黑屏的原因

【观察】加了上面这些之后，屏幕只有状态栏和导航栏。oobe 的主线程停在 oobeeng.dll → `AntiTheftIsDeviceCapable` → RPC 端点查询。
AntiTheftSvc 是按需启动的服务，靠 RPC 接口触发器（D837700E-…）启动，而镜像工具当时的规则去掉了所有触发器，理由是“设备、网络或策略”。
从各包 manifest 统计：有触发器的 75 个服务中，40 个有 RPC 接口触发器，37 个有自定义系统状态（WNF）触发器，都不属于这个理由。
【观察】加回这一个触发器，并用带 `nt/trace.cpp`（事件跟踪会话，触发器靠它送达）的内核，AntiTheftSvc 在 oobe 启动后
随即启动，oobe 继续。
WNF 触发器在我们的内核上是否有效、缺了它们有什么影响，没有试过。

## 13. Start 与应用（调试盘）

**本节除第 13.8 节外全部在调试盘上得到。** 有两种调试盘：把 oobe 标为完成的，和从许可页之后继续 oobe 的（第 13.9 节）。
许可条款只能由用户自己接受，所以测试没有从许可页一路走到 Start。
“图”表示在截图里看到，“日志”表示在内核日志里看到。截图没有放进仓库。

### 13.1 结果

| 项 | 结果 | 依据 |
|---|---|---|
| Start | 应用列表和图标，触摸滚动 | 图 |
| 设置（ARM64） | 第一页；“System” 子页；返回键先回第一页，再回 Start | 图 |
| 存储（ARM64） | StorageSense.exe 打开设置的 Storage 页 | 图 |
| 文件资源管理器（ARM64） | 带菜单的第一页；返回键先关菜单，再离开 | 图 |
| Windows 键 | 从应用回到 Start | 图 |
| 主题 | 亮色和洋红强调色在第二次开机后仍在；选择后立即生效（第 13.4 节） | 图 |
| 预装的商店应用 | 34 个区分架构的包全部是 ARM32 | 包文件 |

### 13.2 “Loading...” 是外壳的画面

【观察】“Loading...”、动点和带应用图标的启动画面由外壳画：设置的进程刚启动就冻结它（SIGSTOP），屏幕上仍然出现同样的画面。
所以它不说明应用画了什么；只有应用自己才有的内容才算。

【观察】应用出现在屏幕上时，外壳（MobileUI、ViewManagerInterop.dll）里的次序：
`OnRequestNavigateToView` → `BeginPresentView` → `SetWindow` → `OnRequestEndPresentView(视图, 1)` → `put_IsClientWindowReady(1)` →
`HandleAppChromeProxyPresented` → `NtModerncoreGetNavigationWindowVisual`。应用没有在进程状态管理器（PSM）登记时 “End” 不来，
画面停在 “Loading...”。登记失败的原因是 ALPC 的 `AlpcConnectedSIDInformation` 查询被拒绝，现已修好。

`NtGdiDdDDIWaitForVerticalBlankEvent` 现在已实现（设置会调用它）；它不是上面那个问题的原因，也没有看到它带来可见的变化。

### 13.3 离开应用时的崩溃

【观察】文件资源管理器在按返回键离开后以 0xc000027b 结束（一次）。调用链是 RMClient.dll 的 `CommitMemoryLevelChangeCallback`，经
twinapi.appcore 到快速失败；之前两行是 `NtQueryInformationProcess` 类 0x45 被拒绝，RMClient 的 `GetAppMemoryInformation` 用它。
【推断】崩溃由这个拒绝引起。现在回答该类和 `NtQuerySystemInformation` 类 0x7B（同一函数接着会问）。
【观察】之后同一进程用返回键离开 6 次都没有结束，日志中没有 0xc000027b。更长的测试见第 13.6 节。
【观察】崩溃之后，同一会话里再启动它时只有新的应用容器令牌，没有新进程，屏幕停在 Start。已经有意重现，见第 13.6 节。

### 13.4 选择主题时画面不变

【观察】内核的 `NtNotifyChangeKey` 原来只返回 “pending”，从不发信号。Windows.UI.ApplicationTheme.dll（设置和文件资源管理器都载入它）用
KEY_NOTIFY 打开 `Control Panel\Theme`（RVA 0x9288），经 `RegNotifyChangeKeyValue` 等待变化。
【观察】实现注册表通知（nt/keywatch）后问题消失：强调色和浅色模式立即在设置、状态栏、导航栏和 Start 生效（调试盘）。

### 13.5 默认磁贴

【观察】默认磁贴、壁纸和半透明磁贴在 oobe 正常结束后出现，再次开机后仍在。调试盘，走了一遍。
【观察】早先的调试盘没有磁贴，是因为跳过了 oobe：Start 在任何应用安装之前就应用了布局。正常顺序是 oobe 自己启动 AppPreInstaller，最后才启动 Start。
内核和镜像在这里都没有错。
【观察】`DefaultLayouts.xml` 在 Phone 和 Messaging 旁边放的是 Skype（第 1 列第 0 行）和 Edge（第 1 列第 1 行）。
Edge 不在镜像里。Skype 已登记（DeploymentState 2），但随后的 MDIL 绑定失败（0x80073cf9），所以没有磁贴：DeploymentExt.dll 用
`GetSystemWow64DirectoryW` 找 MDILBinder.exe，得到 SysWOW64，而程序在 SysArm32。KernelBase（0x12aae0、0x190bdc）只有在系统信息类 0xB5
列出 0x1C4 时才选 SysArm32，我们的内核当时只列出 ARM64（后来的情况见 06-provisioning.md 3.3）。
ETW 提供者：`65cacb72-8567-457a-bc48-e16b67fb3e27`（布局）、`8d43f18f-af82-450a-bfb7-d6f1b53570ba`（磁贴模型）。

### 13.6 可靠性

全部在调试盘上：从点按到出现只有该应用才能画出的画面。每个应用只有第一次是新进程，其余是回到仍在运行的进程。

| 开机 | 启动 | 失败 | 时间 |
|---|---|---|---|
| 第一次，改正 0xc000027b 之后，轮流 | 40 | 0 | 设置：中位 970 ms；文件资源管理器：中位 804 ms |
| 同一次开机，连续 10 次文件资源管理器 | 10 | 0 | 785 至 1040 ms |
| 另一块盘的第二次开机，旧内核 | 第 9 次时会话重启 | 1 | dwm.exe 崩溃，见下 |
| 又一块盘的第二次开机，改正后的内核，轮流 | 20 | 0 | 新进程 1623 ms 和 1437 ms，其余 711 至 1112 ms |

**无锁链表。**【观察】dwm.exe 以 0xc0000005 结束，位置是 ntdll.dll 的 `ExpInterlockedPopEntrySListFault`，由 d3d10warp.dll 的工作线程调用。
`RtlInterlockedPopEntrySList` 会读取一个可能刚被别的线程取走并释放的元素。Windows 认得这一条指令，出错后从
`ExpInterlockedPopEntrySListResume` 重新开始；同一地址超过 0x400 次才算真正的错误（ntoskrnl.exe 15254，0x194314）。我们的内核原来直接报告异常。
改正在 trap.cpp 的 `pop_again`；测试 `poplist` 在旧内核上 3 次都失败，在新内核上 3 次都通过。32 位的 ntdll.dll 没有这些导出名，没有查。

**应用进程被杀死。**【观察】原来对应用进程发 SIGKILL 后（在前台或后台），它在同一会话里不能再启动（6 次点按都没有新进程）。原因：
应用容器的 Global、Local、Session 三个符号链接在第二次启动时已经存在，内核不认得 OBJ_OPENIF。
改正后设置和文件资源管理器 12 次杀死（前台、后台各 6 次）之后的 12 次启动都成功，1.2 至 2.5 秒。在前台被杀死时 Start 自己回来。

### 13.7 写时复制的文件视图

【观察】ESENT.dll 只读映射数据库，再把单个页改为 PAGE_WRITECOPY。内核原来把写入落到文件里，使数据库损坏。改正后随机杀死会话 12 次，
没有坏页。没有测断电。测试：`view`。

### 13.8 许可页与全局共享句柄

【观察】许可页的正文由 mshtml.dll 画出，它的纹理经全局句柄共享。实现之后正文显示、可以滚动、可以选中文字（普通盘）。
正文是 `System32\en-us\oobehtm.dll.mui` 里压缩包中的 tou.htm，没有链接。

规则来自 dxgkrnl.sys 15254 的反汇编【观察】：

- 句柄 = 代 << 30 | 序号 << 6 | 2。查找时不检查会话。
- `QueryResourceInfo` 只写大小，不复制数据；未知句柄是 0xC000000D。
- `OpenResource` 的个数、运行时数据大小和资源数据大小必须相等，否则 0xC000000D；总缓冲区太小是 0xC0000017。各分配的数据紧挨着，不对齐。
- 创建标志 0x10（RestrictSharedAccess，mshtml 使用）附带一张允许名单，起初只有创建者。`ConfigureSharedResource` 修改名单，只有创建它的设备可以。
  两种打开方式都检查名单。

测试 `shared`：第二个进程、拒绝、授权与撤回、逐字节比较，以及进程用 TerminateProcess 或信号结束后的释放。键控互斥体见第 13.14 节。

### 13.9 oobe 在许可页之后（调试盘）

向导的许可页和隐私页只由用户本人回答；没有回答的盘到不了 Start，这是 Windows 自己的规则。镜像和 App 不写任何回答，`w10m-image verify` 拒绝带有回答的镜像。
许可页之后依次是：日期和时间、Wi-Fi、Choose settings、设备归属、Cortana、All done，然后 Start 自己出现。

- 时区的选择在内核实现 `NtSetSystemInformation` 0x66 后生效并保存（列表标出所选时区，下次开机 `time /t` 随之改变）。
- 已知问题：页面上时区一栏的文字始终是空的，时间一栏不随时区改变；日志中没有被拒绝的调用，原因未查。

### 13.10 设置与文件资源管理器（调试盘）【观察】

- 设置的十个一级分类都能打开。“24-hour clock” 开关在重启会话后仍是打开的。
- 点搜索框出现触摸键盘；输入 “color” 有候选词和搜索结果，点结果进入 Colors 页。
- 文件资源管理器：This Device、Documents、其中的文件夹和文件。点 .txt 时外壳激活 Word；它是 32 位的商店应用，没有启动。
- Windows 自己在 Documents 里写了 “Non-Production Errors.txt”：生产自检，说明没有 Secure Boot。保持原样。
- `NtDesktopCaptureBits`（dwm.exe 在启动应用和打开任务切换器时调用）已实现（`dcomp/driver.cpp`），只有窗口管理器可以调用。
  任务切换器的卡片显示应用的真实画面；点卡片切换，点 X 只关闭那一个应用（图和日志）。
- 搜索键打开 Cortana 的页面，没有出现同意页（图）。没有在那里输入文字：文字会发给微软的服务器。

### 13.11 滚动时的帧率（WARP，1440x2560，虚拟机 6 个核）【观察】

每 2 秒一个值；处理器时间以一个核为 100 %。

| 画面 | 每秒帧数 | 全部 | StartHost / 应用 | dwm |
|---|---|---|---|---|
| Start，静止 | 0.7 至 0.9 | 2 % | 0.1 % | 0.9 % |
| Start 的磁贴 | 23 至 43 | 295 % | 270 % | 22 % |
| Start 的应用列表 | 19 至 60 | 301 % | 269 % | 29 % |
| 设置 | 46 至 57 | 46 % | 7 % | 36 % |

【推断】瓶颈是 Start 自己的绘制：它每帧重画整个屏幕（每帧 3.69 百万像素），设置只移动已有的内容。Vulkan 驱动在 Start 上的收益最大。

**显示时钟更快时**（第 4 节）【观察 2026-12-29，同样的虚拟机，WARP；每秒帧数，和整个 Windows 的处理器时间，m4client 两行只算 dwm.exe；
手指上下滚动 8 秒，两到三次】：

| 画面 | 60 Hz | 120 Hz | 240 Hz |
|---|---|---|---|
| 设置 | 60，56 至 57 % | 117 至 118，111 至 118 % | 179 至 185，175 % |
| 设置，在 App 里 | 59 至 60，57 至 65 %，App 自己 9 至 10 % | 118 至 119，87 至 95 %，App 自己 14 至 15 % | 没有测 |
| Start 的应用列表 | 54，433 至 465 % | 60 至 66，452 至 461 % | 没有测 |
| m4client，一个小方块 | 60，5 至 6 % | 119 至 120，6 至 17 % | 230 至 240，12 至 23 % |
| m4client，整个屏幕 | 60，92 至 123 % | 118 至 120，196 至 223 % | 没有测 |

所以画面来得及画完的地方，120 Hz 要 1.5 到 2 倍的处理器时间；Start 用 WARP 绘制的地方几乎没有收益。虚拟机的屏幕只有 60 Hz：
在手机上看起来怎样、耗多少电，还没有见过。

### 13.12 Vulkan 驱动的研究：Start 为什么每帧重画，能快多少

**Start 必须重画整个屏幕，不是我们的内核拒绝了什么。** uixrender.dll（有完整符号）：

- 【观察，反汇编】交换链是 FLIP_DISCARD，带可等待对象（`Device.InitializeDx`，SwapEffect 4，Flags 0x40）；用旧的 `Present`，没有脏矩形
  （`Device.CommitScene`，虚表 0x40）；`Device.PaintScene` 每帧画完整的绘制列表。
- 【观察，断点】每帧 31 至 32 次绘制，最多 40 次。
- 【观察，simpleperf，2000 Hz，5 秒】StartHost 的时间 96.6 % 在 WARP 生成的代码里，内核 1.6 %，其余是 Start 自己和 DLL。

**较小的屏幕不行。**【观察】1080x1920 和 720x1280 时 dwm.exe 以 0xe0554958 结束：“Resource not found:
res://ShellChromeAssets1080x1920!Constants.uix”。微软的包里只有 1440x2560（33 个 `_Res_` 包）。

**测量。** 一个小程序，与 Start 相似的一帧：壁纸、13 个半透明磁贴、18 个图标和文字，共 32 次绘制，1440x2560。【观察】

| | 画完 | 加上把画面取回内存 | 每帧处理器时间（带取回） |
|---|---|---|---|
| WARP（虚拟机 6 核，Apple M4） | 10.8 ms | 10.6 ms（另一次 14.2 ms） | 53 至 64 ms |
| PocketNT 的驱动经虚拟机的 Vulkan（同一 M4 的 GPU） | 0.7 至 0.9 ms | 2.1 至 2.3 ms | 约 3.4 ms（程序 0.7，pntgpu 2.7） |

两种方法的画面相同，抽查的两个点最多差 1 级。手机的 GPU 慢得多，这里只说明处理器省下多少。

**虚拟机的 Vulkan。**【观察】它把主机的 GPU 传进来（“Apple M4”，1.4.323），但没有 `VK_KHR_external_memory_fd` 和空描述符，所以 PocketNT 的
pntgpu 在这里不启动。AHardwareBuffer 可以在两个进程间 mmap，但导入 Vulkan 失败（-2）。
试验用的副本改为共享普通内存、提交前后复制用到的部分，就能运行。旧手机的驱动也可能缺这两项。

手机上没有 kernel32.dll（在 kernelbase.dll 里），所以产品的 pntd3d.dll 不能链接它。

### 13.13 Start 用 GPU 驱动，dwm 留在 WARP（调试盘）

默认关闭；`POCKETNT_GPU=1` 打开，只对 `C:\PROGRAMS\Start\StartHost.exe` 有效（按完整路径判断，别处同名的程序不算）。代码是我们自己的，不改微软的文件：

- `pntd3d.dll`（`driver/umd`）：Windows 程序里的 Direct3D 11 用户态驱动（32 位程序的见第 13.19 节），只导入 kernelbase.dll 和 ntdll.dll；
- `pntgpu`（`driver/gpu`）：Android 进程，执行 Vulkan；每个用 GPU 的程序一个，随最后一个设备结束；
- `win32k/gpu.cpp`：内核的一半，启动 pntgpu，管理共享内存，发现它的死亡。

**与 WARP 共享纹理。**【观察】dwm 上的 WARP 按自己的规则打开共享纹理，不看描述里的行距：宽和高先进到偶数，行距等于偶数宽乘每像素字节数。
描述是 24 个 u32：`{3, 宽, 高, 1, 格式, 行距, 大小, 1, 1, 0, 绑定, 1, 0×10, 0x80, 0}`。每次 Present 后 DXGI 调用 RotateResourceIdentities，
驱动只交换分配和内存，图像不动。

**画面。**【观察，逐点比较】磁贴、滚动后、文件夹、应用列表、字母表、返回后；深色，以及浅色加洋红强调色：与 WARP 最多差 2 级（共 255 级），
差 2 级的每张图最多 3 个点。圆环能动以后，时钟和圆环除外：两次会话里圆环处在不同的时刻。

**滚动时的帧率和处理器时间**【观察，虚拟机 6 核】

| 画面 | WARP | GPU 驱动 |
|---|---|---|
| 磁贴 | 42 至 44 帧，361 % | 44 至 50 帧，62 % |
| 应用列表 | 57 至 60 帧，365 % | 60 帧，91 % |
| 静止 | 1 % | 3 % |

**自动退回 WARP。**【观察】

| 情况 | 结果 |
|---|---|
| GPU 缺少 Direct3D 11.0 必须有的功能，或 pntgpu 一启动就坏 | 本次会话从头用 WARP |
| 滚动时 SIGKILL pntgpu（4 次会话，每次 2 回） | 第一次“设备已移除”，同一个 StartHost 在新的 pntgpu 上继续；第二次改用 WARP |
| 圆环在动时 SIGKILL pntgpu（22 次会话，每次 2 回；改正第 13.15 节的显示模式之后） | 每次都继续显示，没有黑屏（看图） |
| pntgpu 不动（SIGSTOP） | 10 秒后当作丢失，同上 |

**反复启动。**【观察，调试盘；同一份代码，各一个会话，设置和文件资源管理器轮流，由画面判断】

| 驱动 | 启动 | 失败 | 共享纹理：产生 / 释放 |
|---|---|---|---|
| GPU | 40 | 0 | 235 / 231 |
| WARP | 40 | 0 | 235 / 231 |

后来的系列，条件相同【观察】：

| 内核 | 驱动 | 会话 | 启动 | 失败 |
|---|---|---|---|---|
| 0.4 之前的两个候选版 | WARP | 3 | 60 | 0 |
| 0.4 | WARP | 3 | 50 | 0 |
| 合并前最后的树，没有 `POCKETNT_GPU_LACKS` | GPU | 1 | 40 | 0 |
| 同上 | WARP | 1 | 40 | 0 |
| 合并后的 `kernel/`（加了日志行）和镜像里的 pntd3d.dll | GPU | 1 | 40 | 0 |
| 0.5（目录、端口、令牌的描述符也检查） | WARP（`POCKETNT_GPU=0`） | 1 | 40 | 0 |
| 同上 | GPU（`POCKETNT_GPU=1`） | 1 | 40 | 0 |

0.5 的两次会话里，日志里没有崩溃、异常或 “START AGAIN”。

剩下的共享纹理在 4 到 11 个之间变化，取决于计数的时刻，不随启动次数增长。

**pntd3d.dll 和内核必须一起换。** 镜像从 2026-12-26 起带有 pntd3d.dll（`profiles/full.toml` 的 `[[ours]]`，按校验和核对）。合并之前的内核（0.4 和更早）
只要看到这个文件，就让每个程序都用 GPU，不管开关；`dwm` 测试因此颜色错误【观察】。合并后的内核没有 `POCKETNT_GPU` 时不加载它。
驱动由 `kernel/driver/umd/build.sh 目录/pntd3d.dll` 构建，相同的源代码得到相同的文件。

更早的一次 GPU 会话里，设置有一次跳到地址 0 后退出（窗口过程，MinUser 快速失败）。那份代码还漏纹理；之后没有再出现，原因不明。

**没有测试：**导出 GPU 自己的内存（`VK_KHR_external_memory_fd`）。虚拟机没有它，只运行过复制的方式。

**功能级别。** 已决定：只有 StartHost.exe 例外，它可以在缺少流输出、几何着色器或裁剪距离的 GPU 上用 GPU 驱动；其他功能缺一项也不行，其他程序缺任何一项都用 WARP。
驱动此时对 StartHost 声称 11.0，所以创建这些东西必须失败：驱动在创建时检查着色器的指令（`needs_of`，`driver/umd/main.cpp`），缺少就报告“设备已移除”，内核记录一行，
本次会话从此用 WARP。流输出的查询也算在内。

虚拟机的 GPU 正好缺这三项【观察】，所以这条路能在这里测试：

| 测试 | 结果【观察】 |
|---|---|
| 一个测试程序真的创建几何着色器、裁剪距离、流输出、流输出查询 | 四种都得到 0x887A0005，下一个设备是 WARP，同样的调用成功 |
| 同一程序，没有 `POCKETNT_GPU_LACKS=ok` | 从头是 WARP |
| 同一程序改名 `C:\t\StartHost.exe`，`POCKETNT_GPU=1` | 从头是 WARP |
| StartHost，强制第 1、5、9、14 个着色器失败（`POCKETNT_GPU_FAIL=N`），后两次在使用当中 | 同一个 StartHost 改用 WARP 继续，磁贴完整（看图） |

**日志里的一行**说明谁画 Start，每次改变都再写：`[start] drawn by GPU Apple M4`，或 `[start] drawn by WARP, because ...`（开关没有打开、没有 pntgpu、
没有 pntd3d.dll、GPU 缺少什么、丢失了几次、需要缺少的功能）。

**归还纹理。** `pfnDeallocateCb` 带资源句柄时，数量必须是 0，列表必须是空指针；给了列表指针，Direct3D 返回 E_INVALIDARG，内核什么也收不到。
【观察】因此每次离开 Start 再回来就留下 3 个纹理（42 MB），46 个之后会话的共享内存用完，整个会话结束。现已改正。

共享内存快满时（剩 64 MB），内核拒绝新的共享纹理，不再结束会话。设备销毁时，它剩下的纹理一起释放：丢失设备后 Direct3D 自己不释放。

**进程和内存**【观察，设置和文件资源管理器都打开】：两种驱动都是 30 个内核进程（其中 2 个属于测试脚本），GPU 驱动另加 1 个 pntgpu。
StartHost 78 MB（WARP 61 MB），pntgpu 25 MB；全部进程合计 781 MB（WARP 693 MB）。改正漏纹理之前 StartHost 是 135 MB。安装和 oobe 期间没有 pntgpu【推断：只有 StartHost.exe 能启动它，看过的日志里它在 oobe 结束前后才启动】。

**Start 用到的功能**【观察，磁贴、列表、文件夹、圆环】：只有顶点和像素着色器。pntgpu 对其他每种功能（几何、曲面细分、计算、流输出、裁剪距离、
无序访问）在第一次使用时写一行日志，没有出现。

变量（只为测试）：`POCKETNT_GPU_LACKS=ok` 让任何程序在缺功能的 GPU 上也得到驱动，`POCKETNT_GPU_FAIL=N` 让第 N 个着色器失败，`POCKETNT_GPU_MEMORY=copy` 强制复制，`POCKETNT_GPU_NULL=0` 测试没有空描述符的路径，`POCKETNT_TEXTURESTATS=1` 记录每个共享纹理的产生和释放。

### 13.14 Cortana 磁贴的圆环：键控互斥体

【观察】Persona.dll 在自己的线程和设备上画圆环（画面是 PersonaAssets.dll 里的 GIF），经 304x354 的共享纹理交给 Start。它需要三件以前没有的东西（`win32k/dxgk_mutex.cpp`，
`dxgk_share.cpp`）：

1. `NtGdiDdDDICreateKeyedMutex2`，标志 1（NtSecuritySharing）：没有全局句柄；结构已与 d3d11.dll 0xEFB88 核对。
2. `NtGdiDdDDIShareObjects` 一次共享三个对象：纹理、互斥体、围栏。
3. `NtGdiDdDDIOpenResourceFromNtHandle` 把三者一起还给打开者（互斥体 0x54，围栏 0x64）。

等待者每 100 毫秒看一次持有者的进程是否还在；不在了就返回 WAIT_ABANDONED，不会永远等下去。
GPU 驱动另外需要 `OpenResource`：同一进程的两个设备共用一个 pntgpu，所以打开的纹理就是同一个图像。别的进程的纹理见第 13.19 节。

【观察】圆环出现。它在 Start 出现时动一次，以后每次从应用回到 Start 又动一次；从应用列表回来不动。

**代价。** GIF 每 30 毫秒换一帧，每一帧都让 uixrender 重画整个 Start，WARP 每次约 50 到 60 毫秒处理器时间。
【观察，调试盘，虚拟机 6 核，宽磁贴；按 Windows 键从设置回到 Start 之后的 88 秒，各测一次】

| 处理器时间（核秒） | WARP | GPU 驱动 |
|---|---|---|
| StartHost | 93.5 | 1.9 |
| dwm | 9.2 | 7.9 |
| pntgpu | 没有 | 5.3 |
| 合计 | 103 | 15 |

两种驱动下圆环都动约 32 秒，之后 Start 用 0。WARP 期间平均约 3 个核。Start 刚出现时那一次以前量到约 22 秒；为什么不同，没有查。

**磁贴大小**【观察，WARP，每种大小都是新的会话，大小由画面确认，回到 Start 后 28 秒内 StartHost 的核秒】

| Cortana 磁贴 | 核秒 |
|---|---|
| 宽 | 71、75、81、75 |
| 中 | 84（只测一次） |
| 小 | 3、4（圆环显示，但不动） |

这是找到的唯一属于 Windows 自己的办法：用户长按磁贴，把它改成小的。镜像里的默认大小没有改。
注意：在同一次会话里改过大小之后，任何大小的圆环都不再动，所以改完必须重新启动会话再测；开始时因此得到过错误的 0。

**没有找到别的 Windows 设置。**【推断，来自静态分析】Start 的模块不查询“播放动画”（SPI 0x1042），也不查询省电模式；dwmcore 没有降低帧率的设置；
uixrender 里的 `FrameRate` 只是跟踪事件。磁贴的编辑模式只有“取消固定”和“改变大小”【观察】。

**更慢的显示时钟**【观察，实验，代码已去掉】：动画按时间前进，跳过来不及的帧，所以时长不变。这是我们的时钟，不是 Windows 的设置，没有采用。

| 时钟 | Start 出现后 32 秒的核秒 |
|---|---|
| 60 Hz | 68 |
| 30 Hz | 63 |
| 20 Hz | 41 |

### 13.15 Start 永远停在 “Loading...” 或黑屏：显示模式少了 4 字节

【观察】dxgi.dll 按每个显示模式 44 字节计算（0x55AD8），我们的 `NtGdiDdDDIGetDisplayModeList` 只填了 40 字节。最后 4 字节留着内存里原来的内容；
其中一位表示立体显示，被置位时 DXGI 丢掉这个模式，uixrender.dll（`Device.GetFirstMatchingMode`）得不到模式，于是无休止地重试。

- 【观察，试了一次】故意写入 0x10：WARP 上 Start 停在 “Loading...”，两个进程满负荷。
- 【观察】没有故意写入时，在丢失设备的测试中两次出现黑屏；其中一次的跟踪显示同样的无休止查询。
- 【推断】正常启动时也可能偶然发生；没有见过。

现在 44 字节全部填写。测试 `keyed` 用填满 0xFF 的缓冲区检查。

### 13.16 0.6 与 0.5 的内核对比；没有任务的后台宿主为什么会结束（2026-12-26 晚）

两个内核都不改动，同一台虚拟机，同一块盘，交替运行。

**到完整的 Start**【观察】：每种设置各 10 次启动，40 次全部成功。时间从内核启动算起，到整幅画面与参考图相同为止。

| `POCKETNT_GPU` | 0.5 | 0.6 |
|---|---|---|
| 0 | 7.6 秒（7.1 至 8.2） | 7.6 秒（7.0 至 8.4） |
| 1 | 7.6 秒（7.0 至 8.0） | 7.3 秒（7.0 至 8.0） |

除时钟和 Cortana 的圆环外，`POCKETNT_GPU=0` 的 20 张图完全相同；`=1` 的 20 张与它们最多差一级颜色。按日志里的开始和结束计算，同时最多 24 至 25 个进程，两个内核一样。

**各处五轮**【观察，毫秒，最小/中间/最大】，`POCKETNT_GPU=0`，从手指离开到只有这个画面才有的部分出现：

| | 0.5 | 0.6 |
|---|---|---|
| 应用列表 | 854/907/1054 | 862/903/1075 |
| 设置 | 1034/1051/1367 | 1027/1103/1459 |
| 触摸键盘 | 463/472/521 | 416/468/489 |
| 文件资源管理器 | 822/871/1100 | 821/825/1285 |
| 任务切换器 | 291/348/371 | 301/362/416 |
| 搜索键 | 966/972/996 | 967/1011/1208 |
| 回到 Start | 584/978/1027 | 571/976/1020 |

ContactSupport（32 位）第一次出现白页和按钮：9.1 秒对 5.4 秒，`=1` 时 9.9 秒对 4.6 秒。这时标题文字可能还没有画出来，所以不是“页面画完”的时间。
点 Documents 里的 .txt，两个内核都打不开它，有时显示 “Could not launch the file”：能打开文件的都是商店应用。

**没有任务的后台宿主**【反汇编 bisrv.dll、psmsrv.dll 15254；观察】——第一眼像是 0.6 的错误，其实是 Windows 自己的规则：

- 后台宿主（例如 Cortana 的 backgroundTaskHost.exe）没有任务后再留 60 秒（`EmptyHostTimeoutForNonMixedModeHost`，默认 60000 毫秒；混合宿主 300000；我们的注册表都没有设置）。
- BrokerInfrastructure（bisrv.dll，在 DcomLaunch 宿主里）的定时器每隔较短时限的一半，即 30 秒，看一次。
- 到时由 psmsrv.dll 的 `PsmpTerminateJobObject` 结束它的作业，状态是 1；下次需要时重新启动。这不是崩溃。
  两个内核按同样的时刻按搜索键（宿主启动后 70、140、209 秒），宿主都在 209.98 和 209.97 秒结束。

sihost.exe 里 RPCRT4.dll+0x5598c 的访问违例（读 0x2d00000035）两个内核都有，但不是每个会话都有；程序自己处理了它，继续运行。原因没有查。

### 13.17 知道文件权限的盘：0.6，`POCKETNT_FILES=log`（调试盘，2026-12-26 晚）

盘由 0.6 的内核自己建立，所以带有“权限已知”的标记；oobe 只是被标为完成，没有人接受许可或隐私设置。
10 个会话的日志里，每个会话都有 “the rights of 6546 files of the image are known”，没有 “IS NOT COMPLETE”。

**启动**【观察】：没有失败的启动。预装应用装完之后的 5 次为 6.8 至 8.0 秒。没有磁贴，Start 停在应用列表，所以这个数不能与 13.16 的直接比较。
可以比较的是同一块盘的两个副本，一个总是 `log`，一个总是 `off`，轮流各 8 次：

| | 平均 | 中间 | 范围 |
|---|---|---|---|
| `log` | 9.88 秒 | 10.18 秒 | 9.17 至 10.43 秒 |
| `off` | 9.75 秒 | 10.09 秒 | 8.99 至 10.35 秒 |

差 0.13 秒，小于各次之间的差别：看不出变慢，更小的差别这个测量分辨不了。两边都比平时慢约 2 至 3 秒，是因为轮流用两块盘时文件不在缓存里：
同一块盘接连启动 4 次是 10.2、6.8、6.8、7.9 秒。

- **一次 `off` 就会去掉标记**【观察；rights.cpp】，以后用 `log` 也只写 “THE RIGHTS OF FILES ARE NOT KNOWN”。第一次比较因此作废：`off` 和 `log` 用了同一块盘。

**各处**【图，日志】：`POCKETNT_GPU=0` 五轮、`=1` 一轮，每一处每次都出现。没有程序在屏幕上显示错误。点 .txt 时 Windows 问是否到商店找应用（没有按任何按钮）。

**拒绝的名单**：23 种（程序、账户、路径、要求的权限）。现在只写日志，都放行了。按程序：

| 程序 | 路径 | 要求 |
|---|---|---|
| svchost `netsvcs`，LOCAL SERVICE | `C:\Data\SharedData`、`…\ServiceProfiles` | 列目录属性（100080） |
| svchost `LocalService`，LOCAL SERVICE | `System32\IPHLPAPI.DLL` | 只许询问的句柄 |
| RuntimeBroker | `C:\DPP`、`C:\EFIESP`、`C:\MMOS`；`C:\Data\PROGRAMS`、`…\WINDOWSAPPS`；`ProgramData\Microsoft\Windows`（建子目录）、`…\Caches`（写）；`profext.dll` | 100080；100001；4；2；只许询问 |
| DataMigrationManager（容器内） | `C:\Data\ProgramData` | 80 |
| mdilbinder（容器内，只在安装应用时） | `C:\Data\ProgramData` 至 `…\AppRepository\PACKAGES`，共 5 级 | 80 |
| FileExplorer、SearchUI、backgroundTaskHost（容器内） | `ProgramData\Microsoft\Windows\Caches` | READ_CONTROL（20000） |
| backgroundTaskHost（Cortana，容器内） | 自己的 `LocalState\DeviceSearchCache` 和其中的文件 | 含 ACCESS_SYSTEM_SECURITY（1000000） |

【推断】最后一行在真的 Windows 上也会被拒绝，除非账户有 SeSecurityPrivilege；要在 `on` 时单独看。没有覆盖：oobe 自己的页面（这块盘跳过了它们）。

**15.8 分钟的一个会话**【观察】，20 轮，不停地切换画面，`POCKETNT_GPU=0`：

| 启动后 | 处理器时间 | 平均用几个核 | 内存（PSS） | 打开的文件 | 线程 | 进程 |
|---|---|---|---|---|---|---|
| 10 秒，还没有打开应用 | 13 秒 | | 588 MB | 2154 | | 26 |
| 8.5 分钟 | 824 秒 | 1.6 | 1073 MB | 3390 | 752 | 32 |
| 15.7 分钟 | 1532 秒 | 1.6 | 1068 MB | 3369 | 754 | 32 |

后半段 15 次测量：内存 1025 至 1104 MB，文件 3336 至 3447，没有增长的趋势。打开的文件是 Linux 的描述符，不是 NT 句柄。
8.5 分钟之前只有一次测量：第一个测量脚本出错停了。处理器时间主要是 StartHost 和 dwm：动的时候 Start 用 WARP 重画整个屏幕（13.11）。
wininit 在第 648 秒从 7 MB 跳到 32 MB 然后不变：内核那时重写了注册表索引（一次）。没有崩溃，没有 START AGAIN；切换的时间前十轮和后十轮一样。

### 13.18 一个选项：让 pntgpu 不占 Android 的子进程数【只读过源码，没有试过】（2026-12-27）

现状【代码】：每个用 GPU 的 Windows 程序各有一个 pntgpu，不是全部共用一个。Start 一个，每个这样的应用再加一个；它是内核的子进程，算进 Android 的 32 个。

Android 怎么数【源码：`PhantomProcessList.java`，android16-release】：

- 逐个看应用进程的 cgroup，里面的 pid 如果 ActivityManager 自己不认识，就算“幽灵进程”。它自己启动的进程（清单里 `android:process` 的服务）不算。
- 超过上限时先按父进程的 oom adj 排序，相同的新的在前，然后从**末尾**开始结束。我们的进程都是同一个父进程，所以最早的先被结束：会话的宿主和最初的服务。这就是为什么超过以后整个 Windows 都没了，而不是少一个应用。

可以这样做：

1. 应用里声明几个服务，各有自己的进程（`android:process=":gpu0"`、`":gpu1"`……），每个用 GPU 的程序用一个。
2. 内核发一行给应用，带三个描述符（套接字、共享内存、日志）；应用绑定服务，把描述符交过去。
3. 服务装载 pntgpu 的代码作为库。那份代码几乎不用改：它现在用全局变量，出错就 `_exit`，一个程序一个进程时这仍然是对的。

代价：每个这样的进程带着 Android 的运行环境，比 pntgpu 的 25 MB 大，大多少没有量过。

不选的做法：

- 放进应用的主进程：手机 GPU 驱动的一个错误就会结束应用和整个 Windows。
- 所有程序共用一个 pntgpu：全局状态要改成每个程序一份，一次驱动崩溃会让所有程序同时丢失设备。
- `isolatedProcess`：【推断】这样的进程不许打开 GPU 设备。

决定（12 月 27 日）：现在不做。应用 0.6.1 起先引导用户解除 Android 的限制，GPU 默认关闭，内存代价没有量过。

### 13.19 驱动给更多程序用：32 位程序、进程间的纹理、A8、保存的管线（2026-12-29）

Start 的行为没有变：`POCKETNT_GPU=1` 仍然只给 StartHost.exe，dwm 留在 WARP。`POCKETNT_GPU` 也可以写程序名（`a.exe,b.exe`），或写 `apps` 表示每个程序。
App 不会设置这两种，它们只用于测试；每个这样的程序多一个 pntgpu，算进 Android 的 32 个（第 13.18 节）。

**32 位程序。** `Windows\SysArm32\pntd3d.dll` 是同一份源码，用 `kernel/driver/umd/build.sh 目录/pntd3d.dll arm` 构建。环和内存区为它映射在 4 GB 以下；
32 KB 及以上的复制交给内核（`Escape::Copy`），因为程序自己的 memcpy 要经过翻译。内核检查两段内存都属于这个程序。

**进程间的纹理。** 每个进程画到自己在 GPU 上的图像，大家都能看到的是内核的内存，按 WARP 的布局（第 13.13 节）。像素后面有一个 `SharedTail`
（`driver/common/protocol.hpp`）：每次改变都加一的计数，以及 WARP 此刻是否正在画这个纹理。所以进程只在内存变新以后才把它取进自己的图像。

- 有别的进程拥有这个纹理，或能用全局句柄打开它时，图像在 flush 时写到内存；交换链的缓冲只在 present 时写。只由同一进程的两个设备共享的纹理
  只有一个图像，不复制：Cortana 磁贴的圆环就是这样（第 13.14 节）。如果后来别的进程打开这样的纹理，它从下一次 flush 起看到内容。
- WARP 只在第一批使用共享纹理的命令里，或每次拿到键控互斥体后的第一批里，把它写进 `NtGdiDdDDIRender` 的分配列表；以后画它时不再说明【观察】。
  所以内核按上下文记住写过的纹理，它的每批命令之后都算一次改变。dwm 除外：它只读各程序的画面。
- 用 GPU 驱动的程序拿到键控互斥体之后，要等前一个使用者的命令做完，最多 3 秒；WARP 自己的命令在内核的队列里等。

测试 `gpu`（`tests/gfx/gpu.c`，以及用同一份源码的 `tests/arm32/gpu32.c`）让两个程序共享纹理，用全局句柄和键控互斥体；64 位和 32 位，各用 GPU 和 WARP。
两个目录里都要有 `pntd3d.dll`。

**A8_UNORM。** Vulkan 只有在有 VK_KHR_maintenance5 时才有这种格式。没有时，A8 用 R8 代替，红色就是 alpha：采样、画入、混合、清除、计算着色器写入都是。
虚拟机的 GPU 没有这个扩展，所以测试走的正是这条路【观察：13 项检查，与 WARP 相同，只有一处舍入差 1 级，以前就有】。

**保存的管线。** pntgpu 把 GPU 驱动编译好的结果存在 `$TMPDIR/pntgpu.vkcache`，所有程序共用一个文件，在 2 秒没有工作时写。文件带校验和，GPU 和它的驱动版本
必须相同，否则不用。它只节省时间。

**代价**【观察，虚拟机 6 核】

| 画完之后 flush，画的是 | 以前 | 现在 |
|---|---|---|
| 自己的纹理，1440x2560 | 0.02 毫秒 | 0.02 毫秒 |
| 同一进程第二个设备也有的纹理，304x354（圆环） | 0.02 毫秒 | 0.02 至 0.05 毫秒 |
| 别的进程可能有的纹理，1440x2560 | 0.03 毫秒，但它们什么也看不到 | 2.2 毫秒；同一台机器后来的一次会话里 4.6 至 5.7 毫秒 |
| 交换链的缓冲，连同 present，1440x2560 | 6.4 至 7.2 毫秒 | 6.5 至 7.0 毫秒 |

**新驱动配旧内核**（镜像可能比 App 新）画得与以前相同；只有先在一个进程内部共享的纹理，在另一个进程里是空的【观察】。

用 WARP 时（没有打开显卡开关的人都是这样），flush 加 present 与以前一样快：各 3 轮，都是 0.6 至 0.8 毫秒。

**虚拟机经不起许多 pntgpu 接连启动**【观察】：偶尔拿不到一块内存（`[gpu] no arena of 64 MB` 说明在哪一步），Vulkan 扩展在一个进程里没有、在下一个里又有，
虚拟机自己也结束过几次，都在它的 gfxstream 和 MoltenVK 里。以前的构建也一样。所以这类测试要一个一个地跑，并用旧的构建对照。

**没有测试：**任何手机。也就是 GPU 导出自己的内存（`VK_KHR_external_memory_fd`，这里新的只是挑选内存类型和专用分配）、画图的队列不在第一个队列族的 GPU、
有 VK_KHR_maintenance5 的 GPU。

### 13.20 应用对驱动的要求比 Start 多（0.7.10，2026-12-29）

“用显卡画应用和 DWM”（0.7.9）让每个程序都用上了这个驱动。随后用户的手机（Galaxy S26）上相机打不开（09-camera.md 第 13 节），Word 有些页面黑屏。
下面这些都是在 Pixel 10（PowerVR，内存与 GPU 共享）和虚拟机（Apple M4，内存要复制）上找到的；用 WARP 时都没有。

**整个 Windows 黑一两秒，连导航键也黑。**【在 Pixel 上实测：以前每按一次“相机”的快门都有全黑的画面；现在“相机”26 张、Word 60 张里一张也没有】
dwm 有自己的交换链，两个缓冲。它不是每次都画：有时把**上一个**缓冲再显示一次，或从里面复制没有改变的部分。驱动从来没有交换这两个缓冲的图像，
所以 dwm 以为是上一帧的那个，从来没有画过。现在 `rotate()` 交换 surface，`Surface::newer` 表示这一帧在内核的内存里、不在图像里，要读的时候才取。
dwm 在列表里把刚显示过的缓冲放在**最后**；`Device::shown` 记住那是哪个图像。

**画面在新旧之间闪动，或一直是黑的**：应用自己的交换链也有同样的问题，那些缓冲由 dwm 读取。显示之后的次序以内核的内存为准。测试是 `chain`（`tests/gfx/test.sh`）。

**GPU 的内存是副本时，缺文字和图标**（虚拟机；以及缺少某个扩展的手机）：暂存纹理或着色器要读的缓冲，在使用之前没有送到 GPU。Word 的正文就是这样丢的。
现在 `bind_stage` 里的 `touch()` 对带类型的、结构化的和原始的缓冲都这样做，间接绘制和流输出也一样。

**文字从画面中间被切断**【在 Pixel 上实测：Excel 没有列标，行号只到“14”的一半】。Direct2D 把字形放在一个带类型的缓冲里。Direct3D 11 允许一个缓冲有 2^27 个元素；
Vulkan 的 `maxTexelBufferElements` 在 Pixel 的 GPU 上是 65536，在虚拟机里是 67108864，所以虚拟机从来没有出现过。超出的部分读出来都是 0。
现在视图的元素超过上限时，着色器会再翻译一次，把这个缓冲当作普通的字来读（`Key::large`，`dxbc.cpp` 的 `from_words`），那没有这个上限，程序察觉不到。
`POCKETNT_GPU_TEXELS=65536` 让任何 GPU 在测试时也有这个上限，`gpu` 有一轮就这样跑。

- 没有包括的：每个阶段只管前 16 个槽；各部分大小不等的格式（R10G10B10A2、R11G11B10）不管；着色器**写入**的带类型缓冲也不管。它们和以前一样到上限为止。没有发现哪个应用需要这些。

**Direct3D 11.1。** 驱动原来只有 11.0 的接口。这时运行库对带 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` 的设备一律返回 0x887A0004，不管驱动还会什么。
现在有了 11.1：常量缓冲的一部分、`ClearView`、同一纹理内的复制、指定采样数、`msad4`，以及用两个图像表示的 NV12（相机的画面）。没有视频解码的函数。

**更新 App 之后 Windows 一直黑屏**，其实它在运行：旧安装的页面在新页面出现**之后**才报告没有人在看屏幕。现在只有当前的页面可以这样说（`Session.page`）。【实测：三次覆盖安装正在运行的 App】
在虚拟机里，更新还可能让旧的 Windows 留在新的旁边继续运行，新的就停在徽标上，注册表日志也可能损坏。App 每次启动前会结束这样的进程，但以前只按目录认，而更新会改变目录；
现在也按名字认（`Windows.endStrays`）。只在设置了这些测试用的 `wrap` 属性时见过，Pixel 上没有。【实测】

**虚拟机有一次在 Word 打开时整台退出**，是 Mac 一侧的显卡超时（`kIOGPUCommandBufferCallbackErrorTimeout`），之后的五轮都没有再出现。原因不明；第 13.19 节里旧的构建也有同样的情况。

**仍然如此：**在 Pixel 上用文件资源管理器一次删除约 40 个照片文件，Windows 停住约一分钟，三个进程在忙，时钟继续走。没有和 WARP 或旧版本比较过。
