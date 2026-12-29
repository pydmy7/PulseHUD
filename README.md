# PulseHUD

PulseHUD 在屏幕右上角显示一行白色的 **FPS 60**。窗口背景透明，鼠标可以穿透。当前只显示帧率，采样不足时显示 `FPS N/A`。

![PulseHUD 在 Windows 上显示 60 FPS 的实测截图](assets/preview.png)

## 快速开始

| 平台 | 运行方式 | 适用范围 |
| --- | --- | --- |
| Windows | 双击 `PulseHUD.exe` | 默认跟踪前台应用，支持通过 PID 指定进程 |
| Linux | `./PulseHUD -- ./game` | X11 或 XWayland 桌面，游戏通过 Vulkan Loader 呈现 |
| macOS | `sh pulsehud-metal.sh /Applications/Game.app` | 使用系统 Metal HUD，样式与可用选项取决于系统版本 |
| macOS | `./PulseHUD -- ./game` | Cocoa 浮层，目标通过 Vulkan Loader 使用 MoltenVK。尚待实机验证 |

### Windows

建议在 64 位 Windows 上使用 x64 包。解压后直接运行，切换到游戏窗口，等待约一秒。PulseHUD 使用系统的呈现事件，采集路径不依赖 NVIDIA App 或指定品牌的显卡。运行时无需安装 Vulkan SDK。

**浏览器视频**。将正在播放视频的 Chrome 或 Edge 窗口置于前台。PulseHUD 会查找该浏览器的 GPU 子进程，找不到时继续跟踪原窗口进程。多个标签页和窗口可能共享同一 GPU 进程，读数表示浏览器最活跃交换链的呈现频率，可能与视频文件的帧率不同。手动指定 `--pid` 时始终使用指定进程。

- 按 **Ctrl + Shift + F10** 或左键单击托盘图标即可隐藏或显示。若快捷键被占用，可直接用托盘。
- 右键单击托盘图标可以下移一行或退出。再次启动会显示已有的浮层。
- 浮层跟随前台窗口所在的显示器，并适配 DPI。独占全屏可能遮挡桌面浮层，建议使用无边框窗口。

```powershell
.\PulseHUD.exe
.\PulseHUD.exe --pid 1234
.\PulseHUD.exe --gdi
.\PulseHUD.exe --local
```

`--pid` 指定游戏进程，切换窗口后仍然采集该进程。PID 必须为 1 至 4294967295 的十进制整数。缺值、重复指定 PID 或未知参数都会提示用法并以退出码 2 结束。`--gdi` 强制使用 GDI+ 绘制。`--local` 跳过共享服务，直接使用内置 ETW 采集器。各选项可以组合，更改参数前先退出已有实例。

