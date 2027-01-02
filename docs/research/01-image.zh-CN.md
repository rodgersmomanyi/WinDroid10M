# 01 由 CBS 包组装 C: 盘与注册表

[English](01-image.md) · **简体中文**

工具：`crates/w10m-image`（Rust，宿主机运行）。输入 `work/cabs`、`DeviceImaging/*FM.xml`，输出 `work/rootfs/<配置>/`。
标记：【实测】由工具或脚本对全部数据核对过，或在虚拟机里的 PocketNT 上跑过；【代码】读系统二进制的反汇编或字符串得出；【推断】没有直接证据。

## 1. 结论

| | full | core |
|---|---|---|
| 用途 | 接近零售机的完整镜像 + 命令行调试工具 | 到达 Start 和小型内置应用所需 |
| 包 | 293 / 347 | 256 / 347 |
| 微软的文件 | 8916 个，2934.4 MB | 7537 个，1977.9 MB |
| 我们自己的文件 | 70 个 | 相同 |
| PE：ARM64 / ARMNT / x86（资源、winmd） | 2560 / 1674 / 1283 | 2297 / 1663 / 1101 |
| SOFTWARE（键 / 值 / 大小） | 105902 / 179683 / 32.6 MB | 105744 / 179217 / 32.6 MB |
| SYSTEM（键 / 值 / 大小） | 11626 / 30829 / 4.7 MB | 6062 / 21213 / 3.3 MB |
| SAM、SECURITY | 13 个用户、1781 个组（第 6 节） | 相同 |
| 构建耗时 / 内存 | 11 s / 0.9 GB | 5–13 s / 0.7 GB |

大小未压缩，MB = 10^6 字节；不含 hive。除最后一行（较早测的）外，数字都是 0.7 的镜像的。

**发布过的镜像**：包里的 id 用 `w10m-pack info` 看；已装好的盘在 `.w10m-image` 里记着同一个 id。更新测试要用旧的一份，所以发布过的树和包都要留着，并用 `w10m-pack verify` 互相核对。

```
cd <项目根>
cargo build --release --manifest-path crates/w10m-image/Cargo.toml
crates/w10m-image/target/release/w10m-image build --profile crates/w10m-image/profiles/core.toml --out work/rootfs/core --replace
```

其它子命令：`plan`（只列出取舍和大小）、`accounts`（账户清单及其输入的哈希，供 `guest/provision.sh` 使用）、`dump <hive> [键] [--depth n] [--raw]`、`verify <盘>`、`manifest <wcp.dll> <文件>`。
用于已启动过的盘（见 06 第 9 节）：

- `settle <盘>`：把注册表日志 `POCKETNT.JOURNAL` 合并进 hive，包括程序自己装载的 hive，按内核重放的规则做；找不到位置的记录会列出来。
- `provisioned`：把一次首次启动的变化变成一个目录；`build --provisioned 目录` 把它合并进镜像。
- `digest <构建>`：盘的 SHA-256，两者靠它确认是同一块盘。

`verify` 还检查：AntiTheftSvc 有 RPC 触发器；镜像里没有属于某一部手机或某个用户的内容（机器标识、密钥、用户在首次设置里的回答，见 06 第 9 节）；
微软随应用带来的许可证文件原样保留，与 `Programs\CommonFiles\Xaps` 里的原件相同。core 和 full 都通过【实测】。
两个旧格式的 hive（`settings.dat`、`BCD-Template`）工具读不了，`verify` 会列出它们。

**我们自己的文件**：不来自微软的文件写在 profile 的 `[[ours]]` 里，现在有 26 个，另外 48 个是我们的应用的（`own-apps.toml`）。0.7.5 有 22 个：没有 32 位的 `pntd3d.dll`。0.7 有 21 个：没有 32 位的 `pntcamera.dll`。0.6 只有 18 个：没有 `pntcamera.dll`、`pntspeaker.dll` 和 `setup.exe`。

| 文件 | 用途 | 构建前先运行 |
|---|---|---|
| `Windows\System32\pntd3d.dll` | 手机显卡的 Direct3D 11 驱动，见 07 | `bash kernel/driver/umd/build.sh work/build/driver/pntd3d.dll`；构建时就要用这个文件名，因为它写在文件里 |
| `Windows\SysArm32\pntd3d.dll` | 同上，给 32 位程序，见 07 第 13.19 节 | `bash kernel/driver/umd/build.sh work/build/driver/arm/pntd3d.dll arm` |
| `Windows\System32\pntcamera.dll` | 手机的相机，作为 Media Foundation 的媒体源，见 09 | `bash kernel/driver/camera/build.sh work/build/driver/camera/pntcamera.dll`；输出的文件名写在文件里，换了名字散列就不同 |
| `Windows\SysArm32\pntcamera.dll` | 同上，给 32 位程序，包括系统自带的相机，见 09 第 11 节 | `bash kernel/driver/camera/build.sh work/build/driver/camera/arm/pntcamera.dll arm` |
| `Windows\System32\pntspeaker.dll` | 声音输出，见下面“声音只需要一个文件” | `bash kernel/driver/speaker/build.sh work/build/kernel-snd/pntspeaker.dll` |
| `Programs\W10M\setup.exe` | 服务 W10MApps，见 11 | `apps/build.py setup` |
| `Windows\SysArm32\forwarders` 里的 17 个 DLL | 给 32 位程序的 `kernel32.dll` 等转发文件，见 04 第 12.4 节 | `bash kernel/driver/forwarders/build.sh work/build/driver/forwarders` |

