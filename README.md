# GPT-slop_long-kernel

单核 RISC-V 开机示例。在 QEMU `virt` 上，OpenSBI 将控制权交给内核，内核从 UART0 输出 [boot.long](boot.long) 中的开机通报，随后停驻。

## 构建与运行

需要 GNU Make、Python 3.10 或更新版本、支持 `qemu-rv64` 外部平台目录的 `long_bin`，以及 Rust RISC-V 裸机目标。Ubuntu 26.04 可用以下命令安装目标和模拟器：

```sh
rustup target add riscv64imac-unknown-none-elf
sudo apt install qemu-system-riscv qemu-system-gui
```

在项目目录执行 `make window`，会先构建内核，再打开名为 `GPT-slop_long - ttyS0` 的 QEMU 窗口。窗口直接显示客机 UART0 的输出。OpenSBI 的固件信息后会出现内核的开机笔录，最后一条是：

```text
[待机] 现由本核原地等候。需要注意的是，等候本身已经开始，进展仍以没有进展为准。
```

内核随后停驻。关闭窗口即可退出 QEMU。

| 命令 | 用途 |
| --- | --- |
| `make window` | 在图形窗口查看串口 |
| `make run` | 在当前终端查看串口，按 `Ctrl+A` 后按 `X` 退出 |
| `make` | 构建 `build/boot.elf` |
| `make check` | 检查龙语源码 |

默认优先使用同级 `GPT-slop_long` 仓库中的 `long_bin`，也可以将编译器放入 PATH，或用 `LONG_BIN` 指定可执行文件路径。

## 项目文件

- [boot.long](boot.long) 定义龙语入口和开机通报。
- [platform/runtime.rs](platform/runtime.rs) 设置栈、清零 BSS，并提供串口操作。
- [platform/kernel.ld](platform/kernel.ld) 将入口放在 `0x80200000`，为单核 QEMU 配置内存布局。
