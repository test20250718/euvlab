#!/usr/bin/env python
"""Render the EUV workbench design mockups (2D XZ front view, real NXE-style route).

Outputs (docs/design/mockups/):
  workbench-1920x1080.png   main hi-fi reference
  workbench-1366x768.png    degraded reference
  states-1920x1080.png      control states + five fault visuals

The drawing is flat (no gradients/glow/blur) on purpose: everything here is
achievable with egui Painter primitives. Coordinates are logical px; the image
is rendered at 2x and downsampled for clean edges.
"""
from __future__ import annotations

import json
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

SS = 2
ROOT = Path(__file__).resolve().parents[3]
OUT = Path(__file__).resolve().parent
TOK = json.loads((ROOT / "docs/design/design_tokens.json").read_text("utf-8"))
C = TOK["color"]

FONT_REG = r"C:\Windows\Fonts\msyh.ttc"
FONT_BOLD = r"C:\Windows\Fonts\msyhbd.ttc"
FONT_MONO = r"C:\Windows\Fonts\consola.ttf"
_FONTS: dict[tuple[int, str], ImageFont.FreeTypeFont] = {}


def hx(value: str) -> tuple[int, int, int]:
    value = value.lstrip("#")
    return tuple(int(value[i : i + 2], 16) for i in (0, 2, 4))


def mix(a, b, t: float):
    """Blend color a toward b by t (0..1). Both are hex strings or RGB tuples."""
    a = hx(a) if isinstance(a, str) else a
    b = hx(b) if isinstance(b, str) else b
    t = max(0.0, min(1.0, t))
    return tuple(round(a[i] + (b[i] - a[i]) * t) for i in range(3))


def font(size: float, kind: str = "body") -> ImageFont.FreeTypeFont:
    px = max(1, round(size * SS))
    key = (px, kind)
    if key not in _FONTS:
        path = {"body": FONT_REG, "bold": FONT_BOLD, "mono": FONT_MONO}[kind]
        _FONTS[key] = ImageFont.truetype(path, px, index=0)
    return _FONTS[key]


class S:
    def __init__(self, w: int, h: int, bg: str):
        self.w, self.h = w, h
        self.img = Image.new("RGB", (w * SS, h * SS), hx(bg))
        self.d = ImageDraw.Draw(self.img)

    # ---- primitives -----------------------------------------------------
    def rect(self, x, y, w, h, fill=None, line=None, sw=1, r=0):
        self.d.rounded_rectangle(
            [x * SS, y * SS, (x + w) * SS, (y + h) * SS],
            radius=r * SS,
            fill=fill,
            outline=line,
            width=max(1, round(sw * SS)),
        )

    def line(self, pts, color, w=1, dash=None, cap=None):
        pts = [(x * SS, y * SS) for x, y in pts]
        if dash:
            on, off = dash[0] * SS, dash[1] * SS
            for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
                length = math.hypot(x1 - x0, y1 - y0)
                if length <= 0:
                    continue
                ux, uy = (x1 - x0) / length, (y1 - y0) / length
                pos = 0.0
                while pos < length:
                    end = min(pos + on, length)
                    self.d.line(
                        [(x0 + ux * pos, y0 + uy * pos), (x0 + ux * end, y0 + uy * end)],
                        fill=color,
                        width=max(1, round(w * SS)),
                    )
                    pos = end + off
            return
        self.d.line(pts, fill=color, width=max(1, round(w * SS)), joint="curve")

    def poly(self, pts, fill):
        self.d.polygon([(x * SS, y * SS) for x, y in pts], fill=fill)

    def circle(self, cx, cy, r, fill=None, line=None, sw=1):
        self.d.ellipse(
            [(cx - r) * SS, (cy - r) * SS, (cx + r) * SS, (cy + r) * SS],
            fill=fill,
            outline=line,
            width=max(1, round(sw * SS)),
        )

    def arc(self, box, start, end, color, w=1):
        x0, y0, x1, y1 = box
        self.d.arc(
            [x0 * SS, y0 * SS, x1 * SS, y1 * SS],
            start=start,
            end=end,
            fill=color,
            width=max(1, round(w * SS)),
        )

    def text(self, x, y, value, size=12, color="#E7EEF6", kind="body", anchor="lm"):
        self.d.text(
            (x * SS, y * SS), value, font=font(size, kind), fill=color, anchor=anchor
        )

    def length(self, value, size=12, kind="body") -> float:
        return self.d.textlength(value, font=font(size, kind)) / SS

    def save(self, path: Path):
        self.img.resize((self.w, self.h), Image.LANCZOS).save(path, optimize=True)


# ---- palette helpers ----------------------------------------------------
BG = C["bg"]
SURF = C["surface"]
SURF2 = C["surface_alt"]
HOVER = C["surface_hover"]
SUNK = C["surface_sunken"]
BORDER = C["border"]
BORDER2 = C["border_strong"]
TEXT = C["text"]
TEXT2 = C["text_secondary"]
MUTED = C["text_muted"]
DISABLED = C["text_disabled"]
PRIMARY = C["primary"]
ON_PRIMARY = C["on_primary"]
SUCCESS = C["success"]
WARN = C["warn"]
DANGER = C["danger"]
INFO = C["info"]


# ---- real-route target geometry (du, XZ) --------------------------------
SRC = (-176.0, 0.0)
IF = (-70.0, 0.0)
COLL_C = (-123.0, 0.0)
COLL_A, COLL_B = 90.0, 72.7
ILL_C = (10.0, 44.0)
ILL_P0, ILL_P1 = (24.6, 50.6), (-4.6, 37.4)
MASK_Z = 74.0
MASK_P0, MASK_P1 = (45.0, MASK_Z), (145.0, MASK_Z)
RETICLE_X = 95.0
PM1_C = (128.0, 32.0)
PM1_P0, PM1_P1 = (129.6, 42.9), (126.4, 21.1)
PM2_C = (72.0, -8.0)
PM2_P0, PM2_P1 = (75.0, 2.6), (69.0, -18.6)
WAFER_P0, WAFER_P1 = (55.0, -63.0), (135.0, -63.0)
STAGE = [(45.0, -80.0), (145.0, -80.0), (145.0, -68.0), (45.0, -68.0), (45.0, -80.0)]
BBOX = (-292.0, -86.0, 212.0, 98.0)

# absorber positions on the reticle (where mask_absorbed rays stop)
ABSORB_X = [84.0, 88.0, 92.0, 96.0, 100.0, 104.0]
PASS_X = [86.0, 90.0, 94.0, 98.0, 102.0]


def collector_point(theta_deg: float):
    t = math.radians(theta_deg)
    return (
        COLL_C[0] + COLL_A * math.cos(t),
        COLL_C[1] + COLL_B * math.sin(t),
    )


def collector_arc(n: int = 15):
    return [collector_point(145.0 + (70.0 * i / (n - 1))) for i in range(n)]


class P:
    """world (du) -> screen projection inside a plot rect"""

    def __init__(self, rect, bbox=BBOX, pad=18):
        x, y, w, h = rect
        x0, z0, x1, z1 = bbox
        self.scale = min((w - 2 * pad) / (x1 - x0), (h - 2 * pad) / (z1 - z0))
        self.cx = x + w / 2
        self.cy = y + h / 2
        self.mx = (x0 + x1) / 2
        self.mz = (z0 + z1) / 2
        self.rect = rect

    def pt(self, p):
        return (
            self.cx + (p[0] - self.mx) * self.scale,
            self.cy - (p[1] - self.mz) * self.scale,
        )

    def pts(self, points):
        return [self.pt(p) for p in points]

    def du(self, value: float) -> float:
        return value * self.scale


