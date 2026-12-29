# 构建与验证

[返回设备概览](README.zh-CN.md)

## 设备配置

- [board.toml](board.toml) 选择唯一的 iOS 目标和 [内核配置](configs/socrates_ios27_defconfig)。使用默认值或完整的 `ios-27.0.1-24A446`。通用脚本会把 `--os 27` 解析成 iPadOS。
- [板级 DTS](dts/socrates.dts) 引入共享 SM8550 描述，为 XNU 生成 ADT。ABL 另用本机 UEFI 的 `Resources/DTBs/socrates.dtb`，由 [预检脚本](scripts/stage-socrates-dtb.py) 校验并暂存。
- USB 使用 [Socrates 板级驱动](package/QcomDwc3.cpp) 和 `drivers/QcomDwc3`（`7c13943a757cd5e0234b51e13b159c858de6b57b`）的共享头文件。构建后核对 `build/native-legacy-display/build-report.json` 中的 `source_sha256`，应包含 `package/QcomDwc3.cpp` 及两份 `-d94ap.json` USB 描述文件。

## UFS 驱动

标准构建调用 [Socrates UFS 构建脚本](scripts/prepare-socrates-ufs.py)，从 ShengUfs 子模块的固定提交 `d9cdb02c` 导出源码，在构建目录应用 [Socrates 补丁](patches/ShengUfs/socrates.patch)。存储归档与驱动编译检查共用这份源码，子模块保留上游内容。

补丁包含 SMMU 接管修复和根卷并行读取优化。**并行读取尚未实机测试，默认关闭。** `ufs-rp=1` 可在专项测试时开启。届时可对比同一镜像的读取耗时、UFS 超时计数和日志中的 `rp=` 计数。主机模型测试仅覆盖读取拆分、回退和边界条件，实际吞吐仍待测量。

## 离线预检

使用 Python 3.11 以上版本、Git 和 dtc。在仓库根目录执行以下命令，按实际检出位置设置三个变量。

```sh
export UNIXNU_ROOT="$(cd ../UniXNU && pwd)"
export UNIXNU_SM8550="$(cd ../UniXNU-sm8550-common && pwd)"
export UNIXNU_UEFI="$(cd ../uefi-socrates && pwd)"
scripts/package.sh --dry-run
python3 -B scripts/check-socrates-config.py
python3 -B scripts/extract-files.py --check
```

预检在临时目录核对通用脚本、SoC 版本、移植记录、设备树、启动参数和 `release --check` 计划。未设置 `UNIXNU_UEFI` 时跳过 ABL DTB 校验。预检不下载依赖、不编译内核、不接触手机。手动 [package 工作流](.github/workflows/package.yml) 需要预置以上依赖并带有 `socrates` 标签的 macOS 自托管 runner，仅做预检，不上传产物。

提交后、推送前，在待发布的分支上执行与 GitHub 文档工作流相同的差异检查。先确认 `origin/main` 指向推送前的远端提交，并使用上游 UniXNU 的最新检查脚本。

```sh
python3 "$UNIXNU_ROOT/scripts/porting-record.py" check --device . --base origin/main
```

检查比较基准提交与 `HEAD`。每个变更的源码或配置文件都要出现在 `porting.toml` 的 `paths` 中。共享文件对应多个区域时，逐一更新各区域的 `findings` 或 `evidence`。

## 环境光和自动亮度

本节适用于 Redmi K60 Pro（socrates），iOS 27.0.1（24A446），arm64e，16 KiB 页。环境光路径基于 UniXNU-sheng 的 `7ef60815836d540da312697b89712956094d2a77`，板级适配对应 E16IR。仅验证过 OS3.0.304.0.WMKCNXM 的原厂配置、MTP 及第 14 版传感器注册表。

