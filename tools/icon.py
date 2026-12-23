# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Makes metadata/icon16.png, icon32.png and icon64.png from the film itself: the rings of the first part,
9.5 seconds in. Needs Pillow and the PC build (`make -C desktop`)."""
import os, subprocess, tempfile
from PIL import Image, ImageDraw

here = os.path.dirname(os.path.abspath(__file__)); W, H, FPS, AT = 400, 240, 24, 9.5
with tempfile.TemporaryDirectory() as tmp:
    raw = os.path.join(tmp, "one.raw")
    subprocess.run([os.path.join(here, "..", "desktop", "ink"), str(FPS), raw, str(AT), str(AT + .5 / FPS)], check=True, stderr=subprocess.DEVNULL)
    data = open(raw, "rb").read()[:W * H * 2]
frame = Image.new("RGB", (W, H)); px = frame.load()
for i in range(W * H):
    v = data[2 * i] | data[2 * i + 1] << 8; r, g, b = v >> 11, v >> 5 & 63, v & 31
    px[i % W, i // W] = (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)

def icon(size, side):   # a square around the middle; less of it for a small icon, so that the rings stay wide
    big = frame.crop(((W - side) // 2, (H - side) // 2, (W + side) // 2, (H + side) // 2)).resize((512, 512), Image.LANCZOS)
    mask = Image.new("L", (512, 512), 0); ImageDraw.Draw(mask).rounded_rectangle((0, 0, 511, 511), 86, fill=255)
    big.putalpha(mask); return big.resize((size, size), Image.LANCZOS)

out = os.path.join(here, "..", "metadata")
icon(64, 240).save(os.path.join(out, "icon64.png")); icon(32, 232).save(os.path.join(out, "icon32.png")); icon(16, 224).save(os.path.join(out, "icon16.png"))