# ---- layout -------------------------------------------------------------
def layout(w: int, h: int) -> dict:
    if w == 1920:
        m, top, bot, gap, lw, rw = 12, 56, 56, 12, 272, 288
    else:
        m, top, bot, gap, lw, rw = 10, 52, 52, 8, 208, 216
    body_y = m + top + gap
    bot_y = h - m - bot
    body_h = bot_y - gap - body_y
    left_x = m
    canvas_x = left_x + lw + gap
    right_x = w - m - rw
    canvas_w = right_x - gap - canvas_x
    return dict(
        w=w, h=h, m=m, top=top, bot=bot, gap=gap,
        lw=lw, rw=rw, body_y=body_y, body_h=body_h, bot_y=bot_y,
        left_x=left_x, canvas_x=canvas_x, canvas_w=canvas_w,
        right_x=right_x, right_w=rw,
        pad=16 if w == 1920 else 12,
        row_h=50 if w == 1920 else 42,
        group_gap=18 if w == 1920 else 12,
        head_h=44 if w == 1920 else 40,
        footer_h=64,
    )


# ---- shared chrome ------------------------------------------------------
def card(s, x, y, w, h, fill=SURF, line=BORDER, r=10):
    s.rect(x, y, w, h, fill=fill, line=line, r=r)


def chip(s, x, y, text, size=12, fg=None, bg=None, line=None, dot=None,
         kind="body", h=22, pad=8, r=None):
    fg = fg or TEXT2
    bg = bg or mix(SURF, "#000000", 0.18)
    line = line or BORDER
    w = s.length(text, size, kind) + 2 * pad + (10 if dot else 0)
    r = h / 2 if r is None else r
    s.rect(x, y - h / 2, w, h, fill=bg, line=line, r=r)
    tx = x + pad
    if dot:
        s.circle(tx + 2.5, y, 2.6, fill=dot)
        tx += 10
    s.text(tx, y, text, size, fg, kind)
    return w, h


def icon_play(s, cx, cy, color, size=9, filled=True):
    h = size
    pts = [(cx - size * 0.42, cy - h * 0.55), (cx - size * 0.42, cy + h * 0.55),
           (cx + size * 0.62, cy)]
    if filled:
        s.poly(pts, color)
    else:
        s.line(pts + [pts[0]], color, 1.3)


def icon_pause(s, cx, cy, color, h=10):
    s.rect(cx - 4, cy - h / 2, 2.6, h, fill=color, r=1)
    s.rect(cx + 1.4, cy - h / 2, 2.6, h, fill=color, r=1)


def icon_chevron(s, cx, cy, color, size=5, width=1.3):
    s.line([(cx - size, cy - size * 0.45), (cx, cy + size * 0.5),
            (cx + size, cy - size * 0.45)], color, width)


def logo(s, cx, cy):
    s.circle(cx, cy, 10, line=mix(SURF, PRIMARY, 0.75), sw=1.4)
    s.circle(cx, cy, 2.8, fill=PRIMARY)
    for dx, dy in ((0, -13), (0, 13), (-13, 0), (13, 0)):
        s.line([(cx + dx * 0.55, cy + dy * 0.55), (cx + dx * 0.8, cy + dy * 0.8)],
               mix(SURF, PRIMARY, 0.45), 1.2)


def button(s, x, y, w, h, text, primary=False, icon=None):
    if primary:
        s.rect(x, y, w, h, fill=PRIMARY, line=mix(PRIMARY, "#FFFFFF", 0.15), r=6)
        fg = ON_PRIMARY
    else:
        s.rect(x, y, w, h, fill=SURF2, line=BORDER2, r=6)
        fg = TEXT
    tx = x + w / 2
    if icon == "play":
        icon_play(s, x + 16, y + h / 2, PRIMARY if not primary else ON_PRIMARY, 7)
        tx = x + w / 2 + 8
        s.text(tx, y + h / 2, text, 12, fg, "bold" if primary else "body", "mm")
    else:
        s.text(tx, y + h / 2, text, 12, fg, "bold" if primary else "body", "mm")


# ---- top bar ------------------------------------------------------------
def draw_topbar(s, L):
    x0, y0 = L["m"], L["m"]
    w, h = L["w"] - 2 * L["m"], L["top"]
    card(s, x0, y0, w, h, r=10)
    cy = y0 + h / 2
    logo(s, x0 + 28, cy)
    tx = x0 + 48
    s.text(tx, cy - 9, "EUV 光路工作台", 16 if L["w"] == 1920 else 15, TEXT, "bold")
    s.text(tx, cy + 11, "教学级 EUV 虚拟系统", 12, MUTED)

    title_w = max(s.length("EUV 光路工作台", 16, "bold"),
                  s.length("教学级 EUV 虚拟系统", 12))
    px = tx + title_w + 20
    notice = "2D 前视图 XZ / 教学单位 du·tu / 教学级 L0 · 非工程级"
    nw = s.length(notice, 12) + 26
    s.rect(px, cy - 12, nw, 24, fill=mix(SURF, PRIMARY, 0.05), line=BORDER2, r=12)
    s.rect(px + 10, cy - 3.5, 7, 7, fill=None, line=mix(SURF, PRIMARY, 0.6), sw=1.2)
    s.text(px + 23, cy + 0.5, notice, 12, mix(TEXT2, "#FFFFFF", 0.15))

    # right cluster: kernel status, play, run, scenario
    bw, bh = (84, 30) if L["w"] == 1920 else (76, 28)
    kx = x0 + w - 16
    ks = "内核就绪"
    kw = s.length(ks, 12)
    s.text(kx - kw, cy, ks, 12, MUTED)
    s.circle(kx - kw - 9, cy - 0.5, 3.2, fill=SUCCESS)
    play_x = kx - kw - 26 - bw
    run_x = play_x - 8 - bw
    scen_w = 150 if L["w"] == 1920 else 132
    scen_x = run_x - 10 - scen_w
    s.text(scen_x - 8, cy, "场景", 12, MUTED, anchor="rm")
    s.rect(scen_x, cy - bh / 2, scen_w, bh, fill=SURF2, line=BORDER2, r=6)
    s.text(scen_x + 10, cy, "默认光路", 12, TEXT)
    icon_chevron(s, scen_x + scen_w - 12, cy, MUTED)
    button(s, run_x, cy - bh / 2, bw, bh, "运行", primary=True)
    button(s, play_x, cy - bh / 2, bw, bh, "播放", icon="play")


# ---- left panel ---------------------------------------------------------
def group_title(s, x, y, text):
    s.rect(x, y + 2, 2, 11, fill=PRIMARY, r=1)
    s.text(x + 9, y + 7, text, 12, TEXT2)


def slider_row(s, x, y, w, label, value, frac, lo, hi, disabled=False):
    s.text(x, y, label, 12, DISABLED if disabled else TEXT2)
    s.text(x + w, y, value, 12, DISABLED if disabled else TEXT, "mono", "rm")
    ty = y + 24
    s.rect(x, ty, w, 4, fill=mix(SURF2, "#000000", 0.35), r=2)
    if frac > 0:
        s.rect(x, ty, max(2, w * frac), 4, fill=mix(SURF, PRIMARY, 0.55 if disabled else 1.0), r=2)
    thumb_x = x + max(5, min(w - 5, w * frac))
    s.circle(thumb_x, ty + 2, 5.5, fill=SURF, line=DISABLED if disabled else PRIMARY, sw=1.5)
    s.circle(thumb_x, ty + 2, 2, fill=DISABLED if disabled else PRIMARY)
    if lo is not None:
        s.text(x, y + 36, str(lo), 10, C["axis"], "mono")
        s.text(x + w, y + 36, str(hi), 10, C["axis"], "mono", "rm")


def stepper(s, x, y, w, label, value, disabled=False):
    s.text(x, y, label, 12, DISABLED if disabled else TEXT2)
    h = 26
    bx = x + w - 92
    s.rect(bx, y - h / 2, 92, h, fill=SURF2, line=BORDER2, r=6)
    for i, glyph in enumerate(("-", "+")):
        cx = bx + 14 + i * 64
        s.text(cx, y, glyph, 13, MUTED if not disabled else DISABLED, "mono", "mm")
    s.text(bx + 46, y, str(value), 12, TEXT if not disabled else DISABLED, "mono", "mm")