- 同样的源码得到同样的文件【实测】。profile 里有每个文件的 SHA-256，`build` 和 `verify` 只接受这一个；源码改了就要改 profile。`verify` 默认读 `profiles/full.toml`，可用 `--profile` 指定。
- 它们没有签名，也不在 `signed.tsv` 里，所以不能在受保护进程里运行。所有者和权限与 `rights_of` 指定的微软文件相同，写在 `security.tsv`；
  没有一个包有的目录（这里是 `SysArm32\forwarders`）得到那个微软文件所在目录的权限。
- 可以整块去掉的规则（2026-12-27）：另写一个 profile 文件，由 `full.toml` 用一行 `includes = ["own-apps.toml"]` 加进来，它的规则排在最后；删掉这一行就完全没有这一块，`core.toml` 也跟着变。
  我们自己的应用、开发者模式和默认应用就是这样放的：`own-apps.toml` 有六个应用的 48 个文件和 11 个注册表值，没有开发者模式的值（见下）；服务 W10MApps 不在这一块里，它的规则在 `full.toml` 末尾，任何镜像都有。`setup.exe` 或应用重新构建后，profile 里的校验和要一起换，否则构建会停下。带和不带这一块的镜像都构建过，`verify` 都通过，差别只有应用的文件和 `DefaultApplications` 的 7 个值。
- 发布前要看 `verify` 的最后一行 `consent`（2026-12-27）。它只看盘本身，不看 profile，因此镜像里多出来的东西也看得到：名字以 `W10M.` 开头的应用包（来自盘上所有 `AppxManifest.xml`）、
  开发者模式或旁加载是否打开（`AppModelUnlock` 和两处策略键）、哪些扩展名默认由我们的应用打开。它只报告，只有一种情况会失败：镜像自己带有开发者模式或旁加载的值（0 也算，它表示用户关掉了），或带有 setup.exe 的记号 `W10MApps\DeveloperMode`。不带这一块的镜像必须是：
  `consent      own apps: none; developer mode: off; default apps of ours: none`，后面跟着 Wi-Fi 的状态。带应用和不带应用的旁路构建（core）都试过【实测】。现在的 profile 应当得到：六个应用（Browser、Calculator、Camera、Clock、Notes、Photos）、`developer mode: off in the image, switched on by setup.exe for our apps`（盘上有我们的应用，`setup.exe` 里也有这个值的名字，才这样写）、`.bmp .gif .htm .html .jpeg .jpg .png http https .txt .csv`，最后是 `Wi-Fi: off`。
- Wi-Fi 也是单独的一块，`wifi.toml`（2026-12-27），镜像里没有：从 2026-12-29 起由 App 带来 `pntwifi.dll`、由内核打开服务（10-wifi.md 第 2 节），不需要新的镜像。镜像里有它时：内核和 `pntwifi.dll` 必须都带加入网络的补丁；少一个，Wi-Fi 页就会要一个没有去处的密码。加进来的办法是在 `includes` 里写上 `"wifi.toml"`，不必改别的：
  `start = "package"` 让 WlanSvc 按微软包里的值启动，不管 `full.toml` 里“禁用”的规则。两种都构建过【实测】；`verify` 的最后一行写 `Wi-Fi: on`、`off`，或 `INCOMPLETE`（WlanSvc 和 pntwifi 只有一个能启动，这时内核不给适配器）。
- 声音只需要一个文件，`pntspeaker.dll`（2026-12-27），和带声音的内核一起用；三个声音服务在 profile 里仍是“按需”，内核看到这个文件、应用也装好以后自己启动它们。服务 W10MApps 的 `ChecksApps` 和 `setup.exe` 1.3.0 也是一对，缺一个内核就不会写 `POCKETNT.APPS`。
- 开发者模式的开关在更新后保持用户的选择（2026-12-27）【实测，在开发机上，0.6.1 的注册表和一份真实的日志】：0.7 的镜像不带这个值，由 `setup.exe` 1.3.2 在 Windows 自己的部分装完后写一次 1，并记下 `W10MApps\DeveloperMode` = 1；原因见 06-provisioning.md 第 5 节。用户没有动过、由旧的试验镜像带来的 1 在更新时随旧镜像一起去掉（关掉又打开过的也一样），再由 `setup.exe` 写上（用删掉这个值的办法测过，没有在更新后的盘上测）；从 0.6.1 更新时，日志里的 0 或 1 都不变；在“设置”里关掉以后（`SetIsDeveloperModeEnabled` 写 0，不删除），日志里的 0 在以后的更新中都留下，
  不管是在 0.6.1 上还是在带应用的镜像上关的。关掉后 Windows 不再打开我们的应用。程序改过的 `DefaultApplications` 值同样留下。
- 整个文件夹都是我们的时候（2026-12-27）：`[[directory]]` 可以写 `rights = '<SDDL>'`，下面的 `[[ours]]` 就不写 `rights_of`。`security.tsv` 只多一行，内核把它传给下面的一切，包括 Windows 以后放进去的文件。
  微软的包已经有的目录、中间另有权限的目录、不能继承的 SDDL，都会使构建失败。现在用它的是 `Programs\W10M`。
