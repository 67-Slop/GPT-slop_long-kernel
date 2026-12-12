"""Optional end-to-end test. Run against the unified kernel and a public Bilibili BV."""
from array import array
import json
import os
from pathlib import Path
import re
import select
import socket
import subprocess
import tempfile
import time
import unittest
import wave


ROOT = Path(__file__).resolve().parents[1]
VIDEO = os.environ.get("LONG_TEST_VIDEO")
ELF = ROOT / "build/boot.elf"


@unittest.skipUnless(VIDEO, "set LONG_TEST_VIDEO to a public BV number or URL")
class VideoTest(unittest.TestCase):
    def test_playback(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            args = [
                "qemu-system-riscv64", "-machine", "virt", "-m", "512M", "-smp", "1",
                "-bios", "default", "-display", "none", "-monitor", "none",
                "-nodefaults", "-serial", "stdio", "-global", "virtio-mmio.force-legacy=false",
                "-netdev", "user,id=n,dns=10.0.2.3", "-device", "virtio-net-device,netdev=n",
                "-device", "virtio-rng-device", "-device", "virtio-tablet-device", "-device", "ramfb", "-device", "virtio-keyboard-device",
                "-device", "virtio-sound-device,streams=1,audiodev=s",
                "-audiodev", f"wav,id=s,path={path}/sound.wav,out.frequency=48000",
                "-qmp", f"unix:{path}/qmp,server=on,wait=off", "-kernel", str(ELF),
            ]
            with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0) as vm:
                try:
                    self.check_output(vm, path)
                finally:
                    vm.terminate()
                    try:
                        vm.wait(timeout=4)
                    except subprocess.TimeoutExpired:
                        vm.kill()
            with wave.open(str(path/"sound.wav"), "rb") as sound:
                self.assertEqual(sound.getframerate(), 48000)
                self.assertEqual(sound.getnchannels(), 2)
                self.assertEqual(sound.getsampwidth(), 2)
                audible = 0
                while samples := sound.readframes(48000):
                    audible += max(array("h", samples), default=0) > 200
                print(f"Audio above threshold: {audible} seconds")
                self.assertGreaterEqual(audible, 2)

    def check_output(self, vm, path):
        serial = bytearray()

        def read(timeout):
            if select.select([vm.stdout], [], [], timeout)[0]:
                data = os.read(vm.stdout.fileno(),4096)
                self.assertTrue(data, "serial closed")
                serial.extend(data)

        start = time.monotonic()
        while b"nontty> " not in serial and time.monotonic()-start < 10:
            read(0.2)
        self.assertIn(b"nontty> ", serial)
        serial.clear()
        vm.stdin.write(f"play {VIDEO}\r\n".encode())
        with socket.socket(socket.AF_UNIX) as sock:
            sock.settimeout(4)
            sock.connect(str(path/"qmp"))
            with sock.makefile("rwb",buffering=0) as qmp:
                def invoke(command, **kwargs):
                    qmp.write(json.dumps({"execute": command, "arguments": kwargs}).encode()+b"\n")
                    while True:
                        reply = json.loads(qmp.readline())
                        if "event" not in reply:
                            self.assertIn("return", reply)
                            return
                self.assertIn("QMP",json.loads(qmp.readline()))
                invoke("qmp_capabilities")
                frames = set()
                sample = time.monotonic()
                playing = False
                while time.monotonic()-start < int(os.environ.get("LONG_VIDEO_TIMEOUT", "360")):
                    read(.25)
                    if b"nontty> " in serial:
                        break
                    if "按 q 停止。".encode() in serial and time.monotonic() >= sample:
                        if not playing:
                            print(serial.decode(errors="replace"),flush=True)
                            playing = True
                        shot = path/"frame.ppm"
                        invoke("screendump", filename=str(shot))
                        data = shot.read_bytes()
                        self.assertTrue(data.startswith(b"P6\n1280 720\n255\n"),data[:32])
                        if len(set(data[16::73])) > 24:
                            frames.add(hash(data))
                        sample = time.monotonic()+1
                result = serial.decode(errors="replace")
                print(result, f"Distinct detailed frames: {len(frames)}", flush=True)
                self.assertIn("nontty> ", result)
                self.assertNotIn("[后台]",result)
                self.assertIn("\r[接收] [------------------------]   0%", result)
                self.assertIn("\r[接收] [########################] 100%", result)
                self.assertGreaterEqual(len(frames),3)
                done = re.search(r"完成 - (\d+)/(\d+) 帧，音频 (\d+) ms，用时 (\d+) ms",result)
                self.assertIsNotNone(done)
                shown, total, audio, elapsed = map(int,done.groups())
                self.assertGreater(shown, total*.90)
                self.assertNotIn("静音播放", result)
                sync = re.search(r"画面与声卡进度偏差 - 平均 (\d+) us，最大 (\d+) us", result)
                self.assertIsNotNone(sync)
                mean_sync, peak_sync = map(int, sync.groups())
                # The device completes 1024-sample periods at 48 kHz (21.33 ms).
                self.assertLess(mean_sync, 35000)
                self.assertLess(peak_sync, 150000)
                pacing = re.search(r"帧间隔偏差 - 平均 (\d+) us，最大 (\d+) us", result)
                self.assertIsNotNone(pacing)
                # Count delivery jitter against the actual PTS gap, including variable-rate clips.
                mean_us, peak_us = map(int, pacing.groups())
                self.assertLessEqual(mean_us, peak_us)
                self.assertLess(mean_us, 5000, "frame pacing exceeded 5 ms mean absolute error")
                self.assertLess(abs(audio-elapsed),max(500, audio*.03))
                vm.stdin.write(b"ping 10.0.2.2\n")
                serial.clear()
                # UART reads can complete a byte at a time. Wait for the whole reply.
                deadline = time.monotonic() + 6
                while b"nontty> " not in serial and time.monotonic() < deadline:
                    read(.2)
                self.assertIn(b"nontty> ", serial)
                self.assertIn(b"icmp_seq=", serial)
