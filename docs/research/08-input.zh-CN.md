# 08 消息与输入：MinUser、CoreMessaging、MIT/RIM

[English](08-input.md) · **简体中文**

状态（2026-12-26）：M2 的消息部分通过，sihost 就绪；触摸从 App 的协议一直到 oobe 的按钮都已通过（第 6 节“验证”）。

标记：【实测】在 VM 里运行过；【静态】由反汇编、导入表或扫描得出；【推断】没有直接证据。
**范围**：所有运行都在 VM 的 adb shell 下（SELinux 关闭，权限高于 App），没有在 App 沙盒内验证过。

## 1. 结论

- **决定：MIT/RIM 自己写，不运行 win32kbase/win32kmin 的代码。** 这个系统里窗口消息和 CoreMessaging 都在用户态完成，内核的一半没有被使用（第 2 节）；
  剩下要写的是 ISM 读取触摸设备用的十来个 `NtRIM*`，不值得为它带上 408 个内核导入（其中 205 个来自 win32kmin）。
- 同一进程的线程之间：投递、发送、互相发送、线程消息都正确。不同进程之间：MinUser **没有**窗口消息，这是它的设计；进程之间用 CoreMessaging。【实测】
- CoreMessaging 在线程之间、进程之间都能工作，除 ALPC 和等待之外不需要新的内核调用。【实测】
- `WNF_UMGR_SIHOST_READY` 由系统自己发布，sihost 一直运行，`NavigationServer Started` 事件已设置（M5 对 sihost 的要求）。【实测】

## 2. 为什么不需要内核的 CoreMessaging

开关是 `HKLM\Software\Microsoft\Windows NT\CurrentVersion\Windows` 的 `EnableMitInputProcessing`。微软自己的 DebugMenu 称它为
“Enable or Disable converged input stack”：0 关，7 开。【静态】

| 依据 | 内容 |
|---|---|
| 读取者 | MinUser、dwmcore、CoreUIComponents、ISM、InputHost、win32kbase（`gbEnableMit`）；值不存在时用户态各处都按 0 处理 |
| 镜像 | 没有这个值。注册表里没有，875 个组件清单里也没有任何一个会写它（同样的搜索能找到已知存在的值，所以搜索本身有效） |
| MinUser | 只有第 2 位置位时才走内核：`NtMITInitMinuserThread`、`NtMITMinuserWindowCreated/Destroyed`、`NtMITPrepareSend/ReceiveInputMessage`、`NtMITPeekForInput` |
| 运行日志 | 正常启动（还没有外壳）中没有任何 `NtMIT*`、`NtRIM*` 调用；带测试宿主的 dwm（07-graphics.md）只有一次 `NtMITUpdateInputGlobals` 和第 6 节的 RIM 登记，没有 `NtMITCoreMsgK*` |

所以这里运行的是“关”的一种，即旧的输入栈。**不要去打开这个值**：那会使整套内核 MIT 成为必需。

内核那一半的样子也查清了，以备将来需要【静态】：`NtMITCoreMsgKOpenConnectionTo`、`GetConnectionHandle`、`Send` 建在普通 ALPC 之上。
内核向 CoreMessagingRegistrar 请求连接，在自己的 ALPC 端口上接受；两个全局连接，1 为输入投递，2 为输入焦点；每条消息是最多 0xFFA7 字节的单向数据报，
前面有 0x58 字节的头。这部分很小，真要用时自己写也比搬 win32kbase 便宜。

## 3. 窗口消息（MinUser）

- 每个线程的队列是一个 I/O 完成端口：投递用 `NtSetIoCompletionEx`，取用 `NtRemoveIoCompletionEx`；要等的事件用 wait completion packet 接到同一个端口上，
  所以 `MsgWaitForMultipleObjectsEx` 只等一个对象。这些都是已有的调用。【实测】
- 窗口和线程只在**本进程**的表里查找。向别的进程的窗口投递得到 1400，向别的进程的线程投递得到 1444。这不是缺陷，不要在内核里补。【静态】【实测】
- 窗口号默认只在进程内唯一：**两个进程的第一个窗口号码相同**。`SetClassScope(类名, 实例, 2)`（MinUser 导出）之后，号码由 CoreMessagingRegistrar 分配，
  全系统唯一，别的进程能用 `GetWindowThreadProcessId` 查到它的线程和进程，但仍不能向它发消息。【实测】

