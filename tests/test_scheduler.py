"""Serial integration test for a user-built kernel. Never builds an ELF."""
from ipaddress import IPv4Address
import os
from pathlib import Path
import select
import shutil
import subprocess
import time
import unittest


ELF = Path(__file__).resolve().parents[1] / "build/boot.elf"
PROMPT = b"nontty> "
REPLY = "本核已逐字退还原件。".encode()


@unittest.skipUnless(ELF.is_file() and shutil.which("qemu-system-riscv64"), "requires a built RV64 kernel and QEMU")
class SchedulerTests(unittest.TestCase):
    def test_network_boot_scheduling_and_console_handoff(self):
        with subprocess.Popen(
            ["qemu-system-riscv64", "-machine", "virt", "-smp", "1", "-m", "512M",
             "-bios", "default", "-display", "none", "-monitor", "none", "-serial", "stdio",
             "-global", "virtio-mmio.force-legacy=false",
             "-netdev", "user,id=longnet,net=10.0.2.0/24,host=10.0.2.2,dns=10.0.2.3",
             "-device", "virtio-net-device,netdev=longnet", "-kernel", str(ELF)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0,
        ) as qemu:
            data = bytearray()

            def through(marker, timeout=15):
                deadline = time.monotonic() + timeout
                while marker not in data:
                    self.assertTrue(select.select([qemu.stdout], [], [], max(0, deadline-time.monotonic()))[0],
                                    f"timeout waiting for {marker!r}; tail: {data[-180:]!r}")
                    chunk = os.read(qemu.stdout.fileno(), 4096)
                    self.assertTrue(chunk, "QEMU closed the serial output")
                    data.extend(chunk)
                end = data.index(marker) + len(marker)
                result = bytes(data[:end])
                del data[:end]
                return result

            try:
                startup = through(PROMPT)
                self.assertIn("[网卡] 10.0.2.2 已交回 ARP 应答".encode(), startup)
                qemu.stdin.write(b"help\r\n")
                menu = through(PROMPT)
                for word in (b"desktop", b"status", b"reboot", b"shutdown", b"vm", b"play", b"nslookup", b"write"):
                    self.assertIn(word, menu)
                qemu.stdin.write(b"desktop\n")
                self.assertIn(b"make window", through(PROMPT))
                qemu.stdin.write(b"status\n")
                status = through(PROMPT)
                self.assertIn(b"virtio-net", status)
                self.assertIn("[终端] nontty\r\n".encode(), status)
                self.assertIn("[文件] 未挂载".encode(), status)
                qemu.stdin.write(b"write hello.txt test\n")
                self.assertIn("[文件] 未挂载".encode(), through(PROMPT))
                middle = "内层 ttyS1> ".encode()
                command = "提请内核承接".encode()
                leaf = "[第三层串口] 本核已取得发言权。需要注意的是，能开口不代表具备调度能力。\r\n".encode()
                self.assertNotIn(middle, startup)
                self.assertNotIn(leaf, startup)
                self.assertFalse(data)
                self.assertFalse(select.select([qemu.stdout], [], [], 6)[0], "idle TTY received output")
                qemu.stdin.write(b"abc")
                through(b"abc")
                # The input line spans at least one background deadline.
                time.sleep(6)
                self.assertFalse(data)
                self.assertFalse(select.select([qemu.stdout], [], [], 0)[0], "background wrote into input")
                qemu.stdin.write(b"\r\n")
                self.assertEqual(through(PROMPT).count(REPLY), 1)
                ping = b"ping 10.0.2.2"
                for seq, ending in enumerate((b"\r\n", b"\n"), 1):
                    qemu.stdin.write(ping + ending)
                    through("[ping] 10.0.2.2 已回包，".encode())
                    self.assertRegex(through(PROMPT), rb"icmp_seq=" + str(seq).encode() + rb" time=\d+ us\r\n")
                qemu.stdin.write(ping + b"x\x7f\r\n")
                self.assertIn(b"icmp_seq=3 ", through(PROMPT))
                qemu.stdin.write(ping + b"x\n")
                self.assertNotIn(b"[ping]", through(REPLY))
                through(PROMPT)

                qemu.stdin.write(b"play BV17x411w7KC\r\n")
                self.assertIn(b"make window", through(PROMPT))
                for typo in (b"pl", b"play", b"playX"):
                    qemu.stdin.write(typo + b"\n")
                    self.assertIn(REPLY, through(PROMPT))
                lookup = b"nslookup www.bilibili.com"
                qemu.stdin.write(b"nslookup www..bilibili.com\r\n")
                through("[DNS] 请提供有效域名".encode())
                through(PROMPT)
                if os.environ.get("LONG_TEST_DNS") == "1":
                    qemu.stdin.write(lookup + b"\r\n")
                    through(b"[DNS] A ", timeout=10)
                    IPv4Address(through(PROMPT).split()[0].decode("ascii"))

                qemu.stdin.write(command + b"x\n")
                self.assertNotIn(middle, through(REPLY))
                through(PROMPT)

                for vm_command, ending in ((command, b"\r\n"), (b"vm", b"\n")):
                    qemu.stdin.write(vm_command + ending)
                    self.assertNotIn(leaf, through(middle))
                    qemu.stdin.write(b"write hello.txt test" + ending)
                    self.assertIn(REPLY, through(middle))
                    qemu.stdin.write(lookup + ending)
                    inner_reply = through(middle)
                    self.assertIn(REPLY, inner_reply)
                    self.assertNotIn(b"[DNS]", inner_reply)
                    qemu.stdin.write(b"play BV17x411w7KC" + ending)
                    self.assertIn(REPLY, through(middle))
                    for _ in range(2):
                        qemu.stdin.write(vm_command + ending)
                        self.assertEqual(through(middle, 60).count(leaf), 1)
                    qemu.stdin.write("exi错".encode() + b"\x08t" + ending)
                    self.assertNotIn(REPLY, through(PROMPT))
                qemu.stdin.write(b"shutdown now\n")
                self.assertIn(REPLY, through(PROMPT))
                qemu.stdin.write(b"reboot\n")
                self.assertIn(b"OpenSBI", through(PROMPT))
                qemu.stdin.write(b"shutdown\r")
                self.assertEqual(qemu.wait(timeout=5), 0)
            finally:
                qemu.terminate()
                try:
                    qemu.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    qemu.kill()