1. 将本机引导到 TWRP，确保当前槽的 ODM 和 vendor 已映射。分区可未挂载或以只读方式挂载。电脑安装 ADB 后，在设备仓库根目录运行以下命令。多台设备连接时给第一条命令加 `--serial <序列号>`。

   ```sh
   python3 scripts/extract-sensors.py --adb
   python3 scripts/extract-sensors.py --check
   ```

   脚本核对机型和 TWRP，按清单只读获取 ODM、vendor、persist 中的传感器文件及 soc0 属性。遇到读写挂载或清单不符会停止。已有本机导出时可用 `--source <目录>` 代替 `--adb`。目录应包含 `odm/config/`、`vendor/config/`、`vendor/sns_reg_config`、`persist/registry/` 与 `soc0/`。每台手机都需独立提取。缓存 `.cache/sensors/registry.zip`、生成的 `SocratesSensors.generated.h` 和编译后的内核含本机校准数据，请勿发布。

2. 板级构建从缓存生成 266 个条目，缺少输入时会停止。保持 `als=2`、`backlight=1`、`log=1`，并应用设备补丁序列。FastRPC 的保留内存和 GPU 分配器下界需一起调整。亮度和自动模式随已有 UFS 快照保存。

3. 按[界面组件说明](development/socrates-ui/README.md)构建并接入两个动态库。仅编译内核无法给设置页添加开关。用以下命令在 Mac 上检查光感、背光、设置和控制中心交互。

   ```sh
   python3 -B scripts/check-qsh-als-host.py
   python3 -B development/brightness/check.py
   ```

实机复测时，在「辅助功能 → 显示与文字大小」关闭再打开自动亮度，查看两处滑块是否同步、最低和最高亮度能否来回调整。手动拖动后至少保持 30 秒，随后需环境光持续跨过阈值才会接管。另测锁屏唤醒、满亮度重启及冷启动首次打开电话、短信和 Safari 时是否瞬间变亮。首次打开应用的闪亮现象仍待确认。

## 运动传感器

沿用上节的本机注册表。目标为 Socrates、D94AP 24A446、arm64e、16 KiB。E16KC 的传感器代码来自 E16KB，工作区 UniXNU 基线为 `6a8a3639b16b2bae452034e3701b03d8d9a4b111`。设备仓库的 SM8550 固定版本为 `507be685956d29a7e0f256f44547b732618c5375`。

- 初始化 `drivers/ShengHidInput` 到 `57ad33add7ec79c129c0c657307e009c2f09ff3a`。构建的 `source-drivers` 步骤复制当前子模块的 `NativeHidInput.cpp`，在副本应用[运动传感器补丁](patches/ShengHidInput/socrates.patch)。原文件可预先应用可选的通知中心边缘手势补丁。无需另外手动应用运动传感器补丁。
- `board.toml` 的 21 项 `text_fixups` 与 E16KV 的设备树一致。前五项选择 CoreMotion 配置 34、三种标准 HID 用法和软件融合路径。其余项控制会话内计算器的释放、校准请求时机和系统指南针的引导开关。预检校验整张表的摘要。更换固件须重新核对偏移、原始字节和调用目标。
- 运行 `python3 -B scripts/check-qsh-als-host.py` 检查采样请求、熄屏与唤醒切换、HID 量纲与方向。亮屏时加速度计、陀螺仪和磁力计分别请求 100、200、10 Hz。加速度与角速度在新样本到达时通知 HID，多个待处理事件合并为最新样本。实际回调频率取决于传感器和系统。

系统指南针（`com.apple.compass`）使用磁北或真北时自动启用原生校准引导。其他应用保留自己的开关。已启用引导的北向会话如果持续未校准超过一秒，可以提前请求引导，实际显示仍取决于系统前台和校准状态。计算器仅在满足条件时由当前对象保留，销毁时释放。重启后按需重新校准。

实机复测时先冷启动系统指南针，不要预先打开运动检测应用或移动手机校准。需要校准时，按系统提示完成操作，转动手机检查指针响应。再检查四路回调是否持续增长。E16KV 实机已确认原生引导出现。本次仅同步运动配置，未引入测试版的静置陀螺仪补偿或定位服务改动。

## 触感反馈

在上面的环境中初始化 UniXNU 的 `drivers/NativeIOA2Audio` 后，运行两项主机测试。第二项会编译该驱动的 C 核心，并用模拟寄存器和定时器测试板级代码。