## 4. CoreMessaging

- 端口：`\BaseNamedObjects\CoreMessagingRegistrar` 和 `\CoreUISystemWindowIDManager` 由 CoreMessagingRegistrar 服务创建；
  每个会话按需再建 `[CoreUI]-PID(n)-TID(n) {guid}`，对方直接连接。【实测】
- 注册服务要求真实的模拟令牌，现有的 `NtAlpcImpersonateClientOfPort` 满足它。【实测】
- 一次启动中的点对点消息（临时加日志计数，之后已去掉）：InputService 所在进程 → sihost，5 条请求 5 条回复；sihost → WPTCBCritical 的 svchost，1 条和 1 条；
  与注册服务的 4 个连接另计。【实测】
- 线程之间：把工作留在对方的会话里（会话接口第 16 项），由对方的消息循环执行。对方在会话自己的循环里等，或者在 `GetMessage` 里等，都会被唤醒。
  1000 件工作全部按顺序完成；往返 1000 次约 80–110 ms。【实测】

### CoreMessaging.dll 自己的一个缺陷

这个版本的 `Windows.System.DispatcherQueue`（接口 603E88E4，第 7 项返回 `IAsyncAction`，与后来公开的 `TryEnqueue` 不同）会随机丢掉工作：
工作对象 +0xA0 是“已取消”标志，构造时没有清零，分配到的堆内存里碰巧不是 0，这件工作就被静默跳过，状态停在 Started。

【实测】4 次各 1000 件，丢 17 件，这 17 件的标志都不是 0；执行了的 2983 件标志都是 0。
这不是内核的问题，微软的文件不改。除 KernelBase 的转发外，系统里只有 Windows.UI.dll 引用创建它的函数；以后若有界面偶尔少做一件事，可以先查这里。

## 5. sihost 与 `WNF_UMGR_SIHOST_READY`

sihost 以 0 退出不说明任何事：`wWinMain` 只把结果写进 ETW，然后总是返回 0。真正的原因是我们内核的两处错误，都已改正：

| 现象 | 原因 | 改正 |
|---|---|---|
| 启动外壳组件得到 80070005 | RPC 在被模拟的用户身份下发消息时，ALPC 安全属性的上下文句柄是 −2，意思是“发送线程此刻的身份”；我们忽略了它，用了连接时的身份（NETWORK SERVICE） | `nt/alpc.cpp`：−2 带上发送线程的有效令牌；不认识的句柄返回 INVALID_HANDLE 并写日志，不再默默换成连接的令牌 |
| UserManager 拒绝 `UMgrQueryUserContext`，sihost 以 80270234 结束 | `NtAccessCheckByType` 的 PrincipalSelfSid 参数被忽略，访问控制表里的 S-1-5-10 永远不匹配 | `nt/token.cpp`：用给出的 SID 代替 S-1-5-10 |

之后的顺序【实测】：sihost 装入外壳组件 → MobileShellExt 调用 `UMgrLaunchShell` → UserManager 发布该状态（sihost 启动后约 0.16 秒）。
发布的值是会话号，这里为 0；MobileUI 的回调不看值，只看是否发布【静态】。

同时改正的两处（不限于 sihost）：

- 线程栈的保护页：调用内核或内核代写用户缓冲时碰到保护页，现在和程序自己碰到时一样扩展栈；用尽时报 C00000FD。
- `NtSetInformationProcess` 类 0x29（为纤程保留栈空间）以前只回答成功，所有纤程栈都落在同一地址。其它不认识的类当时也只回答成功；现在全部拒绝并写日志，见 02-kernel.md 第 3 节第 29 行。

没有 `--boot` 的会话现在要多等约 10 秒才结束，因为 sihost 一直运行；只影响测试时间。

## 6. 触摸

ISM.dll（在 dwm 里）是唯一直接读输入设备的组件，经 MinUser 使用 RIM 函数；之后由它经 CoreMessaging 送到各个窗口，不再经过内核。
我们给它一块普通的 HID 触摸屏，不走自己的捷径。实现在 `win32k/rim.cpp`。

