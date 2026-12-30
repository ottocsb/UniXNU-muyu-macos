# 小米平板 7 Pro 的 macOS 内核移植

设备为 muyu / SM8635。默认 iPadOS 仍使用 muyu-gpu_defconfig。macOS 27.3（26C5035r）采用 [官方 profile](https://unixnu.com/zh/porting/macos)，以 XNU 12377.121.6 兼容目标用户空间。以下步骤只构建内核，不生成可直接上机的系统。

## WSL Ubuntu 24.04

使用同级 UniXNU 本地 macos 分支 339c6d39763dc499d1ceaf83d8b1ceb067d11630，基于提交 e839161d2405ef2fcb4bea26ba72e6203aabc1bf。所有仓库、缓存和输出均放在 WSL 原生文件系统。新检出时先设置以下环境，避免 Windows 的自动换行转换影响补丁与可执行脚本。已有缓存先检查本地更改和 git ls-files --eol，脚本不会重置工作树。

```bash
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=false
cd ../UniXNU
git submodule update --init --recursive
# 原版 e839161 首次需要此补丁，已修正的本地 macos 分支跳过
git apply --reverse --check ../muyu-macos/patches/linux/unixnu-target.patch 2>/dev/null ||
    git apply ../muyu-macos/patches/linux/unixnu-target.patch
python3 scripts/linux/setup-toolchain.py --print-packages
sudo bash ../muyu-macos/scripts/setup-muyu-linux.sh
python3 scripts/linux/setup-toolchain.py --check
cd ../muyu-macos
JOBS=12 bash scripts/build-muyu-macos.sh
```

官方安装器写入 /opt/unixnu-linux 和 /usr/bin 下的 xcrun、plutil、codesign。先检查同名程序。实测主机 Python 3.12.3、CMake 3.28.3、LLVM/Clang 18.1.3。为保留增量构建目录，本机分步执行安装脚本中的配方，使用相同的 LLVM 58c46bae21181fb4240cf964461bea738d96d50e 及 llvm-xnu-builtin-type.patch，构建交叉编译器时额外指定 LLVM_USE_LINKER=lld、CMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG" 和 Ninja -j14。链接内核使用 cctools-port 1030.6.3-ld64-956.6。

设备安装脚本在临时目录中给官方 LLVM 补丁追加 patches/linux/clang-ptrauth-null.patch。XNU 12377 的 ucred.h 需要四参数 __ptrauth。使用 Clang 已有的 AuthenticatesNullValues 标志，保留空指针的签名和认证。已有旧版交叉 Clang 时官方安装器会跳过 LLVM，需要另选空的 UNIXNU_TOOLCHAIN 前缀或在原 LLVM 源码树应用补丁并重新执行 ninja -C build install-clang。--check 仅检查主机依赖。

## 参考配置

- arm64e、4 KiB CPU 页、macosx 内核目标。sheng 同时有 4 KiB 和 16 KiB 配置，uke 的 main 板文件默认是 iPadOS。这里沿用 muyu 的 4 KiB 参考路径。
- 补丁依次为架构 105、SM7675 共享层 2、macOS 72、设备层 3（控制台、参考内核条件裁剪、栈对齐）。检查器对实际构建树的 XNU 运行临时索引检查，不再改写补丁换行。
- 框架 schema 2 直接编译 dts/muyu.dts。临时 ADT 测试使用合成值，确认 Mac17,11 身份。dtc 报告 arm-io 和 interrupt-controller 的 unit_address_vs_reg 警告。DTS 初始范围从 0x80000000 开始，大小 2 GiB。6 GiB 是 DarwinBoot 请求值，只有历史 iPadOS 证据，需要当前固件最终内存图确认。
- 最小配置关闭驱动归档、原生 UFS 和要求 ArmCpu 的原生定时器。macOS 不继承旧 bootimg 的 splash、initrd 地址和探针。Sm8550Platform 按官方提交显式选择 kits/Sm8550Platform，iPadOS 21 组件输入预检通过，尚未验证完整 GPU 链接或硬件。
- 内核日志在 ../UniXNU/out/muyu/macos-27.3-26C5035r/muyu-macos/logs/。首次运行用 --skip-prelink 隔离原生链接。预链接输入可用下列命令单独获取。

```bash
python3 ../UniXNU/unixnu ipsw -D . --os macos-27 fetch KernelCache DeviceTree
```

本机提取的 kernelcache.decompressed SHA-256 为 d1003b5143ffd88439b4d45b6017f587171cfe6855660bed05370a2ea5db9fe9，与 profile 一致。

## 实机边界

Windows ADB 只读复核 muyu、SM8635、OS4.0.4.0.XOYCNXM、槽位 A，未见 unixnu 分区。禁止复用历史 SHLOG 写盘方案和 userdata 回退路径。每次测试前重新核对设备及槽位。P03 已在实机进入 XNU 并输出启动日志，P05 已启动到等待根设备，尚无根文件系统，未进入用户空间。


## 原生链接结果

WSL 已实际完成 182 个补丁的构建，启用 CONFIG_XNU_KERNEL_CHAINED_FIXUPS。arm64e MH_EXECUTE 含 LC_SEGMENT_SPLIT_INFO 和 LC_DYLD_CHAINED_FIXUPS，llvm-nm -u 无未定义符号。旧增量目录的 1002 条记录仍为 iOS 17，已归档并在新目录重建。1090 条编译记录均为 arm64e iOS 27。本次最小 kernel.macho 共 23763040 字节，SHA-256 为 dc04018702355b9668f1e3e0718bcf361116b8122256769b5ed8cb5c21a929c0。构建时间和路径可能改变下一次摘要。

首次链接发现 Linux 的 libcc_kext 固定为 arm64 iOS 17，现按 profile 生成并按目标更新缓存。reference-only.patch 只随 macOS 参考配置应用，移除缺失的退出跟踪钩子和 owner root 认证失败后的重试，未提供 GPU addon 时拒绝该路径。预链接通过栈符号和重定位检查后停在缺少源码 corecrypto 的 __fips_hmacs。不能把裸内核作为可启动的内核集合。

## P01 屏幕诊断（离线检查与实机 RAM 启动）

本机 Android 启动属性为 dtb_idx=3、dtbo_idx=0。旧资料的 4/24 不适用。使用[小米原厂线刷包](https://bn.d.miui.com/OS4.0.4.0.XOYCNXM/muyu_images_OS4.0.4.0.XOYCNXM_20261117.0000.00_17.0_cn_8306d3c307.tgz)，完整文件 MD5 为 8306d3c307a0b29e19a036da51778086。只解包，不运行包内刷机脚本。boot v4 内核 36751872 字节、无 ramdisk。init_boot v4 含 2588412 字节 ramdisk。vendor_boot v4 页长 4096、一个 vendor ramdisk 分片、四个 DTB。dtbo 只有一个覆盖层，型号为 Muyu SM8635。合并树的 GIC、UFS、8 个 CPU reg 与板级 DTS 一致，splash 与 Mu 的 Display_Reserved 均为 0xe3940000 + 0x02b00000。原厂 memory/reg 为占位值，不能推断 6 GiB 可用。

P01 在原厂启动链加载的临时 Android v4 内核位置放置 gzip(BootShim + FD)，后附原厂合并 DTB。BootShim 复制 3 MiB FD 到 muyu 的 0xa7100000。无 ramdisk、XNU、FAT、DarwinBoot 或系统安装入口。历史 compose-muyu-v0-uefi.py 需要已有 v0 基线和 FAT，本次 v4 是独立的 RAM 诊断，不沿用 v0 流程。

复现时在独立 Mu-Silicium 30cadfb43a8c2a234117a5503ca5b5c0058116c1 检出中初始化子模块。Mu_Basecore 用其自带的 c96049e1353260dadb7477a5ab70dec868db6c65，框架锁定的 cfb93724a06ff86ff5ba971413368a7809ee42a5 无法应用 Auth-Service.patch。使用项目 pip-requirements.txt 的虚拟环境，安装 acpica-tools、nasm，按本仓库 .github/workflows/build-muyu-firmware.yml 校验并放置 OneCrypto DEBUG/AARCH64。以下命令在设备仓库执行，MU 和 STOCK 分别为独立 Mu 检出和原厂镜像目录的绝对路径。

```bash
set -eu
for name in unixnu-integration sec-entry-arg reserve-abl-boot-memory macos-screen; do
    git -C "$MU" apply --ignore-space-change --unidiff-zero "$PWD/patches/uefi/muyu-$name.patch"
done
git -C "$MU/Mu_Basecore" submodule update --init --depth 1 -- \
    BaseTools/Source/C/BrotliCompress/brotli MdeModulePkg/Library/BrotliCustomDecompressLib/brotli \
    MdePkg/Library/BaseFdtLib/libfdt MdePkg/Library/MipiSysTLib/mipisyst SecurityPkg/DeviceSecurity/SpdmLib/libspdm
python3 ../UniXNU/unixnu firmware -D . --os macos-27 --uefi "$MU" \
    --edk2 "$MU/Mu_Basecore" --clang-bin /usr/lib/llvm-18/bin -j6
python3 scripts/muyu-stock-dtb.py "$STOCK" "$STOCK/muyu-3-0.dtb"
python3 ../UniXNU/unixnu bootimg -D . --os macos-27 --uefi "$MU" \
    --fd "$MU/Build/muyuPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" \
    --dtb "$STOCK/muyu-3-0.dtb" --ramdisk none -o "$STOCK/muyu-p01.img"
python3 scripts/check-muyu-p01.py "$STOCK/muyu-p01.img"
```

本次镜像 2920448 字节，SHA-256 为 8592589968f447ca3403442d314cfa4212bf792c0e8d8903373deb6d34437b39。检查器只接受本次已检查的构建。新构建摘要如有变化须重新审查。解压 FVMAIN 共 95 个文件，未发现检查器列出的 12 个存储及加载模块。变量使用 PcdEmuVariableNvModeEnable。BDS 在调用次级存储初始化前打印 MUYU UEFI P01、AfterConsole 与 GOP 尺寸，等待 30 秒后请求冷复位。不能据此证明闭源高通 DXE 绝无写盘行为，离线检查也无法确认回调是否执行。

恢复预案为只做 RAM 测试，事前确认同一设备、版本、槽位、电量与现场录像。卡死时长按电源键强制重启，必要时电源加音量下回到 fastboot 并停止。正常返回后用 ADB 核对 Android 和槽位。不切槽、不刷写、不清数据、不锁引导加载器。Fastboot 返回 OKAY 只能确认命令成功，需另行核对屏显。

### 2026-12-27 首次实机记录（UTC）

启动前核对 WSL 和 Windows 镜像摘要一致。Fastboot 返回 muyu、槽位 a、已解锁。现场有人录像并准备手动复位。

- 11:09:36 仅执行一次 `fastboot boot`。发送和启动均返回 OKAY，总用时 0.311 秒。
- 现场观察者确认屏幕出现 `MUYU UEFI P01` 和 GOP 分辨率 3200 × 2136。根据打印位置可定位到 BDS AfterConsole。未收到原始画面，复位方式未独立核实。
- 11:10:35 首次重新检测到 ADB，距发送约 59 秒。11:10:41 读取到 `sys.boot_completed=1`，仍为 muyu、SM8635、OS4.0.4.0.XOYCNXM、槽位 A、DTB 3 / DTBO 0，数据卷已挂载。

未执行刷写、擦除、格式化、切槽或分区操作。返回检查未逐文件验证用户数据。此轮仅验证 UEFI 屏显路径，镜像不含 XNU。工作区本地日志为 `logs/p01-{fastboot,time,boot,observation,return}.log`，不含屏幕输出。

## P02 交接条件检查

在 P01 的四个补丁之后、编译 firmware 之前应用下列补丁。沿用 P01 编译命令和 DTB，bootimg 输出文件名改为 muyu-p02.img，保持 `--ramdisk none`。检查两次构建时分别保留原镜像。

```bash
git -C "$MU" apply --ignore-space-change "$PWD/patches/uefi/muyu-macos-p02.patch"
# 完成 firmware 和 bootimg 后执行
python3 scripts/check-muyu-p01.py "$STOCK/muyu-p02.img"
```

本次 P02 为 2940928 字节，SHA-256 为 21d60f01d3f649e1aedc1c0b1b2125ac687034fc570de1cb656333dd7deef3b4。BootShim 与 P01 相同。逐文件对比 FVMAIN 共 96 项，仅新增 DarwinBoot，BdsDxe 更新屏显，PcdDxe 只有 RSDS 调试标识中 8 字节不同。另 11 个禁用模块均未出现，变量仍在内存中模拟。沿用 P01 的安全限制和恢复预案。

DarwinBoot 源码版本 e27fa7b0708023282b7bc9850e2b913efe96b51c。入口仅注册协议。P02 查询协议，不调用 Boot，不加载 XNU，不请求文件系统或块设备。屏显 30 秒后请求冷复位。记录以下值用于后续判断。

- GOP 的 stride 以像素计，fmt 为 UEFI PixelFormat 枚举。FB 地址与字节数均为十六进制。仅凭 3200 × 2136 不能推断实际行跨度或扫描输出地址。
- DarwinBoot 预期 rev 20000、ready 1，仅说明协议版本和入口指针符合预期。
- Largest descriptor 为单个最大 EfiConventionalMemory 描述符的基址和字节数，均为十六进制。没有尝试分配内核窗口。DarwinBoot 可合并相邻范围，最终还需核对保留区和对齐要求。

### P02 实机发送与返回记录（2026-12-27 UTC）

Windows 与 WSL 核对镜像 SHA-256 一致。ADB 核实系统版本、槽位 A、电量 40%，Fastboot 复核 muyu、槽位 a、已解锁。只执行一次 RAM 临时启动。

| 时间 | 主机观测 |
| --- | --- |
| 11:18:54 | `fastboot boot` 发送 2872 KB，Sending 和 Booting 均为 OKAY，合计 0.305 秒 |
| 11:19:51 | 首次重新检测到 ADB device，距发送 57 秒 |
| 11:19:56 | `sys.boot_completed=1`，仍为 muyu、SM8635、OS4.0.4.0.XOYCNXM、槽位 A、DTB 3 / DTBO 0，数据卷已挂载，电量 40% |

本地证据为 `logs/p02-{pre,fastboot,time,boot,observation,return}.log`。主机日志不能确认屏显和复位原因。未执行刷写、擦除、切槽或分区操作，未启动 XNU。

现场观察者随后从录像读出以下屏显值。未收到原始画面。

| 项目 | 屏显值 | 结论 |
| --- | --- | --- |
| GOP | stride 3200，fmt 1 | 行跨度 12800 字节，像素格式符合 DarwinBoot 要求 |
| FB | e3940000 | 与原厂设备树的 splash 区和 Display_Reserved 一致。字节数未报告 |
| DarwinBoot | rev 20000，ready 1 | 加载协议已注册 |
| Largest descriptor | 8c0000000，bytes 240000000 | 0x8c0000000 至 0xb00000000 共 9 GiB，可容纳 6 GiB 内核窗口 |

## 平台内核与 26C5035r 预链接

平台配置使用官方 ArmDTPlatform、ArmCpu、内核 pthread 与源码 corecrypto。保持 UFS、GPU、显示归档和 RAM 块设备关闭。Linux ld64 在内核链接时要求解析 ArmCpu 的七个可选弱引用。此配置没有平台睡眠、PSCI 深度空闲和显示状态提供者，因此只在独立 ArmCpu 副本上关闭这两个可选入口。保留 GIC 和架构定时器。未验证实机中断、SMP 或休眠。

框架指定 --os 时总是按 package.defconfig 选择配置。为保留默认最小构建，在独立本地副本应用平台映射，输出目录为 muyu-macos-platform。下列命令在设备仓库执行，首次使用空的工作目录，重跑时可跳过已完成的 clone 与 apply。

```bash
set -eu
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=false
work="$PWD/../tools"
mkdir -p "$work"
git clone --no-hardlinks . "$work/platform"
git clone --no-hardlinks ../UniXNU/drivers/ArmCpu "$work/ArmCpu"
git -C "$work/ArmCpu" checkout --detach 3c8744fc103254033712706f8c45d31d4e386a72
git -C "$work/ArmCpu" apply "$PWD/patches/linux/armcpu-console.patch"
git -C "$work/platform" apply "$PWD/patches/linux/platform-board.patch"
args=(-D "$work/platform" --os macos-27 --local-module "driver:ArmCpu=$work/ArmCpu")
python3 ../UniXNU/unixnu defconfig muyu-macos-platform_defconfig "${args[@]}"
python3 ../UniXNU/unixnu kernel "${args[@]}" --skip-prelink -j18
out=../UniXNU/out/muyu/macos-27.3-26C5035r/muyu-macos-platform
python3 scripts/stamp-kernel-ptrauth.py \
    "$out/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837.unstripped.noctf"
cp "$out/kernel/kernel.macho" "$out/kernel/native.macho"
python3 ../UniXNU/unixnu prelink "${args[@]}" --kernelcache "$PWD/../UniXNU/out/ipsw/26C5035r/kernelcache.decompressed"
python3 scripts/check-muyu-kernel.py "$out"
```

本次平台版 1090 条编译记录均为 arm64e iOS 27 内核 ABI，目标宏为 XNU_TARGET_OS_OSX。ArmCpu 和 ArmDTPlatform 通过 -Werror 构建和对象审计。两轮 corecrypto 各 529 个 C 文件零编译失败，未在实机运行自检。首次 bootstrap 只生成记录，尚未接入归档时缺少 _corecrypto_kext_start，后续正式链接已解析。

| 平台版产物 | 字节数 | SHA-256 |
| --- | ---: | --- |
| native.macho（写入 ABI 标志前） | 24246952 | 04562a24f6805f7aa926e2465abdf5734b4e5233b1be0f21c9244c4cec9ee542 |
| kernel.macho | 142082048 | d29f2251373eb115023c5df041967cfc18f68f65f4a4c914b8f7c25d9033e070 |

MH_FILESET 闭包包含 91 项，4 KiB，缺失引用和桩函数均为 0。名称匹配阶段有 139 个未配对目标，另有 7 个 personality 被剔除。kernel.json 的 mapping_complete=true、loadable=false、runtime_qualified=false。这两个值由预链接工具固定写为 false，不代表检查失败。不要将本机绝对路径、IPSW、固件、构建输出或设备标识提交到 Git。

### 指针认证 ABI 修正

最初的平台内核（kernel.macho 32ebe8a2…）不能启动。arm64e 构建缺少 `-fptrauth-function-pointer-type-discrimination`，苹果 clang 在 `-mkernel` 下默认开启，上游 clang 需要显式指定。该内核有 3747 条 blraaz、9739 条 blraa，苹果 26C5035r kernelcache 为 23 和 252648，两者的函数指针签名不兼容。参数已加入 unixnu-target.patch，只作用于 arm64e。换参数后必须使用空的输出目录。重建后为 9 条 blraaz、13477 条 blraa。

上游 clang 只写用户态子类型 0x80000002，DarwinBoot 要求内核成员与 fileset 同为 0xc0000002，否则返回 LOAD_ERROR。`stamp-kernel-ptrauth.py` 在预链接前检查上述指令比例后写入标志。上文最小内核也早于此修正，需要重建后才能用于启动。

## P03 首次加载 XNU（实机已进入 XNU，早期 panic）

依据 docs/HANDOFF-2026-11-08.md 与 12-02.md，muyu 的 ABL 忽略 v4 镜像自带的 ramdisk，改传 init_boot 的约 35 MiB 内容，因此 P03 使用 Android v0。v0 会使用内核后附的设备树并叠加 dtbo 分区，所以附原厂 vendor_boot 的 3 号 DTB（未合并 overlay），不用 P01/P02 的合并树。P03 实机已确认这条路径可用。

P03 在 P02 补丁之后应用 muyu-macos-p03.patch，新增内存盘、DiskIo 和 FAT 三个模块。UFS、SDCC 和 USB 存储模块仍排除。BDS 只接受唯一且只读的块设备，再调用 DarwinBoot。失败时显示原因，30 秒后请求冷复位。交给 XNU 后没有定时复位，需要长按电源键。没有根文件系统，预期最多到等待根设备或 panic。

```bash
git -C "$MU" apply --ignore-space-change "$PWD/patches/uefi/muyu-macos-p03.patch"
# 按 P01 命令编译 firmware 后执行。work、args、out 沿用上一节。DTB3 为 vendor_boot 中第 4 个 DTB。
export PATH="$MU/Mu_Basecore/BaseTools/Source/C/bin:$PATH"
python3 ../UniXNU/unixnu payload "${args[@]}" --uefi "$MU" --unique-chip-id 1122334455667788
python3 ../UniXNU/unixnu bootimg "${args[@]}" --uefi "$MU" --edk2 "$MU/Mu_Basecore" \
    --fd "$MU/Build/muyuPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" --dtb "$DTB3" \
    --ramdisk "$out/payload/payload.img" -o "$STOCK/muyu-p03.img"
python3 scripts/check-muyu-p03.py "$STOCK/muyu-p03.img" "$out/payload/payload.json"
```

标识 1122334455667788 是合成值。ADT 含随机种子，每次构建的摘要都会变化，需重新审查后更新检查器。本次镜像 42647552 字节，SHA-256 为 0bb8b436da0f78c4f8f085175d1e8282eab0dbe4df12743e11fe72ee9ba2a971。ramdisk 解压后与载荷一致。用主机编译的 DarwinBoot ParseKernel 源码检查载荷内核，返回成功，映像跨度 135 MiB。

### P03 实机结果（2026-12-27 UTC）

启动前复核 muyu、槽位 a、OS4.0.4.0.XOYCNXM。12:49:43 仅执行一次 `fastboot boot`，Sending 和 Booting 均为 OKAY，未写入任何分区。屏幕照片显示 XNU 日志，随后 panic：

```text
arm_vm_init.c:1378 Assertion failed: !kva_active || (ppte[i] == ARM_PTE_EMPTY) ||
((ppte[i] & ARM_PTE_HINT) == (ptmp & ARM_PTE_HINT))
```

PC 与 LR 均位于 `_arm_vm_page_granular_helper`。源码分析：fileset 的 `__PRELINK_TEXT` 段范围包住内核 `__TEXT`。`__TEXT` 先带连续页提示映射，`arm_vm_prot_finalize` 重设 `__PRELINK_TEXT` 保护时不带提示，两者不一致触发断言。UniXNU 文档记载其他 4 KiB 页设备有同样现象，用 `use_contiguous_hint=0` 解决。长按电源键后，12:53:19 恢复 adb，槽位仍为 a，系统启动完成，数据分区仍有原数据。

## P04 关闭连续页提示（实机越过 P03 断言，停在 PAC 失败）

内核与 P03 相同，只增加启动参数 `use_contiguous_hint=0`、`kt_fixed_zones=120`、`-no_slto_panic`。后两项沿用 sheng 的 macOS 配置，并非针对本次 panic。载荷参数在 platform-board.patch，固件参数在 muyu-macos-p04.patch，两者必须一致，检查器会核对。

在 P03 补丁后应用 `patches/uefi/muyu-macos-p04.patch`，重编 firmware，再按 P03 命令生成载荷并打包为 muyu-p04.img，仍用 check-muyu-p03.py 检查。镜像 42647552 字节，SHA-256 为 c2fcf9d0e80aa68c74958931d0ea9397ad69a960255b45e08ef76c7bfa17f19a。固件模块仍为 99 个，仅 BdsDxe 有代码变化，PcdDxe 只有调试 ID 不同。载荷内核与 P03 逐字节相同，ramdisk 解压后与载荷一致，ParseKernel 返回成功。封印步骤只拒绝会改写内核代码的参数，不把启动参数计入摘要，P03 补丁注释中的相反说法有误。

### P04 实机结果（2026-12-27 UTC）

13:02:09 执行一次 `fastboot boot`，两步均为 OKAY。屏幕照片显示 XNU 完成 pmap、VM、zone 和调度器初始化，识别 8 个处理器，corecrypto 的 HMAC 与完整性自检为 PASSED，随后停在：

```text
PAC failure from kernel with IA key while branching to x8 at pc 0xfffffff00c220f9c
```

PC 位于 `IOService::_Dispatch`，目标是 `StateNotificationItemCreate_Impl`。指针用判别码 0xa2a5（成员函数指针）签名，却按 0xbcad（普通函数指针）验证。上游 clang 没有 `__builtin_load_member_function_pointer`，iig 生成的 `SimpleMemberFunctionCast` 走 union 回退分支，不会重签。UniXNU `31f0aed` 让内核代码改用 `OSMemberFunctionCast`。

`scripts/check-pac-pairs.py` 扫描整个内核中签名后随即调用的指针，在 P04 内核上报告 87 处中有 81 处不匹配，全部在 iig 生成的分发函数里。它只能看到直线代码中的成对指令，通过不代表没有其他 PAC 问题。

长按电源键后，13:07:21 恢复 adb，槽位 a，系统启动完成，数据分区仍有原数据。

## P05 修正 iig 成员函数指针（实机已到等待根设备）

重建 iig 工具（UniXNU `31f0aed` 的 setup-toolchain.py 补丁），再从空目录全量重编内核。源码、启动参数和固件代码与 P04 相同，屏幕标记仍为 P04，用 XNU 版本行的编译时间区分。

1090 条编译记录检查通过。check-pac-pairs.py 报告 0 处不匹配，但修正后的调用经过 `_ptmf2ptf`，不在它的可见范围内。因此另用反汇编核对：iig 分发函数中的 102 个转换点均以 0xa83d 签名，转换后按 0x4a27 验证并重签。镜像 SHA-256 为 6de6c012264defcfd3fa7e770c439bbf401c6371140c86ae11ee070be10ed62e，ramdisk 解压后与载荷一致，ParseKernel 返回成功。

### P05 实机结果（2026-12-27 UTC）

13:18:48 执行一次 `fastboot boot`，两步均为 OKAY。屏幕照片显示 AMFI、AppleCredentialManager、CoreAnalyticsHub、网络栈（lo0）、APFS 模块（apfs-3288.60.7）和 Apple System Policy 均完成加载，最后停在：

```text
Waiting on <dict ...>IOProviderClass = IOMedia, UUID = 84581E99-85BE-4957-AC53-2947E887B3E4
```

UUID 与 profile 的 macOS 系统卷一致（照片中首位字符不清晰）。镜像没有存储设备，停在此处符合预期。NVRAM 同步返回 0xe00002d8，原因是没有 NVRAM 控制器，未见它阻止启动。照片未拍到内核版本行，但已越过 P04 的故障点。

用户重启后，13:26:27 确认 adb 已恢复，槽位 a，系统启动完成，数据分区仍有原数据。

下一步需要根文件系统。当前 Android 没有 unixnu 分区，可选 USB 外接盘（不改平板分区）或重新划分 userdata（有数据风险，需要用户另行授权）。

## 内置存储双系统准备（2026-12-27，分区已建，见文末）

用户选择内置存储，`unixnu` 定为 96 GiB。经用户同意，14:01:33 UTC 将第三方 TWRP 3.7.1_16-0-muyu（SHA-256 f2f6ca5ecc64f8fa34d96615103d473ce2351eb38e62dcde71992d42d16784ef）写入 recovery_a，覆盖官方 recovery。恢复时刷回 OS4.0.4.0.XOYCNXM 包内的 recovery.img（SHA-256 50db4514cd50cb4b8cc2b9c99aa76709ac20c0acc61266785eb6088cd3bb67f8）。TWRP 可启动，并能解密挂载 Android 17 的 /data。

只读检查：sda 逻辑扇区 4096 字节，共 61949952 个。GPT 的 32 个条目全部占用，主备表校验通过，userdata 为 LBA 2961408..61949946。官方 `scripts/dual_sys` 在条目全满时会停止，先应用 `patches/dual_sys/gpt-entry-growth.patch`（来自 unixnu-fuxi，在预留的 16 KiB 内把条目数扩到 128）。设备上的 `plan --size-gib 96` 已通过：userdata 缩至 LBA 36783871（129.02 GiB），unixnu 为 36783872..61949695，其余 31 个分区不变。plan 不写存储，执行后主 GPT 与备份逐字节一致。

改分区前须先确认 macOS 内核可读 UFS，并备好已校验的系统镜像，再由用户单独授权。board.toml 中称 probe=9 会写 vendor_boot_a 的注释已过时。

## P06 只读检查 UFS（修正后实机通过）

内核首次加入 UFS 驱动：先加载原版 IOStorageFamily 和 APFS，再启动源码编译的 NativeUfs。配置为 `muyu-macos-storage_defconfig`，步骤与 P04 相同，但用它替换 `muyu-macos-platform_defconfig`，两处 `muyu-macos-platform` 输出目录也相应改名。固件在 P04 补丁后以 `git apply --ignore-space-change` 应用 `patches/uefi/muyu-macos-p06.patch`，屏幕标记为 `MUYU UEFI P06`。

`scripts/policies/macos-27.3-26C5035r/` 是三个系统镜像的签名头和公钥，由 UniXNU 的 make-root-policies.py 生成，共逐块验证 4263936 块。私钥和哈希表只保存在本地。

归档脚本要求存在若干诊断源文件。macOS 通过 `--device kits/muyu/macos` 使用 `package/macos/package/` 中的空文件，存储路径不引用它们，因此本镜像也不含 UFS 日志写入器。iPadOS 仍用原文件。NativeUfs 新增 `native_ufs_store_readv`，因为内核链接不允许 RamBlock 的弱引用悬空。

Ubuntu 的 LLVM 18 `llvm-objcopy` 不支持 Mach-O 的 `--globalize-symbol`，需把 LLVM 24 源码树编译的 `llvm-objcopy` 放在 PATH 前面。

启动参数用 `native-ufs-probe=10`。它走正式根启动的初始化路径，使用内核自己分配的 DMA 缓冲区，校验主 GPT 的两个 CRC，读 userdata 首块，然后主动 panic 显示结果。源码审查只见 NOP、查询读取、TEST UNIT READY、START STOP UNIT（ACTIVE）和 READ(10)，没有写命令。没有选用 probe=9，因为它会清零并占用固件遗留的 16 KiB 内存，而内核可能也在使用这些页。

离线结果：1090 条编译记录，91 项预链接，check-pac-pairs.py 0 处不匹配，ParseKernel 返回成功，ramdisk 解压后与载荷一致，固件只有 BdsDxe 和 PcdDxe 两个模块与 P05 不同。镜像 42692608 字节，SHA-256 为 8c558529d8244072e9147643dd0e454838f41dbf63ee560c86f7ccf19774c619。

上机通过标准：屏幕出现 `NATIVE_UFS root check`，且 `userdata first=2d3000 last=3b147fa`，与 Android 读出的 GPT 一致。未刷根镜像时 `manifest status=1 windows=0` 属正常。

### P06 首次实机结果（2026-12-27 UTC）

15:08:08 执行一次 `fastboot boot`，两步均为 OKAY。内核启动到 UFS 初始化后 panic：`Unaligned kernel data abort`，esr 0x96000061，far 0xfffffff474060040。没有读到分区表。15:13:21 确认 Android 启动完成，槽位 a，/data 已挂载。

PC 位于 `bzero` 的 `dc zva`，由 NativeUfs 的 `hostContiguous` 调用，正在清零请求队列用的写合并页。该页物理地址为 0x8d27db000，而设备树只声明了 0x80000000 起的 2 GiB。XNU 把范围外的地址当作设备内存，设备内存不允许 `dc zva`。

Linux 内存块编号为 16..31 和 272..351（每块 128 MiB），即 DRAM 位于 0x80000000..0x100000000 和 0x880000000..0xb00000000，上限与 P02 读到的 UEFI 描述符一致。macOS 改用 `dts/muyu-macos.dts`，把范围长度设为 0xa80000000，iPadOS 仍用 `dts/muyu.dts`。8 GB 机型的布局未核实。

修正版只重做载荷。内核和固件逐字节不变，设备树除随机种子外仅 `dram-size` 不同。镜像 SHA-256 为 acaf8d263eceb1bf22fd33047bf55f5d92b282f6a39580277876af9ee58a66e6，检查器、ParseKernel 和 ramdisk 回读均通过。

### P06 修正版实机结果（2026-12-27 UTC）

15:17:32 执行一次 `fastboot boot`，两步均为 OKAY。屏幕照片停在主动触发的 panic：

```text
NATIVE_UFS root check
userdata first=2d3000 last=3b147fa
block0 magic 235a04b4 c869841b ext4magic=0d63 ext4blocks=312852503
manifest status=1 windows=0 @NativeUfs.cpp:3080
```

userdata 边界与 Android 读出的 GPT 一致，主 GPT 的头和条目 CRC 均通过驱动校验。这证明 macOS 内核能经正式初始化路径读取内置 UFS。首块没有可识别的文件系统标志，推测是 Android 元数据加密后的密文，未另行核对。尚未测试中断方式的大量读取，也未测试写入。

## P07 根启动内核的只读检查（修正后实机通过）

`muyu-macos-root_defconfig` 在 P06 基础上改用 16 KiB 页，并启用签名根、Cryptex 和数据卷挂载。UniXNU 文档默认 16 KiB，sheng 的 macOS 也用它；A720、A520 和 X4 都支持，但在本机上尚未实测。先上机做只读检查，再改分区。

- `package/macos/package/SourceRootPolicies.cpp` 去掉了 iPadOS 专用的固定摘要，仍验证每个窗口的 RSA 签名。验证在 UFS 启动之前进行，失败会以 `root policy handoff or authentication failed` 停下。
- `patches/linux/no-exit-trace.patch` 只去掉 exit-trace，取代 `reference-only.patch`。
- 根镜像用 `unixnu userdata` 生成，`--object OS.vroot=…/hashes.bin`（SystemOS、App 同理）。对象必须是纯哈希表，驱动按“块数 × 32”核对大小；用 `manifest.bin` 会被拒绝。工具最后打印的 `fastboot flash userdata` 会覆盖 Android，**不要执行**，镜像只能写入 `unixnu` 分区。
- 数据卷种子在 Mac 上生成，含账户凭证，不提交。载荷需要 `--data-ramdisk FILE`，且 `packed_data_ramdisk = true`，否则设备树会把压缩格式当成普通内存盘。

启动参数和固件与 P06 逐字节相同，屏幕标记仍是 `MUYU UEFI P06`，也没有 `data-persist`，因此不打开数据写入窗口。

离线结果：1090 条编译记录，91 项预链接，PAC 0 处不匹配，ParseKernel 成功，ramdisk 与载荷一致，签名头和种子回读一致，设备树除随机种子外只多了 `PackedRAMDisk`。镜像 55607296 字节，SHA-256 为 f112d72166d5a465005bf25edc4fd27e6174d30a4d392a00297f93f78ddacf3a。

上机通过标准与 P06 相同：`NATIVE_UFS root check` 和 `userdata first=2d3000 last=3b147fa`。它不检查根镜像内容、系统挂载和写入。

### P07 首次实机结果（2026-12-27 UTC）

15:34:38 执行一次 `fastboot boot`，两步均为 OKAY。屏幕停在 `DARWINBOOT: boot refused: Compromised Data; firmware retained`，30 秒后自动重启。15:36:40 确认 Android 启动完成，槽位 a，/data 已挂载。XNU 没有运行，16 KiB 页、签名和 UFS 都未测到。

设备树声明了 `PackedRAMDisk`，但 BDS 直接调用启动器时没有传入数据卷，DarwinBoot 因此拒绝。P06 没有数据卷，所以没有暴露。`patches/uefi/muyu-macos-p07.patch` 让固件读取 `scratch-data.img` 并传给启动器，屏幕新增一行 `Data seed … bytes`，标记改为 `MUYU UEFI P07`。镜像检查器新增一项：载荷带数据卷时，固件必须引用该文件；首次的镜像会被它拒绝。

修正版载荷与首次相同，只换固件。镜像 55607296 字节，SHA-256 为 0997c2740ab6c0e6e182a2054d0e1bc0478c2634695b399146ad72b901a20eb4，离线检查通过，尚未上机。

### P07 修正版实机结果（2026-12-27 UTC）

15:41:02 执行一次 `fastboot boot`，两步均为 OKAY。屏幕照片停在主动触发的 panic：`NATIVE_UFS root check`，`userdata first=2d3000 last=3b147fa`，`manifest status=1 windows=0`，首块内容与 P06 相同。

这证明 16 KiB 页内核能在 SM8635 上启动，根策略签名通过内核验证（失败会在 UFS 启动前停下），UFS 读取正常。数据盘在 UFS 之后才启动，因此尚未测到；根镜像内容、挂载和写入也未测。

## P08 根启动（实机进入 launchd，停在 mount-phase-1）

启动参数以 `native-ufs-root=1 muyu-root-partition=unixnu` 取代 `native-ufs-probe=10`，固件应用 `patches/uefi/muyu-macos-p08.patch`。首次启动不加 `data-persist`，数据卷只在内存中，系统窗口只读，内核不向 UFS 写数据。

载荷新增苹果原版信任缓存：`unixnu ipsw fetch` 取 StaticTrustCache、Cryptex1,SystemTrustCache 和 Cryptex1,AppTrustCache，再用 `bundle-ipsw-trust.py` 按此顺序打包，以 `--owner-trust-cache` 传入。缺少它时 launchd 无法通过 AMFI。

在电脑上用驱动的 `RootLayout.h` 解析“计划中的新分区表 + 根镜像”，得到 unixnu 36783872..61949695，清单状态 0，3 个窗口和 3 个哈希表。新分区表只改 userdata 的结束位置并新增 unixnu，条目数从 32 扩到 128；ABL 是否接受 128 项尚未在本机验证。

镜像 56008704 字节，SHA-256 为 005fbf39487e5ceab556268f9b87a7e6e2cb95431bf7aa03be1d977e9873e4eb，离线检查通过。unixnu 分区还不存在，此时启动只会报 `root partition missing`。已知缺口：`apfs-boot-shim` 需要的 `apfs_boot_util` 尚未提供，launchd 的挂载任务可能失败。

## 分区结果（2026-12-27 UTC）

用户授权后，在 TWRP 中亲自执行 `partition.py apply --size-gib 96`。F2FS 缩小、离线超级块、备份 GPT 和主 GPT 均通过脚本回读校验，随后独立读取的两份 GPT 也与计划逐字节一致。userdata 为 2961408..36783871（129.02 GiB），unixnu 为 36783872..61949695（96 GiB，sda33），其余 31 个分区不变。

apply 前需先卸载 TWRP 的 `/data/user/0` 和 `/sdcard` 绑定挂载，否则脚本会在 F2FS 缩小后停在卸载 /data 这一步。

重启 TWRP 后 `verify` 通过，/data 的文件数和占用与改动前相同。16:00:47 确认 Android 启动完成，槽位 a，/data 为 129G，说明 ABL 和 Android 都接受 128 项的 GPT。

### 写入根镜像

用户在 TWRP 中把 `userdata-root.img` 写入 unixnu。WSL 下整盘传输不可靠：`adb exec-in` 只写了约 145 MB 就静默结束，`adb push` 到块设备约 3.5 GB 后 adbd 卡死。改为每 512 MiB 一块，先 push 到 `/tmp` 核对 MD5，再 dd 写入并清缓存回读，已正确的块跳过，33 块全部通过。

最后清缓存整体回读 17603493888 字节，SHA-256 为 35b1c581c7074c626b4b3750af93901a988425e42671f1aaeafd7fd6e13de199，与本地镜像一致；主 GPT 不变。

### P08 首次实机结果（2026-12-27 UTC）

16:31:36 执行一次 `fastboot boot`，两步均为 OKAY。照片显示内核从 unixnu 挂载根系统，`/sbin/launchd` 作为 pid 1 运行，dyld 共享缓存已映射，launchd 打印 `Darwin Bootstrapper Version 7.0.0`，随后运行 fsck 和 fsck_apfs。这是 macOS 27.3 用户空间首次在本机运行。

最后停在 `userspace panic: boot task failure: mount-phase-1 - exited due to SIGABRT`。原版 `apfs_boot_util` 要在根容器中创建 VM 卷，而根容器只读。

同时 disk2 反复报告 `device is not ready`。disk2 应为数据盘：NativeRamBlock 对超过 2 GiB 的种子没有纯内存模式，持久存储打开前写入一律返回未就绪。P08 小节中“数据卷只在内存中”的判断有误，不加 `data-persist` 时数据卷不可写。

## P09 挂载替换程序与持久数据（实机越过数据卷初始化，launchd 随后中止）

- `apfs-boot-shim=1`：用官方 `scripts/macos-boot-shims/apfs_boot_util.c` 替换。在 Mac 上以 macOS 27.0 SDK 编译为 arm64e，按 16384 页临时签名；再用 `addon-add-dir.py` 做成附加包，用 `trust-append-module.py` 把 CDHash 追加到信任缓存。载荷参数为 `--gpu-addon`，包内没有 GPU 插件。
- `data-persist=2 data-reset=1`：数据写入 unixnu 末尾的窗口，LBA 41763999..61687551，在根镜像（止于 41081599）之后，并避开末尾 1 GiB 预留区。驱动对每条写命令再次核对窗口，窗口外一律拒绝。`data-reset=1` 使每次启动都从种子重新开始，调试稳定后去掉。

固件应用 `patches/uefi/muyu-macos-p09.patch`，内核不变。镜像 56008704 字节，SHA-256 为 918cb7b1c2bc2b244798b59efd82d48079777601a27531898499c846989eb5a6，离线检查通过。

### P09 首次实机结果（2026-12-27 UTC）

16:38:48 执行一次 `fastboot boot`，两步均为 OKAY。mount-phase-1、mount-phase-2、init-with-data-volume、usermanagerd、xpcroleaccountd、init_featureflags、auearlyboot 等启动任务依次执行，运行到 aidearlyboot 后停在 `initproc exited -- exit reason namespace 2 subcode 0x6`，即 launchd 收到 SIGABRT。

重启后 Android 启动完成，/data 占用与应用数不变，这是首次写 UFS 之后的检查。

## P10 launchd 兼容（实机进入稳定运行）

- `patches/xnu-27/muyu-macos-launchd-compat.patch`：新增 Darwin 26 libSystem 查询的 `security.mac.lockdown_mode_state_public`，并在 PID 1 异常退出时打印用户态调用栈。tb321fu 的记录中，缺少该接口时 launchd 停在相同位置。
- `zz-muyu-darwin26-spawnattr.patch`：直接复用 iPadOS 分支的补丁，转换 Darwin 26 的 0x100 字节 posix_spawnattr。
- iPadOS 分支的 47 位用户地址和 dyld fixup 补丁只针对 4 KiB 页，未采用。

编译记录 1090 条，闭包 91，PAC 0 处不匹配，未定义符号与 P09 内核相同，ParseKernel 成功。固件只改屏幕标记。镜像 56008704 字节，SHA-256 为 05ef48e1c6fda074d84c651560c09f8a436036dccd8223386338cb86a5216711。

16:46:17 执行一次 `fastboot boot`，两步均为 OKAY。launchd 不再中止，照片显示进程号到 758 时系统仍在运行，没有 panic。画面进入循环：seputil 反复启动并以 0 退出（本机没有 SEP）；另有 xpcproxy 反复以 0x4e00（退出码 78）结束，尚不知对应哪些服务。`Early boot complete` 和 WindowServer 的画面没有拍到。显示、输入和 GPU 驱动尚未接入。

## P11 显示、软件 AES 与 en0（实机黑屏后自动重启，原因未知）

目标是让 WindowServer 打开显示。tb321fu 的记录表明，只加显示时 WindowServer 不会打开它：AppleImage4 会一直等待 IOAESAccelerator，WindowServer 还要等以太网地址生成的 TimeSync 时钟。因此三项一起接入。

- `scripts/build-muyu-macos-display.py`：由 sheng 的 `build-gop-legacy-display-27.py` 裁剪，只构建 GopFramebuffer、SoftwareAES 和 en0，不含 sheng 的 HID、USB、Wi-Fi、蓝牙、音频、相机等部分。夹具在 `scripts/data/macos-27.3-26C5035r/`，只描述苹果 26C5035r 内核集合，不含设备地址。
- `package/macos/MuyuDisplay.cpp`：先加载苹果驱动族，再一次性注册三个类，避免类注册与驱动加载互相等待；之后在 UEFI 帧缓冲上发布显示。像素密度 344 dpi，界面缩放 2。
- `package/macos/MuyuEthernet.cpp`：不收发数据的 en0，只提供本地管理地址。`MuyuDisplayAbsent.c`：GPU、DPU、面板电源和背光尚未接入时的空实现。
- GopFramebuffer 须使用 UniXNU 的 526b52c（与夹具同期），构建时加 `--local-module "driver:GopFramebuffer=<UniXNU>/drivers/GopFramebuffer"`；iPadOS 分支固定的旧版本不变。
- 画面由 CPU 写入现有帧缓冲。没有 `dpu`、`dpu-scanout` 参数，存储驱动中为 SM8550 编写的 DPU 地址转换接管不会执行。存储写入范围与 P10 相同。

离线检查：
- NativeLegacyDisplay 483、NativeAES 285、MuyuEthernet 400 个虚表项的签名标识与苹果内核集合一致。
- 在最终内核中逐个检查 354 个原函数跳转，落点均为对应的原函数；另有 5 个数据绑定，未逐项检查。
- 编译记录 1090 条，闭包 91，PAC 0 处不匹配，没有新增未定义符号，ParseKernel 成功。
- 载荷中的数据种子、信任缓存、根镜像哈希和挂载替换程序与 P10 逐字节一致，ADT 只有随机种子不同。固件变化的模块为 BdsDxe 与 PCD。

内核 SHA-256 为 ffb87ff63ff7bcc3a0e4b19bc29fca06449b3fa9d8f2484fbdddce53dcffd481；镜像 56057856 字节，SHA-256 为 2324aad5ec04fe845468aa16e79f9d56f69a909e2ab198f0e1d60383fb17571c。

预期：屏幕文字在 WindowServer 提交第一帧后停止更新。尚无 GPU 驱动，tb321fu 在同一阶段约 30 秒后因找不到 Metal 设备而中止 WindowServer，因此这一步不会出现可用桌面。

### P11 首次实机结果（2026-12-27 UTC）

17:30:43 执行一次 `fastboot boot`，两步均为 OKAY。用户看到进程号滚动，随后黑屏，然后自动回到 Android；没有照片。约 17:33 时 Android 已重新启动，因此 macOS 运行不超过两分多钟。Android 侧没有可读的崩溃记录。黑屏是否由 WindowServer 接管显示造成、重启由谁触发，都没有证据。

## P12 日志保存（实机取回日志）

- `package/macos/MuyuLog.c`（`log=1`）：每 250 ms 把内核消息缓冲的新增内容写入 NativeUfs 的日志窗口，先写正文再写头部。窗口是 unixnu 的最后 32 MiB（LBA 61941504..61949695），在原有 1 GiB 预留区内，与根镜像和 Data 存储不重叠。驱动同时登记了其下方 256 MiB 的导出区，本写入器不使用。
- `scripts/read-muyu-log.py`：在 TWRP 中只读取回日志。
- 内核崩溃前最后不足 250 ms 的内容可能丢失，崩溃信息本身不写入。
- 主机测试以模拟存储覆盖了环形缓冲回绕和窗口写满，读回内容一致，AddressSanitizer 无报告。

其他改动只有固件参数与屏幕标记。编译记录 1090 条，PAC 0 处不匹配，354 个跳转落点正确，没有新增未定义符号，ParseKernel 成功。

内核 SHA-256 为 33a599064b22825716e3f0b9a76a6672e953babeb6bf05a4f3d50274b1c938c2；镜像 56057856 字节，SHA-256 为 44fafef1acd5cc23d66bd2bcca0a0ada1318c3bef74551081052bd901da62f7a。

### P12 实机结果（2026-12-27 UTC）与复位原因

17:41:02 执行一次 `fastboot boot`，约 2 分 49 秒后 Android 重新启动。在 TWRP 中只读取回 131354 字节日志，时间为硬件计数器秒数：

- 24.4 显示在 3200x2136 帧缓冲上启动；50.3 `Early boot complete`；en0 接入。
- 66.8 起 WindowServer 打开显示，112.2 以 SIGABRT 退出，随后重启。没有任何画面提交。与 tb321fu 缺少 Metal 设备时的表现一致，但日志中没有直接写明原因。
- 126.3 日志突然中断，没有 panic，也没有关机记录。

复位原因的证据（均为 TWRP 只读读取）：

- PMIC 复位历史：普通重启记为 HARD_RESET（已用一次 fastboot 重启对照），异常复位记为三次连续的 WARM_RESET，触发源都是 PS_HOLD，不是过温、欠压或 PMIC 看门狗。
- `rawdump` 分区中有固件写下的小型转储。其中 Gunyah 日志反复记录 1、2、3、4、7 号核心的取指异常，地址都是 0xfffffff00bcc3200，即本内核异常向量表 0xfffffff00bcc3000 的同步异常入口，出错的物理页为 0。转储不带日期，只能确定来自向量表位于该地址的内核（P09 至 P12）。
- 内核只读取 `smp`（默认 1），命令行中的 `sheng-smp=0` 从未生效，因此七个次核一直被启动。
- 次核在关闭 MMU 时读取 `cpu_ttep`，而 XNU 从未把它写回内存，读到 0 后便陷入上述循环。tb321fu 记录过同一问题。

## P13 单核对照（实机稳定）

- 参数改为内核实际读取的 `smp=0`。其余 36 个参数均已核对，在内核中都有对应名称。
- `patches/xnu-27/muyu-cpu-start-ttep.patch`：启动次核前把 `cpu_ttep` 写回内存（多核时才起作用）。
- `MuyuLog.c` 新增 `autoreset=<秒>`：根文件系统挂载后计时，到时写一行日志，再用 PSCI SYSTEM_RESET 重启，测试不再需要人工按键。
- 编译记录 1090 条，PAC 0 处不匹配，354 个跳转落点正确，没有新增未定义符号，ParseKernel 成功，载荷中其余文件与 P11 相同。

内核 SHA-256 为 bc5ec367b77b71b6fa32b6dbdf17c5f5cf6880148132af0a793e536ed5879ee6；镜像为 8725307d0bbf0110c4c00a5967a705fa16be0c7c60ad5fc9cc907aaa95d57f2b。

18:02:21 启动，运行到第 264 秒由 autoreset 重启。PMIC 历史没有新的 WARM_RESET，`rawdump` 内容未变，P11、P12 的异常复位不再出现。cpu1 至 cpu7 的服务一直处于忙状态，WindowServer 启动后没有打开显示。

## P14 多核（实机稳定）

同一内核，只把参数改为 `smp=1 armcpu-spi-ipi=1`。镜像 SHA-256 为 e1fe7ea6e9087d836bf57479fcbe66bf14cae1d1af5fa4c8f4e9052b38b41503。

18:10:18 启动，运行到第 264 秒由 autoreset 重启，没有异常复位。WindowServer 每次打开显示约 30 秒后以 SIGABRT 退出并重启，没有画面提交。这与缺少 Metal 设备的表现一致，日志没有直接写明原因。下一步是 GPU 与 Metal 插件。

## P15 至 P26：GPU、触摸与桌面

### 来源与固定版本

使用前逐仓审查了代码，未发现下载执行、外传数据或越界写盘的行为：NativeMetal 16b0bf51252e8b41ef8315dc8b70d90d4989138e、Adreno735 7e2d8cfa53145cc28b7f2b7047c2b51f3c84ddae、UniXNU-sm7675-common 00ade5a1c21e9cb62034636b4fcc127effd6567d、UniXNU-uke dca14dccc07bc9ef6378d0e81c895e709f5c6e55。IOHIDFamily 用苹果公开的 2238.120.5。GPU 固件取自本机 vendor 分区，SQE 与 ZAP 的哈希与旧记录不同，已按本机实测值更新 board.toml。固件、插件、着色器缓存和 SDK 头文件均不入库。

### 改动

- `board.toml`：加入 Adreno740、AdrenoMetal、AdrenoFirmware、AdrenoPM4、ArmSmmu4K、QcomGeniSpi、ShengNovatekTouch 组件；载荷 176 MiB。
- `package/macos/GpuPowerProbe.cpp`：Adreno 735 上电。
- `package/macos/MuyuTouch.cpp`（`muyu-touch-drv=1`）：把触摸屏作为绝对坐标鼠标接到原版 IOHIDDevice。单指为左键，双指为右键。`muyu-touch-test=1` 从同一路径注入两次点击，只用于测试。
- `package/macos/MuyuLog.c`：panic 文字与消息缓冲写入日志窗口；每 30 秒存一张四分之一大小的截图；Gunyah 看门狗保证测试镜像在卡死时也会重启。`scripts/read-muyu-log.py` 取回日志、panic 和截图。写入范围仍是 unixnu 最后 32 MiB。
- `scripts/xnu-panic-screen.c`：panic 画面停留 90 秒后重启。正式安装的内核不能带此行为和 `autoreset`，否则会循环重启。
- `patches/xnu-27/muyu-block-descriptor.patch`：苹果 kext 的 block 描述符带签名，本内核的 `_Block_copy` 按未签名读取而 panic（P19、P20），读取前剥去签名。
- `patches/xnu-27/muyu-display-method-trace.patch`：按选择子统计显示用户客户端的调用与失败，仅供诊断。
- `scripts/build-muyu-macos-display.py`：编译共用显示驱动的一份副本，把固件上电声明从 `{1,0,0,1,1}` 改为 `{0,1,0,1,1}`。原因见 P25。UniXNU 主体未改。

### 实机结果（均为 `fastboot boot`，未写 boot 分区）

| 版本 | 结果 |
|---|---|
| P15 | panic：`wrong externalMethod for IOUserClient2022`，由诊断探针引起，已去掉 |
| P17、P18 | GPU 上电，插件加载 |
| P19、P20 | panic：block 描述符签名 |
| P21 | 无 panic，GPU 挂起恢复 44 次 |
| P22 | `sheng-gpu-owned-coherent=1` 后挂起为 0，进入 uid 501 用户会话 |
| P23、P24 | 截图证明屏幕仍是控制台文字；WindowServer 的提交全部返回成功，但驱动一帧都没收到 |
| P25 | 桌面显示，79 次提交全部通过校验 |
| P26 | 注入点击后 Finder 窗口和苹果菜单依次打开 |

P24 的原因：原版显示族的提交函数在 requested 状态字为 0 时丢弃画面并返回成功，而共用驱动只声明了 powered。uke、e5、diting 的记录中有同样现象。

预编译着色器放入插件包的 `air-cache`，首次启动不再现场编译。P25 收集到 560 个新着色器，P26 的 Dock 因此约在第 115 秒出现，P25 是第 145 秒。

P25 镜像 261e085fa7f5be7293ff10023ea00f6d8684f15b1aaa2adf7a3c47a313f5987c，内核 2ce651103a263467959b6cafe009749149c8829c41c4f20b263184c04d7aacce。P26 镜像 7b56f71dd72ff942aca25baf51d781a8dcc52869862d59857921dc372e6afdf6，内核 4f7f11dda45e8d2161de3a1b508fa019ed625fa7ee2d95219b78cca9d3b0f77a。

未验证：手指触摸的方向与手感。没有密钥服务、Wi-Fi、音频、USB 和电池驱动。

## P27 至 P36：安装前的测试

P27 至 P32 每次运行约 16 分钟，之后 3 至 5 分钟，均由 `fastboot boot` 启动。

- P27 去掉 `data-reset=1`：Data 保留了上次的内容。空闲 10 分钟后显示休眠，点击可唤醒，但停在要求密码的锁屏，而本机没有键盘。锁屏状态会写入 `com.apple.loginwindow` 的 `autoLoginUserScreenLocked`，重启并自动登录后仍是锁屏。
- P28 在第 54 秒 panic：`Interrupts held disabled timed out: 744 us >= 625 us`。这是 DEVELOPMENT 内核的延迟检查，本内核按 iPhone 平台编译，上限为 500 us；源码中其他平台为 35 ms，抢占检查默认关闭。改用 `interrupt-masked-debug-mode=0 sched_preemption_disable_debug_mode=0`，此后 P29、P30 各跑满 16 分钟，没有 panic。
- 上述运行都以强制复位结束，其中一次是 panic。之后在 Mac 上用 `fsck_apfs -n` 检查 Data，容器和卷均正常。
- P29、P30 证实内核的 `kIOPMDriverAssertionPreventDisplaySleepBit` 不能阻止显示休眠，已删除。
- `scripts/muyu-apfs-boot-util.c` 取代 UniXNU 的 apfs_boot_util 替换程序，在第 2 阶段写入两个初始设置：显示与系统不自动休眠、打开辅助功能键盘。文件已存在时不改动，用户可在系统设置中更改。编译方法与原替换程序相同，CDHash 追加到信任缓存。
- P32：连续 11 分钟没有触摸，显示没有休眠，也没有锁屏。键盘没有出现：Assistive Control 已启动，但没有 `AssistiveControlType`，不开窗口。
- P33：加上 `AssistiveControlType=2`（UniversalAccessCore 的 `UAVirtualKeyboardSetEnabled` 在不用停留点击时写入的值），键盘在桌面和锁屏上都出现。锁屏上输入密码解锁还没有试过。
- P34：测试点击打开聚焦搜索，键盘上的 S 打进搜索框并得到结果；2 秒后的 A 只移动了指针，没有打出字，原因未查。
- P36 与正式版 P35 只差 `autoreset=200`，沿用 P34 的 Data：第 115 秒的截图中桌面、程序坞和键盘都已出现，没有锁屏，没有 panic。
- P35 镜像 f367b9e9b452e50ee3fff9fdaf4ba129b303f433c27913d5ba75dbecc04cf906，`boot_a` 内容 718f21722c970c80e2e6fdbcc7887e8959aff10373d09bffbfe342d242ea1e4a，内核与 P34、P36 逐字节相同。
- 诊断功能（截图、方法统计、看门狗、panic 后 90 秒复位）只在有 `autoreset` 时启用，因此测试版与安装版是同一个内核。

## P37 诊断版（仅限临时启动）

P35 的日志在下一次启动前从 TWRP 取回，最后写入时间为启动后 6798 秒，3275795 字节，SHA-256 为 `7bf93e7cc20c2f877ccaf82e2f45e6ad4cebcc6063c681daee72493b8ff64450`。未见 panic，窗口外接管和拒绝均为 0 页，前四次复制每次 27340800 字节。没有截图，无法据此判断前台操作。

P37 沿用 P35 的 6 GiB 窗口、CPU 复制和持久化 Data。固件在 P35 后叠加 `patches/uefi/muyu-macos-p37.patch`，构建工作副本的 macOS `kernel_args` 在 `log=1` 后加入 `autoreset=180`。两处同时改，保留 `muyu-root-partition=unixnu`，不加 `data-reset`。安装配置不含此超时。工作区依次执行 `bash tools/firmware.sh`、`bash tools/root.sh`、`bash tools/image.sh 37`，打包脚本沿用 P36，只改输出文件名。镜像 SHA-256 为 `1e2502a5f01eebd38f04c03ed0a62eb359914abf37e47919746e34bd4ff76b91`，内核为 `083274bbc74cdc0dc5c6066259a489b03df77a4d44bb62fd6f5189adb8118c7f`。离线检查 91 个预链接条目，429 个绑定检查通过，6 对签名调用无错配。与 P36 比较，Data 种子、vroot、信任缓存与 GPU 附加包一致。

- 内存沿用 UniXNU 的 `window-outside-memory-adoption.patch`。设备层 `patches/linux/muyu-outside-trace.patch` 记录最多 256 个事件，到接管阶段再打印。先看 `muyu outside` 的窗口、结果和 `dropped`，再核对 loader、reserved、candidate 和 aligned-span。DarwinBoot 的 `DarwinOutsideRangesEx` 用零填充未使用的表项，日志中的 `invalid [0x0,0x0)` 代表空槽。candidate 经过保留区扣除和整页对齐，最终接管数以 `memory outside the span` 为准。
- 显示复用 GopFramebuffer 的 `native_legacy_copy_timing_observed`，测量包括写屏障。定时测试中日志线程每隔至少一秒汇总，按 CNTFRQ_EL0 换算微秒，`cps_x100` 除以 100 即每秒成功 CPU 复制次数。它不能直接衡量面板刷新或应用提交帧率。并发采样冲突计入 `missed`。空闲页每页 16 KiB，压缩页数为压缩前的逻辑页数。
- 在设备仓库运行 `python3 scripts/summarize-muyu-macos.py ../logs/p37-kernel-device.log`。加 `--start 90 --end 120` 可按开机秒数筛选完全落在区间内的样本。均值按复制次数加权，空闲区间计入总时间。

### P37 实机结果

`fastboot boot` 临时启动，204.650 秒记录自动复位，日志写到 205 秒，456574 字节，SHA-256 为 `0a8688ab82fc59bc6f85a85b096c0ff8f13fb291038abeb92103fe599a020079`。没有 panic 记录。TWRP 取回日志后已确认 Android a 槽启动完成。未刷写，未重建 Data。

- 21.856 秒，窗口为 `[0x8c1004000,0xa41004000)`。DarwinBoot 的 64 个槽中有 41 个空槽。窗口上方的 `[0xa41004000,0xb00000000)` 被拒绝，一段不足整页，另有一段被保留区 `[0xff800000,0xffb80000)` 切开。低地址 18 段合计 1319.375 MiB，高地址 4 段合计 934.016 MiB。
- 对齐并把上界向下限制到窗口起点所在的映射块后，跨度为 `[0x80000000,0x8c0000000)`，即 33 GiB。日志为 `result=span-over-4GiB dropped=0`，22.282 秒确认接管 0 页、拒绝 0 页。当前实现为跨度中的每一页分配元数据。先验证单个连续地址区间，保留 4 GiB 限制，避免把两段 DRAM 之间的空洞计入。
- 54、84 秒截图均为密码锁屏，两张截图没有捕获屏幕键盘。用户另行确认早晨手动测试时已用锁屏键盘输入密码并进入系统。53.83 秒起有触摸上报。95.74 秒面板状态为开，105.74 秒变为关，115、145、175 秒截图全黑。不能用本轮判断桌面交互性能。
- 179 组样本共 401 次复制，无采样冲突，平均 86.437 ms，最长 160.053 ms。54 至 84 秒内的 29 个完整区间共 29.122 秒，217 次复制，平均 87.623 ms，最长 140.676 ms，每秒 7.45 次。单次平均耗时超过 30 帧目标的 33.33 ms 预算。该区间空闲页折合 54.8 至 169.4 MiB，压缩逻辑页 18057 至 60425。空闲页不包含全部可回收内存。

## P38 高地址内存接管（12 GiB 机型，临时启动）

P37 显示两组候选地址的跨度为 33 GiB。原计划先试低地址，核对实机 TWRP 的 `/proc/iomem`、`/proc/device-tree/reserved-memory/*/reg` 和原厂 DTB 3 + DTBO 0 后改选高地址。低地址候选与 Gunyah、固件、启动画面及受信任界面虚拟机的预留区有交集。高地址以下三段在 P37 都由 DarwinBoot 提供，逐段与 TWRP 的 System RAM 相符，没有与固定保留区重叠。GPU 微码、GMU 和 LLCC 保留区均在低地址。

| 物理地址（左闭右开） | MiB | 16 KiB 页 |
| --- | ---: | ---: |
| `[0x880000000,0x8af900000)` | 761 | 48704 |
| `[0x8b0000000,0x8b7f00000)` | 127 | 8128 |
| `[0x8b8100000,0x8b9f00000)` | 30 | 1920 |

`patches/linux/muyu-high-ram.patch` 只在 `muyu-high-ram=1` 时收窄加载器列表。只接受本次加载器提供且完整落在上述任一段内的范围。仍要扣除 kept、按整页对齐、通过 4 GiB 跨度检查并逐页探测。主窗口仍为 6 GiB。P37 的第四段与主窗口共用一个 32 MiB 页表映射块，超过向下取整后的映射上界，因此排除。对齐后的跨度为 928 MiB，其中两处空洞共 10 MiB，理论可接管上限为 918 MiB。

构建时从 P35 直接应用 `patches/uefi/muyu-macos-p38.patch`，无需叠加 P37 固件补丁。在工作副本 macOS 的 `log=1` 后依次加 `autoreset=180` 和 `muyu-high-ram=1`，打包脚本沿用 P37，版本号改成 38。安装配置默认不启用。内核 SHA-256 为 `1d0aa2f3c551ac25b58006ab02eb301ea86a7af20754910d896bae3f4194fedf`，镜像为 `013ab65920a0bcd115337b412149a472177892cb8aeee577bb0369d7e4174a26`。预链接和镜像检查通过，Data 种子、信任缓存、GPU 附加包和 vroot 与 P37 一致。

在设备仓库执行以下检查。第一条编译打过补丁的内核筛选函数，用模拟设备树检查默认行为、保留区、跨空洞和对齐。第二条核对实际接管范围、逐段计数和内核总计。启动页数加接管页数是内核计数，不能替代「关于本机」的显示结果。

```bash
python3 scripts/test-muyu-high-ram.py ../UniXNU/out/muyu/macos-27.3-26C5035r/muyu-macos-root/tree/.cache/xnu-work
python3 scripts/summarize-muyu-macos.py ../logs/p38-kernel-device.log
```

### P38 实机结果

本轮临时启动，日志 SHA-256 为 `35e493a9daaac182120405630ea710dd57727128f98e4b654548ec6baa50336b`，443452 字节，写到 205 秒。21.315 秒记录 381280 个空闲页和 11936 个已占用页。21.833 秒记录 `result=accepted dropped=0`，逐段接管 48704、8128、1920 页，各拒绝 0 页。22.192 秒内核汇总为 `58752 pages adopted, 0 refused`。合计 451968 个 16 KiB 页，即 7062 MiB（6.8965 GiB）。日志线程采到的空闲内存峰值为 6680.2 MiB，已超过主窗口容量。

55.53 秒起内核收到触摸事件。用户报告点击锁屏密码框没有弹出虚拟键盘，故未核对「关于本机」。135 秒面板开启，145 秒已关闭。204.506 秒记录定时复位，未看到 panic，75 次 GPU 硬件故障寄存器采样均为 0。取回日志后已确认 Android a 槽正常启动，电量 21%。短测未覆盖 30 分钟压力、重启后 Data 文件系统检查或桌面流畅度。P38 通过启动参数启用，构建工作副本已恢复 P35 的固件和默认参数，未写入 boot 分区。

## P39 上移主窗口（12 GiB 机型，临时启动）

P38 的窗口始于 `0x8c1004000`，其上方约 3 GiB 无法走窗口外接管。P39 仍用 6 GiB 主窗口，把更多高地址 DRAM 留在它下方。沿用 DarwinBoot 的 `DarwinWindowStart` 和 XNU 的逐页探测，没有修改 UniXNU。

- 从安装版工作副本出发，先按原流程准备好 `tools/platform`，再在该目录应用设备仓库的 `patches/linux/muyu-p39-board.patch`。固件在 P35 基础上单独应用 `patches/uefi/muyu-macos-p39.patch`。两处参数同时加入 `autoreset=180 muyu-high-ram=2 window-auto=0`。打包脚本沿用 P38，输出版本改为 39。测试完撤下这两份补丁。
- 主窗口下限 `owned_memory_floor=0x96c000000`，`owned_memory_excluded_ranges=64`。DarwinBoot 需要排除表才能使用窗口下限。关闭自动扩窗以固定 6 GiB。内核链接地址在 32 MiB 块内偏移 `0x1004000`，预期窗口为 `[0x96d004000,0xaed004000)`。末端距 TWRP 高地址第一处预留区 `0xaeec10000` 约 28 MiB。
- 模式 2 要求实际窗口大小及所在映射块符合预期，否则记录 `unexpected-window` 并放弃额外接管。沿用 P38 的三段，另取本次加载器提供的 `[0x8c0000000,0x96c000000)` 内整页，最多 2752 MiB。末尾与主窗口共享映射块的部分记录为 `window-twig`，不交给页分配器。保留 4 GiB 跨度上限、保留区扣除与逐页探测。
- 内核 SHA-256 为 `b111616866da304e3d3ed12ecf59b791defe45b967d99ac8f9fff4dbbc79f7f8`，镜像为 `0380684f35547641e8b298aa818bfd8fa84b476bce540f168deacca86094e62a`。与 P38 比较，最终 ADT 仅新增窗口下限、排除表以及随机种子变化。Data 种子、信任缓存、GPU 附加包与 vroot 一致。复用 P38 的主机测试与日志汇总命令，日志文件名改为 P39。

### P39 实机结果

临时启动后，21.909 秒记录 381168 个空闲页、12048 个已占用页，窗口内排除 0 页。22.417 秒确认主窗口起点为 `0x96d004000`，大小 6 GiB，接管跨度为 `[0x880000000,0x96c000000)`。前三段与 P38 一致，第四段接管 176128 页。23.051 秒内核汇总 `234880 pages adopted, 0 refused`。合计 628096 个 16 KiB 页，即 9814 MiB（9.584 GiB），比 P38 多 2752 MiB。空闲内存峰值 9447.2 MiB。

按两段 DRAM 共 12 GiB 计算，未接管的 2474 MiB 包括以下部分：

| 区间 | MiB | 原因 |
| --- | ---: | --- |
| 低地址 DRAM | 2048 | 与高地址相隔 30 GiB，现有单一映射跨度最多 4 GiB。部分候选与固定预留区重叠 |
| 高地址前三段之后的三处间隔 | 106 | 分别为 7、2、97 MiB，加载器没有提供 |
| 主窗口起点所在映射块的前部 | 16.015625 | 按 32 MiB 边界截断，避免和主窗口共享映射块 |
| 主窗口上方 | 303.984375 | 当前内核只接管窗口下方的页，且 TWRP 记录了顶部保留区 |

55 秒截图为密码锁屏，86 秒面板已关闭。205.431 秒定时复位，日志写到 206 秒，443796 字节，SHA-256 为 `bcf4437531b3e4350c926ad8006660b0e7f8c97f572b04c820682d86ed6a4eb0`。未见 panic，80 次 GPU 硬件故障寄存器采样均为 0。取回日志后确认 Android a 槽启动完成，电量 20%。未写入 boot 分区，工作副本已恢复默认固件和启动参数。尚未验证「关于本机」、桌面交互、30 分钟内存压力及重启后的 Data 文件系统。

## P40 锁屏键盘（临时启动）

P39 停在密码界面。P40 的启动替换程序在第 2 阶段只读检查 loginwindow 设置。当 `autoLoginUserScreenLocked` 为真时，尝试为对应账户恢复 `virtualKeyboardOnOff=true` 和 `AssistiveControlType=2`。不修改登录策略，仍需本人输入密码。保留其他偏好项，以临时文件原子替换；文件损坏、属主不符或存在硬链接时跳过修复。

- 在普通 macOS 用户下运行 `python3 scripts/test-muyu-keyboard.py`。编译启动替换程序时链接 CoreFoundation，并同步更新附加包和信任缓存。
- 从 P35 固件应用 `patches/uefi/muyu-macos-p40.patch`，平台沿用 `patches/linux/muyu-p39-board.patch`。内核与 P39 相同，保留 `autoreset=180`，只供临时启动。
- 镜像 SHA-256 为 `398b3ab92ac26024dea0745510e3df68394bdcd7d95e4fabe55da06f505968c8`。将 EDK II 的 TianoCompress 放入 PATH 后，运行 `python3 scripts/check-muyu-p03.py <镜像> <payload.json> --framework ../UniXNU`。P39、P40 各自解包校验通过，P40 配 P39 清单因 SHA-256 不符被拒绝。P40 附加包内 `bootshim/apfs_boot_util` 的 SHA-256 为 `f84781f8802d2298491019c17867ff2eef1cb828104bf0087da3c790fc3edf0d`。首次 fastboot 传输完成。P39 和 P40 启动参数相同，不能仅凭参数判定版本。

### P40 实机结果

12 月 30 日重启进 TWRP 取回上一轮的日志，445800 字节，SHA-256 为 `42521dd03326502df27e3113828d1064b15fe36fb5d595ed348ae5d970373533`，与 P39 不同。按最后一次临时启动记录归入 P40。55 秒为密码界面，85 秒已进入桌面，205 秒仍可见辅助键盘和「关于本机」。没有截到输入密码的过程，不能确认键盘如何出现。204.837 秒记录 autoreset，未见 panic。内核管理 9814 MiB。

末次 formats 的第 3、10 项均为十六进制 23e，574 次均为半精度表面 CPU 路径。用 `python3 scripts/summarize-muyu-macos.py <日志> --start 85` 统计，120.579 秒内复制 305 次，均值 76.464 ms，最大 116.513 ms。这个计时不含源映射和缓存维护，复制次数不能当作屏幕刷新率。

## P41 半精度画面转换（临时启动）

查阅 [UniXNU 组件目录](https://unixnu.com/reference/components) 和本地 GopFramebuffer 的 NativeLegacyDisplay.cpp。原有 fb-diff 分支位于半精度路径返回之后，无法加速该转换。设备构建脚本只在编译副本中替换 convertHalfRows 内层循环，保留源映射、色彩表、边界检查和写入屏障。四个连续像素完全相同时只查一次 RGB，按对齐的 64 位写出两像素，行首和尾部可单独写一个像素。固件从 P35 应用 P41 补丁，平台沿用 P39，附加包、信任缓存及 Data 种子沿用 P40。

主机回归命令如下，96 组输入与原标量实现逐字节相符。

```bash
g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined scripts/test-muyu-half-row.cpp -o /tmp/muyu-p41-row
/tmp/muyu-p41-row
```

P41 内核 SHA-256 为 `ba92fa023230bca6c67cd50b8c3b80027638322d0527518a0b17c56ee3a48387`，临时镜像为 `48f024318aab11a8f7871020f4d41cf03a9234fba6eafa4caf8d4639f4f75f6c`。1090 项编译记录通过检查，与 P40 相比没有新增未定义符号。完整解包校验通过，固件和平台参数一致。

### P41 实机结果

12 月 30 日临时引导，日志 442160 字节，SHA-256 为 `62c55b2b69c24ca211fc82c8e32b3ab2b5215eb4e18772c9a7a89455b7b4d57b`。第 55 秒已显示桌面窗口和屏幕键盘，第 85 秒在照片应用，第 176 秒可见桌面和键盘。第 194.919 秒触摸统计 1981 个接触报告全部发布，错误 0。第 205.227 秒定时复位，未见 panic。内存仍为 9814 MiB。取回日志后 Android a 槽启动完成，电量 25%。

用 `python3 scripts/summarize-muyu-macos.py <日志> --start 85 --end 205` 对比完整采样区间。

| 版本 | 采样秒数 | 复制次数 | 平均耗时 | 最大耗时 | 漏采 |
| --- | ---: | ---: | ---: | ---: | ---: |
| P40 | 119.575 | 305 | 76.464 ms | 116.513 ms | 0 |
| P41 | 118.538 | 662 | 58.383 ms | 104.125 ms | 0 |

均值下降 23.65%，两次窗口内容和操作不同，尚不能隔离代码改动带来的收益。P41 仍超出 33.33 ms 的整帧预算。未发现上游半精度路径传入变化区域。下一步可测试按块比较前后帧，记录跳过的写入量及比较成本，并验证切换表面、熄屏唤醒后的全帧刷新。

## P42 GPU 与显示分段计时（临时启动）

参照 [GPU 帧诊断](https://unixnu.com/zh/porting/gpu-diagnostics) 和 [NativeMetal 架构](https://github.com/UniXNU/LLM-Docs/tree/main/native-metal)。本机沿用 P41 的 NativeAdrenoMetalV2、半精度 CPU 写屏和 Data。平台从安装配置应用 `patches/linux/muyu-p42-board.patch`，固件从 P35 应用 `patches/uefi/muyu-macos-p42.patch`。P42 两份补丁已包含 P39 内存参数，不重复叠加。

- `gpu-trace=1` 开启 NativeGpuTrace 环。`sheng-gpu-timeline=1` 在两条命令环启用 CP 时间戳。本机的 MuyuDisplayAbsent.c 将 boot_latency_enabled 固定为 0，gpuPerfTick 会提前返回，本轮未启用依赖它的 `gpu-perf=1`。
- 仅在有定时复位的日志线程每秒读取一次，最多 4096 条，仅输出汇总。按 NativeAdrenoSubmit::noteJobTime 的规则，时间戳状态为 31、结束晚于开始且跨度小于 60 秒才计入 GPU 作业耗时。计数器为 19.2 MHz，包含所有进程的作业，不能当作一帧的渲染时间。
- 以请求 ID 匹配 GopFramebuffer 事件。1 到 7 表示验证至开始传输，2 到 3 表示显式等待，7 到 6 表示开始传输至提交给显示族完成处理。该区间包括映射、缓存维护与画面复制，不代表面板亮起的时间。原有 `muyu perf` 单独统计转换和写入。两类采样边界可能相差一帧。
- 主机测试在设备仓库运行 `g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=undefined -I../tools/uke-src/Adreno740 scripts/test-muyu-gpu-trace.cpp -o /tmp/test-muyu-trace && /tmp/test-muyu-trace`。日志用 `python3 scripts/summarize-muyu-macos.py <日志> --start 85 --end 205`。
- 内核 SHA-256 为 `780810724673038e2bbe5dae1f6e5952874aebccd46543e378df2052cdfcc9f6`，临时镜像为 `ac0eda468bc82a0e44cb4ec8fc003ee56c052927e50e58d782ab35c076cd09fe`，完整解包校验通过。两个启动参数之外，P41 和 P42 的内核参数相同。

### P42 实机结果

12 月 30 日临时启动，第 55 秒已有桌面与键盘，第 85 秒可见音乐应用。第 205.047 秒定时复位，内核日志 415342 字节，SHA-256 为 `e2203c105778abd75fadae1b55bd79242486234e932d6081ca9de71ea5f8a49a`，未见 panic。取回后 Android a 槽启动完成。内核管理 9814 MiB。

全程 659 次 GPU 提交均完成并有有效硬件时间戳，作业平均 3.711 ms，最大 113.419 ms。追踪开启后 168 组 trace 与紧随其后的 perf 逐组帧数一致，累计 244 帧，与 formats 的十六进制 f4 一致。丢失、未匹配、恢复和显式等待计数均为 0。部分 trace 行与之前的系统消息粘连，时间取紧接着的 perf 记录。

| 内核时间 | 显示帧数 | 验证至传输均值 | 传输至完成均值 | 其中转换与写入均值 | GPU 作业数 | 作业均值 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 55 至 85 秒 | 65 | 0.403 ms | 64.236 ms | 56.233 ms | 109 | 7.880 ms |
| 85 至 205 秒 | 108 | 0.456 ms | 67.596 ms | 55.167 ms | 447 | 2.426 ms |

后一个区间 CPU 转换与写入占传输至完成耗时约 82%，其余约 12.4 ms 还包括映射、缓存维护和完成处理。未采集用户态逐帧编码和面板实际翻页，不据此推算交互帧率，也不能排除 GPU 长尾。P42 沿用 P41 的渲染路径，两个版本的操作场景不同。

## P43 半精度转换并行测试（临时启动）

### NativeMetal 的适配范围

核对运行包记录的 NativeMetal 提交 `16b0bf51252e8b41ef8315dc8b70d90d4989138e`：

- 在 `rust/metal-plan/src/batch_builder.rs`，只有 PlannedOp::PresentScanout 分支调用 `validate_gop_scanout_target`。该检查接受 3048×2032 和 3000×2120。不能直接用它提交 3200×2136 的屏幕。当前显示驱动仍在执行半精度 CPU 转换，P42 的计数不支持把卡顿归因于此处拒绝。
- `objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm` 的 `newBufferWithBytesNoCopy` 走导入、页对齐与资源视图创建。线性缓冲区上的计算转换可以独立验证，尚不能确认扫描缓冲能被这条路径成功导入。
- `rust/backend-xnu-adreno/src/abi.rs` 定义了等待与完成方法，查询模式的实现在 `lib.rs`。本次核对没有找到 NativeMetal 用户态等待并完成 GOP 帧的循环。设备的 MuyuDisplayAbsent.c 也仍将 `native_gop_handoff_call` 和 `native_gop_handoff_memory` 实现为空接口。必须连同显示端和接收端一起验证。
- 参考着色器来自 AdrenoMetal 源码中的 `shaders/scanout_convert.ll`。这里只在主机测试转换运算，没有引入旧版 Metal 运行时或更换插件。实际装入 NativeMetal 的计算管线、共享缓冲导入、完成同步和退出回退仍需实测。

从工作区根目录执行主机测试。Clang 按主机指令集编译参考着色器的 LLVM IR，对比两种颜色编码、完整 3200×2136、带行填充的奇数宽度和边界工作组。六组与 CPU 结果逐字节一致。

```bash
clang-18 -Wno-override-module -O2 -c tools/uke-src/AdrenoMetal/shaders/scanout_convert.ll -o /tmp/p43-convert.o
clang++-18 -std=c++17 -O2 -Wall -Wextra -Werror -IUniXNU/drivers/GopFramebuffer muyu-macos/scripts/test-muyu-half-frame.cpp /tmp/p43-convert.o -o /tmp/test-muyu-frame
/tmp/test-muyu-frame
```

### 内核与显示

沿用 P42 的计时和用户态附加包。平台从安装配置应用 `patches/linux/muyu-p43-board.patch`，固件从 P35 应用 `patches/uefi/muyu-macos-p43.patch`。新增 `muyu-half-workers=3`，只在定时测试时创建辅助线程。每次领取连续 32 行，显示线程也参与。每个线程在结束前执行写入屏障，最后一个线程完成后才允许释放映射。未启用时继续单线程执行。

内核 SHA-256 为 `d1ab4dc339b6fc805ec305337ca62a73cf249bbe0fd62e37284355655547cb38`，镜像为 `4570140aba0c58f106a6bc63180230c06228ba8c291f755e30c258fd7038d29d`。1090 项编译记录、启动参数和完整载荷解包检查通过。

### P43 实机结果

12 月 30 日临时启动，第 25.021 秒确认 3 个辅助线程已创建。86 秒可见系统设置窗口，176 秒可见 Finder。内核日志 597022 字节，SHA-256 为 `0cc7681c4c7f64d2f11ba446759360289133a10c030bd045d052028d15e3f8d4`。全程 954 次画面复制、954 次匹配的显示完成、1329 次带硬件时间戳的 GPU 作业。没有记录到漏采、未匹配完成、GPU 恢复或 panic。第 200.467 秒触摸统计 1703 次全部发布，错误 0。205.192 秒定时复位。取回日志后 Android a 槽启动完成，电量 25%，电池温度 25.8°C。

与 P42 同样执行 `python3 scripts/summarize-muyu-macos.py <日志> --start 85 --end 205`。两轮操作与画面不同，不能当作固定负载基准。

| 版本 | 复制次数 | 转换写入均值 | 转换写入最大值 | 传输至完成均值 | 验证至传输均值 |
| --- | ---: | ---: | ---: | ---: | ---: |
| P42 | 108 | 55.167 ms | 102.990 ms | 67.596 ms | 0.456 ms |
| P43 | 526 | 11.915 ms | 25.045 ms | 25.191 ms | 0.458 ms |

转换写入均值下降 78.4%，传输至完成均值下降 62.7%。后者还包括约 13.3 ms 的其他开销，需分开测量映射、缓存维护及结束处理。该时段每秒采样内最高复制率约 20.96 次/秒，不能等同面板刷新率。尚未验证 30 FPS 持续拖动、长期温度和撕裂情况。P43 仍为 CPU 写屏，未改变 NativeMetal。辅助线程仅在带测试参数的镜像上启用。

用户实机反馈（2026-12-30）：P43 的操作流畅度明显优于此前体验过的版本。后续以 P43 作为交互体验对照，实际显示帧率与面板刷新率仍需分别测量。

## P44 首选简体中文与显示分段计时（临时启动）

沿用 P43 的平台补丁、辅助线程和 GPU 时间戳，固件从 P35 应用 `patches/uefi/muyu-macos-p44.patch`。P44 仍用原 Data，未替换系统卷。内核 SHA-256 为 `d3d246f669ba0368e426420a16a23156d8152c770e1e57622c2297a460a12413`，镜像为 `25760dc630b52f4b6f1af48f05b80c27f844497573d02ff25f131b3c79107ea0`。

### 语言

`scripts/muyu-apfs-boot-util.c` 第 2 阶段在系统和自动登录账户的 Library/Preferences 目录处理 `.GlobalPreferences.plist`，把 `zh-Hans-CN` 放到 AppleLanguages 首位，保留其余语言顺序。保留 AppleLocale、时区、输入法、登录策略和其他键。若原有文件损坏、属主不符或有多个硬链接则跳过。成功后在各目录分别创建 `.muyu-zh-Hans-v1` 标记，之后可以在系统设置中自行切换。用于登录窗口的系统域与用户域分别处理。

原有 macOS 构建可继续用 Xcode 链接 CoreFoundation 并运行 `python3 scripts/test-muyu-keyboard.py`。P44 测试镜像在 Linux 使用 Clang、Zig 0.14.1 的 Darwin 头文件和 libSystem 接口、CoreFoundation 最小接口声明与 ld64.lld-18 交叉构建 arm64 可执行文件。逐页校验临时签名后用 `trust-append-module.py` 追加启动程序的 CDHash，用 `addon-add-dir.py` 替换 P40 附加包中的 `bootshim/apfs_boot_util`。比较 704 项，只有这一项改变。

### 计时

全帧半精度路径在取得 CPU 映射、调用 flush_dcache64 和释放映射的前后读单调时钟。日志线程每秒记录样本数和三项累计微秒数。`scripts/summarize-muyu-macos.py` 按完成的映射次数报告均值，旧日志仍可用。转换和写入耗时沿用原计数器。

### P44 实机结果

第 55 秒已显示简体中文系统设置，第 85 秒菜单、日期和设置均为中文，第 176 秒应用程序面板为中文。未单独验证登录窗口。日志 582871 字节，SHA-256 为 `e7b41d6688ea2f7d4c079d4332d55762118c5f09873cf40e2c4bef89de760280`。第 205.164 秒定时复位，未见 panic。

第 85 至 205 秒，370 次映射与 370 次画面复制及显示完成相符。映射平均 0.101 ms，缓存维护 14.347 ms，转换和写入 12.387 ms，解除映射 0.641 ms，传输到完成合计平均 27.496 ms。下一步保持完整的缓存维护范围和转换前的同步，验证并行分段处理。

## P45 分段缓存维护（临时启动）

使用 P43 平台配置、P44 中文启动程序与附加包，固件从 P35 应用 `patches/uefi/muyu-macos-p45.patch`。只对原尺寸半精度画面的源映射并行调用 `flush_dcache64`。按 512 KiB 分段，包含行填充和末尾不足一段的部分。每个参与线程执行屏障，所有段结束后才开始转换。小映射、非 16 KiB 对齐的地址、未启用线程池以及其他画面路径沿用整段刷新。未跳过缓存维护。

内核 SHA-256 为 `0c5f07e780ace9de44621dd5337b39618c88721f3d37ae869ed0e68e9f24b580`，镜像为 `420fa7e306f6b5b64c33d4d1707ad1d77ed388e751a6cc01963b579a4ae2c0a9`。完整解包校验通过，与 P44 的参数、GPU 附加包、信任缓存和 Data 种子一致。P43 主机测试增加 7 种缓存区间检查，包括 0、边界两侧和最大 32 位长度。主机模拟两个提交线程、三个辅助线程处理 1000 帧，分段长度合计与预期相符，不能代替硬件一致性验证。

### P45 实机结果

第 116 和 176 秒的桌面菜单保持简体中文。第 205.019 秒定时复位，未见 panic。日志 502380 字节，SHA-256 为 `f77f7fc676d729d6308e46f9bf88c22d6393bed8220e6e93b8244c946a04986d`。

用 `python3 scripts/summarize-muyu-macos.py <日志> --start 85 --end 205` 统计。4 条 trace 紧接在其他日志末尾，没有独立时间戳。按紧随其后的 perf 配对后，共有 118 个完整区间，映射、复制、显示完成均为 1114 次。5752 个 GPU 作业完成并带有效时间戳，未匹配、丢失和恢复计数均为 0。

映射、缓存维护、转换写入、释放平均各为 0.084、2.969、10.392、0.584 ms。传输至完成均值 14.048 ms，较 P44 低 48.9%。两次操作负载不同。约一秒的采样区间中最高复制率为 26.89 次/秒，连续十个区间最高 21.81 次/秒。复制率不表示面板刷新率或持续拖动帧率。

## P46 显示请求间隔（临时启动）

核对 UniXNU GPU 适配文档、组件目录、LLM-Docs 和 GopFramebuffer 的 NativeLegacyDisplay.cpp。沿用 P43 平台配置和 P45 的显示、GPU 与数据路径，固件从 P35 应用 `patches/uefi/muyu-macos-p46.patch`。内核 SHA-256 为 `58ceca05db5482b9dd29fe87d3af3d59deef4f5b3f54d62500635f0d5cb33346`，镜像为 `8802a6cec9d2ad4cd3a6364b9306d2cd411b5b8d4e2ff2c67244ace466fccccb`。

按连续请求编号统计事件 1 的间隔。超过 100 ms 单列，只有前一请求已出现事件 6 才拆分间隔。事件 6 在原始 completeCurrentSwap 调用前，间隔包含后续完成通知。事件 1 记录驱动验证通过的时刻。VSync 钩子单独记录配置频率、通知次数和定时器超期重排，不能据此测量物理刷新率。

### P46 实机结果

第 205.327 秒自动复位，已返回 Android。日志 481816 字节，SHA-256 为 `8ee2125ddc5049de56d938e78948a3d9aae4b98d8292e702b09d66c06223a482`。全程 376 次复制，446 个 GPU 作业，未见 panic、追踪丢失或 GPU 恢复。配置 60 Hz，钩子记录 0 次通知。第 85 至 205 秒只有 3 次复制，截图停留在中文信息对话框。

第 57.748 秒开始记录触摸。运行 `python3 scripts/summarize-muyu-macos.py <日志> --start 57.8 --end 61.9`，4.017 秒内复制 110 次（27.38 次/秒）。110 个相邻间隔平均 36.670 ms，前次验证至完成标记 14.681 ms，至下一次验证还需 21.989 ms。40 次验证至完成超过 16667 微秒。没有验证排队或显示 fence 等待。全部 110 个间隔中都有 GPU 作业完成，末次完成到验证平均 0.274 ms。全局 GPU 作业与显示请求尚无逐帧归属关系。该样本未验证持续拖动 30 FPS。

## P47 GPU 提交前后计时（临时启动）

沿用 P46 参数和 GPU 附加包，以 P35 为基础应用 `patches/uefi/muyu-macos-p47.patch`。内核 SHA-256 为 `bdc252767a543cbf607d884a3246d648a0a958e1ca9210cc623182f5439b4cef`，经完整解包复核并实际启动的镜像为 `da553b9d05323f81fb18e6da49e31f9dfbdebbb37211a425d863593f45f8661b`。

核对 Adreno740 的 NativeAdrenoSubmit.cpp、NativeAdrenoKernelTime.cpp 和 NativeGpuTrace.inc。使用作业完成记录自带的 submit_us，与前一显示完成标记、GPU 完成记录及下一次显示验证按同一单调时钟比较。沿用 P46 的连续编号和 100 ms 上限。仅在间隔内恰有一次全局 GPU 作业完成、提交时间落在间隔内、硬件戳有效且没有重放时分段。CP 计时单列，不重复累加。计数跨采样周期保留，按后一次验证所在区间归类。主机测试覆盖跨周期、多作业、越界时间、无效戳与重放。

### P47 实机结果

第 85 秒为中文音乐窗口，第 176 秒可见信息对话框。第 205.011 秒定时复位，回读后已进入 Android。日志 505675 字节，SHA-256 为 `659b0a0416a162f8ada32653deb6632fcfb28f838b93a806a41b46356ac77e6b`。全程 1559 次复制、1946 个带硬件时间戳的 GPU 作业，未见 panic、追踪丢失或 GPU 恢复。

运行 `python3 scripts/summarize-muyu-macos.py <日志> --start 85 --end 205`，按下表替换起止秒数。各列均为符合条件的间隔均值，单位 ms。

| 时间范围（秒） | 样本 | 前帧完成标记至提交 | 提交至 GPU 完成 | GPU 完成至下次验证 | CP 硬件计时 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 85–205 | 942 | 26.706 | 3.017 | 0.444 | 2.959 |
| 85–127 | 554 | 23.511 | 0.389 | 0.397 | 0.339 |
| 160–205 | 366 | 31.683 | 7.151 | 0.521 | 7.078 |

85 至 205 秒共 1095 次复制，1013 个相邻验证间隔不超过 100 ms，平均 46.770 ms。其中前帧验证至完成标记 15.360 ms，至下一次验证 31.410 ms。没有验证排队或显示 fence 等待。第 160.057 秒开始记录触摸，后段操作与前段负载不同。全局 GPU 作业与画面没有一一对应的证据。提交前包含显示完成通知、调度、用户态工作以及驱动提交准备，尚未区分各项耗时。下一步应测量完成通知返回、显示客户端调用及 GPU 提交入口，按同一场景复测。持续 30 FPS 和面板刷新率仍未验证。

时间窗口校验。XNU 的 `libkern/os/log.c` 以 `%06u` 打印微秒，P47 的 `162.1000112` 表示 163.000112 秒。按微秒字段解析后，`--start 159.9 --end 162.5` 包含 47 次复制，结束时间放宽到 163.01 秒时为 70 次。后一个窗口内有 68 个符合条件的间隔，提交前、提交至完成、完成至验证分别为 23.840、0.419、0.383 ms。P43 至 P47 的 85 至 205 秒结果与上表均不变。

## 安装到 boot_a（尚未执行）

系统镜像和 Data 已在 `unixnu`，独立启动只需再写 `boot_a`。`vbmeta`、`init_boot`、`vendor_boot`、`recovery_a`、`userdata` 都不改。

1. 正式版的参数不含 `data-reset`、`autoreset`、`muyu-touch-test`。
2. `scripts/make-boot-partition.py AVBTOOL IN OUT` 生成 96 MiB 的分区内容。`vbmeta` 把 `boot` 作链式分区，没有 AVB footer 的镜像即使在已解锁时也会被拒绝；`fastboot boot` 不检查这一点。
3. 核对设备为 muyu、当前槽 a，核对镜像 SHA-256，然后 `fastboot flash boot_a`。
4. 进入 TWRP（recovery_a，不依赖 boot_a），回读 `boot_a` 核对 SHA-256，再重启并断开电脑验证。

恢复 Android：按住音量下和电源进入 fastboot，`fastboot flash boot_a` 写回同版本（OS4.0.4.0.XOYCNXM）的原厂 `boot.img`。写入前已确认它与本机 `boot_a` 逐字节相同，关键分区备份在三处且哈希一致。b 槽是空的，不能用来启动。

工具打印的 `fastboot flash userdata` 会清除 Android 数据，不要执行。
