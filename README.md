# GPT-slop_long-kernel

单核 RISC-V 开机示例。在 QEMU `virt` 上，OpenSBI 将控制权交给内核，内核从 UART0 打印 [boot.long](boot.long) 中的第一句话，随后停驻。

## 构建与运行

需要 GNU Make、Python 3.10 或更新版本、支持 `qemu-rv64` 外部平台目录的 `long_bin`，以及 Rust RISC-V 裸机目标。Ubuntu 26.04 可用以下命令安装目标和模拟器：

```sh
rustup target add riscv64imac-unknown-none-elf
sudo apt install qemu-system-riscv
```

在本仓库根目录运行：

```sh
make
make run
```

产物为 `build/boot.elf`。`make run` 会先构建缺失或过期的内核。`make check` 只检查龙语源码。默认优先使用同级 `GPT-slop_long` 仓库中的 `long_bin`，也可以将编译器放入 PATH，或用 `LONG_BIN` 指定可执行文件路径。

固件启动信息后预期出现：

```text
本核已取得发言权。需要注意的是，能开口不代表具备调度能力。
```

在终端依次按 `Ctrl+A` 和 `X` 退出 QEMU。

## 项目文件

- [boot.long](boot.long) 定义龙语入口和开机通报。
- [platform/runtime.rs](platform/runtime.rs) 设置栈、清零 BSS，并提供串口操作。
- [platform/kernel.ld](platform/kernel.ld) 将入口放在 `0x80200000`，为单核 QEMU 配置内存布局。