```
App（或 POCKETNT_INPUT 文件）→ 会话宿主 host.cpp → 会话内存里的环（64 个时刻）→ dwm 里的一个内核线程 → 完成 ISM 等待着的 NtRIMReadInput
```

环里保存的是“此刻哪些手指按着”，不是变化。按下、移动、抬起由读的一方与自己上次所知比较得出，所以即使落后超过 64 个时刻，也不会有手指永远按着。

### 登记的类型【静态，触摸一项实测】

| 类型（十六进制） | 1 | 2 | 4 | 8 | 10 | 20 |
|---|---|---|---|---|---|---|
| 设备 | 鼠标 | 键盘 | 笔 | 触摸板 | **触摸屏** | 其它 HID（三次） |
| 缓冲长度 | F0 | 78 | 108 | 3A8 | 6F0 | 28、28、1 |

后三种指针设备的长度都是 0x60 + 触点数 × 0xA8：笔 1、触摸板 5、触摸屏 10。现在只有触摸屏存在；其它类型可以登记，读请求一直等待。

### 顺序【实测】

1. `NtRIMRegisterForInput(类型, 用途*, 个数, 仅观察者用*, 设备事件, 定时器, 定时器, 上下文, 回调, 管理器*)`：有触摸屏时立即设置设备事件。
2. `NtRIMOnPnpNotification`：对新设备调用一次用户回调，编号 2，参数 0x30 字节：管理器、设备句柄、2（到来；3 为离开）、2（HID）、未知、用途 4、用途页 0xD、上下文、回调。
3. 在回调里 ISM 依次调用 `GetDevicePreparsedData`（先问长度）、`GetDeviceProperties`、`GetSourceProcessId`。
4. `NtRIMReadInput(管理器, 缓冲*, 长度, 事件, 设备*, 类型*, IO_STATUS_BLOCK*)`。已有一个读在等待时再读，回答成功，原来的继续等：ISM 在设备到来后会这样做。

HID 描述数据：ISM 只用 `HidP_GetCaps` 取用途和用途页，所以给出的数据只有文件头和这两项，不描述任何字段【静态】。以后若有别的程序要解析报告，需要补全。
`GetDeviceProperties` 给出触摸屏所在的 HMONITOR；ISM 用它的左上角把坐标换成相对于屏幕的。

### 帧的布局（ISM 15254 读取的部分）【静态】

| 帧头偏移 | 内容 | 触点偏移（每个 0xA8） | 内容 |
|---|---|---|---|
| 18 | 触点数 | 8（u16） | 指针号 |
| 28（u64） | ISM 原样传下去，含义不明；填 0 | 10 起 | 即公开的 `POINTER_TOUCH_INFO`：10 类型（2 = 触摸），14 指针号，18 帧号，1C 标志，20 设备 |
| 34 | 没有触点了；只对触摸板读取 | 30、40 | 像素坐标、原始像素坐标；ISM 读后者 |
| 3C、40（u64） | 毫秒、性能计数器 | 38、48 | 百分之一毫米 |
| 58（u64） | 触点数组的地址（紧接帧头） | 9C、A0 | 压力；未知，填 0 |

指针号每次按下都是新的；App 的手指号可以重复使用。

### App 与内核之间的多点协议

一行文本、一个换行，表示同一时刻的**全部**手指，UTF-8/ASCII，字段之间一个空格：

```
T <毫秒> <手指数> [<手指号> <状态> <x> <y>]…\n
```

| 字段 | 含义 |
|---|---|
| 毫秒 | 十进制，`MotionEvent.getEventTime()`；内核目前只检查格式，时间用收到的时刻 |
| 手指数 | 0 到 10；0 表示全部离开 |
| 手指号 | 0 到 2³²−1，`getPointerId()` |
| 状态 | `d` 按下，`m` 按着（移动或没动），`u` 抬起，`c` 被系统取消 |
| x、y | 桌面的像素，整数，与 `m` 行相同；超出屏幕的收到边上 |

