# Linux 和 macOS 发布验证

在源码根目录运行构建命令。实机验证使用对应版本的解压包，先切换到包含 `PulseHUD` 的目录。记录提交号、系统版本、CPU 架构、GPU、驱动、显示协议、缩放比例、目标程序和每项结果。单独注明跳过的测试及原因。

## Linux

在 README 列出的开发依赖之外，自动化图形测试使用 `mesa-vulkan-drivers`、`vulkan-tools`、`xvfb`、`xauth` 和 `x11-utils`。

```sh
cmake --preset linux -DPULSEHUD_TEST_X11=ON
cmake --build --preset linux --parallel
ctest --preset linux --output-on-failure
./build/linux/PulseHUD/Release/CoreTests --require-vulkan
```

`X11Vulkan` 在独立的 Xvfb 显示会话中启动 `vkcube`，通过 X11 窗口标题确认浮层已绘制出正帧率。测试覆盖 Vulkan 层的自动发现、帧事件传递和浮层更新。Xvfb 和 WSL 环境无法验证真实桌面合成器的行为。

### 原生桌面

分别在目标机器的 X11 会话和启用 XWayland 的 Wayland 会话中执行。用下面的命令记录实际环境并启动 Vulkan 示例。

```sh
printf 'Session=%s DISPLAY=%s\n' "$XDG_SESSION_TYPE" "$DISPLAY"
./PulseHUD -- vkcube
./PulseHUD --lower -- vkcube
```

- [ ] 初始 `N/A` 变为正帧率。关闭示例后浮层随之消失，命令正常返回。
- [ ] 背景透明，鼠标可以点击文字下方的窗口。`--lower` 将读数下移一行。
- [ ] 在多显示器下切换前台窗口，核对位置和缩放。在 XWayland 下单独记录合成器是否允许置顶。
- [ ] 以无边框模式运行一个已知帧率上限的 Vulkan 应用。分别设置 30 和 60 FPS，等读数稳定后与应用的实际呈现频率比较。
- [ ] 运行 `./PulseHUD -- /bin/sh -c 'exit 23'`，随后用 `echo $?` 确认退出码为 23。

## macOS

准备 Xcode 工具链并加载 Vulkan SDK 环境。要验证自绘浮层，机器还需能够通过 Vulkan Loader 枚举 MoltenVK 设备。

```sh
cmake --preset macos
cmake --build --preset macos --parallel
ctest --preset macos --output-on-failure
./build/macos/PulseHUD/Release/CoreTests --require-vulkan
```

`MetalScript` 和 `MetalLauncher` 分别检查独立脚本与 `--metal` 入口的环境变量、参数边界、应用包解析和退出状态。Linux 只运行脚本的普通可执行文件测试。通过上述启动测试无法证明 Metal HUD 已显示，仍需在 Mac 上验证以下两条路径。

### 系统 Metal HUD

换成可直接启动的 Metal 应用，确保每次启动前已退出上次实例。

```sh
sh ./pulsehud-metal.sh "/Applications/Game.app"
./PulseHUD --metal -- "/Applications/Game.app"
```

- [ ] 两种入口均启动目标，检查右上角 FPS 是否随负载变化，记录系统版本与实际显示效果。可用选项见 [Apple 的 Metal HUD 配置说明](https://developer.apple.com/documentation/xcode/customizing-metal-performance-hud)。
- [ ] 退出后从相同终端直接启动应用，确认本次启动选项没有影响后续会话。

### Cocoa 浮层与 MoltenVK

将路径换成通过 Vulkan Loader 加载 MoltenVK 的程序本体。直接链接 MoltenVK 的程序会绕开显式层。

```sh
./PulseHUD -- /path/to/vulkan-game
./PulseHUD --lower -- /path/to/vulkan-game
```

- [ ] 浮层最初显示 `N/A`，随后出现正帧率。核对 Retina 缩放、透明背景、点击穿透和下移效果。
- [ ] 切换桌面空间或进入全屏，观察置顶行为。退出目标后浮层消失。
- [ ] 若持续显示 `N/A`，使用 `VK_LOADER_DEBUG=layer ./PulseHUD -- /path/to/vulkan-game` 记录加载日志，确认目标加载了 `VK_LAYER_PULSEHUD_capture`。
