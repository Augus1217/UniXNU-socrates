# Socrates 灵动岛与状态栏适配 (`SocratesUI.dylib`)

面向 Redmi K60 Pro（`socrates`，1440×3200 `@3x` = `480×1066 pt`，居中单挖孔摄像头）的 iOS 27.0.1（`24A446`）运行时 UI 布局适配动态库，已在 16 KiB 实机验证通过。

## 解决的问题

1. **灵动岛单层整体上移遮盖挖孔（`-8.83 pt`，`11.33 → 2.5 pt`）**
   - 不拆分修改 `SBUISystemApertureLayoutMetrics` 内部参数，避免动态展开条与静态融球锚点胶囊错位形成双层凸起。
   - 主动扫描 `UIWindow allWindowsIncludingInternalWindows:YES onlyVisibleWindows:NO` 与 `UIApplication.connectedScenes` 中所有 `SystemAperture` 窗口（包含 `SBSystemApertureWindow`、`SBUISystemApertureSecureWindow`、`SBSystemApertureCurtainWindowScene`），在竖屏无旋转状态下将其直接子视图统一上移 `-8.83 pt`，并在 `SBSystemApertureContainerView.setCenter:` 与相关 `viewDidLayoutSubviews` 中持续维持。
2. **状态栏时钟与电量外移并防展开挤出屏幕**
   - Hook `STUIStatusBarVisualProvider_DynamicSplit` 的 `sensorAreaRect`（`y = 2.5 pt`）及 `STUIStatusBar.layoutSubviews`。
   - 竖屏时将 `leading`（时钟）向左最多移动 `42 pt`、向上 `8 pt`，`trailing`（电量/Wi-Fi）向右最多移动 `54 pt`（E16MZ，比原先增加 12 pt）、向上 `8 pt`，并按 `18 pt` 屏幕边缘安全边距统一钳制整个区域，确保灵动岛展开时时钟和电量不会被挤出屏幕外。
   - 启动后补查已挂载的状态栏，窗口挂载、场景激活和首次解锁时重新同步图标，处理勿扰月亮晚于时钟出现的情况。
3. **键盘听写通知风暴修复（解决键盘打字延迟与动画卡顿）**
   - `assistantd` / `localspeechrecognition` 在后台反复超时重启会高频触发 `UIDictationConnection dictationConnnectionDidChangeAvailability:`，驱动 `UISystemKeyboardDockController updateDockItemsVisibility` 在前台 App 主线程疯狂扫盘加载图标并请求 `kbd`，导致前台 App 主线程长期跑满 96%~98% CPU。
   - 对 `dictationConnnectionDidChangeAvailability:` 做 2 秒节流，并对 `updateDockItemsVisibility` 做 250 ms 防抖与防重入保护，实机验证英文/拼音键盘均恢复流畅。
4. **同步亮度和自动调节开关**
   - `Slider.inc` 同步控制中心与设置滑块，`Settings.inc` 处理「显示与文字大小」中自动亮度开关的加载和页面重建。亮度通信需要 IOKit。非 UIKit 进程跳过界面适配。

## 编译与打包说明

1. 在设备仓库根目录运行以下命令，使用 Xcode 的 iPhoneOS SDK 构建两份 16 KiB 签名的动态库。

   ```sh
   UNIXNU_ROOT=/path/to/UniXNU bash development/brightness/build.sh
   ```

   输出位于 `.cache/brightness/`。脚本对主仓库 HEAD 的 `BacklightMode.m` 临时应用亮度补丁并引入 `Bridge.inc`，不修改主仓库。此步骤只构建库。打包时同时更新附加包里的 `light/lib/UniXNUBacklight.dylib` 和 `light/lib/SocratesUI.dylib`，按原流程更新两者的签名记录。
2. 注入与信任缓存：
   - 将 `SocratesUI.dylib` 放入 `kernel.macho.gpuaddon` 的 `light/lib/SocratesUI.dylib`（挂载到 `/usr/lib/SocratesUI.dylib`）。
   - 在 NativeAdrenoMetal 的最终链接命令中加入 `-Wl,-needed_library,"$PWD/SocratesUI.dylib"`（按实际路径调整），再完成原有构建检查和签名。检查成品的 `LC_LOAD_DYLIB` 是否包含 `/usr/lib/SocratesUI.dylib`，仅将库放入镜像不会自动加载。
   - 将 `SocratesUI.dylib` 与重签后的 `NativeAdrenoMetal` 的 CDHash 写入 `kernel.macho.trustcache`。
3. 配套 ADT `/product` 显示属性（可选）：
   - `display-corner-radius`: `24/1`（适配 K60 Pro 屏幕圆角半径）
   - `island-notch-location`: `114`

## E16MZ 本地验证

目标为 socrates，iOS 27.0.1（24A446），arm64e，16 KiB。使用 UniXNU `6a8a3639`、NativeMetal `349bfcfe` 和 ShengHidInput `57ad33add7ec79c129c0c657307e009c2f09ff3a`。E16MZ 实机反馈电量位置基本合适。仍需分别确认开启勿扰后冷启动的首次布局、下拉手感和横屏误触。