- 例：`T 5012 2 0 m 110 200 1 d 700 2000`：0 号移动，同时 1 号按下。
- 之前按着而这一行没有写到的手指算抬起。`d` 遇到同号还按着的手指，先抬起旧的。
- 一帧里有 `c` 时，这一帧抬起的都带取消标志；`ACTION_CANCEL` 把所有手指写成 `c`。
- 格式不对的行整行忽略。
- 旧的 `m <x> <y> <按钮>` 仍然有效：手机上按钮 1 就是一根手指（号码 0），没有按钮的移动忽略。其它行不变。两种不要混用。

### 验证

- 【实测】`touch` 测试按 ISM 的方式登记并读取，核对设备、描述数据、两指、重复按下、取消、旧协议。
- 【实测】正常启动中 dwm 里的 ISM：18 帧进入它的触摸处理函数，18 帧都以 0 返回（用 `POCKETNT_BREAK` 查看）。
- 【实测】命中测试和应用收到触摸：oobe（首次开机向导）的页面在屏幕上，点按它的按钮会翻到下一页，欢迎、区域、日期、Wi-Fi 各页都走过（后两页在许可页之后，是在一块误点了“接受”的测试盘上看到的，那块盘已经删除）。
- 【未查明】外壳自己画在 dwm 里的东西（导航栏的三个键、操作中心里的按钮）不响应点按，而边缘滑动和 Start 能用；ISM 读了帧但没有交给任何人。

### 用脚本点按时的规则

每次点按之前都要确认屏幕上是哪一页，不能按时间盲点：各页的“下一步”与许可页的 **“接受”在同一位置**，页面何时出现也不固定。
许可协议由用户本人决定，脚本不接受。做法：把标题区的像素求和，与允许点按的页面名单比较，许可页不在名单里；对不上就不点。
只用于查看后面各页的盘要标明“仅供调试”，不能进入镜像或 App。

### 没有实现

`NtRIMDeviceIoControl`、`NtRIMSetTestModeStatus`、观察者（`*InputObserver*`、`ObserveNextInput`）、`NtRIMAreSiblingDevices` 和 26 个 `NtMIT*`。
到目前为止的启动中没有人调用它们【实测】；一旦被调用，会按各自的返回类型失败并写日志（02-kernel.md 第 4 节）。两个登记用的定时器从不触发。

`NtMITUpdateInputGlobals`（win32k/mit.cpp）已实现：ISM 用它报告“有人在操作”。它更新最后输入时间（SERVERINFO +0x1500），并最多每 0.5 秒发布一次
`WNF_ISM_LAST_USER_ACTIVITY`（0x418B1D24A3BC0835，没有数据），ShellChrome.dll 和 startmenu.dll 里都有这个状态名。只有窗口管理器可以调用。做法来自 win32kbase【静态】，dwm 启动时调用一次【实测】。

### 屏幕键盘需要一个启用了的键盘

FingerKB.dll 向 InputLocaleManager 要已启用的键盘，得到空列表时故意写空指针结束进程（fingerkb+3062d4，dwm 以 C0000005 结束）。镜像里所有语言的
`Input\Locales\loc_*\InputMethods\*\Enabled` 都是 0：真机上由制造商的定制打开，即 `Microsoft.Input.InputServer.policy.xml` 里的
`TextInput/PreEnabledKeyboard/<语言>.<序号>`，写到 `HKLM\Software\Microsoft\Input\BootRequest`，值名 `en-US.1`，DWORD 1。
【实测】写入后的下一次启动取走这个请求，并把 `loc_0409\InputMethods\1\Enabled` 改为 1。这个值属于镜像，已加入。

### 导航窗口（win32k/navigation.cpp）

外壳组合各应用画面的办法：应用的 CoreUIComponents 用 `NtModerncoreRegisterNavigationWindowHandle` 登记自己的窗口，内核给每个窗口一个系统视觉对象；
应用用 `NtUserCreateDCompositionHwndTarget` 把画面挂上去，dwm 用 `NtModerncoreGetNavigationWindowVisual` 取得它并放进自己的树。【实测】

- 只有自己进程登记的窗口能取得目标，每个窗口一次；进程结束时窗口随之去掉。
- mshtml 以前在 oobe 里另外登记一个窗口，没有人取它的视觉对象，许可页的正文因此是空的。原因是 SuiteMask 缺 PhoneNT 位（02-kernel.md 第 5 节）；现在它走手机的路径，不再登记窗口，正文能显示【实测】。

