# 05 系统文件压缩与 Android 应用外壳

[English](05-app-packaging.md) · **简体中文**

代码：`crates/w10m-pack`（打包器、解包库、命令行）和 `app/`（Kotlin 应用）。输入是 `work/rootfs/core`（见 `01-image.md`）。

标记：【实测】在宿主机或虚拟机上跑过；【策略】读 Android 16 的 SELinux 策略、AOSP 或官方文档得出；【推断】没有直接证据。
虚拟机：Android 16，6 核，6 GB，4 KB 页。**它没有启用 SELinux，应用进程也没有 seccomp 过滤器**，所以沙盒结论不能在它上面证实（第 6 节逐条说明）。

## 1. 结论

| | core |
|---|---|
| 原始文件 | 7549 个，2015.1 MB |
| 包 | **430.2 MB（21.35%）** |
| release APK | **432.3 MB**（412 MiB） |
| 应用内首次解压（虚拟机，6 线程） | 325 s，峰值内存 1.18 GB |
| 安装后占用 | APK 432 MB + 文件约 2.0 GB |

- 格式：自写的上下文混合（CM）编码器，加针对 PE 文件的可逆变换、内容去重、拆开 appx。比同样处理后的 LZMA2 再小 13.6%，比 `xz -9e` 小 29.8%。
- 代价是首次解压要几分钟。改用 `--codec lzma` 则 APK 大 68 MB，解压只要几秒。目标是最小体积，所以默认用 CM。
- 全部 7549 个文件解包后与原文件逐字节相同【实测】。
- 应用在自己的数据目录里完成了解压、启动内核、显示画面、转发触摸和按键；用当前内核在应用内运行了 15254 原版的 `cmd.exe`【实测】。

MB = 10^6 字节。

## 2. 压缩方法比较

### 2.1 整个 core

宿主机 M4，机器上同时有别的负载，时间只能粗略比较。

| 方法 | 大小 MB | 比例 | 压缩 | 解压 | 解压内存 |
|---|---|---|---|---|---|
| tar + `zstd -19 --long=27` | 677.0 | 33.2% | 223 s，3 线程 | 2.1 s，1 线程 | 0.14 GB |
| tar + `zstd --ultra -22 --long=27` | 664.6 | 32.6% | 448 s，2 线程 | 2.2 s，1 线程 | 0.14 GB |
| tar + `xz -9e` | 613.2 | 30.0% | 272 s，3 线程 | 23 s，1 线程 | 0.07 GB |
| w10m-pack，LZMA2 | 498.2 | 24.7% | 161 s，4 线程 | 8.9 s，4 线程 | 0.58 GB |
| **w10m-pack，CM** | **430.2** | **21.4%** | 266 s，4 线程 | 357 s，4 线程 | 0.93 GB |

full 配置用 CM：8928 个文件、2976.5 MB → **797.5 MB（26.8%）**，461 s，4 线程；APK 约 800 MB。比例较差是因为 Office 等应用自带大量已压缩的数据。这一项只打了包，没有做解包核对。

CM 的压缩和解压速度基本相同，每线程约 1.5–2 MB/s。压缩时内存 1.5 GB（4 线程）。

### 2.2 单项试验（抽样）

| 试验 | 结果 |
|---|---|
| 精确去重 | 只省约 2%，cab 语料 2697 → 2642 MB |
| ARM64 代码 56.7 MB，xz -9e | 14.84 MB；加 ARM64 BCJ 14.02；加自己的变换 13.60 |
| Thumb 代码 40.8 MB，xz -9e | 14.78 MB；加 ARM-Thumb BCJ 14.09；加自己的变换 13.78 |
| 同样变换后 LZMA → CM（12 个上下文的版本） | ARM64 −17%，Thumb −12%，`.pri` −23%，文本 −6%，字体 −6% |
| ARM64 与 ARM32 同名文件相邻 | 比按架构分开差 0.3%（CM）到 8%（LZMA），所以分开 |
| 块 48 MB 换成 96 MB | 没有收益（差别 < 0.1%） |
| CM 统计表 64 MB 换成 128 MB | −1.1% |
| 上下文 8 个换成 12 个 | −0.2% 到 −1.0%，慢约 15–20%，没有采用 |
| 重新压缩 PNG | 去重后共 8.7 MB，zlib 只能重现其中约 9%，没有采用 |

### 2.3 已压缩的容器

