# GPT-slop_long-kernel

QEMU 启动外层龙语内核。外层和内层各运行一份龙语 RISC-V 模拟器，串口由当前层接收键盘输入。

## 构建与运行

需要 GNU Make、Python 3.10 或更新版本、同级 `GPT-slop_long` 仓库中的 `long_bin` 和 Rust 裸机目标。首次配置 Rust 目标可运行 `rustup target add riscv64imac-unknown-none-elf`。Ubuntu 可通过 `sudo apt install qemu-system-riscv qemu-system-gui` 安装 QEMU。

运行 `make window` 打开 QEMU 窗口。点击串口区域，按 `Ctrl+Shift+V` 粘贴剪贴板内容，按回车提交。原有的 `Ctrl+Shift+Insert` 也可粘贴。快捷键由[窗口启动脚本](tools/window.py)为本次 QEMU 进程配置，需要支持 VTE 的 GTK 3 窗口。

运行 `make run` 可以在当前终端用输入法或粘贴中文命令。等待对应提示符出现后再输入下一行。

```text
ttyS0> 提请内核承接
[内层] 再次输入「提请内核承接」启动第三层，输入 exit 退回外层。
内层 ttyS1> 提请内核承接
[第三层串口] 本核已取得发言权。需要注意的是，能开口不代表具备调度能力。
内层 ttyS1> exit
ttyS0>
```

每次提请都从镜像恢复客机内存、寄存器和入口。第三层说完就停驻，把串口还给内层。在内层可以再次提请，也可以输入 `exit` 返回外层。普通文本保留原有回显和签收，行尾支持 CR、LF 和 CRLF。

### 观察任务交班

停在空提示符约五秒，会看到后台签到并重新显示提示符。输入几个字，等两个周期再按回车。输入期间后台继续累加轮次，暂停向串口打印；提交后，下次签到会显示累积的轮次。CRLF 仍只签收一行。

已有新构建的 ELF 时，可运行 `python3 -m unittest discover -s tests` 在独立的 QEMU 进程内核对后台计数、两次串口交接、重复启动和退出。

内层运行期间，外层每轮最多解释 256 条客机指令，再检查后台时钟。此时后台继续计数，串口交给内层。串口任务每轮最多取一个字节，即使持续输入，也会交回执行权。调度器每轮检查一次 RISC-V 时间计数，到期执行一次后台任务；轮次只计实际执行。当前使用协作式轮询，空闲时仍占用 CPU，单次回调或等待串口发送都会延后下一次调度。五秒周期按 [QEMU virt 的默认时基](https://github.com/qemu/qemu/blob/v10.2.0/include/hw/intc/riscv_aclint.h)换算。

| 命令 | 用途 |
| --- | --- |
| `make window` | 在图形窗口查看串口 |
| `make run` | 在当前终端查看串口，按 `Ctrl+A` 后按 `X` 退出 |
| `make` | 构建 `build/boot.elf` |
| `make check` | 检查外层和内层龙语源码 |

默认优先使用同级 `GPT-slop_long` 仓库中的 `long_bin`，也可以将编译器放入 PATH，或用 `LONG_BIN` 指定可执行文件路径。

## 外层网卡

`make run` 和 `make window` 都挂载一块现代 `virtio-net-device`，使用 QEMU 用户模式网络。外层内核开机时发送一帧 ARP 请求，以 `10.0.2.15` 为源地址，查询虚拟网关 `10.0.2.2`。成功时串口会显示：

```text
[网卡] 10.0.2.2 已交回 ARP 应答，收发两席均有实据。
```

这条回执验证客机到虚拟网关的以太帧收发。未找到兼容设备或网关一秒内未应答时，内核打印结果后进入 TTY。

在外层提示符输入以下命令，向虚拟网关发送一次 ICMP Echo Request：

```text
ttyS0> ping 10.0.2.2
```

收到匹配的 Echo Reply 后，终端显示 `icmp_seq` 和实际往返时间（微秒），随后回到 `ttyS0>`。每次命令重新查询网关 MAC，计时从提交 ICMP 请求开始。ARP 和 ICMP 各等待一秒，超时会显示对应阶段。当前命令支持的目标是 QEMU 虚拟网关 `10.0.2.2`。

[ipv4.long](ipv4.long) 负责 IPv4 组包和校验。[icmp.long](icmp.long) 处理 ICMP 回显。[net.long](net.long) 负责探测 QEMU virt 的 MMIO 插槽、协商特性、建立收发队列和核验 ARP。[platform/dma.rs](platform/dma.rs) 提供对齐的 DMA 内存、定宽读写和内存屏障。

龙语调用方从「核验网卡能力并开设收发两席」取得设备基址，返回零表示初始化失败。初始化一次后，「将以太帧递交发送队列」接收设备基址、帧地址和长度，返回已提交的正文长度，零表示未提交。「从接收队列签收一帧」接收设备基址、目标地址和容量，返回复制的字节数。每个方向最多一帧在途，驱动轮询完成环。以太帧长度为 14 至 1514 字节，调用方提供有效的源或目标缓冲区。

### 查询域名

在外层 `ttyS0>` 输入 `nslookup` 和域名，`make window` 和 `make run` 都支持。

```text
ttyS0> nslookup www.bilibili.com
```

内核向 QEMU 的 DNS 服务 `10.0.2.3:53` 发送 UDP 查询。终端每行显示一条 `[DNS] A` 和对应的 IPv4 地址。若宿主机 DNS 返回 `198.18.0.0/15` 范围内的地址，终端会提示这可能是代理映射地址。要查看公网地址，可在宿主机的代理设置中将该域名排除在 Fake IP 规则之外。

[udp.long](udp.long) 负责 UDP 收发和校验。[dns.long](dns.long) 支持 ASCII 域名、名称压缩和同一应答中的 CNAME 链。网关 ARP 等待一秒，DNS 应答等待五秒。应答被截断时会提示，暂不通过 TCP 重试。

构建后运行 `LONG_TEST_DNS=1 python3 -m unittest discover -s tests` 可在串口测试中加入一次实际查询。

## 三层内核

- 外层入口和调度循环在 [boot.long](boot.long)。[command.long](command.long) 按 UTF-8 字节匹配完整命令。[uart.long](uart.long) 通过 UART0 收发字节。
- [guest/middle.long](guest/middle.long) 是内层内核。构建时，`long_bin build --rv64i` 将它和 [vm.long](vm.long) 编入 `build/middle.elf`，随后嵌入外层。内层有 256 KiB 客机 RAM。它从自己的虚拟 UART 读取第二句命令。
- 第三层使用最早的 [龙语源码](guest/boot.long) 和当时生成的 [ELF](guest/first-boot.elf)，分配 64 KiB RAM。内层解释这份 ELF 的整数及压缩指令。第三层写入的字节经过内层和外层的虚拟 UART 到达终端，执行 `wfi` 后结束本次运行。

[tools/embed_guest.py](tools/embed_guest.py) 按 ELF 的 `PT_LOAD` 段制作初始镜像。[platform/guest.rs](platform/guest.rs) 提供工作区、容量和镜像复位。取指、寄存器运算、访存检查和虚拟 UART 均在 [vm.long](vm.long) 中。