```sh
python3 -B development/haptics/test_clock.py
python3 -B package/tests/socrates_haptics_host.py
```

[内核补丁序列](patches/xnu-12377/series)已启用 [Mach 时钟补丁](development/haptics/socrates-mach-clock.patch)。当设备树和硬件计数器均为 19.2 MHz 时，Mach 默认报告 24 MHz，48 kHz 音频每帧对应 500 个 Mach 时钟周期。该设置影响系统计时，硬件频率保持不变。用 `timebase-hz=19200000` 可做原始时基对照测试。

实机测试时长按主屏幕图标，再切换设置中的普通开关。查看持久日志里的 `[haptics]`，确认 `accepted=1`，观察 `hold`、`tap` 和 `verified` 的增量，停止操作后核对 `starts` 与 `stops`。回读可确认驱动码，振动强度仍需实际体验。E16IA 首次探测成功，启动重试仅经主机模拟验证。

## 完整构建前

1. 用 `git submodule update --init --recursive` 初始化 8 个驱动子模块。UniXNU 主仓库仍需要下表所列基准上的本地 iOS profile 和适配改动。
2. 检出 [huoxk/uefi-socrates](https://github.com/huoxk/uefi-socrates) 的下表提交，按 [UEFI 构建说明](https://github.com/huoxk/uefi-socrates/blob/f4c67d3fe15f61e00888e546769baff7b56d90a3/Building.md) 初始化子模块并准备 `local-inputs.sha256` 列出的三个文件。构建时通过 `--uefi /path/to/uefi-socrates` 或 `UNIXNU_UEFI` 指向该检出目录。
3. 依照 [固件清单](proprietary-files.txt) 从本地来源执行 `python3 scripts/extract-files.py <目录>`。缓存位于 `.cache/firmware/`。清单中的可选项允许预检缺失，实际构建阶段仍可能需要。共用源码驱动构建脚本仍读取 Novatek 文件，Socrates 触控使用 Goodix。ABL DTB 直接读取 UEFI 目录。
4. 准备本机 iOS 策略输入 `scripts/policies/ios-27.0.1-24A446/`、系统镜像、Data 种子和 Wi-Fi、蓝牙固件。VPU 暂缺 Socrates 固件和校验值，未启用 sheng 的视频固件打包步骤。私有文件、构建输出、测试镜像及日志均留在 Git 之外。
5. 通过 [scripts/package.sh](scripts/package.sh) 调用主仓库的 release 流程。设备差异写在 `board.toml`，保持入口脚本与主仓库模板一致。完整打包后再核对音频、USB 和显示。

## 源码版本

| 来源 | 检出基准或锁定提交 |
| --- | --- |
| 设备整理前 HEAD | `a91d8aafe845f0c153df8efb9189a2ad6e716cf0` |
| UniXNU（含本地修改和 iOS profile） | `f6d2ecbb5efb16acddbdfba6dba3b93abda0a144` |
| SM8550 common（feeds.toml 和 unixnu.lock） | `507be685956d29a7e0f256f44547b732618c5375` |
| Socrates UEFI | [`f4c67d3fe15f61e00888e546769baff7b56d90a3`](https://github.com/huoxk/uefi-socrates/tree/f4c67d3fe15f61e00888e546769baff7b56d90a3) |
| UEFI Binaries | `a1501e0c2e642d6ac0d8f52c85af2a67b75a7799` |
| NativeIOA2Audio | `b96ef3d69b65cd8a63dbb682481dc4711539c235` |
| NativeMetal（含本地修改） | `7b8620cbd28a257d87d67d1ce3298dd4ad7f8911` |
| GopFramebuffer（含本地修改） | `53f49cd506aa8e07adcfda22a620a2c70671e5b6` |
| DarwinBoot（含本地修改） | `28bf7aead2e1aa5db8433c58db5d3c9bad8bc71d` |

参考 [设备仓库规范](https://unixnu.com/zh/porting/device-repository)、[设备打包脚本](https://unixnu.com/zh/porting/packaging)、[迁移指南](https://unixnu.com/zh/porting/migration)和[移植记录](https://unixnu.com/zh/porting/records)。