- appx/appxbundle 有签名，必须逐字节还原。拆开后有 1578 MB 内容，里面大多是能和别处一起压缩的 PE 和资源。
- 不需要 preflate 那类修正数据：流都由旧版 zlib 产生（1.2.6 之前，级别 6，每 64 KB 一次 full flush；签名文件是普通的级别 9）。
  `zlib/` 是打了补丁的副本，能逐位重现。63 个包中带数据描述符的流全部一致【实测】。
- 打包时逐个流验证，不能重现的原样保存：core 1.95 MB，full 31.6 MB（主要是零售演示的 Office 文档）。

## 3. 格式

```
块 0 | 块 1 | … | 索引（LZMA） | 尾部 56 字节：索引位置、大小、SHA-256、"W10MPAK1"
```

- **块**：最多 48 MB 原始数据，互相独立，可以并行解压。core 有 45 块。每块存 SHA-256。
- **内容**：去重后的单位。文件或者是一个内容，或者由“包的骨架 + 各成员”拼成。
- **索引**：路径（保留大小写）、大小、CRC-32、Windows 属性、统一的修改时间。core 的索引 107 KB。
- **PE 变换**（只依据文件头，不额外存数据，大小不变）：ARM64 的 BL/ADRP 和 Thumb 的 BL 改为绝对地址并按大端排列；指令字段重排；`.pdata`、`.reloc` 做差分。
- **CM**：8 个哈希上下文（按数据种类选择）、长短两个匹配模型、三个混合网络。只用加减乘除和 fma，不用数学库，因此各平台结果相同。
  NEON 与普通代码两条路径产生的包完全相同【实测】。
- 同样的输入产生同样的包，与线程数无关【实测】。

### 安装过程

1. 全部写到 `<目录>.part`，日志 `.journal` 记录已完成的块和包；每次记录前 `syncfs`。
2. 中断后再运行会接着做【实测，应用内强制停止后恢复】。
3. 完成后重命名为正式目录，`.w10m-image` 记录镜像标识。标识相同则立即返回。
4. 新版应用带来另一个镜像时只换改过的文件（`--update`），首次启动没有完成时恢复原样（`--repair`），见第 7 节。

- 线程数 = min(核数, 可用内存的 60% ÷ 每线程约 200 MB)。
- 开始前检查剩余空间。
- 属性写入 `user.nt.attributes`，与 PocketNT 一致；`--attributes` 接收镜像工具写出的 `attributes.tsv`（路径相对 C: 盘根目录，306 项）；表里有镜像中不存在的路径时报错停止。
- `security.tsv` 与 `c/` 一起打包，解压后在 `files/windows/security.tsv`。

## 4. 应用沙盒：结论与依据

| 问题 | 结论 | 依据 |
|---|---|---|
| 从哪里执行自带的程序 | 只能从 `nativeLibraryDir`，文件名须为 `lib*.so`，并且要解压到磁盘（`useLegacyPackaging = true`） | 【策略】`apk_data_file` 有 `execute_no_trans`，`app_data_file` 没有 |
| 映射数据目录中的 PE 代码 | 允许 | 【策略】`untrusted_app_all app_data_file:file { map execute }` |
| 修改过的文件页再变为可执行 | 禁止（`execmod`）。要改的页换成匿名内存 | 【策略】targetSdk ≥ 29 没有这条规则，≤ 28 有 |
| 匿名可执行内存、JIT | 允许 | 【策略】`appdomain self:process execmem` |
| 进程间共享内存 | memfd，可写、可执行、可通过套接字传递 | 【策略】`appdomain_tmpfs { read write map execute }` |
| 系统调用 | 过滤器作用于 zygote 产生的进程，子进程继承。`seccomp`、`clone3`、`userfaultfd`、`membarrier` 在公共允许表中；`mount`、`chroot`、`setuid`、`clock_settime` 等被禁止，触发 SIGSYS | 【策略】bionic 的 SECCOMP 表 |
| 子进程数 | **全系统合计 32 个**，超出的被 SIGKILL | 【实测】见下 |
| 后台 | 前台服务，类型 `specialUse`。`dataSync` 和 `mediaProcessing` 限时 6 小时 | 【实测】系统参数 21600000 ms；熄屏并回到桌面后解压继续 |
| 16 KB 页设备 | 不能支持。Windows 要求 4 KB 粒度，兼容模式只解决 ELF 对齐 | 前半【策略】；“兼容模式不改变 mmap 粒度”是【推断】 |
| APK 大小 | 432 MB 远低于 ZIP32 的 4 GB 界限；应用商店的限制与自用无关 | 界限本身没有测试 |
| 读取 APK 内的包 | `openFd()` 给出 APK 路径、偏移、长度，解包器直接读，不先复制 | 【实测】前提是 `noCompress` |

### 两个参考项目的多进程做法