def fault_row(s, x, y, w, label, selected):
    s.circle(x + 6, y, 5.5, fill=None, line=PRIMARY if selected else BORDER2, sw=1.4)
    if selected:
        s.circle(x + 6, y, 2.4, fill=PRIMARY)
    s.text(x + 20, y, label, 12, TEXT if selected else TEXT2)


def draw_left(s, L):
    x0, y0, w, h = L["left_x"], L["body_y"], L["lw"], L["body_h"]
    card(s, x0, y0, w, h)
    compact = L["w"] < 1600
    pad = L["pad"]
    x = x0 + pad
    iw = w - 2 * pad
    y = y0 + pad + 6
    s.text(x, y, "参数", 13, TEXT, "bold")
    s.text(x, y + 22, "改动后点『运行』提交", 12, MUTED)
    y += 40 if compact else 44

    g = L["group_gap"]
    rh = L["row_h"]
    show_range = not compact
    fault_h = 24 if compact else 26

    def group(text):
        nonlocal y
        group_title(s, x, y, text)
        y += 22 if compact else 20

    def slider(label, value, frac, lo, hi):
        nonlocal y
        if show_range:
            slider_row(s, x, y, iw, label, value, frac, lo, hi)
        else:
            slider_row(s, x, y, iw, label, value, frac, None, None)
        y += rh

    group("光源")
    slider("sigma 部分相干", "0.70", 0.70, 0, 1)
    slider("dose 剂量", "30.0", (30 - 1) / 99, 1, 100)
    y += g

    group("光学")
    slider("NA 数值孔径", "0.33", (0.33 - 0.1) / 0.5, 0.1, 0.6)
    slider("离焦 defocus", "0.0", 0.5, -200, 200)
    y += g

    group("胶")
    slider("PEB 扩散 nm", "5.0", 5 / 30, 0, 30)
    y += g

    group("采样")
    slider("光线数", "21", (21 - 5) / 196, 5, 201)
    stepper(s, x, y + 4, iw, "seed 随机种子", 1)
    y += 32 + g

    group("故障")
    for key, label, sel in (
        ("none", "无故障", True),
        ("source_power_drop", "光源功率跌落", False),
        ("stage_desync", "平台失同步", False),
        ("contamination_spike", "污染突增", False),
        ("combined", "组合故障", False),
    ):
        fault_row(s, x, y, iw, label, sel)
        y += fault_h

    if not compact:
        y += 18
        s.rect(x, y, iw, 32, fill=None, line=BORDER2, r=6)
        s.text(x + iw / 2, y + 16, "恢复场景默认", 12, TEXT2, anchor="mm")


# ---- right panel --------------------------------------------------------
def metric_card(s, x, y, w, h, label, value, suffix, sub, frac=None, color=None):
    color = color or PRIMARY
    vs = 22 if h > 100 else 20
    s.rect(x, y, w, h, fill=SURF2, line=BORDER, r=8)
    s.text(x + 12, y + 15, label, 12, TEXT2)
    vy = y + (50 if h > 100 else 44)
    s.text(x + 12, vy, value, vs, TEXT, "mono", "ls")
    vw = s.length(value, vs, "mono")
    if suffix:
        s.text(x + 12 + vw + 2, vy, suffix, 10, MUTED, "mono", "ls")
    s.text(x + 12, y + h - (25 if frac is not None else 18), sub, 12, MUTED)
    if frac is not None:
        s.rect(x + 12, y + h - 12, w - 24, 3, fill=mix(SURF2, "#000000", 0.35), r=1.5)
        s.rect(x + 12, y + h - 12, max(2, (w - 24) * frac), 3, fill=color, r=1.5)


def dot_row(s, x, y, w, color, label, value):
    s.circle(x + 3, y, 3, fill=color)
    s.text(x + 12, y, label, 12, TEXT2)
    s.text(x + w, y, value, 12, TEXT, "mono", "rm")


def draw_right(s, L, d):
    x0, y0, w, h = L["right_x"], L["body_y"], L["rw"], L["body_h"]
    card(s, x0, y0, w, h)
    compact = L["w"] < 1600
    pad = L["pad"]
    x = x0 + pad
    iw = w - 2 * pad
    y = y0 + pad

    s.text(x, y + 6, "实时指标", 13, TEXT, "bold")
    chip(s, x + iw - 52, y + 6, "seed 1", 10, fg=MUTED,
         bg=mix(SURF, "#000000", 0.15), line=BORDER, kind="mono", h=18, pad=6, r=4)
    y += 28

    cw = (iw - 8) / 2
    ch = 88 if compact else 112
    gap = 8
    metric_card(s, x, y, cw, ch, "命中率", "23.8", "%", "5 / 21 条", d["throughput"], SUCCESS)
    metric_card(s, x + cw + gap, y, cw, ch, "均匀度", "0.640", None, "0.00 – 1.00", d["uniformity"], INFO)
    metric_card(s, x, y + ch + gap, cw, ch, "强度因子", "1.00", None, "相对亮度")
    metric_card(s, x + cw + gap, y + ch + gap, cw, ch, "平台偏移", "+0.0", "du", "X 方向")
    y += 2 * ch + gap + (16 if compact else 24)

    # ray split
    s.text(x, y + 4, "光线去向", 12, TEXT2)
    s.text(x + iw, y + 4, "21 条", 12, MUTED, "mono", "rm")
    y += 18
    hit_w, abs_w, miss_w = 5 / 21, 6 / 21, 10 / 21
    usable = iw - 4
    bx = x
    for i, (key, frac) in enumerate((("ray_hit", hit_w), ("ray_absorbed", abs_w), ("ray_missed", miss_w))):
        sw = usable * frac
        s.rect(bx, y, sw - (2 if i < 2 else 0), 6, fill=C[key], r=2)
        bx += sw
    y += 6 + (12 if compact else 14)
    row_h = 18 if compact else 20
    dot_row(s, x, y, iw, C["ray_hit"], "命中晶圆", "5")
    y += row_h
    dot_row(s, x, y, iw, C["ray_absorbed"], "掩模吸收", "6")
    y += row_h
    dot_row(s, x, y, iw, C["ray_missed"], "未收集", "10")
    y += 16 if compact else 26

    # animation
    s.text(x, y + 4, "动画", 12, TEXT2)
    y += 18
    anim_h = 24 if compact else 28
    for label, value, suffix in (("锡滴 Z", "69.2", "du"), ("激光相位", "0.009", "")):
        s.text(x, y, label, 12, TEXT2)
        sw = s.length(suffix, 10, "mono") if suffix else 0
        s.text(x + iw, y, suffix, 10, MUTED, "mono", "rm")
        s.text(x + iw - (sw + 4 if suffix else 0), y, value, 12, TEXT, "mono", "rm")
        y += anim_h
    s.text(x, y, "激光脉冲", 12, TEXT2)
    chip(s, x + iw - 38, y, "开", 12, fg=SUCCESS, bg=mix(SURF, SUCCESS, 0.11),
         line=mix(SURF, SUCCESS, 0.3), dot=SUCCESS, h=20, pad=8, r=5)
    y += anim_h
    s.text(x, y, "当前故障", 12, TEXT2)
    chip(s, x + iw - 44, y, "无", 12, fg=TEXT2, bg=SURF, line=BORDER2,
         dot=MUTED, h=20, pad=8, r=5)
    y += anim_h + (4 if compact else 8)

    # selection
    s.text(x, y + 4, "选中回读", 12, TEXT2)
    s.text(x + iw, y + 4, "点击画布", 12, MUTED, anchor="rm")
    y += 20
    sh = 64 if compact else 84
    s.rect(x, y, iw, sh, fill=SUNK, line=BORDER, r=8)
    s.text(x + 12, y + 20, "点击光线顶点或命中点", 12, MUTED)
    s.text(x + 12, y + 40, "读取 ray_id / 分量 / 坐标 / 强度", 12, C["axis"])
    y += sh + (18 if compact else 24)

    if not compact:
        s.text(x, y + 4, "运行信息", 12, TEXT2)
        y += 20
        for label, value in (("内核", "已就绪"), ("队列", "空闲"), ("本次", "21 条 · 0.8 ms")):
            s.text(x, y, label, 12, MUTED)
            s.text(x + iw, y, value, 12, TEXT2, anchor="rm")
            y += 24

    if not compact:
        s.text(x, y0 + h - 12, "teaching_v0.1 · 2D XZ", 10, C["axis"], "mono")


