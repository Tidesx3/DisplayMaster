"""Renders the DisplayMaster mark (laptop screen + tablet) to .ico/.png assets and the
installer's pictures.

Same geometry as the Android AppLogo / adaptive icon so both apps share one mark.
Usage: python tools/make_icons.py
"""
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
ACCENT = (59, 107, 255)       # #3B6BFF
CONNECTED = (0, 191, 165)     # #00BFA5
BACK = (143, 168, 255, 150)   # translucent accent-light outline
INK = (11, 13, 18, 255)       # #0B0D12


def gradient(size, c0, c1):
    """Diagonal linear gradient image."""
    w, h = size
    img = Image.new("RGBA", size)
    px = img.load()
    for y in range(h):
        for x in range(w):
            t = (x + y) / max(1, (w + h - 2))
            px[x, y] = tuple(int(c0[i] + (c1[i] - c0[i]) * t) for i in range(3)) + (255,)
    return img


def render(size: int, background: bool) -> Image.Image:
    ss = 4  # supersample for smooth edges
    s = size * ss
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    if background:
        d.rounded_rectangle([0, 0, s - 1, s - 1], radius=int(s * 0.22), fill=INK)
        pad = 0.14
    else:
        pad = 0.0
    k = 1 - 2 * pad

    def box(x, y, w, h):
        return [s * (pad + x * k), s * (pad + y * k), s * (pad + (x + w) * k), s * (pad + (y + h) * k)]

    # Back: laptop screen outline.
    d.rounded_rectangle(box(0.06, 0.14, 0.62, 0.44), radius=int(s * 0.08 * k),
                        outline=BACK, width=max(1, int(s * 0.075 * k)))
    # Front: tablet with gradient fill.
    front = box(0.36, 0.38, 0.58, 0.48)
    fw, fh = int(front[2] - front[0]), int(front[3] - front[1])
    mask = Image.new("L", (fw, fh), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, fw - 1, fh - 1], radius=int(s * 0.09 * k), fill=255)
    img.paste(gradient((fw, fh), ACCENT, CONNECTED), (int(front[0]), int(front[1])), mask)
    return img.resize((size, size), Image.LANCZOS)


def glow(img: Image.Image, center, radius, color, strength):
    """Adds a soft round light to an RGB image."""
    r = int(radius)
    spot = ImageChops.invert(Image.radial_gradient("L")).resize((2 * r, 2 * r), Image.BICUBIC)

    def falloff(v):  # Pillow's gradient ends in the corners: let it end at the edges, and smoothly
        t = max(0.0, (v / 255 - 0.2929) / 0.7071)
        return int(255 * strength * t * t * (3 - 2 * t))

    spot = spot.point(falloff)
    layer = Image.new("RGB", img.size)
    layer.paste(Image.new("RGB", spot.size, color), (int(center[0]) - r, int(center[1]) - r), spot)
    return ImageChops.screen(img, layer)


def installer_panel(w: int, h: int) -> Image.Image:
    """The tall picture on the installer's first and last page: the desktop reaching over from
    the PC's screen onto the tablet, on the app icon's dark background."""
    ss = 3
    W, H = w * ss, h * ss
    img = Image.new("RGB", (W, H), INK[:3])
    img = glow(img, (W * 0.10, H * 0.20), W * 1.35, ACCENT, 0.55)
    img = glow(img, (W * 0.95, H * 0.74), W * 1.35, CONNECTED, 0.45)
    img = img.convert("RGBA")

    def layer():
        im = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        return im, ImageDraw.Draw(im)

    def rect(x, y, bw, bh):  # all in fractions of the width, y from the picture's middle
        return [W * x, H / 2 + W * y, W * (x + bw), H / 2 + W * (y + bh)]

    # PC screen on its stand.
    im, d = layer()
    line = int(W * 0.022)
    d.rounded_rectangle(rect(0.10, -0.50, 0.66, 0.46), radius=int(W * 0.05), fill=(255, 255, 255, 16),
                        outline=BACK[:3] + (255,), width=line)
    d.rectangle(rect(0.215, -0.04, 0.03, 0.10), fill=BACK[:3] + (255,))
    d.rounded_rectangle(rect(0.12, 0.05, 0.22, 0.024), radius=int(W * 0.012), fill=BACK[:3] + (255,))
    # Windows on it.
    d.rounded_rectangle(rect(0.17, -0.43, 0.24, 0.17), radius=int(W * 0.018), fill=(255, 255, 255, 46))
    d.rounded_rectangle(rect(0.44, -0.43, 0.25, 0.10), radius=int(W * 0.018), fill=(255, 255, 255, 28))
    img = Image.alpha_composite(img, im)

    # Tablet in front, with a shadow.
    box = rect(0.36, -0.20, 0.54, 0.42)
    im, d = layer()
    d.rounded_rectangle([box[0], box[1] + W * 0.03, box[2], box[3] + W * 0.03], radius=int(W * 0.055), fill=(0, 0, 0, 150))
    img = Image.alpha_composite(img, im.filter(ImageFilter.GaussianBlur(W * 0.035)))
    fw, fh = int(box[2] - box[0]), int(box[3] - box[1])
    mask = Image.new("L", (fw, fh), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, fw - 1, fh - 1], radius=int(W * 0.055), fill=255)
    small = gradient((fw // 8, fh // 8), ACCENT, CONNECTED).resize((fw, fh), Image.BICUBIC)
    img.paste(small, (int(box[0]), int(box[1])), mask)
    # A window and a pen stroke on the tablet.
    im, d = layer()
    d.rounded_rectangle(rect(0.42, -0.14, 0.30, 0.20), radius=int(W * 0.018), fill=(255, 255, 255, 70))
    d.rounded_rectangle(rect(0.45, -0.105, 0.16, 0.018), radius=int(W * 0.009), fill=(255, 255, 255, 200))
    d.rounded_rectangle(rect(0.45, -0.065, 0.22, 0.018), radius=int(W * 0.009), fill=(255, 255, 255, 120))
    d.rounded_rectangle(rect(0.45, -0.025, 0.19, 0.018), radius=int(W * 0.009), fill=(255, 255, 255, 120))
    img = Image.alpha_composite(img, im)
    return img.convert("RGB").resize((w, h), Image.LANCZOS)


def main():
    assets = ROOT / "windows" / "ui" / "DisplayMaster.App" / "Assets"
    assets.mkdir(parents=True, exist_ok=True)
    sizes = [16, 20, 24, 32, 40, 48, 64, 256]
    # App icon: mark on the dark rounded tile. Tray icon: bare mark (small sizes read better).
    render(256, True).save(assets / "AppIcon.ico", sizes=[(n, n) for n in sizes])
    render(256, False).save(assets / "TrayIcon.ico", sizes=[(n, n) for n in [16, 20, 24, 32, 48]])
    render(128, False).save(assets / "Logo.png")
    print("wrote", assets)

    # Installer: one picture per display scaling (100 %, 150 %, 250 %), Setup takes the best match.
    installer = ROOT / "windows" / "installer" / "images"
    installer.mkdir(parents=True, exist_ok=True)
    for w, h in [(202, 386), (336, 643), (534, 1022)]:
        installer_panel(w, h).save(installer / f"panel-{w}.png", optimize=True)
    for n in [58, 97, 159]:
        render(n, False).save(installer / f"logo-{n}.png", optimize=True)
    print("wrote", installer)


if __name__ == "__main__":
    main()
