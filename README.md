# GPT-slop_long-kernel

QEMU 的 OpenSBI 启动外层龙语内核。外层先用龙语模拟一颗 RISC-V 核，运行第一版串口内核。内层停驻后，外层进入交互终端，轮流处理输入和后台计时。

## 构建与运行

需要 GNU Make、Python 3.10 或更新版本、支持 `qemu-rv64` 外部平台目录的 `long_bin`，以及 Rust RISC-V 裸机目标。Ubuntu 26.04 可用以下命令安装目标和模拟器：

```sh
rustup target add riscv64imac-unknown-none-elf
sudo apt install qemu-system-riscv qemu-system-gui
```

在项目目录执行 `make window`，会先构建内核，再打开名为 `GPT-slop_long - ttyS0` 的 QEMU 窗口。窗口直接显示客机 UART0 的输出。开机时，外层写出报头，紧随其后的正文和 CRLF 来自内层的 UART 写指令。

```text
[内层串口] 本核已取得发言权。需要注意的是，能开口不代表具备调度能力。
```

点击串口区域，在 `ttyS0> ` 后输入一行，按回车。示例交互如下：

```text
ttyS0> 在吗？
本核已逐字退还原件。阁下手里那份叫回显，本核手里这份叫收悉，理解情况另案核实。
ttyS0>
```

正文逐字节原样回显，每个行尾触发一条固定应答。支持 CR、LF 和 CRLF。关闭窗口即可退出 QEMU。

### 观察任务交班

停在空提示符约五秒，会看到后台签到并重新显示提示符。输入几个字，等两个周期再按回车。输入期间后台继续累加轮次，暂停向串口打印；提交后，下次签到会显示累积的轮次。CRLF 仍只签收一行。

已有新构建的 ELF 时，可运行 `python3 -m unittest discover -s tests` 在独立的 QEMU 进程内核对空闲签到、输入期间计数和 CRLF。

调度器固定轮询两个任务。串口任务每轮最多取一个字节，即使持续输入，也会交回执行权。调度器每轮检查一次 RISC-V 时间计数，到期执行一次后台任务；轮次只计实际执行。当前使用协作式轮询，空闲时仍占用 CPU，单次回调或等待串口发送都会延后下一次调度。五秒周期按 [QEMU virt 的默认时基](https://github.com/qemu/qemu/blob/v10.2.0/include/hw/intc/riscv_aclint.h)换算。

| 命令 | 用途 |
| --- | --- |
| `make window` | 在图形窗口查看串口 |
| `make run` | 在当前终端查看串口，按 `Ctrl+A` 后按 `X` 退出 |
| `make` | 构建 `build/boot.elf` |
| `make check` | 检查龙语源码 |

默认优先使用同级 `GPT-slop_long` 仓库中的 `long_bin`，也可以将编译器放入 PATH，或用 `LONG_BIN` 指定可执行文件路径。

## 项目文件

- [boot.long](boot.long) 包含外层龙语入口、串口接收任务、后台任务和调度循环。接收端轮询就绪位，读取一个字节后决定回显或签收整行。[uart.long](uart.long) 读取 UART0 的线路状态寄存器，等待发送保持寄存器可写，再发送一个字节。正文按 UTF-8 字节发送，行末追加 CR、LF。故障通报也使用这条路径。
- [platform/runtime.rs](platform/runtime.rs) 设置栈、清零 BSS，并提供单字节 volatile 读写、硬件时间计数和 CPU 停驻原语。
- [platform/kernel.ld](platform/kernel.ld) 将入口放在 `0x80200000`，为单核 QEMU 配置内存布局。

## 内层镜像

[guest/boot.long](guest/boot.long) 保留第一版源码。[guest/first-boot.elf](guest/first-boot.elf) 是当时生成的 RV64 ELF。默认构建复用这份文件，编译的是外层内核。镜像 SHA-256 为 `2d3544195138c52d188275de35fefc544aad4b65bedaf1f572096ec799a8beb7`。

[tools/embed_guest.py](tools/embed_guest.py) 按 ELF 的 `PT_LOAD` 段装入 64 KiB 客机内存，未初始化部分和 32 个整数寄存器归零。[vm.long](vm.long) 从 `0x80200000` 取指，解释该镜像需要的 RV64 整数和压缩指令。客机读 `0x10000005` 得到串口就绪状态，写 `0x10000000` 交付一个字节。`wfi` 结束内层启动。遇到未实现的指令、越界访存或用满 65536 条指令时，外层报告原因并继续启动 TTY。
