"""Draws the app icon: a gold star on a red disc ringed by film.

    python tools/make_icon.py        writes icons/app.png, icons/app.ico and
                                     Android's launcher icons

Our own drawing (paths below), so the icon carries nothing from the game.
Needs Pillow.
"""
import os
from PIL import Image, ImageDraw, ImageFilter

S = 1024                                    # drawing size; scaled down after
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "icons")


import math


def rotated_ellipse(d, cx, cy, rx, ry, angle, fill):
    """An ellipse at (cx, cy), radii rx, ry, turned by angle degrees."""
    a = math.radians(angle)
    pts = []
    for i in range(96):
        t = 2 * math.pi * i / 96
        x, y = rx * math.cos(t), ry * math.sin(t)
        pts.append((cx + x * math.cos(a) - y * math.sin(a), cy + x * math.sin(a) + y * math.cos(a)))
    d.polygon(pts, fill=fill)


def smooth(mask, r):
    """Rounds a mask's corners: blurred, then cut at half."""
    return mask.filter(ImageFilter.GaussianBlur(r)).point(lambda v: 255 if v >= 128 else 0)


def grow(mask, r):
    """The mask made about r wider all round (for the outline)."""
    return mask.filter(ImageFilter.GaussianBlur(r)).point(lambda v: 255 if v >= 12 else 0)


def star(cx, cy, r_out, r_in, turn=-90):
    """A five-pointed star's points about (cx, cy)."""
    pts = []
    for i in range(10):
        a = math.radians(turn + 36 * i)
        r = r_out if i % 2 == 0 else r_in
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def draw(size_px):
    """A gold star on a red disc ringed by film: fame and the movies."""
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    c = S / 2
    disc = Image.new("L", (S, S), 0)
    ImageDraw.Draw(disc).ellipse((24, 24, S - 24, S - 24), fill=255)
    img.paste((40, 22, 30, 255), (0, 0), disc)                  # the film ring, dark
    holes = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(holes)
    for i in range(16):                                         # its sprocket holes
        a = 2 * math.pi * i / 16
        x, y = c + 438 * math.cos(a), c + 438 * math.sin(a)
        rotated_ellipse(d, x, y, 30, 22, math.degrees(a), 255)
    img.paste((235, 225, 210, 255), (0, 0), smooth(holes, 6))
    inner = Image.new("L", (S, S), 0)
    ImageDraw.Draw(inner).ellipse((130, 130, S - 130, S - 130), fill=255)
    img.paste((200, 36, 40, 255), (0, 0), inner)                # the red middle
    st = Image.new("L", (S, S), 0)
    ImageDraw.Draw(st).polygon(star(c, c + 18, 330, 140), fill=255)
    st = smooth(st, 10)
    img.paste((70, 35, 5, 255), (0, 0), grow(st, 14))           # the star's outline
    img.paste((255, 200, 40, 255), (0, 0), st)
    shine = Image.new("L", (S, S), 0)
    ImageDraw.Draw(shine).polygon(star(c - 40, c - 30, 120, 50), fill=110)
    img.paste((255, 240, 170, 255), (0, 0), smooth(shine, 20).point(lambda v: 110 if v else 0))
    return img.resize((size_px, size_px), Image.LANCZOS)


def main():
    os.makedirs(OUT, exist_ok=True)
    big = draw(256)
    big.save(os.path.join(OUT, "app.png"))
    big.save(os.path.join(OUT, "app.ico"), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    # Android: the launcher icon, and the adaptive icon's foreground (its
    # middle 288 of 432 is what every mask shows).
    res = os.path.join(OUT, "..", "android", "app", "src", "main", "res")
    if os.path.isdir(res):
        draw(144).save(os.path.join(res, "mipmap-xxhdpi", "ic_launcher.png"))
        fg = Image.new("RGBA", (432, 432), (0, 0, 0, 0))
        fg.paste(draw(288), (72, 72))
        fg.save(os.path.join(res, "drawable-nodpi", "ic_launcher_foreground.png"))


if __name__ == "__main__":
    main()