# ---- bottom bar ---------------------------------------------------------
def draw_bottom(s, L):
    x0, y0 = L["m"], L["bot_y"]
    w, h = L["w"] - 2 * L["m"], L["bot"]
    card(s, x0, y0, w, h, r=10)
    cy = y0 + h / 2
    s.circle(x0 + 30, cy, 15, fill=SURF2, line=BORDER2, sw=1)
    icon_play(s, x0 + 30, cy, PRIMARY, 9)

    s.text(x0 + 58, cy, "时间", 12, MUTED)
    s.text(x0 + 92, cy, "0.00", 13, TEXT, "mono")
    s.text(x0 + 122, cy, "tu", 10, MUTED, "mono")

    right_pad = 16
    track_x = x0 + 152
    track_w = w - (track_x - x0) - (280 if L["w"] == 1920 else 190)
    ty = cy
    s.rect(track_x, ty - 2, track_w, 4, fill=mix(SURF2, "#000000", 0.35), r=2)
    for i in range(11):
        tx = track_x + track_w * i / 10
        s.line([(tx, ty - 5), (tx, ty + 5)], mix(SURF, BORDER2, 0.55), 1)
    s.text(track_x, ty + 16, "0", 10, C["axis"], "mono")
    s.text(track_x + track_w, ty + 16, "10 tu", 10, C["axis"], "mono", "rm")
    s.circle(track_x, ty, 6, fill=SURF, line=PRIMARY, sw=1.5)
    s.circle(track_x, ty, 2.2, fill=PRIMARY)

    fx = x0 + w - right_pad
    hint = "拖拽平移 · Ctrl+滚轮缩放" if L["w"] == 1920 else "Ctrl+滚轮缩放"
    s.text(fx, cy, hint, 12, MUTED, anchor="rm")
    fw = s.length(hint, 12)
    chip_x = fx - fw - 20 - 92
    chip(s, chip_x, cy, "故障：无", 12, fg=TEXT2, bg=SURF2, line=BORDER2,
         dot=MUTED, h=24, pad=9, r=6)


# ---- scene --------------------------------------------------------------
BEAM = "#A9CBE8"


def build_rays():
    rays = []
    # 10 uncollected rays: emitted to the open side, lost in the vessel
    for i in range(10):
        ang = math.radians(-52 + 104 * i / 9)
        length = 26 + 4 * (i % 3)
        end = (SRC[0] + length * math.cos(ang), SRC[1] + length * math.sin(ang))
        rays.append(dict(points=[SRC, end], reason="missed", intensity=1.0))
    # 11 collected rays: source -> collector -> IF -> illuminator facets -> reticle
    angles = [146, 152, 158, 164, 170, 188, 194, 200, 206, 212, 215]
    for i, ang in enumerate(angles):
        col = collector_point(ang)
        t = 0.15 + 0.7 * i / 10
        q = (ILL_P0[0] + (ILL_P1[0] - ILL_P0[0]) * t,
             ILL_P0[1] + (ILL_P1[1] - ILL_P0[1]) * t)
        absorbed = i % 2 == 0
        if absorbed:
            k = i // 2
            r = (ABSORB_X[k], MASK_Z)
            pts = [SRC, col, IF, q, r]
            rays.append(dict(points=pts, reason="mask_absorbed", intensity=0.64))
        else:
            k = i // 2
            r = (PASS_X[k], MASK_Z)
            m1 = (PM1_P0[0] + (PM1_P1[0] - PM1_P0[0]) * (0.4 + 0.12 * k),
                  PM1_P0[1] + (PM1_P1[1] - PM1_P0[1]) * (0.4 + 0.12 * k))
            m2 = (PM2_P0[0] + (PM2_P1[0] - PM2_P0[0]) * (0.4 + 0.12 * k),
                  PM2_P0[1] + (PM2_P1[1] - PM2_P0[1]) * (0.4 + 0.12 * k))
            wpt = (92 + 1.5 * k, -63.0)
            pts = [SRC, col, IF, q, r, m1, m2, wpt]
            rays.append(dict(points=pts, reason="wafer_hit", intensity=0.454))
    return rays


def draw_grid(s, pj, plot, labels=True):
    x, y, w, h = plot
    for gx in range(-250, 201, 50):
        a = pj.pt((gx, -84))
        b = pj.pt((gx, 84))
        s.line([a, b], C["grid"] if gx % 100 else C["grid_strong"], 0.6)
    for gz in range(-80, 81, 20):
        a = pj.pt((-292, gz))
        b = pj.pt((212, gz))
        s.line([a, b], C["grid"] if gz % 40 else C["grid_strong"], 0.6)
    if not labels:
        return
    # axis labels
    for gx in (-250, -150, -50, 50, 150):
        px, _ = pj.pt((gx, 0))
        s.text(px, y + h - 10, str(gx), 10, C["axis"], "mono", "mm")
    for gz in (-80, -40, 0, 40, 80):
        _, py = pj.pt((0, gz))
        s.text(x + 4, py, str(gz), 10, C["axis"], "mono", "lm")
    # scale bar
    bx, by = x + w - 96, y + h - 14
    s.line([(bx, by), (bx + 60, by)], C["axis"], 1.2)
    s.line([(bx, by - 4), (bx, by + 4)], C["axis"], 1.2)
    s.line([(bx + 60, by - 4), (bx + 60, by + 4)], C["axis"], 1.2)
    s.text(bx + 66, by, "50 du", 10, C["axis"], "mono")