- 转发文件配旧内核没有害处，只是找不到【推断，没有测】。
- **`pntd3d.dll` 只能配 2026-12-26 14:45 之后的内核。** 更早的内核只要看到这个文件就给所有程序用显卡驱动，不看 App 的开关：用旧内核测试 dwm，
  它装载的是 pntd3d.dll 而不是 WARP，画面颜色不对；新内核默认仍用 WARP，dwm 测试通过【实测】。旧内核要设 `POCKETNT_GPU=0`，或者从盘上删掉这个文件。

输出：`c/` 是盘的内容；`report.json` 列出每个包、每条规则的理由和丢弃量；`security.tsv` 是文件和目录的 SDDL（6900 余条，宿主文件系统存不下）；
`security.bin` 是同样的内容，供内核直接映射（`src/packed.rs`；格式和用法见 02-kernel.md 第 24 节）。它带着版本号和 `security.tsv` 的 SHA-256，`verify` 核对两者一致。其中五个目录（C: 的根、`Data`、`Data\Users` 等）没有一个包说过，是我们定的（`UNSAID`）；有包说了的话，构建会停下；
`attributes.tsv` 是非默认的文件属性（306 条：路径、制表符、十六进制的 FILE_ATTRIBUTE_*），交给 `w10m-pack --attributes`；
`absent.tsv` 是包里有、盘上没有的程序模块（core 330 个，full 109 个），供 `verify` 使用；
`signed.tsv` 是微软签名的程序：SHA-256、签名级别、允许的受保护进程种类、路径（core 4918 个），内核据此决定谁可以在受保护进程里运行。
同样输入两次构建，整个输出目录逐字节相同【实测】。失败的构建只留下 `<out>.partial`；`--replace` 先换名再删旧的。

## 2. Manifest 解压（DCM + PA30）

- 875 个 `.manifest` 全部是 `DCM\x01` + PA30。基准是 `servicing\wcp.dll` 的资源（类型 614，名称 1），9066 字节 XML。
- 解码器是自己写的（`src/pa30/`），只支持 RAW 类型，可执行文件的变换会明确拒绝。格式要点：
  - 头：`PA30`、FILETIME，然后是位流（低位在前，开头 3 位是填充位数）：类型集、类型、标志、目标大小、哈希算法、哈希、预处理缓冲、补丁缓冲。
  - 整数：一元编码的半字节个数 + 半字节。
  - 补丁：rift 表、分块 Huffman 码长（主表 600、长度表 256、对齐表 16）、LZX 式匹配。窗口以基准开头，目标接在后面。
  - Huffman 与 DEFLATE 相反：数值最小的码最长。
- **PA30 头里没有哈希。** 875 个头的算法都是 0、哈希为空，所以不能与头部的哈希比较。替代检查更强：
  解码结果的 SHA-256 必须出现在该包签名目录 `update.cat` 中。
- 【实测】875/875 解码成功、长度与头部一致、是格式良好的 XML、SHA-256 在 `update.cat` 中；347/347 个 `update.mum` 也在。
  工具每次构建都强制检查，任何一项不符即失败。没有验证 `update.cat` 自身的签名链。

不需要回退到运行 `msdelta.dll`。

## 3. 文件落位

- `update.mum` 与 manifest 对 9335 个文件的目标和 SHA-256 完全一致【实测】。连接键是 cab 内路径：manifest 的 `name` 是组件目录内的源路径，目标 = `destinationPath` + `name` 的最后一段。
- 宏：

| 宏 `$(runtime.…)` | 位置 |
|---|---|
| bootdrive | `C:\` |
| systemroot、windows | `\Windows` |
| system32、drivers、wbem | `\Windows\System32`、`…\drivers`、`…\wbem` |
| system、fonts、inf | `\Windows\System`、`\Windows\Fonts`、`\Windows\INF` |
| programdata、startmenu | `\ProgramData`、`\ProgramData\Microsoft\Windows\Start Menu` |

- 分区：MainOS → `C:\`；Data → `C:\Data`；EFIESP → `C:\EFIESP`（只留引导配置 BCD，不装任何引导程序）；UpdateOS 是另一套系统，不落位。
- **ARM32 包（`arm64.arm`，`*.guest`）的 `System32` → `SysArm32`，包括数据文件。** 证据：
  - 【代码】wcp.dll、CbsCore.dll 对该架构使用 `\SystemRoot\SysArm32\`、`SysArm32\drivers\`。
  - 【代码】ARM64 的 `AppPreInstaller.exe` 直接写着 `%systemdrive%\Windows\SysARM32\Provisioning\Microsoft\`，与 41 个 `MPAP_*` 文件的落位吻合。
  - 【实测】与 ARM64 包自带的 1485 个 `SysArm32` 文件没有任何重名。
  - 【实测】导入检查：ARM64 按 System32、ARM32 按 SysArm32 解析，经 apisetschema 展开，共核对 433 306 个导入函数，
    只有 1 个 ARM32 函数缺失（`msvcrt!??1type_info`，coreclr 等 4 个文件引用）。
- 【实测】选入的包之间没有同名冲突。包里的目录大小写不统一（`DATA\USERS`、`Data\Users`），工具统一为一种写法：
  全部 manifest 的 2299 个目录里有 316 个不止一种写法。【实测】装到虚拟机（区分大小写）后，9856 个路径中没有只差大小写的。
  每次构建结束时，工具逐个比较盘上的实际名称与应有的写法，不一致即失败，因为 macOS 会掩盖这类错误。
- `System32\win32kbase.sys` 两个配置都保留，core 里的其它 win32k 文件仍丢弃：PocketNT 把它映射到用户态，用其中的 DirectComposition 部分给 dwm 生成批次。
  内核按固定地址调用它，所以 `verify` 要求文件存在且 PE 时间戳是 `0xE71B774D`；缺文件、时间戳不同都会失败【实测】。
- 外壳用 `res://模块!资源` 取别的模块里的界面资源，丢错模块要到运行时才看得出来。`verify` 扫描盘上所有 PE 文件里的这种引用：
  模块不在盘上、包里却有，就失败，除非配置里有 `[[absent]]` 规则写明理由（现在一条也不需要）。【实测】core 引用 212 个模块，
  20 个在任何包里都没有（如 `ut_phoneshellui`、`ieframe.dll`），其余都在；拿掉 `HWRPanel.dll` 的副本按预期失败，并指出是 `ShellChrome.dll` 引用的。