在设备仓库根目录执行以下命令，将 E16MY 沿用的边缘识别调整应用到已初始化且未修改的 ShengHidInput 子模块。已应用过的工作树可直接执行最后一行。补丁不会随设备仓库自动应用。

```sh
patch_file="$PWD/development/socrates-ui/notification-edge.patch"
git -C drivers/ShengHidInput apply --check "$patch_file" &&
    git -C drivers/ShengHidInput apply "$patch_file"
python3 development/socrates-ui/check-edge.py drivers/ShengHidInput
```

测试枚举 1440×3200 个像素，检查触点起始边缘标记。新增范围仅位于面板左侧 60% 的顶部，阈值为 108 px（36 pt）。不改变触点坐标。驱动按物理坐标判断，横屏时区域不会随界面旋转。

打包后用下列脚本检查解包出的插件和布局库。它核对加载依赖、签名、页大小及构建记录里的布局库摘要，不验证设备上的实际加载状态。

```sh
sh development/socrates-ui/check-ui.sh addons/NativeAdrenoMetal.bundle light/lib/SocratesUI.dylib
```

## 屏幕旋转与通话距离感应

目标为 socrates、iOS 27.0.1 (24A446)、arm64e、16 KiB。E16JD 实机确认旋转正常，E16JF 实机确认听筒通话遮挡熄屏和移开亮屏。免提和蓝牙分支仅做主机逻辑测试。

- SpringBoard 读取 AppleARMBacklight 的 SocAccelerometer，遵循旋转锁定。设备竖直握持时判定方向，平放或数据过期时不强制旋转。
- 通话版需要在具备 voiceGranted 和 voice.requestedCall 的 AudioProbe.cpp 末尾包含 development/baseband/VoiceLease.inc，并导出 C 链接的 volatile int32_t soc_voice_stats[12]。第 0 项为 DSP 阶段（10 表示运行），第 7 项为免提标记。请勿重复定义 soc_voice_lease。
- 当前基础音频源码缺少这套通话接口。缺少接口时不发布 SocCallProximity，普通旋转仍可使用。实机记录仅对应上述测试镜像。
- 熄屏后仍保留距离传感器订阅，挂断时停止发布通话状态。系统未识别听筒时使用 DSP 路由判断。系统明确报告外接设备或免提时不触发。

在仓库根目录执行 `python3 scripts/check-qsh-als-host.py` 运行传感器和界面判定测试。

## 抬起唤醒（E16JO、E16JQ-L10n）

熄屏后，SSC 确认 pickup 订阅成功时，驱动停止连续请求加速度数据。匹配实机采集的 1024 事件后，驱动开启 1.4 秒采样窗口。手机抬高约 30° 并稳定 80 毫秒后，SpringBoard 请求点亮锁屏。通话、顶部遮挡和过期事件不会直接触发亮屏。未收到成功应答时沿用加速度识别。

在 E16JO 测试镜像上，三次拿起都通过了姿态判断，静置时熄屏采样计数保持不变。可用 SocPickupTrace 核对订阅应答，用 SocLiftDiag 核对采样计数，用 SocPickupLog 对照最近 32 条事件和软件识别时间。设备日志和校准数据留在本机。

E16JQ-L10n 在「显示与亮度 → 自动锁定」下方显示系统原有的「抬起唤醒」。本机使用 SSC 识别抬起动作，设置资源只移除该行对 PSRaiseToWakeCapability 的要求，并添加偏好变更通知。SpringBoard 读取 SBSupportLiftToWake 并同步给驱动。驱动仅接受来自 SpringBoard 可执行文件的单个 SocLiftEnabled 数值（0 或 1）。

从设备仓库根目录执行以下命令。SYSTEM 指向本机只读挂载的 24A446 系统卷根目录。ADDON 指向已包含新版 SocratesUI 的附加包。输出目录需为空闲的新路径。

```sh
stage=$(mktemp -d)
python3 development/socrates-ui/stage-display.py "$SYSTEM" "$stage/dbs"
python3 "$UNIXNU_ROOT/scripts/addon-add-dir.py" "$ADDON" "$stage/localized.gpuaddon" light/dbs "$stage/dbs"
```

将生成的 localized.gpuaddon 用作 kernel.macho.gpuaddon。启用 backlight=1 并应用设备补丁系列中的 socrates-backlight-overlay-mount.patch。生成器保留 9 份本地化表，用标记文件使附加包保留 56 个空语言目录。仅打包 Display.plist 时实机出现整页英文。生成资源只在本机使用，不提交到仓库。

E16JQ-L10n 实机确认开关可见、中文显示恢复。关闭后可通过 SocPickup 检查熄屏订阅是否停止。重启后的状态、待机功耗和仓库整合版尚未实测。
