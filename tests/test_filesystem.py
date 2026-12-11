"""Boot independent guests against the same disposable raw disk."""
from contextlib import contextmanager
import os
from pathlib import Path
import select
import shutil
import subprocess
import tempfile
import time
import unittest


ELF = Path(__file__).resolve().parents[1] / "build/boot.elf"
PROMPT = b"ttyS0> "


@unittest.skipUnless(ELF.is_file() and shutil.which("qemu-system-riscv64"), "requires a built RV64 kernel and QEMU")
class FilesystemTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.disk = Path(temp.name) / "longfs.img"
        self.disk.write_bytes(bytes(32 * 512))

    @contextmanager
    def boot(self, mounted=True):
        args = [
            "qemu-system-riscv64", "-machine", "virt", "-m", "128M", "-bios", "default",
            "-display", "none", "-monitor", "none", "-serial", "stdio",
            "-global", "virtio-mmio.force-legacy=false",
            "-drive", f"if=none,id=longdisk,format=raw,file={self.disk}",
            "-device", "virtio-blk-device,drive=longdisk", "-kernel", str(ELF),
        ]
        with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0) as vm:
            def command(line=None, ending=b"\r\n"):
                if line is not None:
                    vm.stdin.write(line.encode() + ending)
                output = bytearray()
                deadline = time.monotonic() + 10
                while not output.endswith(PROMPT):
                    timeout = max(0, deadline - time.monotonic())
                    self.assertTrue(select.select([vm.stdout], [], [], timeout)[0], output[-240:])
                    data = os.read(vm.stdout.fileno(), 4096)
                    self.assertTrue(data, "QEMU closed the serial console")
                    output.extend(data)
                text = output[:-len(PROMPT)].decode()
                if line is None:
                    return text
                self.assertTrue(text.startswith(line + "\r\n"), text)
                return text[len(line) + 2:]

            try:
                startup = command()
                self.assertEqual("[文件] 已挂载" in startup, mounted, startup)
                yield command
            finally:
                vm.terminate()
                try:
                    vm.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    vm.kill()

    def test_persistence_and_bounds(self):
        name = "a" * 32
        text = "龙" * 156
        with self.boot() as run:
            self.assertEqual(run("ls"), "")
            self.assertIn("查无此件", run("cat hello.txt"))
            self.assertIn("已写入并刷盘", run("write hello.txt Hello, 龙语!"))
            self.assertIn("已写入并刷盘", run(f"write {name} {text}", b"\n"))
            self.assertIn("已写入并刷盘", run("write empty"))
            before = self.disk.read_bytes()
            self.assertIn("Hello, 龙语!".encode(), before)
            self.assertIn("超过", run(f"write {name} {text}x"))
            self.assertIn("超过", run("write hello.txt " + "x" * 1100))
            self.assertIn("用法", run("write bad/path rejected"))
            self.assertIn("用法", run(f"write {name}x rejected"))
            self.assertEqual(run("ls"), f"hello.txt\r\n{name}\r\nempty\r\n")
            self.assertEqual(run("cat hello.txt"), "Hello, 龙语!\r\n")
            self.assertEqual(self.disk.read_bytes(), before)
        with self.boot() as run:
            self.assertEqual(run("cat hello.txt"), "Hello, 龙语!\r\n")
            self.assertEqual(run(f"cat {name}"), text + "\r\n")
            self.assertEqual(run("cat empty"), "\r\n")
            self.assertEqual(self.disk.read_bytes(), before)
            for slot in range(3, 32):
                self.assertIn("已写入并刷盘", run(f"write f{slot} test"))
            self.assertIn("32 席", run("write overflow"))
            self.assertIn("已写入并刷盘", run("write hello.txt new"))
            self.assertEqual(run("ls").count("hello.txt"), 1)
        with self.boot() as run:
            self.assertEqual(run("cat hello.txt"), "new\r\n")
            self.assertEqual(run("cat f31"), "test\r\n")
            self.assertNotIn("龙语".encode(), self.disk.read_bytes()[:512])

    def test_remove_exact_name_and_reuse_sector(self):
        with self.boot() as run:
            self.assertIn("已写入并刷盘", run("write hello.txt first"))
            self.assertIn("已写入并刷盘", run("write hello.txt2 second"))
            before = self.disk.read_bytes()
            for line in ("r", "rm", "rmx hello.txt", "rm ", "rm hello.txt extra",
                         "rm hello.txt ", "rm *", "rm HELLO.TXT", "rm " + "a" * 600):
                self.assertNotIn("已删除", run(line))
            self.assertEqual(self.disk.read_bytes(), before)
            self.assertIn("已删除并刷盘", run("rm hello.txt"))
            self.assertIn("查无此件", run("rm hello.txt", b"\n"))
            self.assertEqual(run("ls"), "hello.txt2\r\n")
            self.assertEqual(self.disk.read_bytes(), bytes(512) + before[512:])
        with self.boot() as run:
            self.assertIn("查无此件", run("cat hello.txt"))
            self.assertEqual(run("cat hello.txt2"), "second\r\n")
            self.assertIn("已写入并刷盘", run("write new.txt third"))
            self.assertIn(b"new.txt", self.disk.read_bytes()[:512])
            self.assertEqual(self.disk.read_bytes()[512:], before[512:])

    def test_corrupt_volume_is_not_reformatted(self):
        with self.boot() as run:
            self.assertIn("已写入并刷盘", run("write hello.txt hello"))
        broken = bytearray(self.disk.read_bytes())
        broken[40] ^= 1
        self.disk.write_bytes(broken)
        with self.boot(mounted=False) as run:
            self.assertIn("未挂载", run("write hello.txt replace"))
        self.assertEqual(self.disk.read_bytes(), broken)
