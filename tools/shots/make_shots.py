#!/usr/bin/env python3
"""Render the WRISTDECK UI on the PC and export README images.

Builds tools/shots/render_host.cpp together with the real UI sources, runs it,
and turns the 120x120 indexed frames into 4x PNGs that mimic the watch panel
(each canvas row is drawn twice on the ST7789, the second one dimmed: CRT mode).

    python3 tools/shots/make_shots.py            # writes docs/img/
"""
import glob
import os
import subprocess
import sys
import tempfile

from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "docs", "img")
SCALE = 4
SCANLINE = 140 / 256  # same dim factor as hal/display.cpp


def build(binary):
    srcs = [os.path.join(ROOT, "tools/shots/render_host.cpp"), os.path.join(ROOT, "src/ui/shell.cpp")]
    srcs += sorted(glob.glob(os.path.join(ROOT, "src/core/gfx/*.cpp")))
    cmd = ["g++", "-O2", "-std=gnu++17", "-I" + os.path.join(ROOT, "src"), *srcs, "-o", binary]
    subprocess.run(cmd, check=True)


def crt(img):
    """120x120 -> 480x480 with the watch's scanline look."""
    big = img.resize((img.width * SCALE, img.height * SCALE), Image.NEAREST)
    px = big.load()
    for y in range(big.height):
        if (y // (SCALE // 2)) % 2 == 1:  # lower half of every canvas row
            for x in range(big.width):
                r, g, b = px[x, y]
                px[x, y] = (int(r * SCANLINE), int(g * SCANLINE), int(b * SCANLINE))
    return big


def main():
    os.makedirs(OUT, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        binary = os.path.join(tmp, "render_host")
        build(binary)
        subprocess.run([binary, tmp], check=True)
        stills = sorted(glob.glob(os.path.join(tmp, "0*.ppm")))
        for path in stills:
            name = os.path.splitext(os.path.basename(path))[0]
            crt(Image.open(path).convert("RGB")).save(os.path.join(OUT, name + ".png"), optimize=True)
            print("wrote", name + ".png")
        # animated dashboard
        frames = [crt(Image.open(p).convert("RGB")).resize((240, 240), Image.NEAREST)
                  for p in sorted(glob.glob(os.path.join(tmp, "tty0_*.ppm")))]
        frames = [f.quantize(colors=255, method=Image.MEDIANCUT) for f in frames]
        frames[0].save(os.path.join(OUT, "tty0.gif"), save_all=True, append_images=frames[1:],
                       duration=100, loop=0, optimize=True, disposal=1)
        print("wrote tty0.gif")
        # gallery strip of every screen
        tiles = [Image.open(os.path.join(OUT, os.path.basename(p)[:-4] + ".png")).resize((240, 240), Image.LANCZOS)
                 for p in stills]
        gap = 12
        strip = Image.new("RGB", (len(tiles) * (240 + gap) - gap, 240), (8, 6, 14))
        for i, t in enumerate(tiles):
            strip.paste(t, (i * (240 + gap), 0))
        strip.save(os.path.join(OUT, "gallery.png"), optimize=True)
        print("wrote gallery.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())