默认先尝试已安装、版本兼容的 [PresentMon](https://github.com/GameTechDev/PresentMon) 共享服务。服务不可用、重连失败或连续三次采集失败时，自动切换到内置 PresentData。目标正常退出或暂时没有新帧时可继续显示 `N/A`。启动时若 Windows 拒绝本地 ETW 会话，程序会尝试请求管理员权限。运行中若无法恢复采集，程序会提示重启。

### Linux 和 macOS

将 `PulseHUD`、`VkLayer_PulseHUD.json` 和 `libPulseHUDLayer.so`（macOS 为 `.dylib`）留在同一目录。从终端启动游戏本体，`--` 之后的参数原样传给游戏。

```sh
./PulseHUD -- vkcube
./PulseHUD --lower -- ./game --fullscreen
```

`--lower` 将浮层下移一行。程序只向本次启动的子进程传入 Vulkan 层配置，游戏退出时会话结束。启动器若提前退出、清除环境或关闭继承的文件描述符，采集可能中断。Linux 尚无原生 Wayland 浮层，合成器可能限制 XWayland 窗口置顶。此路径不能自动采集任意 OpenGL 应用。

macOS 的 Metal 游戏可以用 `./PulseHUD --metal -- /Applications/Game.app`，也可直接运行随附的 `pulsehud-metal.sh`。两者都为目标设置 `MTL_HUD_ELEMENTS=fps` 和 `MTL_HUD_ALIGNMENT=topright`，通过 [Apple Metal 性能 HUD](https://developer.apple.com/documentation/xcode/customizing-metal-performance-hud) 显示。脚本可以单独使用。直接链接 MoltenVK 的程序会绕过 Vulkan Loader，无法通过显式层采集。

如果可以修改目标应用，使用 `./PulseHUD --native -- ./game` 并在成功呈现后调用 `FrameSender.h` 中的 `pulseSendFrame(swapChainId)`。Metal 应用也可通过 `MetalCapture.h` 在提交呈现前调用一次 `pulseTrackDrawable(drawable)`。这条路径仍使用 PulseHUD 的 Vulkan 渲染器。

## 架构

### 跨平台分层

PulseHUD 沿用最初 FPS Only 方案的四层划分。下面是各层的职责和长期扩展方向，实际 CMake 目标与源码目录见后文。

```text
PulseHUD
├── Core                       统一核心
│   ├── FrameRate              帧率计算与数据过期
│   └── Config                 项目配置与运行参数
├── Renderer                   统一渲染
│   ├── ImGui                  FPS 文字与布局，预留设置界面
│   └── Vulkan                 跨平台离屏绘制
├── Capture                    帧率采集
│   ├── PresentMon             Windows 呈现事件
│   ├── VulkanLayer            Vulkan 交换链呈现事件
│   └── Metal                  macOS 原生呈现回调
└── Platform                   系统适配
    ├── Windows                Win32 分层窗口、托盘与快捷键
    ├── Linux                  X11 / XWayland 透明窗口
    └── macOS                  Cocoa 浮层与 Metal HUD 启动入口
```

| 逻辑层 | 当前实现 | 边界与后续计划 |
| --- | --- | --- |
| Core | `src/PulseCore/FrameRate.h`、`config/config.h.in` | 核心只处理时间戳与读数。当前配置头提供构建信息，运行参数仍由各平台解析，统一的运行时 Config 属于后续规划。 |
| Renderer | `src/PulseCore/Hud.cpp`、`Hud.h` | 使用 Dear ImGui 和 Vulkan 生成透明像素。当前与核心同属 `PulseCore` 目标，设置界面尚未实现。 |
| Capture | `src/PresentMonCapture/`、`src/PulseHUDLayer/`、`src/PulseHUD/macos/MetalCapture.h` | 各采集器取得呈现时间戳。Linux 和 macOS 通过 `FrameSender.h` 与 `Session.cpp` 传递事件。Metal 回调需要目标应用主动接入。 |
| Platform | `src/PulseHUD/windows/`、`linux/`、`macos/` | 负责窗口、屏幕定位、输入穿透与进程生命周期。macOS 的 `--metal` 直接使用系统 HUD，独立于共享渲染器。 |

### 依赖选型

- **Dear ImGui** 负责 FPS 文字与布局，后续设置界面可复用同一套 UI。
- **Vulkan SDK** 提供构建所需的 Vulkan 头文件。`volk` 在运行时加载 Vulkan。HUD 的 Vulkan 绘制与被测应用的图形 API 相互独立。
- **PresentMon** 用于 Windows 上跨图形 API 的帧率采集，支持共享服务和内置 ETW 两条路径。
- **NoGraphicsAPI** 是图形抽象层的设计参考，当前工程没有链接或编译它。

### 数据流

采集和绘制分开。Windows 从系统读取事件，Linux 和 macOS 从目标应用接收时间戳。三端共用帧率计算、文字布局与离屏绘制，各自负责窗口合成。

```mermaid
flowchart TD
    W[Windows 前台窗口] --> T[PresentationTarget 选择窗口进程或浏览器 GPU 进程]
    T --> P[PresentMon 共享服务或本地 ETW]
    PID[手动指定 PID] --> P
    G[由 PulseHUD 启动的 Vulkan 应用] --> L[PulseHUDLayer]
    A[接入 FrameSender 的应用] --> S[Session 私有数据报通道]
    L --> S
    P --> F[FrameRate 按交换链统计]
    S --> F
    F --> H[Hud · Dear ImGui + Vulkan]
    H --> B[预乘 Alpha 的 BGRA 像素]
    B --> WIN[Win32 分层窗口]
    B --> X[X11 透明窗口]
    B --> C[Cocoa NSPanel]
    F --> D[Windows GDI+ 备用绘制]
    D --> WIN
    M[macOS --metal 或独立脚本] --> N[系统 Metal HUD]
```

1. **采集**。Windows 的 `PresentMonCapture` 为目标进程取得 QPC 时间戳，切换进程时清空历史。Unix 上的 `PulseHUDLayer` 在 `vkQueuePresentKHR` 返回后按交换链处理成功或 `VK_SUBOPTIMAL_KHR` 的结果。`Session` 按进程和交换链区分事件，使用单调时钟。数据报以非阻塞方式发送，通道拥塞时可能丢样。
2. **计算**。`FrameRate` 丢弃重复和乱序时间戳，按最近约一秒内的帧间隔数除以经过的秒数，再四舍五入。多条交换链取有效样本最多的一条，避免把视频或副窗口的帧数相加。样本跨度不足 100 毫秒或空闲超过 1.5 秒时显示 `N/A`。读数反映应用呈现频率，可能与屏幕刷新率、实际显示帧数不同。
3. **绘制**。每 200 毫秒检查一次读数。`Hud` 缓存整数帧率和缩放比例，只在变化时重绘一小块透明纹理。渲染器无需创建自己的交换链。平台窗口通过 `std::span` 读取像素。Windows 的 Vulkan 初始化或绘制失败时自动回退到 GDI+。

以后添加其他指标时，可给每个指标提供独立的采集和统计逻辑，再让 `Hud` 接收包含各项读数的快照。当前 `Hud` 只接收 FPS 和缩放比例。

## 工程结构

沿用 `Template` 的顶层 CMake、分目标目录和 PowerShell 入口。每个目标由所在目录的 `CMakeLists.txt` 管理。

```text
PulseHUD/
├── CMakeLists.txt          项目版本、目标组织、安装与 CPack
├── CMakePresets.json       各平台的配置、构建和测试预设
├── make.ps1                Windows 默认构建入口
├── assets/                 图标和实测截图
├── cmake/                  编译选项、生成版本头、导出目标路径
├── config/                 config.h.in
├── external/               Vulkan 头文件查找、imgui、volk、PresentMon
├── scripts/                初始化 Windows 工具链与读取目标路径
├── src/
│   ├── PulseCore/          帧率计算、渲染器、Unix 子进程会话
│   ├── PresentMonCapture/  Windows 共享服务及 ETW 适配器
│   ├── PulseHUDLayer/      Vulkan 显式层和清单模板
│   └── PulseHUD/           windows、linux、macos 程序入口和浮层
└── tests/                  Core、Session、Windows
```

## 从源码构建

`make.ps1` 只用于 Windows。Linux 和 macOS 直接使用下方对应的 CMake 预设。获取完整源码后，无需额外克隆 Dear ImGui、volk、PresentMon 或 NoGraphicsAPI，也无需初始化 Git 子模块。

所有预设均使用 **clang++、C++26 和 Ninja Multi-Config**。需要 CMake 3.28 或更新版本、Ninja、支持 `-std=c++26` 的 Clang 及 Vulkan 头文件。C++ 标准为必需项，关闭编译器扩展。项目自带所用版本的 Dear ImGui、volk 和 PresentMon 源码，第三方许可见 `external/` 和发行包的 `licenses/`。

CMake 自动检测 `ccache`。找到后会为尚未指定启动器的编译器启用缓存，并打印启动器路径。未安装时仍可正常编译。运行 `ccache -s` 查看缓存统计。

`CMAKE_EXPORT_COMPILE_COMMANDS` 默认开启。配置后，`build/<预设>/compile_commands.json` 包含 Debug、Release 和 RelWithDebInfo 的编译命令。clangd 的 `--compile-commands-dir` 可指向该目录。切换配置时复用同一构建目录，输出位于 `build/<预设>/PulseHUD/<配置>/`。

### Windows

安装 LLVM、Visual Studio C++ 桌面开发工具、Windows SDK 和 Vulkan SDK。PowerShell 脚本通过 `vswhere` 查找 C++ 工具链，为 `clang++` 提供 MSVC 兼容的头文件、库和链接工具。

```powershell
./make.ps1 -target PulseHUD
./make.ps1 -test -package
./make.ps1 -config Debug -test
./make.ps1 -target PulseHUD -noRun
./make.ps1 -preset clang-x86 -test -package
```

`./make.ps1 -target PulseHUD` 编译后使用 `cmake -E time` 直接运行程序，终端等待该进程退出。按 **Ctrl+C** 可结束本次启动的进程，也可以从托盘退出。已有实例时，第二次启动会唤起旧实例并立即返回。`-noRun` 只编译。

默认预设为 `ninja-multi-config-clang`，默认配置为 Release。`-package` 将压缩包放入 `dist/`。默认可执行文件为 `build/ninja-multi-config-clang/PulseHUD/Release/PulseHUD.exe`。

也可直接使用 CMake。若本地有 PresentMon 的测试样本，可将环境变量 `PRESENTMON_ROOT` 指向其源码根目录，额外启用 ETL 回放测试。

```powershell
./scripts/launch-vsdev.ps1
cmake --preset ninja-multi-config-clang "-DPRESENTMON_TEST_ETL=$env:PRESENTMON_ROOT/Tests/Gold/test_case_0.etl"
cmake --build --preset ninja-multi-config-clang --config Release
ctest --preset ninja-multi-config-clang -C Release --output-on-failure
```

### Linux

Ubuntu 24.04 可安装以下开发包。运行时需要 Vulkan Loader、可用的 Vulkan 驱动和 X11 或 XWayland 显示会话。

```sh
sudo apt install clang cmake ninja-build libvulkan-dev libx11-dev libxext-dev libxrandr-dev libxrender-dev
cmake --preset linux
cmake --build --preset linux --config Release --parallel
ctest --preset linux -C Release --output-on-failure
./build/linux/PulseHUD/Release/PulseHUD -- vkcube
```

示例程序 `vkcube` 由 `vulkan-tools` 提供。

### macOS

准备支持 Objective-C++26 的 Xcode 命令行工具、CMake、Ninja、Vulkan SDK 和 MoltenVK，并在终端中加载 Vulkan SDK 环境。配置时会试编译 Cocoa 头文件。若 SDK 的旧头文件与 C++26 不兼容（例如 Xcode 16.4），只有 Cocoa 入口 `main.mm` 改用 Objective-C++23，其余 C++ 源码仍使用 C++26。

```sh
cmake --preset macos
cmake --build --preset macos --config Release --parallel
ctest --preset macos -C Release --output-on-failure
```

## 验证

`FrameRate` 测试多交换链、乱序、低帧率和超时。`RenderHud` 校验文字、透明边缘与不同缩放下的像素。没有可用的 Vulkan 设备时该项会跳过，可直接运行 `CoreTests --require-vulkan` 强制检查。`TraceReplay` 使用可选的 ETL 文件，`Session` 在 Linux 和 macOS 上覆盖子进程启动、帧事件、信号和退出状态。

`PresentationTarget` 在 Windows 上验证浏览器 GPU 进程识别、普通窗口回退、指定 PID 优先和 GPU 进程退出。使用本地 30 FPS 视频在 Chrome 和 Edge 验证了 GPU 进程选择与实时采集。

`Options` 检查 Windows 参数解析和提权重启参数。`CaptureRecovery` 模拟共享服务持续失败、短暂故障、回退和本地重试。本地 ETW 按应用呈现时间统计，无需等待桌面合成完成。回放用例根据 [PresentMon v2.3.1 的参考数据](https://github.com/GameTechDev/PresentMon/blob/v2.3.1/Tests/Gold/test_case_0.csv) 中 PID 10792 的 18 个时间戳，预期为 66 FPS。另一个用例检查仅有内核翻转事件的 PID 11112，按 ETL 中 19 次 `Flip_Info` 提交计算，预期为 60 FPS。

### Windows 实时验证

在有 D3D11 设备的 Windows 桌面上退出已有 PulseHUD，使用以下命令。将预设换成 `clang-x86` 即可验证 32 位版本，并将开发环境参数改为 `-Arch x86`。

```powershell
./scripts/launch-vsdev.ps1 -Arch x64
cmake --preset ninja-multi-config-clang -DPULSEHUD_TEST_LIVE=ON
cmake --build --preset ninja-multi-config-clang
ctest --preset ninja-multi-config-clang -L live -V
```

四项测试分别用本地 ETW 和共享服务跟踪 30、60 FPS 的 D3D11 程序。测试独立记录成功的 Present 调用次数和时间。稳定期至少采集 5 个读数，至少 75% 的读数须为正且误差不超过 2 FPS 或实测值的 10%（取较大者）。停止呈现 1.5 秒后应恢复为 `N/A`。缺少共享服务、ETW 权限或可用设备时会明确标记跳过。使用 `-DPULSEHUD_TEST_LIVE=OFF` 重新配置可关闭实时测试。

已在 Windows x64、x86 验证本地 ETW 实时采集和录制回放。在 WSL Ubuntu 上验证了 Linux 构建和 Xvfb 下的 Vulkan 浮层。原生 Linux 桌面与 Mac 的显示效果需要在相应设备上检查，步骤见[平台验证清单](docs/platform-validation.md)。

## 构建和发行包

GitHub Actions 在分支推送、拉取请求和手动运行时构建 Windows x64、Windows x86、Linux x86_64 和 macOS arm64。Windows 使用固定版本和校验值的 ETL 样本。Linux 使用 Mesa、Xvfb 和 `vkcube` 检查浮层是否持续显示正帧率。macOS 测试 Metal 的两个启动入口。自动测试无法覆盖的桌面行为见平台验证清单。

每个构建任务都会用 CPack 生成可直接解压的 ZIP 或 tar.gz 包，核对程序、资源、平台依赖和许可，并附上 SHA-256 校验文件。推送与 CMake 版本相符的标签（例如 `v1.1.0`）后，四个平台均成功并通过校验才会生成 GitHub Release 草稿，公开发布需另行确认。

## 许可

PulseHUD 使用 [MIT 许可](LICENSE)。随附的第三方组件保留各自的许可和声明，详见源码中的 `external/` 和发行包中的 `licenses/`。
