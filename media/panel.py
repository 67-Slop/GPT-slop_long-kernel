"""Rasterize the three RAM framebuffer panels into the guest image at build time."""
from functools import cache
from pathlib import Path
from subprocess import check_output
import sys

from PIL import Image, ImageDraw, ImageFont


@cache
def font(size: int, bold: bool = False, mono: bool = False):
    face = "DejaVu Sans Mono" if mono else "Noto Sans CJK SC:lang=zh-cn"
    if bold:
        face += ":style=Bold"
    name = check_output(["fc-match", "-f", "%{file}", face], text=True)
    return ImageFont.truetype(name, size)


def panel(title: str, subtitle: str, detail: str, badge: str) -> bytes:
    image = Image.new("RGB", (640, 360), "#0d1420")
    draw = ImageDraw.Draw(image)
    accent, white, gray = "#55e1c7", "#ebf2fc", "#a1b2cc"
    draw.rounded_rectangle((32, 26, 62, 56), radius=8, fill=accent)
    draw.polygon([(43, 33), (43, 49), (55, 41)], fill="#0d1420")
    draw.text((74, 40), "GPT-slop_long", font=font(17, True, True), fill=white, anchor="lm")
    draw.text((608, 40), "RISC-V  /  " + badge, font=font(13, False, True), fill=accent, anchor="rm")
    draw.line((32, 77, 608, 77), fill="#253246")
    draw.text((32, 122), title, font=font(29, True), fill=white, anchor="lm")
    draw.text((33, 168), subtitle, font=font(16), fill=gray, anchor="lm")
    draw.rounded_rectangle((32, 202, 608, 258), radius=10, fill="#172539", outline="#2b4159")
    draw.text((49, 229), ">", font=font(19, True, True), fill=accent, anchor="lm")
    draw.text((75, 229), detail, font=font(17, False, True), fill=white, anchor="lm")
    draw.text((33, 308), "serial0   输入命令       ramfb   观看视频       Q   退出播放",
              font=font(15), fill=gray, anchor="lm")
    return image.tobytes("raw", "BGRX")


def main(path: Path):
    with path.open("wb") as out:
        out.write(panel("播放 B 站视频", "点上方 serial0，输入下方命令或换成你的 BV 号，再切回 ramfb。",
                        "play BV17x411w7KC", "READY"))
        out.write(panel("正在接收视频", "内核正在接收并核对音画数据，准备好后自动开播。",
                        "HTTPS   /   MP4   /   H.264 + AAC", "LOADING"))
        out.write(panel("本次未能开播", "点上方 serial0 查看原因，检查链接后可重新输入播放命令。",
                        "play https://www.bilibili.com/video/BV17x411w7KC", "STOPPED"))


if __name__ == "__main__":
    main(Path(sys.argv[1]))