- core 因此保留 `HWRPanel.dll`（`ShellChrome.dll` 要它的 `WritingPanel.uix`）和 `HWRFramework.dll`（前者创建的两个 COM 类在其中）；识别器仍丢弃。
- `System32\dllhost.exe`（COM 代理进程）只在 `microsoft.mobilecore.updateos` 包里，由配置中的 `[[file]]` 规则单独取出；同一版本 10.0.15254.0。
- 空目录 `EFIESP`、`DPP`、`MMOS` 是手机其它分区的挂载点，由 `[[directory]]` 规则建立。
- 【实测】输出盘上除 hive（full 另有 582 个 `.cat`/`.mum`）外，每个文件的 SHA-256 都能在 `update.mum` 中找到，用独立脚本核对。

### 首次启动时的三次目录复制

`BootPrep.exe` 是 smss 按 `Session Manager\BootExecuteNoPnpSync` 运行的原生程序。【代码】若 `C:\Data\FirstBoot.Complete` 不满足跳过条件，它逐文件复制：

| 源 | 目标 |
|---|---|
| `C:\ProgramData` | `C:\Data\ProgramData` |
| `C:\Users\Default` | `C:\Data\Users\Default` |
| `C:\Windows\System32\Config\SystemProfile` | `C:\Data\Users\System` |

工具在构建时已做这三次复制，所以不依赖 BootPrep；它再运行一次也只是覆盖。工具不生成 `FirstBoot.Complete`，因为 AccountProvSvc 也引用它。

## 4. 包的选择

配置在 `crates/w10m-image/profiles/`，每条规则都有理由，`core` 继承 `full` 再追加丢弃规则。

**这份包不能拼出纯零售镜像**【实测】：FM 中 Production 一侧的 `RELEASE_PRODUCTION.*` 等 6 个包不存在，只有 `RELEASE_TEST`（发布类型标记、`SBCPUpdatePolicy.dat`、Miracast 接收）。Production 一侧原本含什么无从得知。
只有 en-US 界面资源，只有 1440x2560。

full 选入：

| 内容 | 包 | MB |
|---|---|---|
| OneCore 基础（mobilecore.prod、PRODUCTION_CORE） | 2 | 1577.8 |
| BasePackages | 213 | 431.6 |
| 数据分区应用（16GBFeaturesOnData / OnSystem） | 23 | 614.2 |
| 键盘 8 种语言 | 8 | 143.9 |
| en-US 语音 | 1 | 47.9 |
| Continuum | 3 | 39.8 |
| 零售演示 | 4 | 26.0 |
| 短信、Skype | 6 | 12.6 |
| PRERELEASE_PROTECTED（真正的 `startmenu.dll`、`ShellChrome.dll`、`oobeeng.dll`） | 19 | 11.9 |
| MS_SELFHOST（cmd、reg、sc、tlist、kill、tracelog、netsh、telnetd、ftpd…） | 2 | 11.3 |
| 小功能（STANDARD_FEATURE_1 含键盘用的 `FingerKB.dll`） | 4 | 8.5 |
| PerfMon、SystemInfo | 2 | 1.0 |
| 软件导航栏、RELEASE_TEST | 4 | 0.3 |

full 不选（54 个包）：UpdateOS、引导分区、高通测试工具与 WDTF、内核调试 / 转储 / 测试 `ci.dll`、工厂刷机、微软自测应用、FieldMedic / 反馈、selfhost 启动图和反馈磁贴、DebugMenu（它的注册清单在被排除的高通测试包里，装了也注册不上）。

core 再去掉：

| 内容 | MB |
|---|---|
| Office、MSN、Xbox、音乐、视频、3D Viewer、钱包的完整版（系统分区的占位包保留） | 593.6 |
| 键盘：保留 en-US 和 zh-CN | 88.7 |
| 语音模型、空间音效 | 52.6 |
| NT 内核、win32k、驱动、INF，以及 `DriverDatabase` 等 5697 个键 | 50.2 |
| Continuum | 39.8 |
| OneDrive、反馈中心 | 26.1 |
| 零售演示 | 26.0 |
| 默认之外的铃声 | 24.8 |
| OCR、手写识别器 | 20.7 |
| 繁体中文、日文分词 | 12.7 |
| 更新服务栈（含 x86 部分）、升级迁移 | 11.7 |
| 测试侧和带界面的工具 | 1.2 |
| 遥测 | 2.7 |