| | PocketNT | iDroid |
|---|---|---|
| 客体进程 | 一个 Windows 进程对应一个 Linux 子进程，自带一份内核 | iOS 进程同样是应用的子进程，数量上百 |
| 产生方式 | 会话开始时、装过滤器和建线程之前先留一个 zygote，由它 fork 再 exec | 引导用户解除 32 个的限制，不解除就无法运行 |
| 应用组件 | 一个前台服务 | 前台服务加一个独立的 `:watch` 进程 |
| targetSdk | 36 | 37 |

这里沿用 PocketNT 的方式。把 Windows 进程放进 `android:process` 声明的组件里可以绕开子进程计数，但每个都带一份 ART，且地址空间布局不受控制，所以不采用【推断】。

### 子进程限制

用 `app/probe` 在应用内启动 40 个子进程【实测】：

- 系统一次杀掉 9 个，剩 32 个；**被杀的包括最早的会话主进程**，整个 Windows 随之结束。应用显示了原因。
- 每个 Windows 进程是一个子进程，另加会话主进程、zygote、GPU、声音。`01-image.md` 记录 core 有 51 个自动启动服务，合并进程后仍可能接近 32。
- 解除方法：开发者选项“停止限制子进程”（Disable child process restrictions，Android 16 的设置中有），或
  `adb shell settings put global settings_enable_monitor_phantom_procs false`。设置后 41 个全部存活【实测】。
- 应用检测限制是否还在（读法取自 iDroid），在解压和失败画面上给出开发者选项的入口。
- 内核应尽量让服务共用 svchost 来控制数量；没有可靠的办法保证主进程和 zygote 不先被杀。

其它观察【实测】：子进程与应用同在 cgroup `/apps/uid_X/pid_Y`，强制停止应用时一起结束；子进程的 `oom_score_adj` 停在启动时的 0。

### targetSdk

选 **36**，minSdk 27。

- 28 会放开 `execve` 和 `execmod`，但 PocketNT 的做法不需要它们，而低 targetSdk 会带来安装警告，也可能被以后的系统拒绝。
- 36 起返回键必须用 `OnBackInvokedCallback`，已处理。

### Android 8.1 到 11

0.8.1 之前应用要求 Android 12。笔记和提交历史里都没有写原因，只是更旧的版本没有试过。这些版本的不同之处：

| | 版本 | 做法 |
|---|---|---|
| 应用可用的系统调用名单里没有 `membarrier` | 8、9【策略】 | 内核改为打断自己的各个线程（`barrier_in_all`，见 02-kernel）。内核和解包程序里的每一条 `svc` 都与 bionic 8.0 到 12 的名单比对过，它们真正调用的没有别的缺项。万一还有调用被 Android 拒绝，会以 `ENOSYS` 失败，日志里记一次 |
| 沙盒的其它规则 | 8 到 11【策略】 | 不用改：`nativeLibraryDir` 里的程序、数据目录里的代码、可执行的 memfd 都与 12 一样允许 |
| 查询主机名 | 接收整条 DNS 查询的命令 `resnsend` 从 10 开始有 | 之前用同一个套接字的旧命令 `getaddrinfo` 和 `gethostbyaddr`，所以只能回答地址和名字（`dns.cpp`）。链接进内核的 C 库帮不上忙：它去问 0.0.0.0【实测，8.1 和 9】 |
| 子进程限制 | 12 之前没有 | 不显示那一页 |
| 屏幕边缘的系统栏和摄像头 | 11 之前 | `Bars.kt` 里新旧两种写法并列。尺寸直接取自窗口，因为最外层的视图会把它们用掉【实测，9】 |
| 应用隐藏了的系统栏 | 10 及以前按主屏幕键会取消隐藏，8.1 上弹出键盘也会【实测，8.1 和 9】 | 被取消时，以及窗口回到前面时，再隐藏一次 |
| `windowLayoutInDisplayCutoutMode` 的 `always` | 9 和 10 会因此结束应用【读 `PhoneWindow` 源码】 | 那里用 `shortEdges`（`values-v30`） |
| 声音流的用途和内容类型、麦克风的来源 | AAudio 从 9 开始有 | 运行时查找；直接引用它们的库在 8.1 上加载不了 |
| 由几个文件组成的字体 | 10 开始有 | 之前只用 Windows 的一个文件，中文用 Android 自己的 |
| 询问是否设为主屏幕 | 10 开始有 | 之前打开系统设置里的那一页 |
| Wi-Fi 网络的名字和加密类型 | 12 起由网络自己给出 | 之前用 `getConnectionInfo()`，类型取自扫描列表 |
| 使用手机 GPU 的进程 | 13 开始有 | 与 12 相同：软件适配器 |
| 不用顶点缓冲区画图 | SwiftShader 4.1（11 及以前的虚拟机用的图形实现）这时什么也不画【实测】 | `w10m-screen` 用了一个缓冲区 |
| 更换密钥所需的第 3 版签名方案 | 9 开始有 | 发布的安装包只有这一种签名，所以 8.1 会拒绝：见 building.md |