def draw_component_glyphs(s, pj, wafer_dx=0.0, source_dim=1.0):
    stage = [(x + wafer_dx, z) for x, z in STAGE]
    wafer_p0 = (WAFER_P0[0] + wafer_dx, WAFER_P0[1])
    wafer_p1 = (WAFER_P1[0] + wafer_dx, WAFER_P1[1])
    # stage
    s.poly(pj.pts(stage[:-1]), mix(SUNK, C["viz_stage"], 0.06))
    s.line(pj.pts(stage), mix(SUNK, C["viz_stage"], 0.55), 1.2)
    sx0, sz = pj.pt((45 + wafer_dx, -80))
    sx1, _ = pj.pt((145 + wafer_dx, -68))
    for cx, cy, dx, dy in ((sx0, sz, 1, 1), (sx1, sz, -1, 1), (sx0, sz - pj.du(12), 1, -1),
                           (sx1, sz - pj.du(12), -1, -1)):
        s.line([(cx, cy), (cx + 8 * dx, cy), (cx, cy + 8 * dy)], C["viz_stage"], 1.6)

    # collector (ellipse arc) + aperture + back ticks
    arc = pj.pts(collector_arc())
    s.line(arc, C["viz_mirror"], 3.4)
    for i in range(1, 12):
        t = math.radians(145 + 70 * i / 12)
        px, pz = collector_point(145 + 70 * i / 12)
        nx, nz = -math.cos(t), -math.sin(t)
        a = pj.pt((px + nx * 2.4, pz + nz * 2.4))
        b = pj.pt((px + nx * 5.4, pz + nz * 5.4))
        s.line([a, b], mix(SUNK, C["viz_mirror"], 0.5), 1)
    ax, ay = pj.pt((-213.0, 0.0))
    s.circle(ax, ay, 4.5, fill=SUNK, line=mix(SUNK, C["viz_laser"], 0.55), sw=1.2)

    # laser + emitter
    lx0, lz0 = pj.pt((-280, 0))
    lx1, lz1 = pj.pt(SRC)
    s.line([(lx0, lz0), (lx1, lz1)], C["viz_laser"], 2.6)
    ex, ey = pj.pt((-288, 0))
    s.rect(ex - 5, ey - 6, 9, 12, fill=mix(SUNK, C["viz_laser"], 0.12),
           line=mix(SUNK, C["viz_laser"], 0.55), sw=1)
    s.line([(ex + 4, ey - 5), (ex + 4, ey + 5)], C["viz_laser"], 1.6)

    # droplet stream
    top, bot = pj.pt((-176, 70)), pj.pt((-176, -40))
    s.line([top, bot], mix(SUNK, C["viz_droplet"], 0.32), 1.1, dash=(3, 4))
    for dz in (42, 18, -8):
        px, py = pj.pt((-176, dz))
        s.circle(px, py, 2.2, fill=mix(SUNK, C["viz_droplet"], 0.6))
    # generator + catcher
    gx, gy = pj.pt((-176, 72))
    s.rect(gx - 5, gy - 5, 10, 6, fill=mix(SUNK, C["viz_droplet"], 0.2),
           line=mix(SUNK, C["viz_droplet"], 0.55), sw=1)
    s.poly([(gx - 3, gy + 1), (gx + 3, gy + 1), (gx, gy + 5)],
           mix(SUNK, C["viz_droplet"], 0.55))
    cx2, cy2 = pj.pt((-176, -44))
    s.line([(cx2 - 5, cy2 - 4), (cx2 + 5, cy2 - 4), (cx2 + 3, cy2 + 2),
            (cx2 - 3, cy2 + 2), (cx2 - 5, cy2 - 4)], mix(SUNK, C["viz_droplet"], 0.45), 1)
    # current droplet marker
    dx, dy = pj.pt((-176, 69.2))
    s.circle(dx, dy, 3.4, fill=C["viz_droplet"])
    s.circle(dx, dy, 6.6, line=mix(SUNK, C["viz_droplet"], 0.35), sw=1)

    # mask + pattern teeth + reticle stage bracket
    mx0, my = pj.pt(MASK_P0)
    mx1, _ = pj.pt(MASK_P1)
    s.line([(mx0, my), (mx1, my)], C["viz_mask"], 6)
    for tx in ABSORB_X:
        px, py = pj.pt((tx, MASK_Z))
        s.line([(px, py + 2), (px, py + pj.du(4))], mix(SUNK, C["viz_mask"], 0.45), 1.6)
    bx0, by = pj.pt((50, 78))
    bx1, _ = pj.pt((140, 78))
    s.line([(bx0, by), (bx1, by)], mix(SUNK, BORDER2, 0.8), 1)
    s.line([(bx0, by), (bx0, by - pj.du(5))], mix(SUNK, BORDER2, 0.8), 1)
    s.line([(bx1, by), (bx1, by - pj.du(5))], mix(SUNK, BORDER2, 0.8), 1)

    # illumination facet mirror
    ix0, iy0 = pj.pt(ILL_P0)
    ix1, iy1 = pj.pt(ILL_P1)
    s.line([(ix0, iy0), (ix1, iy1)], C["viz_mirror"], 3.4)
    nx, nz = 0.41, -0.91
    s.line([(ix0 - nx * 4, iy0 - nz * 4), (ix1 - nx * 4, iy1 - nz * 4)],
           mix(SUNK, C["viz_mirror"], 0.5), 1)
    for i in range(1, 8):
        t = i / 8
        px = ILL_P0[0] + (ILL_P1[0] - ILL_P0[0]) * t
        pz = ILL_P0[1] + (ILL_P1[1] - ILL_P0[1]) * t
        a = pj.pt((px, pz))
        b = pj.pt((px + nx * 4.5, pz + nz * 4.5))
        s.line([a, b], mix(SUNK, C["viz_mirror"], 0.55), 1.2)

    # POB mirrors
    for p0, p1, sign in ((PM1_P0, PM1_P1, 1), (PM2_P0, PM2_P1, 1)):
        a, b = pj.pt(p0), pj.pt(p1)
        s.line([a, b], C["viz_mirror"], 3.4)
        dx, dy = (b[0] - a[0]), (b[1] - a[1])
        ln = math.hypot(dx, dy) or 1
        nx2, ny2 = -dy / ln, dx / ln
        s.line([(a[0] - nx2 * 4, a[1] - ny2 * 4), (b[0] - nx2 * 4, b[1] - ny2 * 4)],
               mix(SUNK, C["viz_mirror"], 0.5), 1)
        for t in (0.25, 0.5, 0.75):
            px = a[0] + dx * t
            py = a[1] + dy * t
            s.line([(px, py), (px + nx2 * 5, py + ny2 * 5)],
                   mix(SUNK, C["viz_mirror"], 0.45), 1)

    # wafer + resist + substrate hatch
    wx0, wy = pj.pt(wafer_p0)
    wx1, _ = pj.pt(wafer_p1)
    s.line([(wx0, wy), (wx1, wy)], C["viz_wafer"], 5)
    s.line([(wx0, wy - 3), (wx1, wy - 3)], mix(SUNK, "#DDF6E6", 0.8), 2.4)
    for i in range(9):
        px = wx0 + (wx1 - wx0) * (i + 0.5) / 9
        s.line([(px, wy + 3), (px + 4, wy + 9)], mix(SUNK, C["viz_wafer"], 0.35), 1)

    # source
    sx, sy = pj.pt(SRC)
    dim = source_dim
    s.circle(sx, sy, 13, line=mix(SUNK, C["viz_source"], 0.12 * dim), sw=1)
    s.circle(sx, sy, 8.5, line=mix(SUNK, C["viz_source"], 0.35 * dim), sw=1.2)
    s.circle(sx, sy, 5, fill=mix(SUNK, C["viz_source"], dim))
    s.circle(sx, sy, 1.6, fill=mix(SUNK, "#FFF7D6", dim))


def draw_rays(s, pj, rays, alpha=1.0):
    for r in rays:
        pts = pj.pts(r["points"])
        if r["reason"] == "missed":
            s.line(pts, mix(SUNK, C["ray_missed"], 0.46 * alpha), 1.3, dash=(4, 3))
            continue
        reason_col = C["ray_hit"] if r["reason"] == "wafer_hit" else C["ray_absorbed"]
        body = 0.27 + 0.42 * r["intensity"]
        s.line(pts, mix(mix(SUNK, BEAM, body * alpha), reason_col, 0.16), 1.5)
        # terminal part coloured by reason
        a, b = pts[-2], pts[-1]
        t0 = 0.72
        start = (a[0] + (b[0] - a[0]) * t0, a[1] + (b[1] - a[1]) * t0)
        s.line([start, b], mix(SUNK, reason_col, (0.62 + 0.32 * r["intensity"]) * alpha), 1.7)


def label(s, pj, text, anchor_du, align, target_du, color, hide=False):
    if hide:
        return None
    h = 20
    w = s.length(text, 12) + 22
    ax, ay = pj.pt(anchor_du)
    if align == "lm":
        x = ax
    elif align == "rm":
        x = ax - w
    else:
        x = ax - w / 2
    y = ay - h / 2
    tx, ty = pj.pt(target_du)
    # leader from nearest point on chip box to the target
    lx = min(max(tx, x + 4), x + w - 4)
    ly = min(max(ty, y + 4), y + h - 4)
    s.line([(lx, ly), (tx, ty)], mix(SUNK, color, 0.45), 1)
    s.rect(x, y, w, h, fill="#0F151D", line=mix(SUNK, color, 0.3), r=5)
    s.circle(x + 9, y + h / 2, 2.4, fill=color)
    s.text(x + 15, y + h / 2, text, 12, TEXT2)
    return (x, y, w, h)


