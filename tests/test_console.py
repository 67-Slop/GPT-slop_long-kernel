"""Exercise the graphical terminal without a host display, network or disk."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import unittest


ELF = Path(__file__).resolve().parents[1] / "build/boot.elf"


@unittest.skipUnless(ELF.is_file() and shutil.which("qemu-system-riscv64"), "requires kernel and QEMU")
class ConsoleTest(unittest.TestCase):
    def test_keyboard_and_framebuffer(self):
        with tempfile.TemporaryDirectory() as tmp:
            serial = Path(tmp) / "serial"
            args = [
                "qemu-system-riscv64", "-machine", "virt", "-m", "512M", "-bios", "default",
                "-display", "none", "-nodefaults", "-monitor", "stdio", "-serial", f"file:{serial}",
                "-global", "virtio-mmio.force-legacy=false", "-device", "ramfb",
                "-device", "virtio-keyboard-device", "-kernel", str(ELF),
            ]
            with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                  cwd=tmp, text=True) as vm:
                def monitor(command):
                    print(command, file=vm.stdin, flush=True)

                def wait_for(condition):
                    deadline = time.monotonic() + 8
                    while not condition():
                        self.assertIsNone(vm.poll())
                        self.assertLess(time.monotonic(), deadline,
                                        serial.read_text(errors="replace") if serial.exists() else "")
                        time.sleep(.025)

                def capture(name):
                    image = Path(tmp) / name
                    monitor(f"screendump {name}")
                    wait_for(lambda: image.exists() and image.stat().st_size >= 1280 * 720 * 3)
                    data = image.read_bytes()
                    self.assertTrue(data.startswith(b"P6\n1280 720\n255\n"))
                    return data[-1280 * 720 * 3:]

                try:
                    prompt = b"nontty> "
                    wait_for(lambda: serial.exists() and prompt in serial.read_bytes())
                    initial = capture("initial.ppm")
                    for key in [*"statux", "backspace", "s", "ret"]:
                        monitor(f"sendkey {key} 10")
                        time.sleep(.04)
                    wait_for(lambda: serial.read_bytes().count(prompt) == 2)
                    self.assertIn(b"nontty + ramfb 1280x720", serial.read_bytes())
                    current = capture("status.ppm")
                    self.assertNotEqual(current, initial)
                    # The boot transcript stays above the new output.
                    top = 1280 * 3 * 192
                    self.assertEqual(initial[:top], current[:top])
                    self.assertGreater(len(set(initial[:top])), 3)
                finally:
                    vm.terminate()
                    try:
                        vm.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        vm.kill()