没有包括 Android 8.0，因为没有可以试的环境。

运行过的内容【实测，8.1、9、10、11 各一台虚拟机，Linux 6.12】：首次启动到向导第一页；用已完成首次设置的盘进入“开始”屏幕，打开计算器、Notes+（用 Windows 的键盘）、闹钟和时钟，在 Browser+ 里打开一个 HTTPS 网页，Android 的按键，应用自己的各页和 Android 的键盘，设为主屏幕（8.1 上只走到 Android 的选择页），关机。这些虚拟机没有 SELinux，也没有 Android 的系统调用过滤器，所以由一个小程序通过属性 `wrap.run.w10m.app` 装上各版本的名单；SELinux 的规则只读过。没有试过：真机、比 6.12 旧的 Linux、摄像头、Wi-Fi，以及 8.1 和 9 上的声音（这两个虚拟机里的声音服务是空壳）。10 和 11 上有声音流在播放。内核自己的测试在 8.1、9、10、12 的名单下跑过；120 项中有 10 项在 10 和 12 上没有通过，在 12 上用改动之前的内核跑也同样没有通过，多数是因为测试盘缺文件。8.1 和 9 上另有几项缺虚拟机里的工具。

### PE 文件的对齐

内核若要直接映射文件，文件对齐必须是 4 KB【实测，core】：

| | 文件对齐 0x1000 | 0x200 |
|---|---|---|
| ARM32 | 1617 个，570 MB | 47 个，34 MB |
| ARM64 | 606 个，111 MB | **1690 个，853 MB** |

PocketNT 对 0x200 的文件另存一份按页对齐的副本（`<root>.images`）。全部用到时多占约 0.9 GB。

## 5. 应用骨架

| 文件 | 内容 |
|---|---|
| `Session.kt` | 状态：解压 → 启动 → 运行 / 失败 |
| `Windows.kt` | 解包器与内核进程、日志、清理残留进程 |
| `Link.kt` | PocketNT 会话协议（抽象套接字、memfd 帧、文本行） |
| `Screen.kt` | SurfaceView；把帧中变化的部分交给 `crates/w10m-screen` 画；触摸 |
| `MainActivity.kt` | Windows 的画面、它周围的页面、返回键（发送 `VK_BROWSER_BACK`） |
| `Panel.kt`、`Guide.kt` | 代替 Windows 显示的页面：进度、已关机、错误与重试；Android 的进程数限制 |
| `SettingsActivity.kt`、`Ask.kt` | 应用的设置和日志；对话框 |
| `Look.kt` | 以上各页的样子：Windows 10 Mobile 的尺寸、颜色、字体和控件（第 5.1 节） |
| `SessionService.kt` | 前台服务；通知里说明正在解压、恢复、更新，或 Windows 正在设置自己（这时没有“关机”按钮） |

无第三方 Java 依赖。内核文件名沿用 `libpocketnt.so`、`libpntgpu.so`、`libpntsound.so`，因为内核按这些名字寻找同伴。

```
# 1. 打包。发布的包（0.6 起）都用 --codec lzma，不写就是 cm：小 13%，但在手机上解包慢得多
cargo build --release --manifest-path crates/w10m-pack/Cargo.toml
crates/w10m-pack/target/release/w10m-pack pack work/rootfs/core work/pack/core.w10p --codec lzma --skip report.json,attributes.tsv,absent.tsv,security.tsv --attributes work/rootfs/core/attributes.tsv

# 2. 构建（解包器由 Gradle 调用 cargo 构建）
cd app
export ANDROID_HOME=<SDK 所在目录>
JAVA_HOME=$(/usr/libexec/java_home -v 21) ./gradlew assembleDebug assembleRelease
#    -Pw10m.pack=<包>        默认 work/pack/core.w10p
#    -Pw10m.kernel=<目录>    默认 work/build/kernel，内含 pocketnt、pntgpu
#    -Pw10m.suffix=.dev      另一个应用标识，可与正式的同时安装
#    -Pw10m.build=<目录>     另一个构建目录（再加 --project-cache-dir，两个人可以同时构建）

# 3. 安装；开发时可指定内核就绪后启动的程序（仅 debug 版）
adb install -r app/build/outputs/apk/debug/WinDroid-debug.apk
adb shell run-as run.w10m.app sh -c 'echo cmd.exe > files/start'
adb shell run-as run.w10m.app cat files/kernel.log
```

