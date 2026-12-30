# UniXNU-muyu-pad7pro-verynew

小米平板 7 Pro（代号 `muyu`，高通 SM8635 “cliffs”，Adreno 735）运行 [UniXNU](https://github.com/UniXNU/UniXNU) 的设备仓库。仓库包含两条独立的线：

| 线 | 位置 | 状态 |
| --- | --- | --- |
| **macOS 27.3**（26C5035r） | `board.toml` 的 macOS 覆盖段，[MACOS.md](MACOS.md) | 能临时引导到桌面，**没有永久安装**；桌面很卡，只用到 6 GiB 内存 |
| **iPadOS 27.0.1**（24A446） | `board.toml` 默认配置（格式 2），[BUILD.md](BUILD.md) | 默认主线。到达 SpringBoard，GPU Metal 桌面、原生 PAC 诊断、Wi-Fi 和 Iris 视频路径已验证 |
| iPadOS 17.7.11（21H461） | 标签 `line-ipados-17`（格式 1） | 归档的备用线，能到桌面，CPU 合成约 1.4 帧每秒 |

两条线的结果不能互相代替。下文按线分开说明。

## 从哪里读起

| 目的 | 文档 |
| --- | --- |
| 接手 macOS | [进度与目标](PROGRESS.md) → [阶段总结 2026-12-28](docs/HANDOFF-2026-12-28.md) → [MACOS.md](MACOS.md) |
| 接手 iPadOS | [AGENTS.md](AGENTS.md) → [BUILD.md](BUILD.md) → [交接 2026-12-23](docs/HANDOFF-2026-12-23.md) → [porting.toml](porting.toml) |
| 用 Claude Code 开发 | [CLAUDE.md](CLAUDE.md) |

## macOS 27.3 现状（2026-12-30）

| 项目 | 状态 |
| --- | --- |
| 启动 | 由电脑执行 `fastboot boot`。安装镜像已生成，**没有写入 `boot_a`**，平板不能独立启动，正常开机仍是 Android |
| 最新实机证据 | P43 第 86 秒可见系统设置，第 176 秒可见 Finder，定时复位后返回 Android |
| 系统语言 | P44 首次启动设为简体中文，保留以后手动选择的语言 |
| 安装版候选 P35 | 与 P36 内核相同，只去掉自动复位；临时引导过，没有日志和截图 |
| 性能 | P43 测试版多核转换写入平均 11.915 ms，传输到完成平均 25.191 ms，仍需验证持续交互帧率 |
| 内存 | 12 GiB 机型从 P39 测试版起接管 9814 MiB，安装候选版仍为 6 GiB |
| 触摸 | 注入点击正常；手指准确度没有记录 |
| 键盘 | 桌面键盘可见，曾漏字。锁屏解锁成功过，仍需重复验证 |
| 不可用 | Wi-Fi、音频、USB、电池、密钥服务；时钟每次开机重置 |

macOS 根系统在单独的 `unixnu` 分区（96 GiB），Android 的 `userdata` 保留。构建主机是 WSL Ubuntu 24.04，步骤见 MACOS.md。优先级和验收条件见 [PROGRESS.md](PROGRESS.md)，恢复限制见[阶段总结](docs/HANDOFF-2026-12-28.md)。

## iPadOS 27.0.1 现状（2026-12-23）

本节及以下 iPadOS 内容是原有记录，没有因 macOS 工作而重新验证。

| 阶段 | 状态 |
| --- | --- |
| UEFI（`fastboot boot`）/ UniXNU 菜单 / 载荷 ramdisk | 可用；实验只用内存启动 |
| DarwinBoot / XNU 27 线 | 到达 SpringBoard；恢复原生 PAC，带 `MUYU PACFAIL` / `MUYU PACSTACK` 诊断 |
| 内存窗口 | 定为 **6 GiB**（`owned_memory_size = 0x180000000`）；7/8 GiB 进不了内核 |
| 显示 / GPU | Uke GPU 与显示栈，Adreno 735 GMU HFI 启动；ADT 省略 `display-rotation`（方向经用户确认） |
| 输入 | Novatek 触摸和实体按键，均为原生 IOService |
| 存储 / 根 | UFS 根，`native-ufs-allow-unverified=1`；iPadOS 根在 `userdata` |
| Wi-Fi | `Ath12kWifi`（[WIFI-PORT](docs/WIFI-PORT.md)）：`wifi-webkit-8` 300 秒成功，600 秒受 PAC 阻塞 |
| 视频 | `QcomIris` 与 VideoToolbox 半虚拟化已实机验证（p149/p150）：5 个 VT 会话，21 个固件帧，`out == in`，`drop 0` |
| 当前阻塞 | 播放一帧后停止，因为**没有音频输出设备**：`AudioQueue` 返回 `-66681`，`Invalidating all (0) audio devices` 重复 30 万次以上；音频 HAL 是本地未完成工作，不在此快照中 |
| 诊断 | SHLOG 在 **`unixnu` 末尾 32 MiB**（`sheng-log=1`、`msgbuf=4194304`）；用户态 syslog 经 macOS `usbmuxd` → `lockdownd` → `com.apple.syslog_relay` |
| 温控 / DVFS | 未实现；长时间实验需要墙充并监控温度 |

`porting.toml` 的 15 个区域记录状态、输入、步骤、发现、限制、下一步和证据。设备的刷写状态和逐轮记录保存在仓库之外。

`STATUS.md` 和 2026-11 的交接是历史基线，其中 “blocked on dyld's slide”“GPU paused” 等说法已过时。

### 构建与启动

完整步骤见 [BUILD.md](BUILD.md)：macOS + Xcode + Homebrew LLVM，按 `unixnu.lock` 执行 `./unixnu fetch`，`defconfig muyu-gpu_defconfig`，内核 → 载荷 → `patch-vendor-boot.py`，`fastboot boot`，取回 SHLOG。

- `patches/xnu-27/` 是 27 线的设备层，`series` 列出 iPadOS 使用的 55 个补丁；`series-macos` 及其专用补丁属于 macOS。四层 `patch_series` 还会使用架构、SoC 和系统层。`patches/xnu/` 只属于归档的 17 线标签。
- `proprietary-files.txt` 和 `board.toml` 固定设备固件（GPU、触摸、Iris VPU），二进制均不提交。
- 本地检查为 `scripts/audit-27-config.py` 和 `porting-record.py check --device .`，CI 的 `ci.yml` 与 `porting-record.yml` 执行相同检查。macOS 补丁目前会使前者报告一项已知失败，见 [CLAUDE.md](CLAUDE.md)。

### p134 构建参考

package134 使用的准确源码是 `8c174fba22ac176777201b8422ae64e2e9f97cc8`（`xnu: restore Uke SystemOS root identity and rooted-union Files/widget patches`，2026-12-22 18:36:46 +0800）。2026-12-23 记录时，`main` 比它新 29 个提交。脱敏的 p134 内核附属文件和构建元数据见 [docs/evidence/p134](docs/evidence/p134/README.md)，其中标明了哪些完全对应、哪些不完全对应。两个 p134 可启动镜像各 117 MiB，超过 GitHub 的 100 MiB 限制，在源码仓库之外分发。

## 文档

| 文档 | 线 | 内容 |
| --- | --- | --- |
| [PROGRESS.md](PROGRESS.md) | macOS | 状态、优先级、验收条件 |
| [docs/HANDOFF-2026-12-28.md](docs/HANDOFF-2026-12-28.md) | macOS | 阶段总结、设备状态、恢复限制 |
| [MACOS.md](MACOS.md) | macOS | P01 至 P44 的构建、镜像哈希和实机记录 |
| [CLAUDE.md](CLAUDE.md) | 两条线 | 命令、结构和易错点 |
| [AGENTS.md](AGENTS.md) | iPadOS 为主 | 协作规则与安全限制 |
| [BUILD.md](BUILD.md) | iPadOS | 27 线构建、启动、取日志 |
| [docs/HANDOFF-2026-12-23.md](docs/HANDOFF-2026-12-23.md) | iPadOS | PAC 诊断、6 GiB 窗口、Iris/VideoToolbox p149/p150、SHLOG 分区 |
| [docs/evidence/p134/](docs/evidence/p134/README.md) | iPadOS | 脱敏的 p134 内核附属文件、来源和后续构建报告 |
| [porting.toml](porting.toml) | 两条线 | 15 个区域的状态、发现、限制、下一步和证据 |
| [STATUS.md](STATUS.md) | iPadOS | 2026-11-08 基线交接（历史） |
| [docs/VIDEO-PORT-2026-12-23.md](docs/VIDEO-PORT-2026-12-23.md) | iPadOS | Iris/VideoToolbox 与固件固定 |
| [docs/WIFI-PORT.md](docs/WIFI-PORT.md) | iPadOS | Ath12kWifi 接入与实机验证 |
| [docs/USB-BRINGUP-20261218.md](docs/USB-BRINGUP-20261218.md) | iPadOS | usbmuxd、lockdownd、syslog 转发 |
| [docs/LOG-WINDOW-4M-20261218.md](docs/LOG-WINDOW-4M-20261218.md) | iPadOS | SHLOG 窗口从 1 MiB 扩到 4 MiB |
| [docs/GPU-SCANOUT-20261216.md](docs/GPU-SCANOUT-20261216.md)、[docs/GPU-CLIFFS-MMIO.md](docs/GPU-CLIFFS-MMIO.md)、[docs/GPU-PROBE-RUNBOOK.md](docs/GPU-PROBE-RUNBOOK.md) | iPadOS | GPU 扫描输出与寄存器 |
| [docs/ABANDONED-CHANNELS.md](docs/ABANDONED-CHANNELS.md) | iPadOS | 已移除的日志通道及原因 |
| [docs/BUILD-NAMING.md](docs/BUILD-NAMING.md) | iPadOS | 构建标签规则 |
| [docs/IPADOS17-ARCHIVE.md](docs/IPADOS17-ARCHIVE.md) | iPadOS 17 | 归档线的构建说明 |

## 硬件

- SM8635 “cliffs”，12 GB 内存（因机型而异），UFS。iPadOS 用 4 KiB 页，macOS 的 root 配置用 16 KiB 页。
- 显示：iPadOS 记录为 1840×2880；macOS 所用设备的 UEFI 帧缓冲实测 3200×2136。两者不一致，未核实原因，不要互相套用。
- 触摸：Novatek `NVT-ts-spi`，GENI SPI `0xa90000`。
- GPU：Adreno 735，`qcom,adreno-gpu-gen7-11-0`，GMU 固件 `gen71100`。
- 视频：高通 Iris VPU，`vpu30_2v.mbn`。
- `userdata`：iPadOS 记录所用的设备上是 iPadOS 根，Android 数据已不存在；macOS 所用的设备上仍是 Android 数据。

## 安全

这是在已解锁引导加载器的设备上进行的实验性移植，没有温控。长时间实验会升温，请使用墙充并看管。启动实验只用 `fastboot boot`，修改刷写或启动路径前先读 [AGENTS.md](AGENTS.md)。macOS 的永久安装需要设备所有者单独批准，步骤和恢复方法见 [MACOS.md](MACOS.md) 末节。

框架工具可能打印 `fastboot flash userdata`。在保留 Android 的设备上执行会清除数据。

## 来源

本仓库按 [unixnu.com](https://unixnu.com) 的设备仓库要求发布：公开的 `main` 分支、`unixnu` 主题、格式 2 的 `board.toml`、包含 15 个区域的 `porting.toml`、可复用的 `Device documentation` CI 检查，以及脱敏内容（不含个人用户名、本机绝对路径、设备序列号、凭据和会话日志）。

派生自同为 SM8635 的 [UniXNU-braveark](https://github.com/tattwamashi/UniXNU-braveark)。共用部分保留 `braveark` 名称（`drivers/BravearkPreflight`、`package/BravearkLastLog.c`、启动参数 `-bravearktextconsole`、日志前缀 `BRAVEARK:`）；设备专用部分用 `muyu`（如 `muyu-*` 启动参数；早期说明中的 `kits/muyu` 目前不在仓库里）。设备身份以 `board.toml` 为准。

## 许可

与 UniXNU 相同（BSD-2-Clause-Patent），见 [LICENSE](LICENSE)。
