#!/usr/bin/env python3
"""McDebugin logo: a hamburger whose patty is a 40-pin DIP, in 2:1 pixel isometric, with
"McDebugin" in script across the bun.

  tools/make_logo.py                    preview only: tools/logo.png (3x)
  tools/make_logo.py --png <file>       preview at --scale (default 2)
  tools/make_logo.py --c modules/ui_screens/src/ui_logo.c    firmware data (then rebuild)

Drawn as indexed-colour pixel art (no anti-aliasing, so the palette stays small). Writes a
scaled PNG preview and, with --c, the logo as C run-length data for the firmware: per row,
(length, colour index) runs; index 0 is transparent (not drawn).
"""
import argparse
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H = 360, 250  # canvas; the drawing is centred in it

# name -> RGB. Order = palette index; 0 is transparent.
PALETTE = [
    ("clear", (0, 0, 0)),
    ("outline", (58, 34, 14)),
    ("bun", (222, 146, 48)),
    ("bun_light", (246, 190, 96)),
    ("bun_dark", (176, 104, 30)),
    ("seed", (255, 240, 200)),
    ("lettuce", (92, 186, 60)),
    ("lettuce_dark", (46, 128, 36)),
    ("cheese", (255, 200, 40)),
    ("cheese_dark", (214, 150, 20)),
    ("chip_top", (62, 62, 68)),
    ("chip_front", (34, 34, 38)),
    ("chip_end", (48, 48, 54)),
    ("pin", (214, 214, 220)),
    ("pin_dark", (136, 136, 146)),
    ("crumb", (250, 222, 160)),
]
IDX = {name: i for i, (name, _) in enumerate(PALETTE)}

# "McDebugin" across the bun, in a script face: Z003 (URW's Zapf Chancery, Debian/Ubuntu
# package fonts-urw-base35). --font picks another file.
FONT = "/usr/share/fonts/opentype/urw-base35/Z003-MediumItalic.otf"
TEXT_SIZE = 30

# 2:1 pixel isometric: x to the lower right, y to the lower left, z up. The viewer looks from +x,
# +y, so larger x + y is nearer. Origin = centre of the bottom of the bottom bun.
OX, OY = W // 2, 180


def iso(x, y, z):
    return (OX + (x - y), OY + (x + y) / 2 - z)


def poly(d, pts3, fill, outline=IDX["outline"]):
    d.polygon([iso(*p) for p in pts3], fill=fill, outline=outline)


def ring(z, r, a0=0.0, a1=2 * math.pi, n=64, wobble=None):
    """Points of a horizontal circle arc (optionally with a wavy radius) at height z."""
    pts = []
    for i in range(n + 1):
        t = a0 + (a1 - a0) * i / n
        rr = r + (wobble(t) if wobble else 0)
        pts.append(iso(rr * math.cos(t), rr * math.sin(t), z))
    return pts


NEAR0, NEAR1 = -math.pi / 4, 3 * math.pi / 4  # the half of a circle that faces the viewer


def cylinder(d, z0, z1, r, side, top):
    band = ring(z1, r, NEAR0, NEAR1) + ring(z0, r, NEAR0, NEAR1)[::-1]
    d.polygon(band, fill=side, outline=IDX["outline"])
    d.polygon(ring(z1, r), fill=top, outline=IDX["outline"])


# chip (DIP-40), long axis along x; the burger is about as wide as the chip
R = 46                    # bun radius
CL, CW, CT = 196, 88, 15  # body length, width, thickness
PINS = 20
PITCH = (CL - 12) / (PINS - 1)
Z_BUN = 20                # top of the bottom bun
Z_BODY = Z_BUN + 12       # underside of the chip body
Z_PIN = Z_BUN - 4         # pin tips


def chip_pins(d, side):
    """One row of 20 pins: a stub out of the body, then the leg down (into the bun)."""
    y_body = side * CW / 2
    y_leg = side * (CW / 2 + 5)
    zm = Z_BODY + CT / 2
    for i in range(PINS):
        x = -PITCH * (PINS - 1) / 2 + i * PITCH - 1.5
        poly(d, [(x, y_body, zm), (x + 3, y_body, zm), (x + 3, y_leg, zm), (x, y_leg, zm)],
             IDX["pin"], IDX["pin_dark"])
        poly(d, [(x, y_leg, zm + 1), (x + 3, y_leg, zm + 1), (x + 3, y_leg, Z_PIN + 3),
                 (x + 1.5, y_leg, Z_PIN), (x, y_leg, Z_PIN + 3)], IDX["pin"], IDX["pin_dark"])