def draw_labels(s, pj, mode):
    items = [
        ("mask", "反射式掩模 · 6° 斜入射", (95, 90), "mm", (95, 76), C["viz_mask"]),
        ("pob", "投影光组 POB", (158, 42), "lm", (138, 36), C["viz_mirror"]),
        ("illum", "照明镜组", (-16, 66), "mm", (0, 48), C["viz_mirror"]),
        ("source", "等离子体光源", (-150, 40), "lm", (-174, 4), C["viz_source"]),
        ("droplet", "锡滴流", (-166, 62), "lm", (-174, 62), C["viz_droplet"]),
        ("collector", "收集镜（椭球）", (-258, 58), "lm", (-200, 42), C["viz_mirror"]),
        ("laser", "驱动激光 CO₂", (-268, 16), "lm", (-252, 0), C["viz_laser"]),
        ("wafer", "晶圆", (38, -51), "rm", (55, -62), C["viz_wafer"]),
        ("stage", "晶圆台", (152, -77), "lm", (144, -74), C["viz_stage"]),
    ]
    placed = []
    for key, text, a, align, t, col in items:
        rect = label(s, pj, text, a, align, t, col)
        if rect:
            placed.append((key, rect))
    # micro labels for the two POB mirrors
    for name, p in (("M1", (133, 47)), ("M2", (79, 7))):
        px, py = pj.pt(p)
        s.text(px, py, name, 10, C["axis"], "mono")


def draw_if(s, pj):
    x, y = pj.pt(IF)
    s.poly([(x, y - 5), (x + 5, y), (x, y + 5), (x - 5, y)], fill=None)
    s.poly([(x, y - 4), (x + 4, y), (x, y + 4), (x - 4, y)], fill=INFO)
    s.line([(x, y + 6), (x, y + 18)], mix(SUNK, INFO, 0.4), 1)
    chip(s, x - 56, y + 28, "IF 中间焦点", 12, fg=TEXT2,
         bg="#0F151D", line=mix(SUNK, INFO, 0.35), dot=INFO, h=20, pad=8, r=5)


def draw_hits(s, pj, fault="", wafer_dx=0.0):
    for k in range(5):
        x = 92 + 1.5 * k + wafer_dx
        px, py = pj.pt((x, -63))
        s.circle(px, py, 7, line=mix(SUNK, C["viz_hit"], 0.22), sw=1)
        s.circle(px, py, 4, fill=C["viz_hit"])
        s.circle(px, py, 1.5, fill="#3B2A08")
    for k, x in enumerate(ABSORB_X):
        px, py = pj.pt((x, 73.4))
        s.line([(px - 3, py - 3), (px + 3, py + 3)], C["ray_absorbed"], 1.4)
        s.line([(px - 3, py + 3), (px + 3, py - 3)], C["ray_absorbed"], 1.4)


def draw_scene(s, pj, fault="none", labels=True, axes=True, defect=None,
               wafer_dx=0.0, mini=False):
    plot = pj.rect
    s.rect(plot[0], plot[1], plot[2], plot[3], fill=SUNK)
    if axes:
        draw_grid(s, pj, plot, labels=not mini)
    axis_top = pj.pt((RETICLE_X, 86))
    axis_bot = pj.pt((RETICLE_X, -72))
    s.line([axis_top, axis_bot], mix(SUNK, BORDER2, 0.5), 1, dash=(2, 7))
    source_dim = 0.45 if fault in ("source_power_drop", "combined") else 1.0
    draw_component_glyphs(s, pj, wafer_dx=wafer_dx, source_dim=source_dim)
    if wafer_dx:
        ghost = [(WAFER_P0[0], WAFER_P0[1]), (WAFER_P1[0], WAFER_P1[1])]
        s.line(pj.pts(ghost), mix(SUNK, C["viz_wafer"], 0.3), 1.2, dash=(3, 3))
        s.line(pj.pts([(WAFER_P0[0], -65), (WAFER_P1[0], -65)]),
               mix(SUNK, C["viz_wafer"], 0.3), 1, dash=(2, 4))
    alpha = 1.0
    if fault in ("source_power_drop", "combined"):
        alpha = 0.42
    if fault in ("contamination_spike", "combined"):
        alpha = 0.62
    draw_rays(s, pj, build_rays(), alpha)
    if fault in ("contamination_spike", "combined"):
        for i in range(6):
            px, pz = collector_point(150 + 12 * i)
            a = pj.pt((px, pz))
            s.line([(a[0] - 2, a[1] - 2), (a[0] + 2, a[1] + 2)],
                   mix(SUNK, C["viz_mask"], 0.8), 1.2)
    draw_hits(s, pj, wafer_dx=wafer_dx)
    if labels:
        draw_labels(s, pj, fault)
        draw_if(s, pj)
        if defect:
            px, py = pj.pt(defect[0])
            chip(s, px - 44, py - 30, "平台失同步 +12.0 du", 12, fg=WARN,
                 bg=mix(SUNK, WARN, 0.1), line=mix(SUNK, WARN, 0.35), dot=WARN,
                 h=20, pad=8, r=5)


def draw_canvas(s, L):
    x0, y0, w, h = L["canvas_x"], L["body_y"], L["canvas_w"], L["body_h"]
    card(s, x0, y0, w, h)
    hh = L["head_h"]
    pad = 16
    s.text(x0 + pad, y0 + hh / 2, "XZ 前视光路", 13, TEXT, "bold")
    tw = s.length("XZ 前视光路", 13, "bold")
    s.rect(x0 + pad + tw + 10, y0 + hh / 2 - 9, 30, 18, fill=SURF2,
           line=BORDER, r=4)
    s.text(x0 + pad + tw + 17, y0 + hh / 2 + 0.5, "2D", 10, TEXT2, "mono")
    chip(s, x0 + pad + tw + 46, y0 + hh / 2, "教学示意", 12, fg=TEXT2,
         bg=mix(SURF, "#000000", 0.15), line=BORDER, h=20, pad=8, r=5)

    # right tools: legend (1920 only), toggles, zoom
    compact = L["w"] < 1600
    cy = y0 + hh / 2
    rx = x0 + w - pad
    zx = rx - 118
    s.text(zx, cy, "−", 15, TEXT2, "mono", "mm")
    s.rect(zx + 18, cy - 12, 58, 24, fill=SURF2, line=BORDER, r=5)
    s.text(zx + 47, cy, "100%", 11, TEXT2, "mono", "mm")
    s.text(zx + 82, cy, "+", 15, TEXT2, "mono", "mm")
    s.text(zx + 100, cy, "适应", 12, MUTED)

    tog = [("光线", True), ("标签", True), ("网格", True)]
    tws = [26 + s.length(t, 12) for t, _ in tog]
    tog_w = sum(tws) + 8 * (len(tog) - 1)
    tx0 = zx - 30 - tog_w
    tx = tx0
    for (t, on), tw2 in zip(tog, tws):
        s.rect(tx, cy - 6, 12, 12, fill=mix(SURF, PRIMARY, 0.75) if on else SURF2,
               line=None if on else BORDER2, r=3)
        if on:
            s.line([(tx + 3, cy), (tx + 5, cy + 2.5), (tx + 9, cy - 2.5)], ON_PRIMARY, 1.4)
        s.text(tx + 17, cy, t, 12, TEXT2)
        tx += tw2 + 8
    s.line([(tx0 - 14, cy - 8), (tx0 - 14, cy + 8)], BORDER, 1)

    if not compact:
        items = [("命中晶圆", C["ray_hit"], "solid"), ("掩模吸收", C["ray_absorbed"], "solid"),
                 ("未收集", C["ray_missed"], "dash"), ("命中点", C["viz_hit"], "dot")]
        lws = [(8 if kind == "dot" else 14) + 8 + s.length(t, 12) for t, _, kind in items]
        leg_w = sum(lws) + 14 * (len(items) - 1)
        lx = tx0 - 28 - leg_w
        for (t, col, kind), lw in zip(items, lws):
            if kind == "dot":
                s.circle(lx + 4, cy, 3.4, fill=col)
            elif kind == "dash":
                s.line([(lx, cy), (lx + 14, cy)], col, 1.6, dash=(4, 3))
            else:
                s.line([(lx, cy), (lx + 9, cy)], BEAM, 1.6)
                s.line([(lx + 9, cy), (lx + 14, cy)], col, 1.6)
            s.text(lx + (14 if kind != "dot" else 8) + 8, cy, t, 12, TEXT2)
            lx += lw + 14

    s.line([(x0 + 1, y0 + hh), (x0 + w - 1, y0 + hh)], BORDER, 1)

    footer_h = L["footer_h"]
    plot = (x0 + 1, y0 + hh + 1, w - 2, h - hh - footer_h - 2)
    pj = P(plot)
    draw_scene(s, pj, "none", labels=True, axes=True)
    s.text(plot[0] + 16, plot[1] + plot[3] - 44,
           "拖拽平移 · Ctrl+滚轮缩放 · 点击光线顶点/命中点回读", 12,
           mix(SUNK, MUTED, 0.8))

    fy = y0 + h - footer_h
    s.line([(x0 + 1, fy), (x0 + w - 1, fy)], BORDER, 1)
    lines = [
        ("真实光路：驱动激光 → 锡滴 → 收集镜 → IF → 照明（场/光瞳） → 掩模 6° → 投影 6 镜 4× → 晶圆",
         TEXT2),
        ("教学简化：照明以 1 片、投影以 2 片代表；角度与比例为可读性放大，不计算真实倍率。", MUTED),
        ("du 长度抽象单位 · tu 时间抽象单位 · intensity 教学相对值 [0,1]（非功率/反射率）；光学引导非严格物理追迹。", MUTED),
    ]
    for i, (line, col) in enumerate(lines):
        s.text(x0 + pad, fy + 14 + i * 18, line, 12, col)