### 键盘和手机的按键（win32k/rim.cpp、input.cpp）

手机外壳里没有哪个 win32k 窗口拥有焦点，所以键只能像触摸一样，由 dwm 里的 ISM 通过 RIM 自己读。以前内核没有这样的设备，
音量键、返回键和真键盘的键都“发给线程 0 的窗口 0”，没有任何作用【实测】。现在 `NtRIMRegisterForInput` 有三个设备：

| 设备 | 登记的类型 | 数据 |
|---|---|---|
| 触摸屏 | 0x10 | 帧，见上 |
| 键盘 | 2 | `KEYBOARD_INPUT_DATA`，每项 12 字节：单元、扫描码、标志（1 抬起，2 前缀 E0）、附加值；ISM 一次留 10 项的位置 |
| 按键 | 0x20，用途 1 / 页 0x0C（consumer control） | HID 报告 7 字节：编号 0，然后最多三个正按住的用途，各 16 位 |

登记 0x20 时第 3、4 个参数是用途的个数和表，每项 {用途, 页} 各 16 位【静态，测试核对】。

**为什么按键要单独一个设备。**【实测】同样的键从键盘来时，音量键有效（出现音量条），返回键没有任何作用。ISM 把用途换成按键编号，再交给外壳
（`System\RawShellButtonRouterInput`）【静态】：

| 用途 | 按键编号 | 虚拟键 |
|---|---|---|
| 0x224 | 2 | A6 返回 |
| 0xE9 / 0xEA / 0xE2 | 5 / 6 / 26 | AF / AE / AD 音量加、减、静音 |
| 0xB5 / 0xB6 / 0xB7 / 0xCD | 22 / 23 / 24 / 25 | B0 – B3 播放 |
| 0x223、0x225、0x226、0x227、0x22A | 34、35、36、37、38 | AC、A7、A9、A8、AB |
| 0x183、0x18A、0x192、0x194 | 30、31、32、33 | B5、B4、B7、B6 |

编号 13 以上的，ISM 按 `ButtonsAsVKeys`（镜像里是 1）又换回虚拟键；它自己的那张表与上表一致，这就是上表的核对。
搜索键 AA（用途 0x221）ISM 的这张表里没有，不起作用。

设备的描述（`HIDP_PREPARSED_DATA`）由微软的 hid.dll 解析：头 0x2C 字节，之后每个字段 0x68 字节，之后每个集合 0x10 字节。字段标志的最低位
不是“数组”，而是“同一数组在下一个字段里继续”；多写了这一位，hid.dll 会读到字段之外，用途少 1【实测】。

**一个键只走一条路**（`phone_takes`）：

- 有焦点的 win32k 窗口照旧得到键盘的键；没有时才进键盘设备。按键和 Windows 键总归外壳。
- 在哪里按下，就在哪里抬起，即使中间焦点变了。
- 程序用 `SendInput` 发出的键不进这两个设备：以前也到不了那里，而且 ISM 自己也会发键。
- Android 按住时一再送来的 `ACTION_DOWN`：键盘的键是重复（扫描码再来一次），按键没有重复，报告只说明谁被按住。
- 画面离开屏幕（最后一个显示端发 `z 0 0` 或断开）时，按住的键全部抬起。
- 读的一方落后超过 256 次时，改为比较状态，不会有键一直按着。

键盘和按键没有列进设备清单（nt/pnp.cpp）：手机看到接有真键盘时，可能不再显示屏幕键盘【推断】。

**看到的结果**【实测，图片；调试盘：越过了首次设置，没有人接受许可或隐私页】

- 音量加、减、静音：开始屏幕上出现 Windows 自己的音量条。
- 返回：设置的“系统”页 → 设置首页 → 打开它的应用列表；屏幕键盘开着时先收起键盘。在开始屏幕上不变。
- 设置的搜索框：`wifi`、两次退格、`12`、两次左键、`x` 得到 `wix12`；Shift、连字符、Home、End、Delete、回车（打开搜索结果）都正确；
  一次按下加五次重复得到六个 `b`；按住 `c` 时画面离开屏幕，只有一个 `c`，也不再重复。