- 服务的启动方式见第 7 节。
- 【实测】core 的丢弃没有让任何导入失效：缺失的 DLL 是 full 缺失集合的子集。第一次调用时才载入的 DLL 起初没有查，结果到 0.7.5 为止缺了一个：`VideoSinkOTA.dll`，系统自带的相机因此结束（09 第 12 节）。现在保留它，同类的只有这一个。程序自己按名字载入的 DLL 没有查。
- 还能继续压的部分（未丢，有风险）：Cortana 90 MB（搜索键和提醒用）、SysArm32 582 MB（ARM32 应用必需，可以按需解压）、字体 97 MB。

## 5. 注册表

来源是 manifest 的 `registryKeys`，全部包共 128 870 个键元素、232 579 个值元素。

### 合并规则

| 情况 | 处理 | 依据 |
|---|---|---|
| 键值相同 | 保留一份（3120 次） | 【实测】 |
| 一方 `priority="-1"`（mobilecore 的默认值） | 另一方胜出（747 次） | 【实测】除列表外，每个冲突恰有一个胜者 |
| 同级 REG_MULTI_SZ | 合并去重（54 次，如 `AppsUnderDefApps`） | 【推断】 |
| `operationHint="replace"` | 替换 | 【推断】按字面 |
| 同级且数据不同 | 报告冲突 | 【实测】0 次 |

编码细节：QWORD 的 16 位十六进制是内存字节序；类型可以是 8 位十六进制数；空字符串写成一个 UTF-16 NUL。

### ARM32 重定向（WowAA32Node）

【代码】规则表来自 wcp.dll（0x18031dbb8），完整抄录在 `src/wow.rs`：

- `HKLM\SOFTWARE\X` → `HKLM\SOFTWARE\WowAA32Node\X`，共享子树除外（如 `Policies`、`Microsoft\SecurityManager`、`Microsoft\Input`、`Microsoft\Shell`）。
- `Classes` 共享，但 `CLSID`、`Interface`、`DirectShow`、`Media Type`、`MediaFoundation` → `Classes\WowAA32Node\…`，另有 4 个 CLSID 例外。
- `SYSTEM` 不重定向。

运行时的 32 位进程用的是同一套规则，分在两处【代码】：`wow64.dll` 里有一棵树（0x6790），32 位程序打开键时由它改写路径；另有 73 个由 `smss.exe` 在开机时建立的注册表链接，把两边都要看到的键接回共享的那一份。

### 安全描述符

- 键：SDDL 转成二进制，并按 CI/IO/NP、CREATOR OWNER、通用权限规则向下继承，写入 `sk` 单元。PocketNT 目前忽略它们，但 AppX 部署会检查（见 06-provisioning.md）。
- `opaqueObject`（服务 `Security`、AppID 权限、WMI、WNF）：基础描述符加各包追加的 ACE。只有追加部分的，从 `flags` 选出的默认所有者、DACL 和标签开始。
  默认值的三张表和规则取自微软制作镜像时用的 `UpdateAPI.dll`（ResourceAccessControl）【静态】，见 `merge.rs` 的 `compose`；core 中有 271 个对象用到这些默认值。
- hive 根的描述符取桌面系统的常见值【推断】。

### hive 与 PocketNT

- 写出 `SYSTEM SOFTWARE SAM SECURITY DEFAULT DRIVERS`，以及 `NTUSER.DAT`（来自 HKCU）到 `Users\Default`、`Data\Users\Default`、`Data\Users\DefApps`、`Users\user`（PocketNT 现在读最后一个）。
- 格式 regf 1.5，用 `lh`/`ri` 列表和 `db` 大数据。
- 【实测】把 PocketNT `registry.cpp` 中的 hive 读取代码原样编译到宿主机，读 full 的 7 个 hive 和 core 的 4 个，结果与工具的 `dump` 逐行相同（SOFTWARE 285 586 行）。
  单元测试另用第三方库 `nt-hive` 读取。
- `CurrentControlSet` 不写入，由内核按 `Select\Current` 建立链接。
- HKLM\BCD 是另一个文件：`EFIESP\efi\Microsoft\Boot\BCD`，112 个键，来自 `Microsoft.EFIESP.Production` 和 `Microsoft.MS_BOOTSEQUENCE_RETAIL.EFIESP`；
  StorageSvc 经 `bcd.dll` 按路径装载它。内容与手工做的那份逐行相同【实测】。

### 与 `make_rootfs.py`（Windows 11）相比

| 项目 | Windows 11 | 这里 |
|---|---|---|
| hive | 从镜像复制 | 从 manifest 生成 |
| `Select`、`Setup`、`ComputerName`、`Session Manager`、环境变量 | 镜像自带 | 包里都有，工具不需要补值 |
| 目录 | 建用户目录、`Temp`、`LogFiles`、`winevt\Logs`、`AppRepository` | 同样，但按 ProfileList 建在 `C:\Data` 下 |
| pntd3d | 复制进去 | 同样，用 `[[ours]]`（第 1 节） |
| comctl32 v6、pntaudio、pntshell、字体替换 | 复制进去 | 没做，由内核 / 外壳部分决定 |
| 账户 | lsass 首次运行时建立 | 已在镜像里，见第 6 节 |

PocketNT 启动时会改写计算机名、ProfileList（改成 `C:\Users\user`）和服务启动类型，适配 15254 时需要重新审视。

## 6. 账户（SAM 与 SECURITY）

### 真机的镜像怎样得到账户