def render_workbench(w, h, path):
    s = S(w, h, BG)
    L = layout(w, h)
    draw_topbar(s, L)
    draw_left(s, L)
    draw_canvas(s, L)
    draw_right(s, L, dict(throughput=0.238, uniformity=0.64))
    draw_bottom(s, L)
    s.save(path)



# ---- states board -------------------------------------------------------
BTN_STATES = ["默认", "悬停", "按下", "禁用", "焦点"]


def draw_button_state(s, x, y, w, h, kind, state, label="运行"):
    focus = state == "焦点"
    st = "默认" if focus else state
    if kind == "primary":
        fill = {"默认": PRIMARY, "悬停": C["primary_hover"], "按下": C["primary_pressed"],
                "禁用": mix(SURF, PRIMARY, 0.14)}[st]
        fg = ON_PRIMARY if st != "禁用" else DISABLED
        line = None
    elif kind == "secondary":
        fill = {"默认": SURF2, "悬停": HOVER, "按下": mix(SURF2, "#000000", 0.25),
                "禁用": SURF}[st]
        fg = TEXT if st != "禁用" else DISABLED
        line = BORDER2 if st != "禁用" else BORDER
    else:
        fill = {"默认": SURF2, "悬停": HOVER, "按下": mix(SURF2, "#000000", 0.25),
                "禁用": SURF}[st]
        fg = PRIMARY if st != "禁用" else DISABLED
        line = BORDER2
    r = 6 if kind != "icon" else 7
    s.rect(x, y, w, h, fill=fill, line=line, r=r)
    if kind == "icon":
        icon_play(s, x + w / 2, y + h / 2, fg, 8)
    else:
        s.text(x + w / 2, y + h / 2, label, 12, fg, "bold" if kind == "primary" else "body", "mm")
    if focus:
        s.rect(x - 3, y - 3, w + 6, h + 6, fill=None, line=mix(BG, C["focus"], 0.6), sw=1.4, r=9)


def draw_slider_state(s, x, y, w, state):
    frac = 0.46
    tw = 4
    track = mix(SURF2, "#000000", 0.35)
    fill_col = PRIMARY
    if state == "禁用":
        fill_col = mix(SURF, PRIMARY, 0.18)
        track = mix(SURF2, "#000000", 0.55)
    s.rect(x, y, w, tw, fill=track, r=2)
    if frac > 0:
        s.rect(x, y, max(2, w * frac), tw, fill=fill_col, r=2)
    tx = x + w * frac
    if state == "拖动":
        s.rect(tx - 20, y - 32, 40, 18, fill=SURF2, line=BORDER2, r=4)
        s.text(tx, y - 23, "0.33", 10, TEXT, "mono", "mm")
        fill_col = C["primary_hover"]
    if state == "悬停":
        s.circle(tx, y + 2, 7.5, fill=None, line=mix(BG, C["focus"], 0.55), sw=1.1)
    s.circle(tx, y + 2, 5.5, fill=SURF if state != "禁用" else SURF,
             line=DISABLED if state == "禁用" else fill_col, sw=1.5)
    s.circle(tx, y + 2, 2, fill=DISABLED if state == "禁用" else fill_col)


def draw_fault_strip(s, x, y, w, h, title, enum, caption, fault, wafer_dx=0.0):
    s.rect(x, y, w, h, fill=SURF, line=BORDER, r=10)
    dot = {"none": MUTED, "source_power_drop": WARN, "stage_desync": WARN,
           "contamination_spike": C["viz_mask"], "combined": DANGER}[fault]
    chip(s, x + 12, y + 22, title, 12, fg=TEXT2, bg=SURF2, line=BORDER, dot=dot, h=20, pad=8, r=5)
    s.text(x + w - 12, y + 22, enum, 10, C["axis"], "mono", "rm")
    pw, ph = w - 24, 190
    px, py = x + 12, y + 40
    pj = P((px, py, pw, ph), pad=6)
    draw_scene(s, pj, fault, labels=False, axes=True, wafer_dx=wafer_dx, mini=True)
    s.text(x + 12, y + h - 18, caption, 12, MUTED)


