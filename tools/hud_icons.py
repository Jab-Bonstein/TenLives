#!/usr/bin/env python3
"""Draw TenLives' own on-screen-display and menu-bar icons (no Apple artwork) as 8-bit alpha masks and write them as a
C header for the kernel overlay (src/xnu-124.7/iokit/Families/IOGraphics/CheetahHUDIcons.h).

  HUD (white on the dark rounded square, 80x80): speaker with 0-3 sound waves, sun (display brightness),
  small sun over a key (keyboard light).
  Menu bar (black, 1x): Wi-Fi fan (wedge + 3 arcs, drawn per part so missing bars can be grey), battery outline,
  charging bolt.
Shapes are signed-distance / polygon tests sampled 4x4 per pixel. usage: tools/hud_icons.py [out.h]
"""
import math, os, sys

SS = 4


def raster(w, h, inside):
    out = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            n = 0
            for sy in range(SS):
                for sx in range(SS):
                    if inside(x + (sx + 0.5) / SS, y + (sy + 0.5) / SS):
                        n += 1
            out[y * w + x] = round(255 * n / (SS * SS))
    return out


def poly(pts):
    def f(x, y):
        c = False
        j = len(pts) - 1
        for i in range(len(pts)):
            xi, yi = pts[i]; xj, yj = pts[j]
            if (yi > y) != (yj > y) and x < (xj - xi) * (y - yi) / (yj - yi) + xi:
                c = not c
            j = i
        return c
    return f


def rrect(x0, y0, x1, y1, r):
    def f(x, y):
        if x < x0 or x > x1 or y < y0 or y > y1:
            return False
        cx = min(max(x, x0 + r), x1 - r); cy = min(max(y, y0 + r), y1 - r)
        return (x - cx) ** 2 + (y - cy) ** 2 <= r * r
    return f


def disc(cx, cy, r):
    return lambda x, y: (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def arc(cx, cy, r, half_width, a0, a1, round_ends=True):
    """ring band of radius r (thickness 2*half_width) between angles a0..a1 (degrees, 0 = right, counter-clockwise,
    y up), with round caps"""
    ends = [(cx + r * math.cos(math.radians(a)), cy - r * math.sin(math.radians(a))) for a in (a0, a1)]
    def f(x, y):
        d = math.hypot(x - cx, y - cy)
        ang = math.degrees(math.atan2(cy - y, x - cx))
        if abs(d - r) <= half_width and a0 <= ang <= a1:
            return True
        if round_ends:
            return any((x - ex) ** 2 + (y - ey) ** 2 <= half_width ** 2 for ex, ey in ends)
        return False
    return f


def union(*fs):
    return lambda x, y: any(f(x, y) for f in fs)


def minus(a, b):
    return lambda x, y: a(x, y) and not b(x, y)


def ray(cx, cy, ang, r0, r1, hw):
    """rounded bar from radius r0 to r1 at angle ang"""
    ax, ay = cx + r0 * math.cos(ang), cy + r0 * math.sin(ang)
    bx, by = cx + r1 * math.cos(ang), cy + r1 * math.sin(ang)
    def f(x, y):
        vx, vy = bx - ax, by - ay
        t = max(0, min(1, ((x - ax) * vx + (y - ay) * vy) / (vx * vx + vy * vy)))
        px, py = ax + t * vx, ay + t * vy
        return (x - px) ** 2 + (y - py) ** 2 <= hw * hw
    return f


def speaker(waves):
    body = rrect(10, 30, 24, 50, 3)
    cone = poly([(22, 31), (38, 17), (41, 17), (41, 63), (38, 63), (22, 49)])
    parts = [body, cone]
    for k in range(waves):
        parts.append(arc(43, 40, 10 + 10 * k, 2.6, -48, 48))
    return union(*parts)


def sun(cx, cy, core, r0, r1, hw, n=8):
    return union(disc(cx, cy, core), *[ray(cx, cy, 2 * math.pi * i / n + math.pi / 8, r0, r1, hw) for i in range(n)])


def kbd_light():
    s = sun(40, 30, 7, 12, 19, 2.2)
    key = minus(rrect(20, 50, 60, 70, 4), rrect(23.5, 53.5, 56.5, 66.5, 2))
    return union(s, key)


# menu-bar Wi-Fi fan: 20 x 16, apex at (10, 14.5): a small sector (bar 1) and three arcs (bars 2-4), +-45 degrees
def wifi_part(k):
    cx, cy = 10, 14.5
    if k == 0:
        def sector(x, y):
            d = math.hypot(x - cx, y - cy); ang = math.degrees(math.atan2(cy - y, x - cx))
            return d <= 3.2 and 45 <= ang <= 135
        return sector
    return arc(cx, cy, 2.0 + 3.6 * k, 1.15, 45, 135)


def battery_outline():
    return union(minus(rrect(0.5, 1.5, 22.5, 11.5, 2.4), rrect(2, 3, 21, 10, 1.2)), rrect(23, 4.5, 25, 8.5, 1))


def bolt():
    return poly([(5.5, 0.5), (1.0, 7.0), (4.3, 7.0), (3.2, 11.5), (8.0, 4.6), (4.8, 4.6), (6.2, 0.5)])


def scaled(f, k):  # the HUD shapes are drawn on an 80-unit grid; the masks are 100 px
    return lambda x, y: f(x / k, y / k)


HUD = 100
ICONS = [
    ("hud_speaker0", HUD, HUD, scaled(speaker(0), HUD / 80)), ("hud_speaker1", HUD, HUD, scaled(speaker(1), HUD / 80)),
    ("hud_speaker2", HUD, HUD, scaled(speaker(2), HUD / 80)), ("hud_speaker3", HUD, HUD, scaled(speaker(3), HUD / 80)),
    ("hud_sun", HUD, HUD, scaled(sun(40, 40, 12, 18, 30, 3.0), HUD / 80)), ("hud_kbd", HUD, HUD, scaled(kbd_light(), HUD / 80)),
    ("menu_wifi0", 20, 16, wifi_part(0)), ("menu_wifi1", 20, 16, wifi_part(1)),
    ("menu_wifi2", 20, 16, wifi_part(2)), ("menu_wifi3", 20, 16, wifi_part(3)),
    ("menu_battery", 26, 13, battery_outline()), ("menu_bolt", 9, 12, bolt()),
]


def main():
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "src/xnu-124.7/iokit/Families/IOGraphics/CheetahHUDIcons.h")
    with open(out, "w") as fh:
        fh.write("/* generated by tools/hud_icons.py -- TenLives' own icons (alpha masks), not Apple artwork */\n")
        for name, w, h, f in ICONS:
            m = raster(w, h, f)
            fh.write(f"#define {name}_w {w}\n#define {name}_h {h}\nstatic const unsigned char {name}[{w * h}] = {{\n")
            for i in range(0, len(m), 24):
                fh.write("  " + ",".join(str(v) for v in m[i:i + 24]) + ",\n")
            fh.write("};\n")
    print("wrote", out)
    if "--preview" in sys.argv:		# ASCII preview for checking shapes
        for name, w, h, f in ICONS:
            m = raster(w, h, f); step = max(1, w // 40)
            print(name)
            for y in range(0, h, step):
                print("".join(" .:-=+*#%@"[m[y * w + x] * 9 // 255] for x in range(0, w, step)))


if __name__ == "__main__":
    main()