- 【代码】wcp.dll 的组件安装器（`GroupTrusteeInstaller`，grouptrustee.cpp）装载 `offlinelsa.dll` 和 `offlinesam.dll`。条件是 `System32\AccountProvSvc.dll` 存在。
- 数据来源是 manifest 的 `<groupTrustee>`，只有两个包有：Microsoft.MainOS.Production（10 个账户、176 个组）和 Microsoft.Comms.guest。
  注册表里的 `offlineProvisioned` 与 SecurityManager 不参与建账户，由更新程序读取。
- `Control\Lsa\OfflineLSA\DBOptions` 给出机器 SID `S-1-5-21-2702878673-795188819-444038987` 和 `CreateEmptyAuditPolicy`；`OfflineSAM\DBOptions` 是空的。

RID 按建立的顺序分配，从 1000 起：

| RID | 名称 | 依据 |
|---|---|---|
| 1000–1028 | `ReservedGroup1`…`29` | 【代码】建到 RID ≥ 0x404 为止 |
| 1029 | `ServiceUserGroup` | 【代码】【实测】 |
| 1030 | `DefAppsCapabilitiesGroup` | 同上 |
| 1031–2780 | `CapabilityGroup1`…`1750`，**RID = 1030 + N** | 同上 |
| **2781** | **`DefApps`** | 同上，以前只是推断 |
| 2782–2790 | PRINTSVC、VSSTDCOLSVC、WPAUDIO、WPCOMMSSERVICES、WPCRITICAL、WPNETWORK、WPNETWORKDRM、WPNETWORKPII、WPNONETWORK | 按名称排序【代码】；“先账户后组”的次序是【推断】，但没有任何 ACL 使用这些 RID |

与 ACL 核对【实测】：镜像的注册表值、键描述符和 `security.tsv` 共提到 384 个不同的 RID（core 44 838 次），全部在 SAM 中。`verify` 每次都检查，有一个找不到就失败。
另一个独立的证据：注册表中能力的 `ServiceCapabilitySID` + `BoundServiceGroups` 与 manifest 的组成员按 RID = 1030 + N 对照，146 个完全一致，27 个是其子集，没有矛盾。

### 工具的做法

SAM 的内容由微软的 DLL 生成，不是手写：

1. `guest/provision.c`（ARM64 Windows 程序）照抄 wcp.dll 的调用次序，调用 offlinesam / offlinelsa 的 `…External` 函数。普通版本要 `NtLoadKey`，PocketNT 没有。
   它们写到单独的 `\Registry\Machine\Provision` 下，运行中系统自己的 lsass 不会混进来。
2. `guest/provision.sh <设备目录>` 完成编译、运行、取回，约 3 秒，结果存为 `accounts.tsv`（1.6 MB 文本）。
3. 构建时导入。`accounts.tsv` 开头记录输入的 SHA-256：账户清单、provision.c、三个 DLL、`Lsa` / `ProductOptions` / `UILanguages` 三个键。
   有一项不同，构建就失败并指出是哪一项。用 `--without-accounts` 可以构建没有账户的盘。

- 重复运行（比较了三对结果）只在域的时间戳、RXACT 的 2 个无意义字节和随机密钥（引导密钥及用它加密的 `PolEKList`）上不同【实测】。所以要缓存，不能每次重做。
- 引导密钥在 `Control\Lsa\{JD,Skew1,GBG,Data}` 的类名里，另外还需要 `Lsa\SecureBoot`=1；少了它 lsass 解不开数据库，不装载任何安全包【实测】。
- `SECURITY\SAM` 是指向 `SAM\SAM` 的链接。NT 内核在启动时建立它，这里写在 hive 中，PocketNT 能跟随。

### 在 PocketNT 上的结果

`guest/check.sh <设备目录>` 在新装的盘上检查，全部【实测】：

- `LookupAccountName` 找到全部 1794 个名称（13 个用户、1781 个组），RID 与 `accounts.tsv` 逐行相同。
- `ObjectName` 为 `.\DefApps` 的服务以 `…-2781` 运行，令牌中的 57 个组与 SAM 完全相同。手工比较过的 WPNETWORK（102）、WPCRITICAL（41）、WPNONETWORK（87）的组也一致。
  条件一：账户要有 `SeServiceLogonRight`。镜像里没有，因为真机上是 AccountProvSvc 首次启动时授予的；check.sh 自己授予。
  条件二：服务要在运行时创建。hive 中已有的服务，其 `ObjectName` 目前被内核改成 LocalSystem。
- `AccountProvSvc` 越过了 80070534。对照：同一内核、没有账户的盘停在 80070534；有账户的盘继续登录 LocalService，停在内核拒绝的 `NtLoadKey`（80070005）。
  当前内核上它更早就停在 80070FA0（空的设备接口列表）；上面两次对照用的是改了一条指令的 AccountProvSvc.dll 副本，跳过这一步；副本只放在测试盘里，镜像里的文件不改。
- 再预先建好各账户的 `HKU\<SID>` 键，AccountProvSvc 会自己给 DefApps 授予服务登录权、为它的 16 个服务写入 `_SC_*` 密码，之后 `.\DefApps` 服务不经 check.sh 授权也能启动；它停在装载 DefApps 配置文件的 `NtLoadKeyEx`。
- 新盘首次启动到服务可用由约 1.0 秒降到 0.3 秒：lsass 不必先运行一遍来建数据库。