def draw_state_board(path):
    W, H = 1920, 1080
    s = S(W, H, BG)
    s.text(24, 40, "组件状态与故障视觉规格", 20, TEXT, "bold")
    s.text(24, 64, "与主稿同一套设计令牌 · 平涂实现：无渐变、无阴影、无模糊、无辉光", 12, MUTED)
    s.text(W - 24, 40, "v1.0 · 1920×1080", 10, C["axis"], "mono", "rm")
    s.line([(24, 84), (W - 24, 84)], BORDER, 1)

    # ---- controls
    s.text(24, 104, "控件状态", 13, TEXT, "bold")
    for i, st in enumerate(BTN_STATES):
        s.text(100 + i * 156 + 60, 130, st, 12, MUTED, anchor="mm")
    for row, (kind, label) in enumerate((("primary", "主按钮"), ("secondary", "次按钮"), ("icon", "图标按钮"))):
        by = 148 + row * 58
        s.text(24, by + 16, label, 12, TEXT2)
        for i, st in enumerate(BTN_STATES):
            draw_button_state(s, 100 + i * 156, by, 120, 32, kind, st,
                              "运行" if kind == "primary" else "播放")

    s.text(24, 340, "滑块状态", 13, TEXT, "bold")
    for i, st in enumerate(["默认", "悬停", "拖动", "禁用"]):
        sx = 100 + i * 200
        s.text(sx, 364, st, 12, MUTED)
        draw_slider_state(s, sx, 390, 180, st)

    s.text(24, 436, "步进 / 选择 / 开关", 13, TEXT, "bold")
    # stepper states
    for i, st in enumerate(["默认", "悬停", "禁用"]):
        bx = 100 + i * 200
        s.text(bx, 458, st, 12, MUTED)
        s.rect(bx, 474, 150, 28, fill=SURF2 if st != "禁用" else SURF,
               line=BORDER2 if st != "禁用" else BORDER, r=6)
        s.text(bx + 18, 488, "−", 13, DISABLED if st == "禁用" else MUTED, "mono", "mm")
        s.text(bx + 75, 488, "1", 12, DISABLED if st == "禁用" else TEXT, "mono", "mm")
        s.text(bx + 132, 488, "+", 13, DISABLED if st == "禁用" else MUTED, "mono", "mm")
    # radio + toggle
    for i, st in enumerate(["选中", "未选", "禁用"]):
        bx = 720 + i * 90
        sel = st == "选中"
        s.circle(bx, 488, 5.5, fill=None, line=PRIMARY if sel else (BORDER2 if st != "禁用" else BORDER), sw=1.4)
        if sel:
            s.circle(bx, 488, 2.6, fill=PRIMARY)
        s.text(bx + 12, 488, st, 12, TEXT2 if st != "禁用" else DISABLED)
    for i, st in enumerate(["开", "关", "禁用"]):
        bx = 1000 + i * 90
        on = st == "开"
        s.rect(bx, 480, 34, 18, fill=mix(SURF, PRIMARY, 0.7) if on and st != "禁用" else SURF2,
               line=BORDER if not on else None, r=9)
        s.circle(bx + (24 if on else 10), 489, 6, fill=ON_PRIMARY if on else MUTED)
        s.text(bx + 42, 488, st, 12, TEXT2 if st != "禁用" else DISABLED)
    # fault chips
    for i, (t, col) in enumerate((("无故障", MUTED), ("功率跌落", WARN), ("组合故障", DANGER))):
        bx = 1320 + i * 180
        chip(s, bx, 488, t, 12, fg=TEXT2, bg=SURF2, line=BORDER, dot=col, h=22, pad=8, r=6)

    # ---- cards
    s.text(924, 104, "指标卡与反馈状态", 13, TEXT, "bold")
    cx, cy = 924, 136
    cw, chh = 336, 106
    for i, (title, value, sub, frac, col) in enumerate((
        ("默认", "23.8", "5 / 21 条", 0.238, SUCCESS),
        ("故障态", "6.1", "1 / 21 条", 0.061, WARN),
        ("悬停态", "23.8", "5 / 21 条", 0.238, SUCCESS),
        ("空值", "--", "未运行", None, MUTED),
    )):
        bx = cx + (i % 2) * (cw + 12)
        by = cy + (i // 2) * (chh + 34)
        s.text(bx, by - 12, title, 12, MUTED)
        hover = title == "悬停态"
        s.rect(bx, by, cw, chh, fill=SURF2, line=C["border_strong"] if hover else BORDER, r=8)
        s.text(bx + 12, by + 16, "命中率", 12, TEXT2)
        s.text(bx + 12, by + 54, value, 24, TEXT if title != "空值" else DISABLED, "mono", "ls")
        if title != "空值":
            s.text(bx + 16 + s.length(value, 24, "mono"), by + 54, "%", 12, MUTED, "mono", "ls")
        s.text(bx + 12, by + chh - 24, sub, 12, MUTED)
        if frac is not None:
            s.rect(bx + 12, by + chh - 12, cw - 24, 3, fill=mix(SURF2, "#000000", 0.35), r=1.5)
            s.rect(bx + 12, by + chh - 12, (cw - 24) * frac, 3, fill=col, r=1.5)

    # pick popover
    px, py = 1632, 124
    s.text(px, py - 10, "拾取回读", 12, MUTED)
    s.rect(px, py, 264, 130, fill=SURF2, line=BORDER2, r=8)
    s.text(px + 12, py + 18, "ray #10 · 晶圆", 12, TEXT2, "bold")
    s.text(px + 252, py + 18, "×", 14, MUTED, anchor="rm")
    s.text(px + 12, py + 44, "x", 10, C["axis"], "mono")
    s.text(px + 30, py + 44, "250.0 du", 12, TEXT, "mono")
    s.text(px + 12, py + 64, "z", 10, C["axis"], "mono")
    s.text(px + 30, py + 64, "−40.0 du", 12, TEXT, "mono")
    s.text(px + 12, py + 84, "intensity", 10, C["axis"], "mono")
    s.text(px + 70, py + 84, "0.454", 12, TEXT, "mono")
    s.text(px + 12, py + 108, "命中 · 强度按相对值显示", 12, MUTED)

    # error banner
    s.text(924, 404, "错误 / 空态 / 计算中", 12, MUTED)
    ex, ey, ew, eh = 924, 418, 496, 56
    s.rect(ex, ey, ew, eh, fill=mix(SURF, DANGER, 0.10), line=mix(SURF, DANGER, 0.45), r=8)
    s.poly([(ex + 18, ey + 34), (ex + 26, ey + 18), (ex + 34, ey + 34)], DANGER)
    s.text(ex + 42, ey + 28, "device_view 失败：结果缺少 rays 字段。", 12, TEXT)
    s.text(ex + ew - 44, ey + 30, "重试", 12, C["primary_hover"])
    s.rect(ex + ew - 64, ey + 18, 52, 24, fill=None, line=mix(SURF, PRIMARY, 0.45), r=5)

    # empty state
    s.text(1440, 404, "画布空态", 12, MUTED)
    s.rect(1440, 418, 216, 100, fill=SUNK, line=BORDER, r=8)
    s.circle(1548, 454, 12, fill=None, line=BORDER2, sw=1.2)
    s.line([(1548, 448), (1548, 454), (1553, 457)], MUTED, 1.4)
    s.text(1548, 484, "尚未运行", 12, MUTED, anchor="mm")
    # loading
    s.text(1676, 404, "计算中", 12, MUTED)
    s.rect(1676, 418, 220, 100, fill=SUNK, line=BORDER, r=8)
    s.text(1786, 452, "正在重算光路…", 12, TEXT2, anchor="mm")
    s.rect(1696, 478, 180, 3, fill=mix(SURF2, "#000000", 0.3), r=1.5)
    s.rect(1696, 478, 76, 3, fill=PRIMARY, r=1.5)

    # ---- faults
    s.text(24, 596, "五种故障的视觉编码", 13, TEXT, "bold")
    s.text(24, 614, "组件数量、id、折线点数不变；只改变位置与相对亮度", 12, MUTED)
    faults = [
        ("无故障", "none", "基线：21 条光线 / 5 命中 / 6 掩模吸收 / 10 未收集", "none", 0.0),
        ("光源功率跌落", "source_power_drop", "光线亮度 ×0.42；源点与外圈同步变暗", "source_power_drop", 0.0),
        ("平台失同步", "stage_desync", "晶圆/平台 X +12.0 du；虚线为标称位置", "stage_desync", 12.0),
        ("污染突增", "contamination_spike", "光线亮度 ×0.62；收集镜面出现污染点", "contamination_spike", 0.0),
        ("组合故障", "combined", "三者叠加：变暗 + 位移 + 污染点", "combined", 12.0),
    ]
    for i, (title, enum, caption, fault, dx) in enumerate(faults):
        draw_fault_strip(s, 24 + i * 372, 632, 360, 264, title, enum, caption, fault, dx)

    s.text(24, 928, "叠加规则：故障只改变位置与相对亮度；组件 id、数量、折线点数不变；combined = 三项同时生效。",
           12, MUTED)
    s.text(24, 950, "故障是教学联动，不替代统计模型；不表示真实机台行为、功率或反射率。",
           12, C["axis"])
    s.text(24, 1046, "图例：命中晶圆 = 末端绿；掩模吸收 = 末端红；未收集 = 灰色虚线；命中点 = 琥珀色圆点。",
           12, MUTED)
    s.save(path)

if __name__ == "__main__":
    render_workbench(1920, 1080, OUT / "workbench-1920x1080.png")
    render_workbench(1366, 768, OUT / "workbench-1366x768.png")
    draw_state_board(OUT / "states-1920x1080.png")
    print("rendered workbench mockups")

