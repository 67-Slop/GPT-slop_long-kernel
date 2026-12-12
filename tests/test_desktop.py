"""Exercise the guest desktop through virtio-tablet and a disposable LongFS volume."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess
import tempfile
import threading
import time
import unittest


ELF = Path(__file__).resolve().parents[1] / "build/boot.elf"
PROMPT = b"nontty> "


@unittest.skipUnless(ELF.is_file() and shutil.which("qemu-system-riscv64"), "requires kernel and QEMU")
class DesktopTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.disk = self.root / "disk.img"
        self.disk.write_bytes(bytes(16384))
        self.vm = subprocess.Popen([
            "qemu-system-riscv64", "-machine", "virt", "-m", "512M", "-bios", "default",
            "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "stdio",
            "-qmp", "unix:monitor,server=on,wait=off", "-global", "virtio-mmio.force-legacy=false",
            "-drive", "file=disk.img,format=raw,if=none,id=d", "-device", "virtio-blk-device,drive=d",
            "-netdev", "user,id=n,dns=10.0.2.3", "-device", "virtio-net-device,netdev=n",
            "-device", "virtio-rng-device", "-device", "ramfb", "-device", "virtio-keyboard-device", "-device", "virtio-tablet-device",
            "-kernel", str(ELF),
        ], cwd=self.root, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
        self.addCleanup(self.stop)
        self.command()
        sock = socket.socket(socket.AF_UNIX)
        self.addCleanup(sock.close)
        sock.settimeout(4)
        sock.connect(str(self.root / "monitor"))
        self.qmp = sock.makefile("rwb", buffering=0)
        self.addCleanup(self.qmp.close)
        self.assertIn("QMP", json.loads(self.qmp.readline()))
        self.request("qmp_capabilities")

    def stop(self):
        self.vm.terminate()
        try:
            self.vm.wait(timeout=4)
        except subprocess.TimeoutExpired:
            self.vm.kill()
            self.vm.wait()
        self.vm.stdin.close()
        self.vm.stdout.close()

    def command(self, line=None):
        if line is not None:
            self.vm.stdin.write((line + "\r").encode())
        data = bytearray()
        deadline = time.monotonic() + 8
        while not data.endswith(PROMPT):
            self.assertTrue(select.select([self.vm.stdout], [], [],
                                          max(0, deadline - time.monotonic()))[0], data[-200:])
            chunk = os.read(self.vm.stdout.fileno(), 4096)
            self.assertTrue(chunk)
            data.extend(chunk)
        return data.decode()

    def request(self, action, **args):
        self.qmp.write(json.dumps({"execute": action, "arguments": args}).encode() + b"\n")
        while True:
            result = json.loads(self.qmp.readline())
            if "event" not in result:
                self.assertIn("return", result)
                return

    def move(self, x, y):
        self.request("input-send-event", events=[
            {"type": "abs", "data": {"axis": axis, "value": int((v + .5) * 32768 / size)}}
            for axis, v, size in [("x", x, 640), ("y", y, 360)]
        ])

    def button(self, down):
        self.request("input-send-event", events=[
            {"type": "btn", "data": {"button": "left", "down": down}}
        ])

    def click(self, x, y):
        self.move(x, y)
        self.button(True)
        self.button(False)
        time.sleep(.06)

    def wait_pixel(self, x, y, color="82caff"):
        offset = (y * 2 * 1280 + x * 2) * 3
        deadline = time.monotonic() + 4
        while True:
            self.request("screendump", filename="frame.ppm")
            frame = (self.root / "frame.ppm").read_bytes()
            self.assertTrue(frame.startswith(b"P6\n1280 720\n255\n"))
            rgb = frame.split(b"\n", 3)[3]
            if rgb[offset:offset + 3].hex() == color:
                return
            self.assertLess(time.monotonic(), deadline, (x, y, rgb[offset:offset + 3].hex()))
            time.sleep(.03)

    def test_window_drag_editor_and_console(self):
        self.assertIn("[Desktop]", self.command("desktop"))
        self.wait_pixel(80, 78, "000000")
        self.wait_pixel(13, 12, "d2b5fc")
        self.wait_pixel(615, 5, "f6f1ff")
        self.click(590, 130)
        self.wait_pixel(32, 76)
        self.move(132, 90)
        self.button(True)
        self.move(224, 120)
        self.button(False)
        self.wait_pixel(124, 106)
        self.click(138, 119)
        self.click(590, 211)
        self.wait_pixel(102, 72)
        self.vm.stdin.write("note.txt\r\nHello 龙字\b语".encode())
        time.sleep(.15)
        self.click(622, 12)
        self.wait_pixel(145, 107, "d3b6ff")
        self.click(220, 215)
        self.click(455, 290)
        self.assertIn("Hello 龙语".encode(), self.disk.read_bytes())
        self.click(590, 130)
        self.wait_pixel(124, 106)
        self.assertIn("Hello 龙语\r\n", self.command("cat note.txt"))
        self.request("send-key", keys=[{"type": "qcode", "data": "esc"}])
        time.sleep(.15)
        self.assertIn("已挂载", self.command("status"))
        self.assertIn("[Desktop]", self.command("desktop"))
        self.click(590, 60)
        self.wait_pixel(38, 50)
        self.click(110, 128)
        self.wait_pixel(102, 72)
        self.vm.stdin.write(b"!\r")
        time.sleep(.15)
        self.assertIn("Hello 龙语!".encode(), self.disk.read_bytes())
        self.click(590, 60)
        self.click(375, 128)
        self.wait_pixel(145, 107, "d3b6ff")
        self.assertIn(b"note.txt", self.disk.read_bytes())
        self.click(391, 215)
        self.click(622, 11)
        self.assertIn("查无此件", self.command("cat note.txt"))
        self.assertEqual(bytes(16384), self.disk.read_bytes())

    def window_action(self, y):
        self.click(117, 12)
        self.wait_pixel(100, 103, "57566b")
        self.click(127, y)
        self.wait_pixel(112, 90, "d3b6ff")

    def test_browser_links_history_and_scroll(self):
        requests = []
        delayed = threading.Event()

        class Site(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                requests.append(self.path)
                if self.path == "/start":
                    self.send_response(302)
                    self.send_header("Location", "/pages/one")
                    self.end_headers()
                    return
                if self.path == "/wait":
                    delayed.wait(4)
                    return
                if self.path == "/pages/one":
                    page = ('<head><title>Local</title><style>hidden</style></head>'
                            '<script>hidden</script><h1>中文</h1>'
                            '<p><a href="../two?x=1&amp;y=2">Next page</a></p>'
                            + "".join(f"<div>Line {n}</div>" for n in range(20)))
                else:
                    page = "<h1>Two</h1><p>Back to the first page</p>"
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Transfer-Encoding", "chunked")
                self.end_headers()
                data = page.encode()
                for chunk in (data[:8], data[8:]):
                    self.wfile.write(b"%x\r\n" % len(chunk) + chunk + b"\r\n")
                self.wfile.write(b"0\r\n\r\n")

        site = ThreadingHTTPServer(("127.0.0.1", 0), Site)
        self.addCleanup(site.server_close)
        self.addCleanup(site.shutdown)
        self.addCleanup(delayed.set)
        threading.Thread(target=site.serve_forever, daemon=True).start()
        url = f"http://10.0.2.2:{site.server_port}"

        def expect_request(index, path):
            deadline = time.monotonic() + 5
            while len(requests) <= index:
                self.assertLess(time.monotonic(), deadline, requests)
                time.sleep(.03)
            self.assertEqual(requests[index], path)

        self.command("desktop")
        self.wait_pixel(13, 12, "d2b5fc")
        self.click(117, 12)
        self.wait_pixel(100, 103, "57566b")
        self.click(123, 197)
        self.wait_pixel(10, 42)
        self.vm.stdin.write((url + "/starx\bt\r").encode())
        expect_request(0, "/start")
        expect_request(1, "/pages/one")
        self.wait_pixel(30, 168, "4c84af")
        self.request("input-send-event", events=[
            {"type": "btn", "data": {"button": "wheel-down", "down": down}}
            for down in (True, False)
        ])
        self.wait_pixel(30, 149, "4c84af")
        self.click(63, 140)  # Space between two words of one link.
        expect_request(2, "/two?x=1&y=2")
        self.wait_pixel(30, 149, "10131b")
        self.click(32, 86)
        expect_request(3, "/pages/one")
        self.wait_pixel(30, 149, "4c84af")
        self.click(62, 86)
        expect_request(4, "/two?x=1&y=2")
        self.wait_pixel(30, 149, "10131b")
        self.click(92, 86)
        expect_request(5, "/two?x=1&y=2")
        self.click(226, 86)
        self.vm.stdin.write((url + "/wait").encode())
        time.sleep(.15)
        self.click(515, 86)
        expect_request(6, "/wait")
        self.request("send-key", keys=[{"type": "qcode", "data": "esc"}])
        time.sleep(.2)
        self.click(32, 86)
        expect_request(7, "/two?x=1&y=2")
        self.click(24, 54)
        self.wait_pixel(10, 42, "000000")
        self.click(622, 12)
        self.assertIn("icmp_seq=", self.command("ping 10.0.2.2"))

    def test_window_network_and_video(self):
        self.command("desktop")
        self.wait_pixel(13, 12, "d2b5fc")
        self.click(590, 130)
        self.wait_pixel(32, 76)
        help_text = self.command("help")
        for word in ("status", "reboot", "shutdown", "ls", "vm"):
            self.assertIn(word, help_text)
        for cmd in ("ping 10.0.2.2", "nslookup bad..name", "play invalid"):
            self.assertNotIn(cmd.split()[0], help_text)
            self.assertIn("[Window]", self.command(cmd))
        self.window_action(120)
        self.assertIn("icmp_seq=1 ", self.command())
        self.click(350, 252)
        self.window_action(144)
        self.vm.stdin.write(b"bad..namx\be\r")
        self.assertIn("请提供有效域名", self.command())
        if os.environ.get("LONG_TEST_DNS") == "1":
            self.vm.stdin.write(b"\b" * len("bad..name") + b"www.bilibili.com\r")
            self.assertIn("[DNS] A ", self.command())
        self.request("send-key", keys=[{"type": "qcode", "data": "esc"}])
        self.wait_pixel(112, 90, "252531")
        self.window_action(168)
        self.vm.stdin.write(b"invalid")
        time.sleep(.12)
        self.click(460, 252)
        self.assertIn("请提供 BV", self.command())
        self.click(350, 252)
        self.click(622, 12)
        full_help = self.command("help")
        for cmd in ("ping", "nslookup", "play"):
            self.assertIn(cmd, full_help)

    def test_window_preserves_partial_shell_line(self):
        self.command("desktop")
        self.wait_pixel(13, 12, "d2b5fc")
        self.click(590, 130)
        self.vm.stdin.write(b"write draft.txt he")
        time.sleep(.15)
        self.window_action(144)
        self.vm.stdin.write(b"bad..name\r")
        time.sleep(.15)
        self.click(350, 252)
        self.command("llo")
        self.assertIn("hello\r\n", self.command("cat draft.txt"))

    def test_menu_overwrite_and_discard(self):
        self.command("write hello.txt first")
        self.command("desktop")
        self.wait_pixel(13, 12, "d2b5fc")
        self.click(52, 12)
        self.click(129, 40)
        self.wait_pixel(102, 72)
        self.vm.stdin.write(b"hello.txt\rsecond\r")
        self.wait_pixel(145, 107, "d3b6ff")
        self.assertIn(b"first", self.disk.read_bytes())
        self.click(390, 217)
        self.assertIn(b"second", self.disk.read_bytes())
        self.vm.stdin.write(b"!")
        time.sleep(.08)
        self.click(622, 11)
        self.wait_pixel(145, 107, "d3b6ff")
        self.click(395, 215)
        self.assertIn("second\r\n", self.command("cat hello.txt"))