## 7. 服务的启动方式

配置中的 `[[service]]`（推迟到 `demand` 或 `disabled`，每条带理由）、`[[dependency]]`（从所有 `DependOnService` 中去掉）、`[[trigger]]`（`TriggerInfo` 只留下列出的类型；`except` 里的服务全部保留，没有可失去的触发器的名字会使构建失败）和 `[[drop]] keys`。规则只会推迟启动，不会提前；没有匹配到任何服务的规则会使构建失败。
`report.json` 的 `services` 列出每条规则改了哪些服务、原值是多少。

`[[group]]`（2026-12-27）把服务从 svchost.exe 的一组移到另一组，也就是另一个进程：改 `ImagePath` 里 `-k` 后面的组名和 `Windows NT\CurrentVersion\Svchost` 下的两个名单。
下列情况构建失败：账户（`ObjectName`）不同；只有一边是受限的 SID（`ServiceSidType` 3）；服务不是共享进程的类型（`Type` 不是 0x20）；
有服务没有特权清单（等于账户的全部特权）；进程因此多得到的特权与规则里写的 `gains` 不完全相同。`report.json` 的 `svchost` 列出结果。
**它不检查 `esent.dll`**：两个有数据库的服务放在一起会悄悄丢数据，加规则前要自己查。合并了哪些、为什么，见 `06-provisioning.md` 7.4。
`from` 和 `into` 写同一组时，是把我们自己的服务（它的 `ImagePath` 已经写着这一组）加进 svchost.exe 读的名单。这样的服务也必须有 `RequiredPrivileges`，否则整个进程得到账户的全部特权，构建会停下。

取值来自 `02-kernel.md` 第 5 节（在 VM 里逐项试过）：

| 内容 | 数量 |
|---|---|
| 自动启动 | 24：RpcSs、RpcEptMapper、DcomLaunch、Power、Dnscache、nsi、SystemEventsBroker、AccountProvSvc、ProfSvc、UserManager、StorageSvc、LaunchAppSvc、BrokerInfrastructure、CoreMessagingRegistrar、TaskSchedulerSvc、pacmanservice、execmanservice、InputService、CryptSvc、FontCache、BFE、MpsSvc、PhoneSvc、powernotif（内核回答电池的询问，状态栏需要它） |
| 驱动改为按需 | 55 |
| 其它服务改为按需 | Schedule、SamSs、音频 3 个、Dhcp、NlaSvc、DusmSvc、JITCache、CDPSvc、WLID2MSA、MediaDataSvc |
| 禁用 | 电话与无线（不含 PhoneSvc）、蓝牙、遥测与崩溃上报、selfhost 调试、系统更新、文件共享与 IPsec、Hyper-V 客户机服务；NetSetupSvc、WSearch。共 48 个（`report.json`） |
| 不再禁用 | BFE、MpsSvc：登记 AppX 包时部署引擎要写防火墙规则（规则不作用于套接字，见 `06-provisioning.md` 第 8 节）。PhoneSvc：oobe 的许可页无限等待只有它发布的状态（同上，7.1） |
| 去掉的依赖（nsiproxy、Afd、Tdx、Tcpip） | 17 处：都是由 PocketNT 代替的驱动。nsi 和 BFE 是真正的服务，对它们的依赖保留原样 |
| `TriggerInfo` | 只留下类型 6（RPC 接口，76 个触发器）；去掉 93 个触发器，分属 54 个服务（类型 7 即 WNF 68 个，还没有试过） |

- **不要禁用 `dmwappushservice`**：PhoneProvisioner 会一直等下去，而服务表看不出问题。改动后要看 `kernel/scripts/vm.sh boot` 输出的三个门状态。
- 【实测】新的 core 从全新的盘启动 3 次、已启动过的盘启动 7 次：没有自动服务缺席，`WNF_DEVM_PROVISIONING_COMPLETE` 都由系统发布，Linux 进程 20～22 个。
  第一次启动运行的服务较多，因为在注册应用：现在的 core 第一次 32 个（Linux 进程最多 27 个），之后 25～28 个（最多 21 个），差别都是按需启动的服务。
  两次启动中三个门状态都由系统发布；`WNF_UMGR_SIHOST_READY` 的值是会话号，显示 0 是正常的。
- 去掉的程序：`WinsockSec.exe`、`C:\test\netlogctl.exe` 和两个 `DuMigrationProvisioner`，前两个连同它们的计划（`WPTaskScheduler` 下的两个 GUID）。
  它们是测试和升级工具，每次启动都会运行。（以前写的理由“需要镜像里没有的 `conhost.exe`”不对：手机的控制台在 csrss 里，见 [02-kernel.md](02-kernel.zh-CN.md) 第 20 节。）查过全部 manifest 和整个盘：没有别的程序启动前两个；后两个由 `DataMigrationManager.exe` 启动，
  `PhoneProvisioner.exe` 里也有它们的路径，用途没有逐条分析，去掉后它的结果没有变化【实测】。留下的引用只有事件提供程序的消息文件名和 SecurityManager 的登记。
- 手机镜像里没有 LSM 和 DeviceInstall 服务，内核里对它们的特殊处理在这里不起作用。

## 8. 给内核和外壳的事实

