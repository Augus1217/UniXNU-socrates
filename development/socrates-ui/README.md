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
4. **仅链接 `Foundation` 与 `CoreGraphics`**
   - 不链接 `UIKit`，并在构造函数里检查 `objc_getClass("UIWindow")`，非 UIKit 守护进程直接跳过。

## 编译与打包说明

1. 编译与 16K 页对齐签名：
   ```bash
   SDK=$(xcrun --sdk iphoneos --show-sdk-path)
   xcrun clang -target arm64e-apple-ios27.0 -isysroot "$SDK" -fobjc-arc -O2 \
     -Wall -Wextra -Werror -framework Foundation -framework CoreGraphics \
     -dynamiclib SocratesUI.m \
     -install_name "/usr/lib/SocratesUI.dylib" \
     -o SocratesUI.dylib
   xcrun codesign --force --sign - --pagesize 16384 \
     --identifier org.unixnu.socrates.ui SocratesUI.dylib
   ```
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
