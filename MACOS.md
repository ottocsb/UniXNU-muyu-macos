# 小米平板 7 Pro 的 macOS 内核移植

设备为 muyu / SM8635。默认 iPadOS 仍使用 muyu-gpu_defconfig。macOS 27.3（26C5035r）采用 [官方 profile](https://unixnu.com/zh/porting/macos)，以 XNU 12377.121.6 兼容目标用户空间。以下步骤只构建内核，不生成可直接上机的系统。

## WSL Ubuntu 24.04

使用同级 UniXNU 提交 e839161d2405ef2fcb4bea26ba72e6203aabc1bf。所有仓库、缓存和输出均放在 WSL 原生文件系统。新检出时先设置以下环境，避免 Windows 的自动换行转换影响补丁与可执行脚本。已有缓存先检查本地更改和 git ls-files --eol，脚本不会重置工作树。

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

Windows ADB 只读复核 muyu、SM8635、OS4.0.4.0.XOYCNXM、槽位 A，未见 unixnu 分区。禁止复用历史 SHLOG 写盘方案和 userdata 回退路径。每次测试前重新核对设备及槽位。当前没有 macOS 实机启动证据。


## 原生链接结果

WSL 已实际完成 182 个补丁的构建，启用 CONFIG_XNU_KERNEL_CHAINED_FIXUPS。arm64e MH_EXECUTE 含 LC_SEGMENT_SPLIT_INFO 和 LC_DYLD_CHAINED_FIXUPS，llvm-nm -u 无未定义符号。本次 native.macho SHA-256 为 279566e247f9e066c2782030d1f5164264177082991398ad0f809ab35b40a0d8。构建时间和路径可能改变下一次摘要。

首次链接发现 Linux 的 libcc_kext 固定为 arm64 iOS 17，现按 profile 生成并按目标更新缓存。reference-only.patch 只随 macOS 参考配置应用，移除缺失的退出跟踪钩子和 owner root 认证失败后的重试，未提供 GPU addon 时拒绝该路径。预链接通过栈符号和重定位检查后停在缺少源码 corecrypto 的 __fips_hmacs。不能把裸内核作为可启动的内核集合。