- **路径**：用户目录 `C:\Data\Users`；`%ProgramData%` = `C:\Data\ProgramData`；`TEMP` = `C:\Data\SystemData\Temp`；LocalService / NetworkService 在 `C:\Data\SharedData\ServiceProfiles`。
- **机器 SID 是写死的**：`S-1-5-21-2702878673-795188819-444038987`，账户和 RID 见第 6 节。
- **`Winlogon\Shell` = `coreshellhost.exe`，这个文件不在任何包里**；`MPAP_zStartApp_001` 指向的 `microsoft.windows.zstartapp` 清单也没有。真正的 Start 是 ARM64 的 `Programs\Start\starthost.exe` + `startmenu.dll`（见 `03-shell.md`）。
- **`kernel32.dll`、`advapi32.dll`、`shell32.dll` 等不在 System32**，只在 `System32\forwarders`（17 个，微软的包里仅 ARM64；ARM32 的由我们补上，见第 1 节）。30 个 KnownDLLs 中有 10 个在 System32 没有文件，建立 `\KnownDlls` 时要允许缺失。
- `Wow64\arm` 的默认值是 `wowarmhw.dll`（确认了 `04-arm32.md` 中的推断）。
- `MediaDataSvc` 是 ARM32 服务：`WOW64=1`，DLL 只在 SysArm32。它的包里是自动启动，这里改为按需（第 7 节）。
- `HKLM\DRIVERS` 是单独的 hive，PocketNT 没有挂载；用户态是否需要未知。

## 9. 应用注册与首次启动

本节是运行之前对镜像内容的分析；实际流程和登记结果见 `06-provisioning.md`，两者不同时以那里为准。

包里有什么（full）：

| 内容 | 位置 | 数量 |
|---|---|---|
| 预装应用包 | `Programs\CommonFiles\Xaps` | 45 |
| 完整版应用包 | `Data\SharedData\Provisioning\tempXaps` | 17 |
| 系统应用（已展开，带 AppxManifest.xml） | `Windows\SystemApps` 13、`Windows\DockingController` 1 | 14 |
| `mxipcold_*.provxml` | `Programs\PhoneProvisioner\Microsoft` | 55（另有 OEM 2） |
| `MPAP_*.provxml` | `SysArm32\Provisioning\Microsoft` 41、`System32\Provisioning\Microsoft` 4、`Programs\CommonFiles\Provisioning` 8 | 53 |
| `mxipupdate*_*.provxml` | `Windows\Migrators`，只在系统升级时使用 | 123 |

包里**没有**任何现成的数据库：没有 `StateRepository-*.srd`，没有 `pacman.edb`。它们都由首次启动生成。

运行之前预期的流程：

1. smss 运行 `BootPrep.exe`，复制第 3 节的三个目录。【代码】
2. services 启动 `AccountProvSvc`：账户已在镜像里，它授予登录权、写入服务密码、建立配置文件。【代码】，前两项【实测】
3. `PhoneProvisioner.exe` 处理 `mxipcold_*`：多数是 `AppMetadata`（指向 `System32\Manifests\*PackMan.xml`，注册 Start、设置页等旧式外壳程序），其余是框架包、`InboxPackage`、策略。之后启动 `PhoneProvisionerOEM.exe`、`MvProvisionHost.exe`，完成状态记在 `Software\Microsoft\PhoneProvisioner\ColdBootDone`。【代码】
4. OOBE（`oobeeng.dll`）启动 `AppPreInstaller.exe`，处理 `MPAP_*`：【代码】（先框架后应用的顺序是【推断】）
   - `InboxPackage`：给出 SystemApps 中的 `AppxManifest.xml`。
   - `AppXPackage`：给出占位包、随包的许可证文件，以及 `AltPackagePathOnData` 指向的完整包。
5. 部署经 `pacmanserver.dll`、`InstallerWorker.exe` 和 AppX 部署服务，写入 `pacman.edb` 与 StateRepository。【推断】由字符串和导入得出，没有跟踪。

`PhoneProvisioner.exe` 由 TaskSchedulerSvc 启动，见 `06-provisioning.md`。

provxml 引用检查【实测】：

- full 中所有 `AltPackagePathOnData` 都有文件；core 中缺 10 个，正是它丢掉的完整版应用，对应的 `AppXPath` 占位包都在。
- 有 6 个引用在整份包里都找不到文件，注册时会失败：`SoftAPPackMan.xml`、`SpeechCPL.xml`、`ZunePackMan.xml`、`NocenterSettingsPackMan.xml`，以及 MessageDialog 和 zStartApp 的 `AppxManifest.xml`。

## 10. 未决问题

1. AccountProvSvc 还不能完整运行，要等内核支持空设备接口列表和装载 hive（第 6 节）。
2. offlinesam 建的 SAM 与真机出厂镜像是否相同无从比较：没有真机的 SAM。相同的是代码、输入和 RID。
3. ~~运行时 WowAA32Node 共享键表的位置~~：已查明，在 `wow64.dll` 里，外加 `smss.exe` 建立的 73 个链接（第 5 节）。
4. 由 `UpdateAPI.dll` 的规则得出的描述符没有与真机对照过（没有真机的注册表）。
5. 设备上没有查过解包后的 `user.nt.attributes` 是否都在（打包器接受了整个 `attributes.tsv`）。
6. MapsBroker 现在是禁用的，理由写的是“地图下载”。但是地图控件用的 `MosHostClient.dll` 会打开并启动它，而镜像里有“地图”【证】。改成 `demand` 应当只在用到时多一个进程；没有试过，所以 0.7 不改，以后可以考虑。