其它命令：`w10m-pack unpack | verify | info [--files]`；测试 `cargo test --release`；小镜像用 `--sample 32`。

`app/probe/build.sh screen` 构建另一个替身：它用会话协议发送测试图，并记录收到的输入。用它核对了颜色、行宽、位置、触摸坐标和按键，都正确【实测】。

**虚拟机的 GPU 有一个错误**：在 silidroid 虚拟机（Android 16）的 GPU 上一次性上传大位图或大纹理时，会从早若干页处取图，
导致画面错位（先前硬件画布看到早 4096 字节、改为 1440×2560 后早 8192 字节，单次整帧 `glTexImage2D`/`glTexSubImage2D`
则早 12,288 字节即 3 页，偏右 192 像素、偏下 2 行）。
`crates/w10m-screen` 现通过 EGL / OpenGL ES 3.0 呈现在固定 1440×2560 的表面上（由系统合成器缩放到视图，避免视图尺寸变化时
静止画面变糊）。画面送到 GPU 有两条路径，由 `GL_RENDERER` 决定。虚拟和软件 GPU（`renderer_uses_banded_upload`；虚拟机自称
“ANGLE (Apple, …”）上，先用 `glTexImage2D(..., NULL)` 分配或幽灵化（orphan）纹理存储，再对整帧和局部更新都按每次 128 行分段调用
`glTexSubImage2D` 上传（在虚拟机上逐像素准确【实测】），由 `highp` 片段着色器在 GPU 上完成 BGRA→RGBX 通道互换，
并设 `eglSwapInterval(0)`（由 DWM 经显示时钟控制节拍）。
在手机的 GPU 上，CPU 把已经互换红蓝的画面（NEON，整帧用非临时存储 `stnp`）直接写进三个 `AHardwareBuffer` 之一，它们经
`EGLImageKHR` 就是纹理，驱动不再自己复制一份。变化达到画面一半或更多时，整幅写进下一个缓冲；较小的变化写进上次画的那个缓冲，
先等它的原生栅栏（native fence）发出信号。栅栏不能省：去掉后 379 帧中有 89 帧混进了下一帧的像素（PowerVR，GPU 保持忙碌）【实测】；
驱动给不出栅栏时改用 `glFinish`。缓冲分配或锁定失败时，改用分段上传。
当 EGL/GLES 不可用时，自动回退到 CPU NEON `ANativeWindow_lock` 复制路径。
别的代码若在虚拟机里看到同样的错位，先怀疑大尺寸单次 GPU 上传。

**每帧的开销**（虚拟机，1440×2560，release 编译的本机库）【实测】：

| 做法 | 整幅变化 | 400×300 变化 |
|---|---|---|
| 更早：`copyPixels` 到 Bitmap，再用软件画布加颜色矩阵画 | 6.3–8.6 ms | 同左，总是整幅 |
| CPU 回退：`ANativeWindow_lock` 带脏矩形，NEON 换红蓝，只复制变化的部分 | 0.7–2.5 ms | 0.06–0.19 ms |
| 现在（虚拟机里）：EGL/GLES 3.0，128 行分段 `glTexSubImage2D` 上传 + `highp` 着色器 BGRA→RGBX | 5.2–6.0 ms（虚拟机） | 0.45 ms（虚拟机） |

- CPU 路径在测试虚拟机上等待空闲缓冲另需 40–50 ms，因为其显示固定为 20 Hz（`dumpsys SurfaceFlinger --latency` 报告周期 50 ms）。
  GL 路径使用 `eglSwapInterval(0)`，不在 VSync 阻塞，统计计数的是提交帧而非显示帧。来得比显示快的变化合并成一次。
- 虚拟机数据反映的是虚拟化 GPU 上传开销，不代表真机表现。在 Pixel 10（PowerVR，用这份代码每秒画 60 帧的测试程序）上，每帧耗费整个
  进程（含驱动线程）的 CPU 时间【实测】：整帧变化，分段上传 16.9 ms，`AHardwareBuffer` 7.3 ms；400×300 变化，5.2 和 3.0 ms。
  输出的像素相同。在 Adreno 750 上，作者测得整帧为 8.7 和 1.6 ms。
- 代价是内存：每个缓冲与画面一样大，1440×2560 时为 14.7 MB。第二、第三个只在整帧连续变化时才分配，但之后一直保留：比分段上传多
  29.5 MB【实测】。表面消失时全部释放，因此应用在后台时也不占用。
- 虚拟机里用改过的 `AHardwareBuffer` 画一次要 4 ms，与变化大小无关【实测】，所以那里用分段上传更好。
- 查看：`adb shell setprop log.tag.W10M.frames DEBUG`，日志每 2 秒一行。

应用启动时总是完整开机（`--boot`）；`files/start` 里的程序在开机之外另外启动，供开发用。

**在应用内开机**（2026-12-26，虚拟机，SELinux 关闭，子进程限制保持默认）【实测】：

| 项目 | 结果 |
|---|---|
| 首次启动 | LZMA 测试包，解压 7547 个文件用 7.4 秒（CM 包约 6 分钟），随后自动开机 |
| 服务 | 25 个运行，没有自动服务缺席，约 6 秒后稳定 |
| 三个门 | `WNF_OS_CRITICAL_BOOT_SERVICES_READY`、`WNF_UMGR_SIHOST_READY`、`WNF_DEVM_PROVISIONING_COMPLETE` 都由系统发布 |
| 进程数 | 首次开机采样到最多 23 个（含应用自己），没有被系统杀掉的 |
| 沙盒特有的失败 | 只看到一处：监听 135 端口被拒绝，没有看到后果 |
| dwm | 首次测试以 0x88980003 退出，与 adb shell 下相同。换上修复后的内核、补回 HWRPanel.dll、屏幕固定为 1440×2560 后，装入 131 个模块和 win32kbase.sys，停在“没有显示器” |


### 5.1 应用自己的页面与 Windows 一致

尺寸和颜色取自虚拟机里 Windows 自己的“设置”和对话框的截图，亮色、暗色都量过（宽 1080 像素时 1 epx = 3 像素）[实测]：

| 部分 | 数值 |
|---|---|
| 标题栏 | 48 epx，#171717 / #F2F2F2（暗 / 亮），图标 24，标题 15 半粗 |
| 列表行 | 64 epx，图标 32、强调色，标题 15，下面一行 13、60 % 不透明；按下时为文字颜色的 20 % |
| 按钮 | 32 epx，文字颜色的 20 %，无边框；按下时 40 %，并略微缩小 |
| 开关 | 44 × 20 epx，边框 2，圆点 10；打开时为强调色加白点；右侧写“开”或“关”，名称在上方 |
| 对话框 | 与屏幕同宽、居中，#393939 / #E6E6E6，1 epx 强调色边框，两个等宽按钮 |
| 底栏 | 48 epx，#000000 / #CCCCCC |

- **颜色**：Windows 存在 `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Control Panel\Theme`：`CurrentTheme`（0 亮、1 暗）、`CurrentAccent`，
  具体颜色在 `Themes\<主题>\Accents\<n>\Color`。内核在启动时以及那里的值被设置时读取（`nt/colors.cpp`），会话主机用一行
  `t <亮> <强调色>` 告诉应用。应用保存最后一次的结果，因为它的页面多半在 Windows 关着时才看得到。第一次收到之前用暗色加蓝色，
  也就是镜像自己的默认值。在 Windows 的“设置”里改动后，应用立即跟着变【实测】。
- **字体**：Segoe UI 和微软雅黑属于微软，APK 里没有。应用从已安装的盘（`Windows\Fonts`）读取；还没有盘时用 Android 的字体。
- **图标**是我们自己画的。
- 返回和开始旁边没有搜索键：对应的 `VK_BROWSER_SEARCH` 在这里不起作用（`08-input.md`）。

## 6. 还没有证实的

必须在开启 SELinux 的真机上确认。`app/probe` 就是为此写的：它代替内核运行，把每一项的结果写进日志。

```
app/probe/build.sh && cd app && gradle installDebug -Pw10m.kernel=work/build/probe
```

| 项目 | 虚拟机结果 | 为什么不算数 |
|---|---|---|
| 从 `nativeLibraryDir` 执行 | 可以 | SELinux 关闭 |
| 映射数据目录中的代码、匿名可执行内存、memfd 双映射 | 可以 | 同上 |
| `execmod`、执行数据目录中的文件 | **可以，真机应当失败** | 同上 |
| 内核用到的系统调用 | 可以 | 没有 seccomp 过滤器。`futex_waitv` 不在公共允许表中，不要使用 |
| `user.nt.attributes` 扩展属性 | 可以 | 真机可能使用 f2fs |

PocketNT 声称在免 root 真机上工作，用的是同一组机制，这是间接证据。

另外：

- 解压时间没有在真机上测过。每线程受内存延迟限制，大小核混用时可能明显慢于虚拟机的 325 s【推断】。发热降频也没有测。
- 多点触摸用 `T` 行发送（格式见 `08-input.md`），在虚拟机里用原始事件注入两根手指核对过【实测】。
- 显示速度只在 20 Hz 的虚拟机里测过，真机上 60 Hz 时的等待时间没有测。
- Android 17 的策略没有检查。

## 7. 没有完成的首次启动，与系统更新

两件事都由解包器做，应用在每次开机前运行它，并显示它说的内容。

### 7.1 事实

在已开过机的盘上，用包的索引逐个文件对照【实测】：

- Windows **没有改写任何一个包里的文件**。它新建约 200 个文件（89 MB，大部分是应用框架和数据库），删掉 31 个（在 `C:\Data\ProgramData` 下，安装应用时用过的）。
- 被删的 31 个文件在 `C:\ProgramData` 下各有一份相同的，所以恢复它们不需要解压。
- 注册表的改动全在 `POCKETNT.JOURNAL`。它按路径记录操作，每次启动时叠加在 hive 上，因此换掉 hive 后它仍然有效。
- 首次启动的日志与 hive 重叠很少：SYSTEM 中 21 个值、SOFTWARE 中 33 个值在两边都有，其中 9 个内容相同，不是真的改动。
  用两个相隔 5 小时的镜像比较，镜像改了 886 个值，与日志冲突的只有 1 个。
- 重新生成账户时引导密钥随之改变（`01-image.md` 第 6 节）。日志和 SAM、SECURITY 的内容都用旧密钥加密：只换 SYSTEM 而不保留旧密钥，lsass 起来后系统就反复重启，到不了外壳【实测】。

### 7.2 系统自己的更新方式，以及为什么不用

真机更新时由另一套系统（UpdateOS）把新组件写进 `C:` 和 hive，`C:\Data` 不动；下次启动由 `DataMigrationManager.exe` 依次运行迁移程序，
它们登记在 `DataMigrationFramework\MigratorManifests`【静态，读字符串】。

这里不用它：UpdateOS 和组件服务栈不在盘上，core 连管理器和 `Windows\Migrators` 也没有；而且它是为两个 Windows 版本之间的升级准备的。
我们的更新永远是同一个 15254，只是取舍和配置变了。但采用它的结果：**更新改过的系统内容以新的为准，其余保持原样，`C:\Data` 不动。**

### 7.3 规则：三方比较

“旧”是当前盘所用的包（安装时把它的索引存为 `.w10m-index`），“新”是应用带来的包，“现”是盘上的文件。

| 旧 → 新 | 盘上的文件 | 结果 |
|---|---|---|
| 没有变 | 任何情况，包括被 Windows 删掉 | 不碰 |
| 变了或新增 | 与旧的相同，或不在 | 换成新的 |
| 变了或新增 | 被 Windows 改过，或是它自己建的同名文件 | `C:\Data`、`C:\Users` 下留现有的，其它地方换成新的 |
| 去掉了 | 与旧的相同 | 删除 |
| 去掉了 | 被 Windows 改过 | 留着 |
| 去掉了一个应用的文件夹（里面有 `AppxManifest.xml`，不在 `C:\Data`、`C:\Users` 下） | 任何情况 | 整个删除，连同 Windows 放进去的 `microsoft.system.package.metadata`：只要清单还在，Windows 就认为应用还在。应用数据库里的登记不会因此去掉 |

Windows 自己建的文件不在任何一个包里，所以总是留下。用户数据因此不需要按目录列出来，名单也不会过时。

例外，总是留现有的：

- `config\SAM` 和 `config\SECURITY`，以及引导密钥。密钥在 SYSTEM 的四个键的类名里，新旧不同时，把旧的写进日志。
- 日志里装载过的 hive（`Data\Users\DefApps\NTUSER.DAT` 等）。内核凭文件头、大小和时间认出它们，换掉文件，其中的用户设置就不再生效。

**注册表**：hive 换成新的，日志留下，只去掉这些记录：值在新旧 hive 中不同，并且日志写的与旧 hive 相同（不是真的改动），或者在 `Services` 下（启动方式由镜像决定，手机上没有修改它的界面）。
其它冲突以日志为准，用户的设置不会丢。
所以镜像里改的 HKLM 值会到达已经在用的盘，不需要另外的名单或版本号，内核也不用参与。

**到不了已经在用的盘的**：

- **HKCU 的值**：用户的 hive（`NTUSER.DAT`、`UsrClass.dat`）在日志里装载过，总是留现有的。镜像改了里面的值，只有新盘才有。目前没有这样的需要。
- **新的预装应用、框架**：文件会到，但不会自动登记，见下面“应用数据库”。

更新要重新产生的：

- `c.images`：内核按 inode 和 ctime 核对，换过的文件会自动重做。
- 按“时间 + 大小”判断的缓存（字体等）：换过的文件时间改为更新的时间，不再用包的统一时间。
- 应用数据库：框架、应用包或 `provxml` 改变后，已安装的手机不会自动重新登记，因为 `PhoneProvisioner\ColdBootDone` 已置位。**未解决**。

### 7.4 修复

首次启动被中断时，盘恢复到包的状态。条件只写在一处（`Windows.kt` 的 `firstStart`），现在是“有 `POCKETNT.JOURNAL` 而没有 `POCKETNT.SETUP`”。
之后 `AppPreInstaller.exe` 还要装几分钟应用，那时用户可能已经在向导里做了设置，所以整盘恢复只用于这个条件，装应用中途被杀另行处理，**未解决**。
因此 `POCKETNT.SETUP` 应当留在现在的时刻，应用装完另用一个标记。若把它推迟到装完应用，装应用时被杀就会丢掉用户在向导里的设置。
内核在应用装完时写下 `POCKETNT.APPS`；在那之前应用算作“正在设置”（`settingUp`）：持有唤醒锁，通知请用户不要结束应用。标记一直不来时，最多等 10 分钟。

1. 读一遍所有文件，比较大小和 CRC-32。不用修改时间判断：程序可以改它。
2. 不在包里的都删除；缺的和不同的先从盘上内容相同的完好文件复制，没有的才解压所在的块。

没有 `.w10m-index` 的旧安装遇到新的包时也这样处理。

### 7.5 中断

新文件先放在 `<目录>.part`，盘保持原样。全部写完并落盘后写下 `.commit` 清单，然后才改名、删除。此后中断的话，下次运行先把清单做完，不需要包。
内核只在解包器成功结束后启动，所以看不到一半的状态。

### 7.6 实测

虚拟机，6 核，应用内完整开机，包为当前镜像（7550 个文件，2.02 GB）。文件多在页缓存里，冷读没有测。

| 情况 | 结果 |
|---|---|
| 首次开机约 5 秒后强制停止，再打开 | 识别出来；删除 196 项，不需要解压任何块，1.1 秒；随后正常开机到向导 |
| 同上，另外删掉一个字体（CM 包），恢复中途再强制停止一次 | 再打开后做完：复制 31 个文件，解压 1 块（从头解），26 秒 |
| 更新到另一个镜像（CM 包）：SYSTEM、SOFTWARE、SAM、SECURITY 和引导密钥不同，多一个、少一个文件 | 解压 2 块，18.5 秒。向导停在更新前的那一页，用户的文件和 `HKLM\SOFTWARE` 中的值都在，SAM 和 SECURITY 未动 |
| 更新回来，3 秒时强制停止 | 再打开后做完，18.6 秒，用户的文件还在 |
| 通知 | 设置期间没有“关机”按钮；到时间后在后台自动换成平常的通知 |

2026-12-27，另一台虚拟机，4 核，用解包器和内核，不经过应用。从 0.6 的包更新到服务分组不同的镜像（只有 SYSTEM 和 SOFTWARE 两个文件不同），逐个文件比较 SHA-256：

| 情况 | 结果 |
|---|---|
| 首次启动和装应用都已完成的盘，停在向导 | 2.2 秒。新的分组生效，133 个包、91 个应用都在，没有新的拒绝 |
| 已进入 Start 的盘（调试盘），更新前用 `reg` 把 `ActivateTimeout` 改成 25000 | 2.5 秒。这个值仍是 25000（镜像是 40000）；新的 `EmAckTimout` 和分组都到了；磁贴还在，七个系统应用都能打开 |
| 在 0.05 到 1.7 秒之间的 8 个时刻各用 SIGKILL 结束一次；同一个盘连续结束 15 次；在 `.commit` 清单已写好、文件还没换时结束 3 次 | 再运行一次后，17402 个文件都与没有中断的更新相同 |
| 只剩 15 MB 空间 | 解包器拒绝：`not enough space: 15 MB are free, 134 MB are needed`，盘一个字节也没有变；有空间后再运行，结果相同。应用会显示这句话，不启动 Windows【代码，没有在应用里试】 |

没有测：真机；应用包或框架改变的更新；在应用里更新已进入 Start 的盘；Android 因内存不足结束应用（只测了强制停止）。