- Windows 键回到开始屏幕。
- 用真键盘打过字以后，左上角出现 `ENG`，屏幕键盘收起，在同一个输入框里再点也不出来；重新打开应用、焦点由触摸重新得到时又出现。音量键和返回键不引起这个。

### 一处死锁（已改正）

内核在整个 win32k 服务期间持有会话的用户锁，所以 `NtRIMReadInput` 的顺序是“用户锁 → `g_mu`”；分发输入的线程却是“`g_mu` → 用户锁”。
分发时另一个有设备的管理器正好要下一次读，就互相等待，随后整个 Windows 停住【实测】。0.6 的内核里也有：测试 `readers` 用四个读者约 520 帧就停住；
手机上那里只有触摸一个管理器有设备，按代码只可能在启动时遇到【推断】。现在两边都先取用户锁。

## 7. 回归测试

| 测试 | 内容 |
|---|---|
| `messages` | 线程之间的全部消息方式、同时等事件和消息；两个进程互相查对方窗口的号码、线程、进程，以及跨进程投递得到 1400 |
| `queue` | CoreMessaging 的线程间工作：1000 件的顺序；与等窗口消息的线程往返 1000 次 |
| `boot` | 增加一行 `NavigationServer Started`；`WNF_UMGR_SIHOST_READY` 现在应为 0 |
| `stack` | 栈在程序、内核调用、纤程中的扩展和用尽 |
| `touch` | 见第 6 节；触摸由 `run.sh` 在运行中写进 `POCKETNT_INPUT` 文件 |
| `setting` | 进程、线程、令牌、注册表键的设置能读回；不认识的类得到 C0000003，长度不对得到 C0000004；没有实现的 win32k 服务的两种失败方式 |
| `buttons` | 键盘和按键：重复、抬起、两个按键同时、`z 0 0`；按键的报告由微软的 hid.dll 解析；读者落后 300 次 |
| `readers` | 四个管理器同时读 4000 次触摸 |

进程之间的 CoreMessaging 由 `messages`（窗口号来自注册服务）和 `boot`（sihost 能就绪）间接覆盖；没有单独的测试，因为会话协议要求按微软内部的接口描述生成代码。

## 8. 有三个键的底部栏

底部栏（返回、开始、搜索）由外壳在 `dwm.exe` 里画，手指、全屏视频或锁屏会让它滑走。内核得不到任何通知，只有 Windows 自己的跟踪里有一行 `NavigationBar: Visible=%1`【静态】。
应用需要知道它在不在：设置键属于这条栏，应用自己的页面也有同样的一条。所以应用在画面里找它（`Keys.kt`）。

**底部栏的样子**【实测，1440×2560、1344×2992、1440×3120、1080×2400；单位是 Windows 的单位，1440 宽、400 % 时是宽度的 1/360】：

- 高 48，在最下边。三个键各宽 112，无论屏幕多宽都一起居中。按下时样子不变。
- 深色模式是黑底、`BFBFBF` 的图标；浅色模式是 `CCCCCC` 底、黑色图标；打开“把颜色应用到导航栏”后是较深的主题色。所以颜色也从画面里读。
- 出现约 250 ms，先快后慢；消失约 170 ms，先慢后快。
- 手指从栏上开始往上滑会隐藏它：150 ms 内滑 80 个单位够，75 不够，有一次 90 也没有反应。从下边缘往上 26 个单位以内开始滑会让它回来：滑 30 个单位够，15 不够，有一次 90 也没有反应。

**怎么找**：图标上的 16 个点必须是同一种颜色，旁边的 15 个点必须是栏的底色。先在原位试，再往下试到 22 个单位，这样滑动中的栏也能找到。画面最下面 48 个单位有变化时找一次；
结果有变化时 150 ms 以后再看一次，因为应用看的时候 Windows 可能正在画。

**是谁隐藏的**：手指往上拉之后 2 秒内栏不见了，就是用户隐藏的，否则是 Windows 隐藏的。应用自己的页面只跟随用户。

**反过来**：用户在应用的设置里隐藏或显示底部栏时，应用在 Windows 的栏上模拟一次手指滑动，再看有没有效果，最多试三次。这段时间里要告诉 Windows 有人在看（`z w h`），否则它不报告自己画了什么。