def chip(d):
    x0, x1, y0, y1 = -CL / 2, CL / 2, -CW / 2, CW / 2
    zb, zt = Z_BODY, Z_BODY + CT
    chip_pins(d, -1)  # far row first
    poly(d, [(x0, y0, zt), (x1, y0, zt), (x1, y1, zt), (x0, y1, zt)], IDX["chip_top"])
    poly(d, [(x0, y1, zt), (x1, y1, zt), (x1, y1, zb), (x0, y1, zb)], IDX["chip_front"])
    poly(d, [(x1, y0, zt), (x1, y1, zt), (x1, y1, zb), (x1, y0, zb)], IDX["chip_end"])
    # notch in the near end, pin-1 dot next to it on the near long side
    notch = [(x1 - 9 * math.sin(t), 9 * math.cos(t), zt) for t in
             [math.pi * k / 16 for k in range(17)]]
    d.polygon([iso(*p) for p in notch], fill=IDX["chip_front"])
    dot = [(x1 - 18 + 4 * math.cos(t), y1 - 12 + 4 * math.sin(t), zt) for t in
           [2 * math.pi * k / 16 for k in range(16)]]
    d.polygon([iso(*p) for p in dot], fill=IDX["chip_end"])
    chip_pins(d, +1)  # near row last


def draw_logo():
    img = Image.new("P", (W, H), 0)
    d = ImageDraw.Draw(img)

    # bottom bun: crust band, crumb on the cut face
    cylinder(d, 0, Z_BUN, R + 4, IDX["bun"], IDX["crumb"])
    d.line(ring(7, R + 4, NEAR0 + 0.2, NEAR1 - 0.2), fill=IDX["bun_dark"], width=2)

    chip(d)

    # cheese: a square slice on the chip, the near corners drooping
    zc = Z_BODY + CT + 1
    S = R - 2
    poly(d, [(-S, -S, zc), (S, -S, zc), (S, S, zc), (-S, S, zc)], IDX["cheese"])
    poly(d, [(S, S, zc), (S - 14, S, zc), (S, S, zc - 10)], IDX["cheese_dark"])
    poly(d, [(S, S, zc), (S, S - 14, zc), (S, S, zc - 10)], IDX["cheese_dark"])
    poly(d, [(S, -S, zc), (S, -S + 12, zc), (S, -S, zc - 8)], IDX["cheese_dark"])
    poly(d, [(-S, S, zc), (-S + 12, S, zc), (-S, S, zc - 8)], IDX["cheese_dark"])

    # lettuce: wavy disc, a little bigger than the bun
    zl = zc + 5
    wav = lambda t: 4 * math.sin(9 * t)
    d.polygon(ring(zl - 4, R + 8, n=120, wobble=wav), fill=IDX["lettuce_dark"],
              outline=IDX["outline"])
    d.polygon(ring(zl, R + 7, n=120, wobble=wav), fill=IDX["lettuce"],
              outline=IDX["lettuce_dark"])

    # top bun: a short band, then the dome (upper half of a tall ellipse over the base)
    zb = zl + 2
    HD = 36
    cylinder(d, zb, zb + 6, R + 4, IDX["bun"], IDX["bun"])
    cx, cy = iso(0, 0, zb + 6)
    ax, ay = (R + 4) * math.sqrt(2), (R + 4) * math.sqrt(2) / 2
    dome = [(cx + ax * math.cos(t), cy - (ay + HD) * math.sin(t))
            for t in [math.pi * k / 48 for k in range(49)]]
    dome += [(cx - ax * math.cos(t), cy + ay * math.sin(t))
             for t in [math.pi * k / 48 for k in range(1, 48)]]
    d.polygon(dome, fill=IDX["bun"], outline=IDX["outline"])
    d.arc((cx - ax + 12, cy - ay - HD + 8, cx + ax - 26, cy + ay + HD - 16), 200, 248,
          fill=IDX["bun_light"], width=4)
    d.arc((cx - ax + 3, cy - ay + 2, cx + ax - 3, cy + ay - 3), 20, 160, fill=IDX["bun_dark"],
          width=2)
    # sesame seeds on the dome (angle around, angle from the top)
    for th, ph in ((-0.9, 0.55), (0.0, 0.45), (0.9, 0.4), (1.8, 0.5), (2.6, 0.55), (0.45, 0.12),
                   (-0.3, 1.38), (0.6, 1.42), (1.5, 1.42), (2.3, 1.36)):
        x = (R + 4) * math.sin(ph) * math.cos(th)
        y = (R + 4) * math.sin(ph) * math.sin(th)
        sx, sy = iso(x, y, 0)
        sy = cy + (sy - OY) - (HD + ay * 0) * math.cos(ph)
        d.ellipse((sx - 3, sy - 1.5, sx + 3, sy + 1.5), fill=IDX["seed"], outline=IDX["bun_dark"])
    script_text(img, "McDebugin", (cx, cy - HD * 0.5 - ay * 0.15))
    return img


