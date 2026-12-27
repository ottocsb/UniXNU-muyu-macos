# 小米平板 7 Pro 的 macOS 内核移植

本分支只验证第一阶段的参考内核。默认系统仍为 iPadOS。使用同级 UniXNU（e839161d2405ef2fcb4bea26ba72e6203aabc1bf），在 WSL 的设备仓库根目录运行下列命令。

```sh
python3 ../UniXNU/unixnu defconfig muyu-macos_defconfig -D . --os macos-27
python3 ../UniXNU/unixnu tree -D . --os macos-27
python3 ../UniXNU/unixnu kernel -D . --os macos-27
# XNU 源码缓存就绪后可独立验证
python3 scripts/check-muyu-macos.py --patches
```

实机通过 ADB 确认 muyu、SM8635、OS4.0.4.0.XOYCNXM，槽位 A。未读取分区内容。没有发现 unixnu 分区，不能沿用原仓库的持久化日志方案。

构建预检通过，编译需要补齐 WSL 的 CMake、LLVM 开发包和 UniXNU 交叉工具链。补丁检查仅在临时索引中统一 CRLF 为 LF，不修改源码缓存。正式构建仍需验证换行处理。

当前不含完整平台驱动归档。恢复 GPU 时需核对 Sm8550Platform 下的 ShengGmu.c、ShengGpuSmmu.c 和 ShengGmuCommandDb.c。还需验证固件、原厂 vendor_boot 模板、控制台输出、存储布局和 macOS Data 卷。不要使用 iPadOS 的分区参数或镜像启动。

参考 [UniXNU 官方 macOS 配置](https://unixnu.com/zh/porting/macos)。
