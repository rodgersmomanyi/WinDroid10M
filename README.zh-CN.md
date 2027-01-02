<p align="center">
  <img src="assets/icon.svg" alt="WinDroid 图标：蓝底上的四块白色方格" width="96" height="96">
</p>

<h1 align="center">WinDroid</h1>

<p align="center">
  在普通的安卓应用里，直接运行未经改动的 Windows 10 Mobile。<br>
  不需要 root，不用虚拟机，ARM64 代码直接在处理器上运行。
</p>

<p align="center">
  <a href="README.md">English</a> ·
  <b>简体中文</b> ·
  <a href="docs/building.md">构建</a> ·
  <a href="KNOWN-ISSUES.md">已知问题</a> ·
  <a href="CHANGELOG.md">更新记录</a>
</p>

---

WinDroid 在安卓手机上启动 ARM64 版的 Windows 10 Mobile（版本 10.0.15254）：从第一个系统服务，到“开始”屏幕、设置和应用。
微软的程序原样运行，直接跑在手机的处理器上。被替换的只有它们下面的那一层：一个用户态的 NT 内核，
由 [PocketNT](https://github.com/everettjf/PocketNT) 派生而来，在应用的沙盒里回答它们的系统调用。

> **开发中，供学习研究。** 还有不少毛病。首次启动时，WinDroid 会自动下载 Windows 10 Mobile 系统镜像（`windows.w10p`），
> 也可以自行制作后从本地导入，见 [Windows 镜像](docs/windows-image.md)（英文）。
>
> **感谢 Everett 的 [PocketNT](https://github.com/everettjf/PocketNT)。** WinDroid 的内核是它的修改版，没有 PocketNT 就没有 WinDroid。

## 演示

<p align="center">
  <a href="https://www.youtube.com/watch?v=oISihAvO2KA">
    <img src="assets/demo.jpg" alt="视频：Windows 10 Mobile 在安卓应用里启动，然后是开始屏幕、设置和应用" width="600">
  </a>
</p>

<p align="center">
  <a href="https://www.youtube.com/watch?v=oISihAvO2KA">在 YouTube 上观看视频</a> · 在 Android 16 虚拟机上录制
</p>

| 开始屏幕 | 所有应用 | 设置 |
| --- | --- | --- |
| <img src="assets/start.jpg" alt="带磁贴的开始屏幕" width="240"> | <img src="assets/apps.jpg" alt="所有应用的列表" width="240"> | <img src="assets/settings.jpg" alt="Windows 的设置" width="240"> |

| 文件资源管理器 | 照片+ | 计算器+ |
| --- | --- | --- |
| <img src="assets/explorer.jpg" alt="文件资源管理器" width="240"> | <img src="assets/photos.jpg" alt="本项目的照片应用" width="240"> | <img src="assets/calculator.jpg" alt="本项目的计算器" width="240"> |

## 能用什么

| 方面 | 现状 |
| --- | --- |
| **系统** | 系统服务、账户、`lsass`、COM 与 RPC、首次设置向导；微软自己的外壳：开始屏幕、应用列表、任务切换器、触摸键盘；英文和简体中文 |
| **内置与预装商店应用** | 系统原生 **Microsoft Edge** 浏览器及大多数内置和预装微软商店应用均已支持直接打开运行：设置、文件资源管理器、存储、Cortana、闹钟和时钟、计算器、照片、Word、Excel、PowerPoint、OneNote、Outlook 邮件和日历、Groove 音乐、电影和电视、地图、消息、人脉、电话（虚拟无 SIM 线路）、语音录音机、电子钱包、Xbox、View 3D Preview、提示、Skype、天气、资讯、财经、应用商店等；预装占位版（stub）应用会在首次开机配置时自动升级为完整离线包 |
| **本项目的应用** | 计算器+、照片+、记事本+、时钟+、相机+、浏览器+：[`apps/`](apps) 里的轻量原生 ARM64 配套应用；开始屏幕上的 App Settings 用来打开 WinDroid 的设置 |
| **你自己的应用** | 支持安装 ARM64 / ARM32 / Neutral 架构的 `.appx`、`.appxbundle`、`.msix`、`.msixbundle`、`.xap`、`.cer` 和 `.zip`（支持**无签名**与 **Debug 签名**应用）：在安卓里直接点击安装包即可唤起 WinDroid 安装，也可在**设置 → 文件互传与 Windows 应用安装**、内置**网页设备门户**或 Windows 文件资源管理器中安装 |
| **Android 应用** | 可以让手机上的应用出现在 Windows 的应用列表和开始屏幕里，图标是 Windows 风格，点按后由 Android 打开；WinDroid 也可以做手机的主屏幕（**设置 → Android 应用**，默认关闭） |
| **ARM32 程序** | 通过指令翻译运行（[dynarmic](kernel/third_party/dynarmic)），只有这一种情况会翻译指令 |
| **图形** | 微软的合成器和 Direct3D，用它自带的软件渲染（WARP）；开始屏幕可以改由手机显卡经 Vulkan 绘制，默认关闭 |
| **手机与文件互传** | 触摸、按键、网络、声音、振动、相机、电量、时区；通过**设置 → 文件互传与 Windows 应用安装 → 文件互传**、安卓系统分享菜单、安卓“文件”应用或内置**网页设备门户**（`http://<ip>:8080`）轻松在 Android 与 Windows 之间双向互传文件 |
| **镜像与更新** | 自动下载系统镜像，也可以导入本地 `.w10p` 文件；更新镜像后文件和设置保留 |
| **运行** | 切到后台继续运行，从通知里正常关机 |

**不能用的：** 微软已停止服务的 Windows 10 Mobile 在线功能（如登录微软账号、从应用商店在线下载新应用、OneDrive 云同步等依赖已下线服务器的功能）。
电话、短信、蓝牙和 NFC 不在目标之内。完整列表见 [KNOWN-ISSUES.md](KNOWN-ISSUES.md)（英文）。

## 原理

Windows 10 Mobile 和安卓手机同为 arm64 架构，所以只需要替换内核。

- **真实的进程。** 每个 Windows 进程都是应用沙盒里的一个 Linux 进程，它们共用的内核状态放在共享内存里。
- **系统调用。** Windows 代码里的每条 `svc` 指令会触发一个信号，由同一进程内的内核回答。调用号从 Windows 自己的 DLL 里读取。
- **微软的外壳。** 这个系统的状态栏、导航栏和开始屏幕都属于 `dwm.exe`，所以它原样运行。
- **设备。** 手机的屏幕、触摸、扬声器、相机和电池，以 Windows 自己的设备的形式交给它。

详细设计见 [docs/DESIGN.zh-CN.md](docs/DESIGN.zh-CN.md) 和 [docs/research](docs/research)（中文版是其中的 `*.zh-CN.md`），概览见 [docs/architecture.md](docs/architecture.md)（英文）。

## 要求

| | |
| --- | --- |
| **手机** | arm64，Android 9 或更高；Android 8.1 需要自己构建安装包。Android 8.1 到 11 [只在虚拟机里试过](KNOWN-ISSUES.md#phones) |
| **内存页** | 4 KB。16 KB 内存页的手机不能运行 Windows，应用启动时会说明 |
| **剩余空间** | 约 4–5 GB：Windows 解包后占约 2.6 GB，下载和解包期间 `windows.w10p` 镜像包另占约 0.65 GB |
| **安卓的一项设置** | 开发者选项里的“停止限制子进程”。应用会带你过去；不打开也能用，只是同时能开的应用少一些 |
| **Windows 镜像** | Windows 10 Mobile 10.0.15254 ARM64 镜像（`windows.w10p`）：应用会自动下载，也可以自行制作后从本地导入（[制作方法](docs/windows-image.md)） |

## 开始使用

1. 从 [发布页](../../releases)下载安装 APK（也可从 [APK 工作流](../../actions/workflows/apk.yml)获取构建产物，或按 [docs/building.md](docs/building.md) 自行构建）。
2. 打开 WinDroid，按引导解除安卓的子进程限制（推荐开启，可同时运行更多应用）。
3. 点击应用内的**下载**按钮，WinDroid 会自动下载系统镜像；也可以选择自行制作并复制到手机的本地 `windows.w10p` 文件（[docs/windows-image.md](docs/windows-image.md)）。
4. 等待一到三分钟让 Windows 启动并完成首次初始化（语言、地区和微软许可条款）；首次配置完成后，`W10MApps` 会自动安装本项目配套应用，并将预装商店占位应用升级为完整版。

操作和普通手机一样。屏幕底部是返回、开始、搜索三个键，长按返回键显示打开的应用。安卓通知里的“关机”会正常关闭 Windows。

### 文件互传与安装 Windows 应用

- **WinDroid 自己的设置**：齿轮按钮在 Windows 底部栏里、搜索键的右边。Windows 启动后它显示 5 秒；之后点一下那个位置，它会出现 3 秒，再点它就打开设置。它跟着底部栏一起出现和消失（在底部栏上往上滑可隐藏，从屏幕底边往上滑可恢复）。
- **双向文件互传**：打开**设置 → 文件互传与 Windows 应用安装 → 文件互传**（或长按桌面 WinDroid 图标）即可浏览 Windows 的 `Downloads`、`Documents`、`Pictures`、`Videos`、`Music` 及 `C:\`，一键从 Android 导入文件/文件夹，或将 Windows 文件保存到 Android 的 `Downloads/WinDroid/` 或分享给其他安卓应用。也可在任意安卓应用中通过“分享”直接发送到 WinDroid。
- **安装应用（`.appx` / `.appxbundle` / `.msix` / `.msixbundle` / `.xap` / `.cer` / `.zip`）**：在安卓文件管理器中直接点击安装包（或分享给 WinDroid），或在**设置 → 文件互传与 Windows 应用安装**中选择安装包。支持正式签名、Debug 签名和无签名应用（自动开发者模式注册），自动适配高版本 `MinVersion`，自动提取 `.zip` 发布包中的依赖与证书，并把 `.xap`（Windows Phone 7 和 8，包括 Silverlight 和 XNA）转换成 Windows 能登记的包。带有商店版权保护的文件无法安装；Windows 最多允许 20 个商店以外的应用，包括 WinDroid 自带的。
- **网页设备门户**：在**设置 → 文件互传与 Windows 应用安装**或**文件互传**中开启**网页设备门户**，即可通过局域网电脑浏览器（`http://<手机IP>:8080`）或 Windows 内置的 Edge 浏览器（`http://127.0.0.1:8080`）上传下载文件及远程安装 Windows 应用。

## 安全

Windows 10 Mobile 已经多年没有安全更新。它的程序只有这个安卓应用的权限，但在 Windows 内部，它自己的权限边界只实现了一部分。
不要用它登录账号、输入密码，或打开不信任的网页。见 [SECURITY.md](SECURITY.md)（英文）。

## 仓库结构

| 目录 | 内容 | 语言 |
| --- | --- | --- |
| [`kernel/`](kernel) | 用户态 NT 内核，图形、声音、相机、Wi-Fi 的驱动，以及测试 | C++、C |
| [`app/`](app) | 安卓应用 | Kotlin |
| [`crates/`](crates) | `w10m-image` 组装系统盘，`w10m-pack` 打包和解包，以及屏幕、声音、相机的本机部分 | Rust |
| [`apps/`](apps) | 本项目运行在 Windows 里的程序 | C++ |
| [`provision/`](provision) | 记录首次启动的工具 | C、shell |
| [`scripts/`](scripts) | 镜像构建与发布、签名、检查 | shell |

## 致谢

- [PocketNT](https://github.com/everettjf/PocketNT)（作者 Everett）：`kernel/` 是它的修改版。没有它就没有 WinDroid。
- [iDroid](https://github.com/tiann/iDroid)：用同样的办法在安卓上运行 iOS，本项目的思路和工程配置都参考了它。
- [dynarmic](https://github.com/Vita3K/dynarmic) 及其依赖（ARM32 代码），[zlib](https://zlib.net) 和 [liblzma](https://tukaani.org/xz/)（打包）。各自的协议见 [THIRD-PARTY.md](THIRD-PARTY.md)。

## 法律说明

本仓库和 APK 不含微软的代码和文件。Windows 是微软的软件，适用微软的许可条款：你是否有权使用这些文件、是否遵守这些条款，
由你自己负责。

WinDroid 是独立项目，与微软、谷歌没有关系，也没有得到它们的认可。Windows 是微软公司的商标，Android 是 Google LLC 的商标。

## 开源协议

[GNU 通用公共许可证第 3 版](LICENSE)，与内核所派生的 PocketNT 相同。发布基于 WinDroid 的作品时，必须使用同一协议并提供源代码。
第三方代码保留各自的协议（[THIRD-PARTY.md](THIRD-PARTY.md)）。