def script_text(img, text, centre):
    """Text in the script face, no anti-aliasing: strokes thickened by one pixel, cream with a
    dark outline, centred on centre and tilted slightly up to the right."""
    font = ImageFont.truetype(FONT, TEXT_SIZE)
    l, t, rr, b = font.getbbox(text)
    m = 6
    mask = Image.new("L", (rr - l + 2 * m, b - t + 2 * m), 0)
    ImageDraw.Draw(mask).text((m - l, m - t), text, font=font, fill=255)
    mask = mask.point(lambda v: 255 if v >= 96 else 0).filter(ImageFilter.MaxFilter(3))
    mask = mask.rotate(6, resample=Image.NEAREST, expand=True)
    edge = mask.filter(ImageFilter.MaxFilter(3))
    x = round(centre[0] - mask.width / 2)
    y = round(centre[1] - mask.height / 2)
    img.paste(IDX["outline"], (x, y), edge)
    img.paste(IDX["seed"], (x, y), mask)


def rgb(img, bg):
    out = Image.new("RGB", img.size, bg)
    pal = [c for _, rgbv in PALETTE for c in rgbv]
    p = img.copy()
    p.putpalette(pal + [0] * (768 - len(pal)))
    out.paste(p.convert("RGB"), mask=img.point(lambda v: 255 if v else 0, "L"))
    return out


def runs(img):
    w, h = img.size
    px = img.load()
    rows = []
    for y in range(h):
        row, x = [], 0
        while x < w:
            c, n = px[x, y], 0
            while x < w and px[x, y] == c and n < 255:
                x, n = x + 1, n + 1
            row.append((n, c))
        rows.append(row)
    return rows


def write_c(img, path_c):
    rows = runs(img)
    data, offs = [], []
    for row in rows:
        offs.append(len(data))
        for n, c in row:
            data += [n, c]
    offs.append(len(data))
    def rgb565(r, g, b):
        return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    with open(path_c, "w") as f:
        f.write("// Generated by tools/make_logo.py - do not edit.\n")
        f.write("// clang-format off\n")
        f.write('#include "ui_logo.h"\n\n')
        f.write(f"#if UI_LOGO_WIDTH != {img.size[0]} || UI_LOGO_HEIGHT != {img.size[1]}\n")
        f.write("#error ui_logo.h does not match the generated data\n#endif\n\n")
        f.write("const uint16_t ui_logo_palette[UI_LOGO_COLORS] = {\n")
        for name, (r, g, b) in PALETTE:
            f.write(f"    0x{rgb565(r, g, b):04X}u,  // {name}\n")
        f.write("};\n\n")
        f.write(f"const uint16_t ui_logo_row[UI_LOGO_HEIGHT + 1] = {{\n")
        for i in range(0, len(offs), 12):
            f.write("    " + ", ".join(f"{o}u" for o in offs[i:i + 12]) + ",\n")
        f.write("};\n\n")
        f.write(f"const uint8_t ui_logo_runs[{len(data)}] = {{\n")
        for i in range(0, len(data), 16):
            f.write("    " + ", ".join(str(v) for v in data[i:i + 16]) + ",\n")
        f.write("};\n// clang-format on\n")
    return sum(len(r) for r in rows), len(data)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--png", help="preview PNG")
    ap.add_argument("--scale", type=int, default=3)
    ap.add_argument("--bg", default="16,16,24", help="preview background r,g,b")
    ap.add_argument("--c", help="C file with the run data")
    ap.add_argument("--font", default=FONT, help="script font for the name on the bun")
    a = ap.parse_args()
    if not a.png and not a.c:
        a.png = str(Path(__file__).with_name("logo.png"))
    globals()["FONT"] = a.font
    img = draw_logo()
    used = sorted({img.getpixel((x, y)) for x in range(W) for y in range(H)})
    print(f"logo {W}x{H}, palette entries used {len(used)} of {len(PALETTE)}")
    if a.png:
        bg = tuple(int(v) for v in a.bg.split(","))
        rgb(img, bg).resize((W * a.scale, H * a.scale), Image.NEAREST).save(a.png)
        print(f"preview: {a.png} ({W * a.scale}x{H * a.scale})")
    if a.c:
        n, size = write_c(img, a.c)
        print(f"{a.c}: {n} runs, {size} bytes of run data")


if __name__ == "__main__":
    main()
