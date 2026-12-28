# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

小米平板 7 Pro（`muyu`，SM8635，Adreno 735）的 UniXNU 设备仓库。一个仓库里有两条线，先确认任务属于哪条：

| | iPadOS 27.0.1（24A446） | macOS 27.3（26C5035r） |
| --- | --- | --- |
| 地位 | `board.toml` 的默认主线 | `board.toml` 的 `[os_overrides."macos-27.3-26C5035r"]` |
| 配置 | `muyu-gpu_defconfig` | `muyu-macos-root_defconfig`（分阶段的还有 `-platform`、`-storage`） |
| 内核页 | 4 KiB | 16 KiB（root 配置） |
| 根系统 | 历史记录所用设备的 `userdata` | `unixnu` 分区；`userdata` 仍是 Android |
| 主机 | macOS + Xcode，见 [BUILD.md](BUILD.md) | WSL Ubuntu 24.04，见 [MACOS.md](MACOS.md) |
| 规则与记录 | [AGENTS.md](AGENTS.md)、[porting.toml](porting.toml) | [MACOS.md](MACOS.md)、[PROGRESS.md](PROGRESS.md) |

两条线的结论不能互相套用，例如 iPadOS 的 Wi-Fi、视频、按键已验证，不代表 macOS 可用。接手 macOS 时先读 [PROGRESS.md](PROGRESS.md) 和 [最新交接](docs/HANDOFF-2026-12-28.md)，MACOS.md 按版本查细节。

## 命令

以下在本仓库根目录执行，要求同级有 `../UniXNU`。所有 Git 和构建命令先关闭换行转换，否则补丁会失败：

```bash
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=false
```

检查：

```bash
python3 ../UniXNU/scripts/porting-record.py check --device .   # 登记检查，提交前运行
python3 scripts/audit-27-config.py                             # iPadOS 配置检查
```

`audit-27-config.py` 目前有一项已知 FAIL：4 个 macOS 补丁放在 `patches/xnu-27/`，但只列在 `series-macos`，没有列在 iPadOS 的 `series`。不要为了消除它把 macOS 补丁加进 `series`。

单个主机测试直接运行脚本。以下 5 个不需要额外输入：

```bash
python3 scripts/test-verify-firmware-fd.py
python3 scripts/test-verify-m5-boot-fdt.py
python3 scripts/test-compose-m5-uefi-payload.py
python3 scripts/test-prepare-muyu-s0-observe.py
python3 scripts/test-muyu-touch27-kernel-verifier.py
```

其余 `test-*`、`check-*` 多数需要源码检出、固件或构建产物，缺输入时报错不代表代码有问题。

macOS 最小内核（只验证能编译，不能启动）：

```bash
JOBS=12 bash scripts/build-muyu-macos.sh
```

macOS 完整镜像由工作区脚本完成，在工作区根目录（`..`）执行。它们不在本仓库内，部分依赖 `/tmp` 中的临时检查程序：

```bash
bash tools/firmware.sh      # UEFI 固件，参数来自 BootManager.c
bash tools/root.sh          # 内核、预链接、ABI 与指针认证检查
bash tools/image.sh N       # 载荷、镜像 stock/muyu-pN.img 与离线检查，需要先有 tools/packN.sh
```

`tools/cycle.sh`、`launch-ram.sh`、`fetch-log.sh` 会重启平板，只有用户明确要求时才能运行。

产物检查：`scripts/check-muyu-kernel.py`（内核输出目录）、`scripts/check-pac-pairs.py`（内核）、`scripts/check-muyu-p03.py`（镜像和 `payload.json`；新镜像哈希审查后登记在脚本里）。

## 结构

启动链：ABL → BootShim → Mu-Silicium UEFI（BDS）→ DarwinBoot → XNU。DarwinBoot 从 ramdisk 里的 FAT 载荷取内核、设备树、信任缓存、GPU 附加包和 Data 种子。

- `board.toml`：设备身份、补丁层、载荷与启动参数。macOS 覆盖段只写与 iPadOS 不同的部分。
- `patches/xnu-27/`：设备层内核补丁，iPadOS 用 `series`，macOS 用 `series-macos`。架构、SoC、系统三层补丁来自框架和 `feeds.toml` 固定的 SoC 仓库。
- `patches/uefi/muyu-macos-p*.patch`：依次叠加的固件补丁。
- `patches/linux/platform-board.patch`：macOS 构建实际读取 `../tools/platform`，它对 `board.toml` 等文件的改动以此补丁保存。改了工作副本要重新生成此补丁，并同步 `package/macos/` 和 `scripts/`。
- `package/macos/`：macOS 专用驱动。`MuyuDisplay.cpp` 接入显示族，`MuyuTouch.cpp` 把触摸变成绝对坐标鼠标，`GpuPowerProbe.cpp` 给 GPU 上电，`MuyuLog.c` 写日志与诊断。
- `scripts/build-muyu-macos-display.py`：编译框架显示驱动的一份副本并替换一处状态声明，这样不必改 UniXNU。
- `scripts/muyu-apfs-boot-util.c`：启动时的挂载替换程序，也负责首次写入不休眠和屏幕键盘设置。
- 框架显示、存储、GPU 驱动的源码在 `../UniXNU` 与 `feeds.toml` 指定的仓库，不在这里。macOS 使用的固定版本以 MACOS.md 的 P15 至 P26 一节为准，与 `feeds.toml` 的 iPadOS 版本不同。

## macOS 线容易出错的地方

- 内核启动参数有两份：`board.toml` 的 `kernel_args` 与固件 `BootManager.c` 的 `KERNEL_ARGS`，必须逐字一致，镜像检查器会核对。
- 更换编译参数后使用空的输出目录，旧产物会混入。
- `dts/muyu-macos.dts` 把 DRAM 范围扩到两段，iPadOS 的 `dts/muyu.dts` 只有 2 GiB。两者会改变窗口外内存的接管结果。
- 安装版参数不能含 `data-reset`、`autoreset`、`muyu-touch-test`，否则会清空数据或循环重启。
- `fastboot boot` 不检查 AVB，写入 `boot_a` 的镜像必须先经 `make-boot-partition.py` 加 footer。
- 框架工具最后打印的 `fastboot flash userdata` 会清除 Android，不要执行。
- `loadable=false`、`runtime_qualified=false` 是预链接工具固定写入的值，不是失败。

## 设备与提交规则

- 离线检查通过、`fastboot` 返回 OKAY，都不能写成实机启动成功。实机结论要有日志、截图或用户观察。
- 不刷写、不改分区、不切槽、不锁引导加载器，除非用户当次明确批准。
- 不提交固件、IPSW、数据种子、密钥、设备序列号、用户名和本机绝对路径。新增的非 Markdown 文件要在 `porting.toml` 登记。
- 完成一个有效阶段后更新 MACOS.md 和 PROGRESS.md，并在本地提交；不自行推送。
