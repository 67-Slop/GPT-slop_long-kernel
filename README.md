# GPT-slop_long-kernel

龙语内核运行在 QEMU RISC-V `virt` 机器上。外层可以保存文本文件、浏览网页、播放 B 站公开视频、查询域名和启动内层龙语内核。

## 构建与运行

需要 GNU Make、Python 3.10 或更新版本、Rust 和同级 [GPT-slop_long](https://github.com/67-Slop/GPT-slop_long) 仓库中的 `long_bin`。编译器需要支持 `--rv64gc` 和平台接口。

在 Ubuntu 上安装 Git 和 Rust（通过 rustup 管理）后，将两个仓库克隆到同一目录。

```sh
git clone https://github.com/67-Slop/GPT-slop_long.git
git clone https://github.com/67-Slop/GPT-slop_long-kernel.git
cd GPT-slop_long-kernel
sudo apt install build-essential pkg-config libglib2.0-dev qemu-system-riscv qemu-system-gui curl ca-certificates python3-pil fontconfig fonts-dejavu-core fonts-noto-cjk
rustup target add riscv64imac-unknown-none-elf riscv64gc-unknown-none-elf
make window
```

第一次构建内核时，[构建脚本](media/deps.sh)下载并校验 FFmpeg、Mbed TLS、lwIP 和 jsmn。[图片依赖脚本](media/image.sh)和[QuickJS 构建脚本](media/quickjs.sh)分别下载并校验 stb_image 和 QuickJS。系统缺少裸机工具链时，脚本通过 `apt-get download` 获取交叉编译器、Binutils 和 Picolibc，解压到 `build/cross`。构建产物保存在 `build/`。

`make window` 和 `make run` 都启动 `build/boot.elf`，为客机分配 512 MiB 内存，共用 `longfs.img`。切换启动方式前，先用 `shutdown` 退出当前实例。

### 使用命令行

`make window` 默认打开 1280×720 的 `ramfb`。等到 `nontty>` 出现，输入 `help` 并按回车。在 `ramfb` 或 `serial0` 中按 `Ctrl+V` 或 `Ctrl+Shift+V`，即可将宿主机剪贴板的第一行文字粘贴到当前输入框。粘贴后手动按回车提交。

外层 `nontty>` 和内层 `ttyS1>` 都支持用 `Backspace` 删除行尾字符。中文一次删除一个字。每行最多 2048 字节，超长的行不会执行。

| 命令 | 用途 |
| --- | --- |
| `help` | 显示命令列表 |
| `desktop` | 在 `make window` 的 `ramfb` 中打开测试桌面 |
| `status` | 查看运行时间、网卡、文件系统和终端状态 |
| `vm` 或 `提请内核承接` | 启动下一层内核，在内层用 `exit` 返回 |
| `reboot` | 重启当前虚拟机 |
| `shutdown` | 关闭当前虚拟机 |

### 使用测试桌面

运行 `make window`，在 `nontty>` 输入 `desktop` 并按回车。使用 `ramfb` 标签页操作鼠标。单击右侧图标打开窗口，按住标题栏拖动，单击左上角的叉号关闭。顶部的 `Window` 菜单可以找回被遮住的窗口。右上角显示本次开机后的计时。

- **Files** 列出 `longfs.img` 中的文件。单击文件名打开记事本。单击 `Delete` 并确认后，文件会从磁盘删除。
- **Notes** 输入文件名后按回车，再输入单行正文。用 `Tab` 或单击切换输入框，按退格键删除末尾字符。单击 `Save` 或在正文中按回车写入磁盘。正文支持粘贴中文。
- **Terminal** 支持文件、系统和内层内核命令。输入 `help` 查看列表。

从顶部的 `Window` 菜单打开以下工具。

| 菜单项 | 操作 |
| --- | --- |
| `Ping Gateway` | 向 `10.0.2.2` 发一次请求，查看往返时间 |
| `DNS Lookup...` | 输入域名，按回车或单击 `Look Up`，窗口显示前四个 IPv4 地址 |
| `Play Video...` | 输入 BV 号或含 BV 号的 B 站链接，按回车或单击 `Play`。按 `q` 取消下载或停止播放 |
| `Browser` | 输入网址，按回车或单击 `Go` 打开网页 |

单击输入框后可直接粘贴域名或链接。全屏终端仍可使用 `ping`、`nslookup` 和 `play`。

按 `Esc` 或单击右上角的离开图标回到全屏终端。若菜单或确认框已打开，`Esc` 会先关闭它。记事本关闭后保留当前草稿，退出桌面前会提示确认是否放弃未保存的修改。

[桌面输入与窗口管理](desktop.long)、[窗口绘制](windows.long)、[网络与播放工具](actions.long)和[文件与记事本](notes.long)使用龙语编写。[图形模块](media/desktop.c)提供像素、字形、图标绘制。

### 浏览网页

在桌面打开 **Window → Browser**。输入 `example.org` 并按回车，浏览器默认使用 HTTPS。访问 HTTP 网站时需要写出 `http://`。也可以单击起始页上的 `info.cern.ch`，再点 `Browse the first website`。

单击蓝色链接跳转，用滚轮或右侧箭头翻页。地址栏左侧依次为后退、前进和刷新。单击地址栏可重新输入网址，按 `Esc` 撤销编辑。加载期间桌面暂停响应其他操作，按 `Esc` 可取消请求。

输入 `www.bilibili.com/video/BV17x411w7KC/` 可以试读 B 站视频页。网页提供 Open Graph 封面时，浏览器会在正文上方显示封面、标题和摘要。如果首页返回验证码页，浏览器可能无法显示推荐内容。播放视频请用 **Window → Play Video...**。

浏览器可以打开 UTF-8 HTML、纯文本和 PNG、JPEG 图片。网页内的图片等比缩放，单击带链接的图片可以跳转。加载失败时显示图片的替代文本。

支持行内样式、`<style>` 和前两张外部样式表。可用标签、类、ID 和简单的标签加类名或 ID 选择器。支持文字和背景颜色、粗体、下划线、左右或居中对齐、隐藏元素和图片像素宽度。页面按单列排版。

网址使用 ASCII，最长 1023 字节。主文档解压后最多 512 KiB，显示前 1024 行。单页最多尝试加载 8 张不同的图片，每张最多 1 MiB，解码后合计最多 4194304 像素。

### JavaScript

浏览器在客机内用 QuickJS 自动执行普通内联脚本和外部脚本。状态栏的 `JS` 表示脚本已执行，`JS!` 表示部分脚本加载、执行或页面更新失败。加载时按 `Esc` 可以取消。脚本超过执行上限时保留静态页面或上一次显示的内容。

- 支持简单的 DOM 查询、创建元素、修改正文和样式、按钮点击、`DOMContentLoaded`、`load`、Promise 和 `setTimeout`。定时回调在浏览器位于前台且地址栏未编辑时运行。
- `fetch` 支持同源 GET 和读取文本、JSON。每次加载或交互最多发出 6 次请求。
- 每页最多执行 16 个普通脚本，QuickJS 堆上限为 16 MiB。脚本在初始文档解析后按顺序执行。不支持模块脚本、完整的浏览器 API 和登录会话。

[脚本调度](script.long)用龙语管理页面事件、微任务、定时回调和重绘。[引擎接口](media/script.c)连接 QuickJS 和内核，[DOM 接口](media/dom.js)提供页面操作。

[浏览器](browser.long)和[样式与图片排版](style.long)使用龙语实现。C 模块负责[网络传输](media/transport.c)、[网页分词](media/web.c)、[样式解析](media/css.c)和[图片解码](media/image.c)。

### 保存并读回文件

在外层输入以下命令。执行 `reboot` 后，等到 `nontty>` 再继续。

```text
write hello.txt 你好，龙语
reboot
ls
cat hello.txt
```

看到 `你好，龙语` 即表示重启后读回成功。首次启动时会在项目根目录自动创建 `longfs.img`。重新编译会保留文件。退出 QEMU 后可复制这个镜像备份，删除镜像会丢失所有文件。

- `write` 创建文件或覆盖同名文件。省略正文会写入空文件。
- `ls` 列出文件名，`cat` 显示文件内容。
- `rm hello.txt` 删除指定文件并释放位置。回车后立即执行，不支持通配符或多个文件名。
- 单层目录最多存放 32 个文件，每个文件最多 468 字节单行文本。文件名区分大小写，限 1 至 32 个英文字母、数字、点、短横线或下划线。

[文件系统](fs.long)和 [VirtIO 块设备驱动](block.long)由龙语实现。挂载时会校验每条记录。若校验失败，内核保留原盘并停止挂载。运行 `make build` 后可用 `python3 -m unittest discover -s tests -p test_filesystem.py` 在临时盘上验证重启读回、容量限制和损坏检测。

### 播放 B 站视频

在 `make window` 的全屏终端输入 `play BV17x411w7KC` 并按回车。终端会在同一行刷新接收百分比和数据量。下载完成后，`ramfb` 自动显示视频。按 `q` 取消下载或停止播放。播放结束后恢复命令记录和提示符。

解码跟不上时，播放器优先显示已经到达播放时间的最新画面，跳过部分非参考帧。声卡连续 500 毫秒未确认待播放的数据时，本次视频会转为静音播放。

退出播放后，终端列出实际显示的帧数、解码器输出的帧数、音频时长和播放用时。两项偏差的单位均为微秒（us）。

- **画面与声卡进度偏差** 统计画面时间戳与虚拟声卡已确认的音频时长之差的绝对值。宿主机的显示和扬声器延迟另计。
- **帧间隔偏差** 统计相邻两帧写入显存的时间间隔与视频时间戳间隔之差的绝对值。

完整链接可带 `?p=` 指定分集。以下命令播放第二集。

```text
play https://www.bilibili.com/video/BV17x411w7KC/?p=2
```

当前请求 B 站的低清晰度单文件 MP4，支持 H.264 和 AAC。文件上限为 384 MiB。需要登录、付费或只提供分离音视频流的内容暂不支持。无法播放时，终端会显示原因。

[播放调度](play.long)、[显示驱动](screen.long)和[网卡收发](net.long)由龙语实现。[媒体模块](media/)静态链接到客机，由客机完成 HTTPS 请求、MP4 解封装、音视频解码和声卡输出。检测到本地 PipeWire 套接字时，窗口默认使用原生 PipeWire，否则使用 PulseAudio。可用 `make window AUDIO=pa` 手动选择 PulseAudio。

### 进入内层

运行 `make run` 可以在当前终端用输入法或粘贴中文命令。等待对应提示符出现后再输入下一行。

```text
nontty> 提请内核承接
[内层] 再次输入 vm 或「提请内核承接」启动第三层，输入 exit 退回外层。
内层 ttyS1> 提请内核承接
[第三层串口] 本核已取得发言权。需要注意的是，能开口不代表具备调度能力。
内层 ttyS1> exit
nontty>
```

每次提请都从镜像恢复客机内存、寄存器和入口。第三层说完就停驻，把串口还给内层。在内层可以再次提请，也可以输入 `exit` 返回外层。普通文本保留原有回显和签收，行尾支持 CR、LF 和 CRLF。

### 串口与调度

后台每五秒计时，空闲和打字期间均保持静默。

已有新构建的 ELF 时，可运行 `python3 -m unittest discover -s tests` 在独立的 QEMU 进程内核对串口静默、两次串口交接、重复启动和退出。

内层运行期间，外层每轮最多解释 256 条客机指令，再检查后台时钟。此时后台继续计数，串口交给内层。串口任务每轮最多取一个字节，即使持续输入，也会交回执行权。调度器每轮检查一次 RISC-V 时间计数，到期执行一次后台任务；轮次只计实际执行。当前使用协作式轮询，空闲时仍占用 CPU，单次回调或等待串口发送都会延后下一次调度。五秒周期按 [QEMU virt 的默认时基](https://github.com/qemu/qemu/blob/v10.2.0/include/hw/intc/riscv_aclint.h)换算。

| 命令 | 用途 |
| --- | --- |
| `make tty-window` | 兼容入口，等同于 `make window` |
| `make window` | 启动带命令行和视频播放的 QEMU 窗口 |
| `make player` | 兼容入口，将 `build/player.elf` 链接到 `boot.elf` |
| `make run` | 在当前终端启动，无视频设备，按 `Ctrl+A` 后按 `X` 可退出 |
| `make` | 构建 `build/boot.elf` |
| `make check` | 检查外层和内层龙语源码 |
| `make clean` | 清理内核构建产物，保留 `longfs.img`、交叉工具链、下载缓存和已编译的第三方库 |

默认优先使用同级 [GPT-slop_long](https://github.com/67-Slop/GPT-slop_long) 仓库中的 `long_bin`，也可以将编译器放入 PATH，或用 `LONG_BIN` 指定可执行文件路径。

### 播放验证

下面的命令会在独立的 QEMU 进程中测试串口、DNS 和完整播放。播放测试从虚拟显示器采样，检查声卡录音、交付帧数、音画进度偏差、帧间隔偏差、时长和播放后的网络响应，结束后删除临时画面和录音。

```sh
make build
LONG_TEST_DNS=1 LONG_TEST_VIDEO=BV17x411w7KC python3 -m unittest discover -s tests
```

## 外层网卡

`make run` 和 `make window` 都挂载一块现代 `virtio-net-device`，使用 QEMU 用户模式网络。外层内核开机时发送一帧 ARP 请求，以 `10.0.2.15` 为源地址，查询虚拟网关 `10.0.2.2`。成功时串口会显示：

```text
[网卡] 10.0.2.2 已交回 ARP 应答，收发两席均有实据。
```

这条回执验证客机到虚拟网关的以太帧收发。未找到兼容设备或网关一秒内未应答时，内核打印结果后进入 TTY。

在全屏终端运行以下命令，向虚拟网关发送一次 ICMP Echo Request。

```text
nontty> ping 10.0.2.2
```

收到匹配的 Echo Reply 后，终端显示 `icmp_seq` 和实际往返时间（微秒），随后回到 `nontty>`。每次命令重新查询网关 MAC，计时从提交 ICMP 请求开始。ARP 和 ICMP 各等待一秒，超时会显示对应阶段。当前命令支持的目标是 QEMU 虚拟网关 `10.0.2.2`。

[ipv4.long](ipv4.long) 负责 IPv4 组包和校验。[icmp.long](icmp.long) 处理 ICMP 回显。[net.long](net.long) 负责探测 QEMU virt 的 MMIO 插槽、协商特性、建立收发队列和核验 ARP。[platform/dma.rs](platform/dma.rs) 提供对齐的 DMA 内存、定宽读写和内存屏障。

龙语调用方从「核验网卡能力并开设收发两席」取得设备基址，返回零表示初始化失败。初始化一次后，「将以太帧递交发送队列」接收设备基址、帧地址和长度，返回已提交的正文长度，零表示未提交。「从接收队列签收一帧」接收设备基址、目标地址和容量，返回复制的字节数。每个方向最多一帧在途，驱动轮询完成环。以太帧长度为 14 至 1514 字节，调用方提供有效的源或目标缓冲区。

### 查询域名

在全屏终端输入 `nslookup` 和域名，`make window` 和 `make run` 都支持。

```text
nontty> nslookup www.bilibili.com
```

内核向 QEMU 的 DNS 服务 `10.0.2.3:53` 发送 UDP 查询。终端每行显示一条 `[DNS] A` 和对应的 IPv4 地址。若宿主机 DNS 返回 `198.18.0.0/15` 范围内的地址，终端会提示这可能是代理映射地址。要查看公网地址，可在宿主机的代理设置中将该域名排除在 Fake IP 规则之外。

[udp.long](udp.long) 负责 UDP 收发和校验。[dns.long](dns.long) 支持 ASCII 域名、名称压缩和同一应答中的 CNAME 链。网关 ARP 等待一秒，DNS 应答等待五秒。应答被截断时会提示，暂不通过 TCP 重试。

构建后运行 `LONG_TEST_DNS=1 python3 -m unittest discover -s tests` 可在串口测试中加入一次实际查询。

## 三层内核

- 外层入口和调度循环在 [boot.long](boot.long)。[command.long](command.long) 缓存当前输入行，按回车后匹配命令并提取参数。[console.long](console.long) 处理系统命令和终端输入输出。[uart.long](uart.long) 通过 UART0 收发字节，[画面终端](media/terminal.c) 在 `ramfb` 同步显示。
- [guest/middle.long](guest/middle.long) 是内层内核。构建时，`long_bin build --rv64i` 将它和 [vm.long](vm.long) 编入 `build/middle.elf`，随后嵌入外层。内层有 256 KiB 客机 RAM。它从自己的虚拟 UART 读取第二句命令。
- 第三层使用最早的 [龙语源码](guest/boot.long) 和当时生成的 [ELF](guest/first-boot.elf)，分配 64 KiB RAM。内层解释这份 ELF 的整数及压缩指令。第三层写入的字节经过内层和外层的虚拟 UART 到达终端，执行 `wfi` 后结束本次运行。

[tools/embed_guest.py](tools/embed_guest.py) 按 ELF 的 `PT_LOAD` 段制作初始镜像。[platform/guest.rs](platform/guest.rs) 提供工作区、容量和镜像复位。取指、寄存器运算、访存检查和虚拟 UART 均在 [vm.long](vm.long) 中。
