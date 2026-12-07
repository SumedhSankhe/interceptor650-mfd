#!/usr/bin/env python3
"""Regenerate the IMU design visuals: SVG sources, 466 x 466 PNGs and gallery.html.

Design exercise only. Nothing here is firmware, and every value drawn is ILLUSTRATIVE (see README.md).

Usage (from anywhere):
    python docs/research/imu-visuals/render.py              # SVG + PNG + gallery
    python docs/research/imu-visuals/render.py --no-png     # SVG + gallery only
    python docs/research/imu-visuals/render.py --browser PATH_TO_MSEDGE_OR_CHROME

PNGs are captured with headless Microsoft Edge (or Chrome) at device scale 1, as the gen3 renders were. Text uses
Arial and Arial Black, as the gen3 gallery does (the firmware embeds Liberation Sans Bold and Orbitron Black, which
these stand in for). The script needs Python 3 and a Chromium-based browser; no packages.
"""
import argparse
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SIZE = 466
CX = CY = 233

# Night palette, copied from docs/research/mfd-hmi-gen3/gallery.html (PAL.night).
C = dict(g='#000000', p='#EFD2AA', s='#C09C77', ac='#E49C62', ok='#9CCB7A', cold='#7FB8E6', al='#FF7A4D',
         off='#2A2520', zone='#5A2E20', dim='#5A5045')
EDGE = '#4A4A44'  # the panel-edge ring; drawn in these images only, it is not part of the face
GROUND = '#17120D'  # attitude concept: ground half, a dark warm tone derived from `off`; a design choice


def f(n):
    return f'{n:.1f}'


def pt(cx, cy, r, deg):
    t = math.radians(deg)
    return cx + r * math.cos(t), cy + r * math.sin(t)


def seg(cx, cy, r1, r2, a0, a1):
    x0, y0 = pt(cx, cy, r1, a0)
    x1, y1 = pt(cx, cy, r2, a0)
    x2, y2 = pt(cx, cy, r2, a1)
    x3, y3 = pt(cx, cy, r1, a1)
    return (f'M{f(x0)} {f(y0)}L{f(x1)} {f(y1)}A{r2} {r2} 0 0 1 {f(x2)} {f(y2)}'
            f'L{f(x3)} {f(y3)}A{r1} {r1} 0 0 0 {f(x0)} {f(y0)}Z')


def T(x, y, s, size, fill, anchor='middle', font='Arial', ls=0, op=1):
    w = 900 if font == 'Arial Black' else 700
    extra = f' letter-spacing="{ls}"' if ls else ''
    extra += f' opacity="{op}"' if op != 1 else ''
    return (f'<text x="{f(x)}" y="{f(y)}" text-anchor="{anchor}" font-family="{font}, Arial, sans-serif" '
            f'font-weight="{w}" font-size="{size}" fill="{fill}"{extra}>{s}</text>')


def clock(t='13:05', y=68, size=26):
    return T(CX, y, t, size, C['s'])


def dash(x, y, size, fill=None, anchor='middle'):
    return T(x, y, '\u2014', size, fill or C['s'], anchor)


def face(inner, bg=None):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{SIZE}" height="{SIZE}" viewBox="0 0 {SIZE} {SIZE}">'
            f'<defs><clipPath id="m"><circle cx="{CX}" cy="{CY}" r="233"/></clipPath></defs>'
            f'<rect width="{SIZE}" height="{SIZE}" fill="#000"/>'
            f'<g clip-path="url(#m)"><rect width="{SIZE}" height="{SIZE}" fill="{bg or C["g"]}"/>{inner}</g>'
            f'<circle cx="{CX}" cy="{CY}" r="232.5" fill="none" stroke="{EDGE}" stroke-width="1"/></svg>')


def deg_sign(x_center, y, digits, size, dsize, col):
    """A degree sign just right of a centred numeral of `digits` Arial Black digits."""
    half = digits * 0.37 * size
    return T(x_center + half + 6, y, '\u00b0', dsize, col, anchor='start')


def fmt_deg(v):
    return f'{abs(v):.0f}'


# ---------------------------------------------------------------------------------------------------------------
# 1. LEAN: rim scale with peak memory per side
# ---------------------------------------------------------------------------------------------------------------
LEAN_GAIN = 1.5  # degrees of rim arc per degree of lean: +-60 deg lean fills the top half circle
LEAN_ZONE = 45   # PLACEHOLDER: lean at which the lit segments change colour. Not a validated limit.


def lean_angle(th):
    return -90 + LEAN_GAIN * th


def lean(th, peak_l, peak_r, missing=False):
    out = ''
    for i in range(-12, 12):
        lo, hi = 5 * i, 5 * i + 5
        lit = (not missing) and ((th > 0 and i >= 0 and lo < th) or (th < 0 and i < 0 and hi > th))
        zone = abs(lo if i >= 0 else hi) >= LEAN_ZONE - 5 and (i >= 0 and lo >= LEAN_ZONE - 5 or i < 0 and hi <= -(LEAN_ZONE - 5))
        fill = (C['al'] if zone else C['p']) if lit else (C['zone'] if zone else C['off'])
        out += f'<path d="{seg(CX, CY, 199, 221, lean_angle(lo) + 1.2, lean_angle(hi) - 1.2)}" fill="{fill}"/>'
    # peak memory ticks (one per side), drawn inside the ring
    for pk, sgn in ((peak_l, -1), (peak_r, 1)):
        if pk:
            a = lean_angle(sgn * pk)
            x1, y1 = pt(CX, CY, 172, a)
            x2, y2 = pt(CX, CY, 196, a)
            out += f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" stroke="{C["ac"]}" stroke-width="5" stroke-linecap="round"/>'
    # live marker
    if not missing:
        a = lean_angle(th)
        x1, y1 = pt(CX, CY, 170, a - 2.6)
        x2, y2 = pt(CX, CY, 170, a + 2.6)
        x3, y3 = pt(CX, CY, 192, a)
        out += f'<path d="M{f(x1)} {f(y1)}L{f(x2)} {f(y2)}L{f(x3)} {f(y3)}Z" fill="{C["p"]}"/>'
    # centre readout
    if missing:
        out += dash(CX, 262, 110)
    else:
        out += T(CX, 262, fmt_deg(th), 130, C['p'], font='Arial Black')
        out += deg_sign(CX, 196, len(fmt_deg(th)), 130, 44, C['s'])
        side = 'L' if th < 0 else ('R' if th > 0 else '')
        if side:
            out += T(CX, 300, side, 30, C['ac'])
    # peak readouts
    out += T(150, 392, 'L PEAK', 19, C['s'], ls=1)
    out += T(316, 392, 'R PEAK', 19, C['s'], ls=1)
    out += (T(150, 352, fmt_deg(peak_l), 56, C['p']) if peak_l else dash(150, 352, 50)) if not missing else dash(150, 352, 50)
    out += (T(316, 352, fmt_deg(peak_r), 56, C['p']) if peak_r else dash(316, 352, 50)) if not missing else dash(316, 352, 50)
    return face(out)


# ---------------------------------------------------------------------------------------------------------------
# 2. G-METER: friction circle with a trail
# ---------------------------------------------------------------------------------------------------------------
G_PX = 100  # pixels per 1 g on the dial


def ease(t):
    return t * t * (3 - 2 * t)


def gtrail(ax_end, ay_end, n=18, span=0.9):
    """Synthetic trail: the last n points, 0.1 s apart (ILLUSTRATIVE shape only), easing out to the end point."""
    pts = []
    for k in range(n):
        u = 1 - k * span / (n - 1)  # newest first
        pts.append((ax_end * ease(max(u, 0)), ay_end * ease(max(u, 0))))
    return pts[::-1]  # oldest first


def gmeter(lat, lon, brake_pk, acc_pk, trail=True, missing=False):
    """lat: + right; lon: + forward acceleration (dot up), - braking (dot down), both in g."""
    cx, cy = CX, 196
    out = ''
    for g, dashed in ((0.5, True), (1.0, False)):
        r = g * G_PX
        out += (f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="none" stroke="{C["off"] if dashed else C["dim"]}" '
                f'stroke-width="{2 if dashed else 3}"' + (' stroke-dasharray="3 7"' if dashed else '') + '/>')
    out += f'<line x1="{cx - G_PX - 14}" y1="{cy}" x2="{cx + G_PX + 14}" y2="{cy}" stroke="{C["off"]}" stroke-width="2"/>'
    out += f'<line x1="{cx}" y1="{cy - G_PX - 14}" x2="{cx}" y2="{cy + G_PX + 14}" stroke="{C["off"]}" stroke-width="2"/>'
    out += T(cx, cy - G_PX - 22, 'ACC', 17, C['s'], ls=1.5)
    out += T(cx, cy + G_PX + 36, 'BRK', 17, C['s'], ls=1.5)
    out += T(cx - G_PX - 22, cy + 6, 'L', 19, C['s'])
    out += T(cx + G_PX + 22, cy + 6, 'R', 19, C['s'])
    out += T(cx + G_PX - 6, cy - 6, '1', 15, C['dim'], anchor='end')
    out += T(cx + G_PX / 2 - 6, cy - 6, '.5', 15, C['dim'], anchor='end')
    if not missing:
        pts = gtrail(lat, lon) if trail else [(lat, lon)]
        for k, (x, y) in enumerate(pts[:-1]):
            u = (k + 1) / len(pts)
            out += (f'<circle cx="{f(cx + x * G_PX)}" cy="{f(cy - y * G_PX)}" r="{f(3 + 7 * u)}" fill="{C["s"]}" '
                    f'opacity="{0.25 + 0.6 * u:.2f}"/>')
        x, y = pts[-1]
        mag = math.hypot(x, y)
        col = C['al'] if mag > 0.9 else C['ac']
        out += f'<circle cx="{f(cx + x * G_PX)}" cy="{f(cy - y * G_PX)}" r="13" fill="{col}"/>'
        # peak braking memory: a hollow tick on the BRK axis
        if brake_pk:
            out += f'<path d="M{cx - 9} {f(cy + brake_pk * G_PX)}h18" stroke="{C["ac"]}" stroke-width="4" stroke-linecap="round"/>'
        if acc_pk:
            out += f'<path d="M{cx - 9} {f(cy - acc_pk * G_PX)}h18" stroke="{C["ac"]}" stroke-width="4" stroke-linecap="round"/>'
    # peaks
    out += T(150, 402, 'BRK g', 19, C['s'], ls=1)
    out += T(316, 402, 'ACC g', 19, C['s'], ls=1)
    for xx, v in ((150, brake_pk), (316, acc_pk)):
        out += T(xx, 372, f'{v:.2f}', 46, C['p']) if (v and not missing) else dash(xx, 368, 44)
    return face(out)


# ---------------------------------------------------------------------------------------------------------------
# 3. PITCH: side view, braking dive and wheelie
# ---------------------------------------------------------------------------------------------------------------
PITCH_ZONE = 15  # PLACEHOLDER: nose-up pitch at which the glyph changes colour. Not a validated limit.


def bike_glyph(col, body_rot=0):
    """Abstract side view, front to the right; wheel contacts at y = 70. Line art, not a model of the motorcycle.
    The wheels stay put; the body (frame, tank, engine, fork) can rotate on its own, as it does on its suspension."""
    wheels = '<circle cx="-92" cy="30" r="36"/><circle cx="92" cy="30" r="36"/>'
    body = ('<path d="M-30 -12Q4 -34 46 -22L54 -2L-26 8Z"/>'  # tank
            '<path d="M-92 -2L-26 -10"/><path d="M-104 0L-76 -6"/>'  # seat and rear fender
            '<rect x="-22" y="12" width="62" height="32" rx="6"/>'  # engine
            '<path d="M-92 30L-20 34"/><path d="M-14 46L-84 42"/>'  # swingarm, exhaust
            '<path d="M52 -4L92 30"/><path d="M46 -22L58 -42L84 -42"/><circle cx="68" cy="-14" r="9"/>')  # fork, bars, lamp
    return (f'<g fill="none" stroke="{col}" stroke-width="8" stroke-linecap="round" stroke-linejoin="round">{wheels}'
            f'<g transform="rotate({body_rot:.1f} 0 10)">{body}</g></g>')


PITCH_GAIN = 2.0  # schematic exaggeration of the drawn angle up to 10 deg; the numeral is the true value


def pitch_vis(deg):
    a = abs(deg)
    v = PITCH_GAIN * a if a <= 10 else 2 * 10 + (a - 10)
    return v if deg >= 0 else -v


def pitch(deg, dive_pk, lift_pk, missing=False):
    out = ''
    gy = 222  # ground line y
    col = C['al'] if deg >= PITCH_ZONE else C['p']
    out += f'<line x1="20" y1="{gy}" x2="446" y2="{gy}" stroke="{C["dim"]}" stroke-width="3" stroke-dasharray="3 9"/>'
    if not missing:
        vis = pitch_vis(deg)
        wheelie = deg >= 8
        # nose-up beyond 8 deg: the whole bike pivots on the rear tyre; otherwise only the body moves on its suspension
        whole = f'rotate({-vis:.1f} -92 70)' if wheelie else ''
        body_rot = 0 if wheelie else -vis
        out += (f'<g transform="translate({CX} {gy}) scale(0.82) translate(0 -70)"><g transform="{whole}">'
                f'{bike_glyph(col, body_rot)}</g></g>')
        out += (f'<text x="446" y="{gy - 10}" text-anchor="end" font-family="Arial, sans-serif" font-weight="700" '
                f'font-size="14" fill="{C["dim"]}" display="none"></text>')
    if missing:
        out += dash(CX, 316, 84)
    else:
        txt = f'{deg:+.0f}' if round(deg) else '0'.replace('-', '\u2212')
        out += T(CX, 316, txt, 84, C['p'], font='Arial Black')
        out += deg_sign(CX, 270, len(txt) - 0.35, 84, 34, C['s'])
    out += T(150, 402, 'DIVE', 19, C['s'], ls=1)
    out += T(316, 402, 'LIFT', 19, C['s'], ls=1)
    for xx, v in ((150, dive_pk), (316, lift_pk)):
        out += T(xx, 370, f'{v:.0f}\u00b0' if (v and not missing) else '\u2014', 40, C['p'] if (v and not missing) else C['s'])
    return face(out)


# ---------------------------------------------------------------------------------------------------------------
# 4. RIDE SUMMARY card
# ---------------------------------------------------------------------------------------------------------------
def icon_clock(x, y, s, col):
    k = s / 100
    return (f'<g transform="translate({f(x)} {f(y)}) scale({k})" fill="none" stroke="{col}" stroke-width="7" '
            f'stroke-linecap="round"><circle cx="50" cy="54" r="36"/><path d="M50 32v22l14 10M40 8h20M50 8v10"/></g>')


def summary(l, r, brk, acc, ride='1h04', missing=False):
    out = clock('13:05', 68, 26)
    tiles = [(149, 'LEAN L \u00b0', f'{l:.0f}'), (317, 'LEAN R \u00b0', f'{r:.0f}'),
             (149, 'BRAKE g', f'{brk:.2f}'), (317, 'ACCEL g', f'{acc:.2f}')]
    for k, (x, head, val) in enumerate(tiles):
        row = 165 if k < 2 else 300
        out += T(x, row - 22, head, 23, C['s'])
        out += (dash(x, row + 38, 56) if missing else T(x, row + 38, val, 62, C['p']))
    out += f'<rect x="93" y="236" width="280" height="2" fill="{C["off"]}"/>'
    out += icon_clock(CX - 62, 372, 38, C['s']) + T(CX - 14, 400, ride if not missing else '\u2014', 30, C['s'], anchor='start')
    return face(out)


# ---------------------------------------------------------------------------------------------------------------
# 5. ATTITUDE: calm horizon
# ---------------------------------------------------------------------------------------------------------------
MINUS_ = chr(0x2212)
PITCH_PX = 4.0  # horizon shift per degree of pitch


def attitude(roll, pitch_deg, missing=False, extra=''):
    """roll: lean, negative = left. The horizon turns opposite to the lean. pitch_deg: + nose up."""
    out = ''
    if not missing:
        shift = pitch_deg * PITCH_PX
        g = (f'<g transform="rotate({f(-roll)} {CX} {CY})"><g transform="translate(0 {f(shift)})">'
             f'<rect x="-200" y="{CY}" width="900" height="900" fill="{GROUND}"/>'
             f'<line x1="-200" y1="{CY}" x2="700" y2="{CY}" stroke="{C["s"]}" stroke-width="3"/>')
        for p in (-10, -5, 5, 10):
            half = 34 if abs(p) == 10 else 20
            y = CY - p * PITCH_PX
            g += f'<line x1="{CX - half}" y1="{f(y)}" x2="{CX + half}" y2="{f(y)}" stroke="{C["dim"]}" stroke-width="3"/>'
        g += '</g>'
        # roll scale on the rim, rotating with the horizon, read against the fixed pointer at the top
        for a in (-45, -30, -15, 0, 15, 30, 45):
            if extra and abs(a - roll) > 58:
                continue
            ang = -90 + a
            x1, y1 = pt(CX, CY, 202, ang)
            x2, y2 = pt(CX, CY, 222 if a % 30 == 0 else 214, ang)
            g += (f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" '
                  f'stroke="{C["p"] if a == 0 else C["s"]}" stroke-width="{4 if a == 0 else 3}"/>')
        g += '</g>'
        out += g
    else:
        out += f'<line x1="0" y1="{CY}" x2="466" y2="{CY}" stroke="{C["off"]}" stroke-width="3" stroke-dasharray="3 9"/>'
    # fixed pointer at the top
    out += f'<path d="M{CX - 12} 30L{CX + 12} 30L{CX} 52Z" fill="{C["ac"]}"/>'
    # fixed bike reference
    out += (f'<g stroke="{C["ac"]}" stroke-width="7" stroke-linecap="round" fill="none">'
            f'<path d="M{CX - 92} {CY}H{CX - 34}M{CX + 34} {CY}H{CX + 92}"/></g><circle cx="{CX}" cy="{CY}" r="7" fill="{C["ac"]}"/>')
    # readouts, low and small: this view is meant to be calm
    if missing:
        out += dash(CX, 390, 46)
    else:
        side = 'L' if roll < -0.5 else ('R' if roll > 0.5 else '')
        out += T(CX, 392, f'{abs(roll):.0f}\u00b0', 54, C['p'])
        if side:
            out += T(CX - 62, 390, side, 30, C['ac'])
    return face(out + extra, bg=C['g'])


# ---------------------------------------------------------------------------------------------------------------
# 6. HYBRID: the gen3 Speed and RPM face with a lean needle in place of the charge meter
# ---------------------------------------------------------------------------------------------------------------
def hybrid(kmh, rpm, th, peak_l, peak_r, missing=False):
    out = clock('13:05', 68, 26)
    lit = int(rpm / 300 + 0.5)
    for i in range(30):
        a0 = 135 + i * 9 + 1.2
        a1 = 135 + (i + 1) * 9 - 1.2
        inzone = i >= round(7000 / 300)
        fill = (C['al'] if inzone else C['p']) if i < lit else (C['zone'] if inzone else C['off'])
        out += f'<path d="{seg(CX, CY, 199, 221, a0, a1)}" fill="{fill}"/>'
    mx, my, mr = 233, 525, 149
    k = 0.6  # degrees of arc per degree of lean: +-50 deg lean spans 60 degrees

    def ang(v):
        return 270 + k * v

    def arc(v0, v1, col, w=7):
        x0, y0 = pt(mx, my, mr, ang(v0))
        x1, y1 = pt(mx, my, mr, ang(v1))
        return f'<path d="M{f(x0)} {f(y0)}A{mr} {mr} 0 0 1 {f(x1)} {f(y1)}" fill="none" stroke="{col}" stroke-width="{w}"/>'

    out += arc(-50, -LEAN_ZONE, C['al']) + arc(-LEAN_ZONE + 1, 0, C['dim']) + arc(0, LEAN_ZONE - 1, C['dim']) + arc(LEAN_ZONE, 50, C['al'])
    for v in range(-50, 51, 10):
        x1, y1 = pt(mx, my, mr + 8, ang(v))
        x2, y2 = pt(mx, my, mr + (25 if v == 0 else 19), ang(v))
        out += (f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" stroke="{C["p"] if v == 0 else C["s"]}" '
                f'stroke-width="{4 if v == 0 else 2}"/>')
    x, y = pt(mx, my, mr + 16, ang(-50) - 6)
    out += T(x, y + 8, 'L', 23, C['s'], font='Arial Black')
    x, y = pt(mx, my, mr + 16, ang(50) + 6)
    out += T(x, y + 8, 'R', 23, C['s'], font='Arial Black')
    if not missing:
        for pk, s in ((peak_l, -1), (peak_r, 1)):
            if pk:
                x1, y1 = pt(mx, my, mr - 6, ang(s * pk))
                x2, y2 = pt(mx, my, mr - 22, ang(s * pk))
                out += f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" stroke="{C["ac"]}" stroke-width="5" stroke-linecap="round"/>'
        nx, ny = pt(mx, my, mr + 3, ang(th))
        bx, by = pt(mx, my, 104, ang(th))
        out += f'<line x1="{f(bx)}" y1="{f(by)}" x2="{f(nx)}" y2="{f(ny)}" stroke="{C["p"]}" stroke-width="6" stroke-linecap="round"/>'
        side = 'L' if th < -0.5 else ('R' if th > 0.5 else '')
        out += T(CX, 338, f'{side} {abs(th):.0f}\u00b0'.strip(), 26, C['p'] if side else C['s'])
    else:
        out += dash(CX, 338, 26)
    txt = f'{rpm:,}'
    w_num = sum(13 if ch == ',' else 26.7 for ch in txt)
    x0 = CX - (w_num + 8 + 52) / 2
    rpm_row = (T(x0, 288, txt, 40, C['p'], font='Arial Black', anchor='start')
               + T(x0 + w_num + 8, 288, 'RPM', 19, C['s'], anchor='start', ls=1))
    out += (f'<g>{T(CX, 214, str(kmh), 118, C["p"], font="Arial Black")}</g>'
            f'{T(CX, 238, "KM/H", 19, C["s"], ls=1)}'
            f'{rpm_row}')
    return face(out)


# ---------------------------------------------------------------------------------------------------------------
# 8a to 8f: lean and longitudinal g together, in the gen3 / instrument language (no horizon, no HUD symbology).
# Same three states each. Peaks: lean 47 L / 41 R, braking 0.86 g, acceleration 0.38 g (illustrative).
# ---------------------------------------------------------------------------------------------------------------
DEGC = chr(0xb0)
DASHC = chr(0x2014)


def gtext(g):
    return f'{g:+.2f}'.replace('-', MINUS_)


def lean_text(roll):
    side = 'L' if roll < -0.5 else ('R' if roll > 0.5 else '')
    return f'{side} {abs(roll):.0f}{DEGC}'.strip() if side else '0' + DEGC


def lean_fill(a):
    return C['al'] if a >= LEAN_ZONE else C['p']


def g_fill(g):
    a = abs(g)
    return C['al'] if a >= 0.7 else (C['ac'] if a >= 0.35 else C['p'])


def arcseg(r1, r2, a0, a1, fill, gap=0.6):
    if a1 < a0:
        a0, a1 = a1, a0
    return f'<path d="{seg(CX, CY, r1, r2, a0 + gap, a1 - gap)}" fill="{fill}"/>'


def radial(r1, r2, ang, col, w=4, cx=CX, cy=CY):
    x1, y1 = pt(cx, cy, r1, ang)
    x2, y2 = pt(cx, cy, r2, ang)
    return f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" stroke="{col}" stroke-width="{w}" stroke-linecap="round"/>'


def hbar(cx, y, half, v, lo, hi, peaks, col=None, label_ends=None):
    """A thin horizontal bar, zero at the centre of [lo, hi] mapped to +-half. Fill from zero, peak ticks above."""
    o = f'<line x1="{cx - half}" y1="{y}" x2="{cx + half}" y2="{y}" stroke="{C["off"]}" stroke-width="5"/>'
    mid = (lo + hi) / 2
    k = half / ((hi - lo) / 2)
    for t in (lo, mid, hi):
        o += f'<line x1="{f(cx + (t - mid) * k)}" y1="{y - 9}" x2="{f(cx + (t - mid) * k)}" y2="{y + 9}" stroke="{C["p"] if t == mid else C["s"]}" stroke-width="{3 if t == mid else 2}"/>'
    vc = max(lo, min(hi, v))
    if abs(vc - mid) > 1e-6:
        x = cx + (vc - mid) * k
        o += f'<rect x="{f(min(x, cx))}" y="{y - 5}" width="{f(abs(x - cx))}" height="10" fill="{col or C["ac"]}"/>'
    for pk in peaks:
        if pk is not None:
            o += f'<path d="M{f(cx + (pk - mid) * k)} {y - 12}l-5 -8h10Z" fill="{C["ac"]}"/>'
    return o


# 8a: two rim arcs for lean (left lean on the left arc, right on the right), a bottom arc for g
def c8a(roll, g, pl, pr, pb, pa):
    o = ''
    for i in range(12):  # 5 degrees of lean per segment, 1.5 degrees of arc per degree
        lo, hi = 5 * i, 5 * i + 5
        zone = lo >= LEAN_ZONE - 5
        lit_l = roll < 0 and -roll > lo
        lit_r = roll > 0 and roll > lo
        o += arcseg(199, 221, 135 + 1.5 * lo, 135 + 1.5 * hi, (C['al'] if zone else C['p']) if lit_l else (C['zone'] if zone else C['off']))
        o += arcseg(199, 221, 45 - 1.5 * hi, 45 - 1.5 * lo, (C['al'] if zone else C['p']) if lit_r else (C['zone'] if zone else C['off']))
    for i in range(-10, 10):  # g: 0.1 g per segment, 30 degrees of arc per g; acceleration to the right
        v0, v1 = i / 10, (i + 1) / 10
        lit = (g > 0 and i >= 0 and v0 < g) or (g < 0 and i < 0 and v1 > g)
        zone = (i >= 0 and v0 >= 0.7) or (i < 0 and v1 <= -0.7)
        o += arcseg(199, 221, 90 - 30 * v1, 90 - 30 * v0, (g_fill(v0 if i >= 0 else v1) if lit else (C['zone'] if zone else C['off'])), 0.5)
    for pk, a in ((pl, 135 + 1.5 * pl), (pr, 45 - 1.5 * pr)):
        o += radial(178, 196, a, C['ac'], 5)
    for v in (-pb, pa):
        o += radial(178, 196, 90 - 30 * v, C['ac'], 5)
    o += T(CX, 252, lean_text(roll) if abs(roll) > 0.5 else '0' + DEGC, 118, C['p'], font='Arial Black') if False else ''
    num = f'{abs(roll):.0f}'
    o += T(CX, 244, num, 124, C['p'], font='Arial Black')
    o += T(CX + 0.37 * 124 * len(num) + 8, 188, DEGC, 40, C['s'], anchor='start')
    if abs(roll) > 0.5:
        o += T(CX, 282, 'L' if roll < 0 else 'R', 30, C['ac'])
    o += T(CX, 352, gtext(g), 52, C['p'])
    o += T(CX, 380, 'g', 20, C['s'])
    return face(o)


# 8b: rear-view silhouette that tilts with lean, a g bar under the contact patch
def c8b(roll, g, pl, pr, pb, pa):
    px, py = CX, 316
    o = ''
    for a in (-45, -30, -15, 0, 15, 30, 45):
        o += radial(238, 246, a - 0, C['dim'], 3, px, py).replace('<line', '<line', 1) if False else ''
    for a in (-45, -30, -15, 0, 15, 30, 45):
        x1, y1 = pt(px, py, 240, a - 90)
        x2, y2 = pt(px, py, 250, a - 90)
        o += f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" stroke="{C["s"] if a == 0 else C["dim"]}" stroke-width="3"/>'
    for pk, s_ in ((pl, -1), (pr, 1)):
        x1, y1 = pt(px, py, 236, s_ * pk - 90)
        x2, y2 = pt(px, py, 258, s_ * pk - 90)
        o += f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" stroke="{C["ac"]}" stroke-width="5" stroke-linecap="round"/>'
    o += f'<ellipse cx="{px}" cy="{py + 2}" rx="26" ry="6" fill="{C["off"]}"/>'
    col = C['al'] if abs(roll) >= LEAN_ZONE else C['p']
    sil = (f'<g stroke="{col}" stroke-width="6" stroke-linejoin="round" stroke-linecap="round" fill="{C["off"]}">'
           f'<rect x="-13" y="-150" width="26" height="150" rx="13"/>'
           f'<path d="M-36 -146Q0 -170 36 -146L30 -130H-30Z"/>'
           f'<path d="M-24 -134L-38 -226Q0 -240 38 -226L24 -134Z"/>'
           f'<circle cx="0" cy="-256" r="21"/></g>'
           f'<g stroke="{C["ac"]}" stroke-width="7" stroke-linecap="round" fill="none"><path d="M-92 -186H92"/></g>'
           f'<g stroke="{col}" stroke-width="6" stroke-linecap="round" fill="none"><path d="M-36 -220L-84 -190M36 -220L84 -190"/></g>')
    o += f'<g transform="translate({px} {py}) scale(0.82) rotate({roll})">{sil}</g>'
    o += hbar(CX, 356, 100, g, -1, 1, (-pb, pa))
    o += T(150, 414, lean_text(roll), 42, C['p']) + T(316, 414, gtext(g), 42, C['p'])
    return face(o)


# 8c: a full lean ring around a friction circle with a g dot (lateral g derived from lean for a steady turn)
def c8c(roll, g, pl, pr, pb, pa):
    o = ''
    for i in range(-12, 12):
        lo, hi = 5 * i, 5 * i + 5
        lit = (roll > 0 and i >= 0 and lo < roll) or (roll < 0 and i < 0 and hi > roll)
        zone = (i >= 0 and lo >= LEAN_ZONE - 5) or (i < 0 and hi <= -(LEAN_ZONE - 5))
        o += arcseg(199, 221, -90 + 3 * lo, -90 + 3 * hi, (C['al'] if zone else C['p']) if lit else (C['zone'] if zone else C['off']), 1.2)
    for pk in (-pl, pr):
        o += radial(180, 196, -90 + 3 * pk, C['ac'], 5)
    cx, cy, r = CX, 166, 70
    o += (f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="none" stroke="{C["dim"]}" stroke-width="3"/>'
          f'<circle cx="{cx}" cy="{cy}" r="{r / 2}" fill="none" stroke="{C["off"]}" stroke-width="2" stroke-dasharray="3 6"/>'
          f'<line x1="{cx - r}" y1="{cy}" x2="{cx + r}" y2="{cy}" stroke="{C["off"]}" stroke-width="2"/>'
          f'<line x1="{cx}" y1="{cy - r}" x2="{cx}" y2="{cy + r}" stroke="{C["off"]}" stroke-width="2"/>')
    lat = math.tan(math.radians(roll))  # steady-turn estimate, not a measurement
    for k in range(1, 5):
        u = k / 5
        o += f'<circle cx="{f(cx + lat * r * u * 0.85)}" cy="{f(cy - g * r * u * 0.85)}" r="{2 + 2 * k}" fill="{C["s"]}" opacity="{0.2 + 0.15 * k:.2f}"/>'
    o += f'<circle cx="{f(cx + lat * r)}" cy="{f(cy - g * r)}" r="11" fill="{g_fill(g) if abs(g) >= 0.35 else C["ac"]}"/>'
    for v in (-pb, pa):
        o += f'<line x1="{cx - 8}" y1="{f(cy - v * r)}" x2="{cx + 8}" y2="{f(cy - v * r)}" stroke="{C["ac"]}" stroke-width="3"/>'
    o += T(180, 346, lean_text(roll), 38, C['p']) + T(288, 346, gtext(g), 38, C['p'])
    o += T(180, 375, 'LEAN', 16, C['s'], ls=1) + T(288, 375, 'G', 16, C['s'], ls=1)
    return face(o)


# 8d: typographic, two large numbers with thin bars
def c8d(roll, g, pl, pr, pb, pa):
    o = T(CX, 98, 'LEAN', 19, C['s'], ls=1.5)
    num = f'{abs(roll):.0f}'
    o += T(CX, 196, num, 104, C['p'], font='Arial Black')
    o += T(CX + 0.37 * 104 * len(num) + 8, 150, DEGC, 34, C['s'], anchor='start')
    if abs(roll) > 0.5:
        o += T(CX - 0.37 * 104 * len(num) - 22, 190, 'L' if roll < 0 else 'R', 32, C['ac'])
    o += hbar(CX, 224, 130, roll, -60, 60, (-pl, pr), col=lean_fill(abs(roll)))
    o += T(CX, 292, 'G', 19, C['s'], ls=1.5)
    o += T(CX, 372, gtext(g), 84, C['p'], font='Arial Black')
    o += hbar(CX, 402, 120, g, -1, 1, (-pb, pa), col=g_fill(g))
    return face(o)


# 8e: tacho-style sweep: lean needle over the top half, g needle over the bottom half, readouts in the hub
def c8e(roll, g, pl, pr, pb, pa):
    o = ''
    R0 = 184

    def lean_a(v):
        return -90 + 1.5 * v

    def g_a(v):
        return 90 - 60 * v

    for a0, a1, col in ((lean_a(-60), lean_a(-LEAN_ZONE), C['zone']), (lean_a(-LEAN_ZONE), lean_a(LEAN_ZONE), C['off']),
                        (lean_a(LEAN_ZONE), lean_a(60), C['zone'])):
        x0, y0 = pt(CX, CY, R0, a0)
        x1, y1 = pt(CX, CY, R0, a1)
        o += f'<path d="M{f(x0)} {f(y0)}A{R0} {R0} 0 0 1 {f(x1)} {f(y1)}" fill="none" stroke="{col}" stroke-width="10"/>'
    for v in range(-60, 61, 10):
        o += radial(R0 + 10, R0 + (24 if v % 30 == 0 else 18), lean_a(v), C['p'] if v == 0 else C['s'], 4 if v == 0 else 2)
    x0, y0 = pt(CX, CY, R0, g_a(1))
    x1, y1 = pt(CX, CY, R0, g_a(-1))
    o += f'<path d="M{f(x0)} {f(y0)}A{R0} {R0} 0 0 1 {f(x1)} {f(y1)}" fill="none" stroke="{C["off"]}" stroke-width="10"/>'
    for v in (-1, -0.5, 0, 0.5, 1):
        o += radial(R0 + 10, R0 + (24 if v in (-1, 0, 1) else 18), g_a(v), C['p'] if v == 0 else C['s'], 4 if v == 0 else 2)
    o += T(CX - 206, CY + 7, 'L', 22, C['s']) if False else ''
    for pk, a in ((-pl, lean_a(-pl)), (pr, lean_a(pr)), (-pb, g_a(-pb)), (pa, g_a(pa))):
        xk, yk = pt(CX, CY, R0 - 14, a)
        o += f'<circle cx="{f(xk)}" cy="{f(yk)}" r="5" fill="{C["ac"]}"/>'
    # needles start outside the hub
    o += radial(84, R0 - 6, lean_a(roll), C['p'], 7)
    o += radial(84, R0 - 6, g_a(max(-1, min(1, g))), C['ac'], 7)
    o += f'<circle cx="{CX}" cy="{CY}" r="76" fill="{C["g"]}" stroke="{C["dim"]}" stroke-width="2"/>'
    o += T(CX, CY - 4, lean_text(roll), 38, C['p']) + T(CX, CY + 38, gtext(g), 30, C['p'] if abs(g) < 0.7 else C['al'])
    return face(o)


# 8f: concentric segmented rings: outer for lean, inner for g, both open at the bottom, coloured by magnitude
def c8f(roll, g, pl, pr, pb, pa):
    o = ''
    G = 2.25  # outer: degrees of arc per degree of lean, so 60 degrees of lean fills 135 degrees each side
    for i in range(-12, 12):
        lo, hi = 5 * i, 5 * i + 5
        lit = (roll > 0 and i >= 0 and lo < roll) or (roll < 0 and i < 0 and hi > roll)
        zone = (i >= 0 and lo >= LEAN_ZONE - 5) or (i < 0 and hi <= -(LEAN_ZONE - 5))
        mag = max(abs(lo), abs(hi))
        col = C['al'] if mag > LEAN_ZONE else (C['ac'] if mag > 30 else C['p'])
        o += arcseg(199, 221, -90 + G * lo, -90 + G * hi, col if lit else (C['zone'] if zone else C['off']), 0.9)
    for pk in (-pl, pr):
        o += radial(166, 196, -90 + G * pk, C['ac'], 4) if False else radial(176, 196, -90 + G * pk, C['ac'], 5)
    K = 135  # inner: degrees of arc per g
    for i in range(-10, 10):
        v0, v1 = i / 10, (i + 1) / 10
        lit = (g > 0 and i >= 0 and v0 < g) or (g < 0 and i < 0 and v1 > g)
        mag = max(abs(v0), abs(v1))
        col = C['al'] if mag > 0.7 else (C['ac'] if mag > 0.35 else C['p'])
        zone = mag > 0.7
        o += (f'<path d="{seg(CX, CY, 150, 168, -90 + K * v0 + 0.8, -90 + K * v1 - 0.8)}" '
              f'fill="{col if lit else (C["zone"] if zone else C["off"])}"/>')
    for v in (-pb, pa):
        o += radial(136, 148, -90 + K * v, C['ac'], 4)
    num = f'{abs(roll):.0f}'
    o += T(CX, 242, num, 96, C['p'], font='Arial Black')
    o += T(CX + 0.37 * 96 * len(num) + 8, 190, DEGC, 32, C['s'], anchor='start')
    if abs(roll) > 0.5:
        o += T(CX, 274, 'L' if roll < 0 else 'R', 26, C['ac'])
    o += T(CX, 338, gtext(g), 44, C['p']) + T(CX, 362, 'g', 18, C['s'])
    return face(o)


STATES8 = [('cruise', 'Level cruise, about 0 g', 0, 0.0),
           ('braking', 'Hard braking, about −0.8 g, upright', 0, -0.80),
           ('exit', 'Corner exit, left 30°, about +0.3 g', -30, 0.30)]


def states8(fn):
    return [(sid, label, (lambda fn=fn, r=r, g=g: fn(r, g, 47, 41, 0.86, 0.38))) for sid, label, r, g in STATES8]


C8 = [
    ('c8a', '8a Two rim arcs', 'Lean as segmented rim arcs (left lean on the left, right on the right, filling upward), g as a bottom arc with acceleration to the right; big lean number, g below.',
     'Reads as gen3 rim language and keeps both axes visible at the rim; the arcs are short, so fine values rely on the numbers.', c8a),
    ('c8b', '8b Rear-view bike', 'A rider-and-bike silhouette from behind tilts with the lean, with peak and scale ticks around it and a g bar under the tyre.',
     'The most intuitive picture of lean; the silhouette is simplified art, it takes space, and numbers shrink to the bottom row.', c8b),
    ('c8c', '8c Lean ring and friction dot', 'A full lean ring around a small friction circle; the dot moves with g (lateral position taken as tan(lean), a steady-turn estimate, not a measurement).',
     'Joins concepts 1 and 2 in one picture; the lateral part is derived, not sensed, and the dot is small.', c8c),
    ('c8d', '8d Typographic', 'Two large numbers (lean with an L/R tag, g) with a thin bar under each and peak ticks on the bars.',
     'Calmest and largest numbers; least graphic, so rate of change is harder to see.', c8d),
    ('c8e', '8e Tacho sweep', 'A lean needle sweeps the top half and a g needle the bottom half over scales with ticks and peak dots; both numbers in the hub.',
     'Closest to a classic instrument; needles are slim, numbers smaller (hub), two needles from one pivot take a moment to separate.', c8e),
    ('c8f', '8f Concentric segments', 'An outer segmented ring for lean and an inner one for g, both open at the bottom and coloured by magnitude, numbers in the centre.',
     'Rich at a glance and pure gen3 segments; the two rings look alike, so they need the colour and labels to tell apart.', c8f),
]


# ---------------------------------------------------------------------------------------------------------------
# Concept table
# ---------------------------------------------------------------------------------------------------------------
CONCEPTS = [
    dict(id='lean', name='Lean with peak memory',
         line='Rim scale in 5\u00b0 segments over \u00b160\u00b0; large live angle; a peak tick and value per side.',
         needs='Roll angle (fusion + mounting calibration, neither exists), peak per side kept for the ride.',
         states=[('rest', 'At rest, no peaks yet', lambda: lean(0, 0, 0)),
                 ('left', 'Hard left, peaks from earlier corners', lambda: lean(-38, 47, 41)),
                 ('right', 'Right, past the placeholder zone', lambda: lean(46, 44, 46)),
                 ('missing', 'Sensor missing (explicit state)', lambda: lean(0, 0, 0, missing=True))]),
    dict(id='gmeter', name='G-meter with trail',
         line='Friction circle, 0.5 g and 1 g rings, a fading trail, peak braking and acceleration ticks.',
         needs='Longitudinal and lateral acceleration (gravity removed: fusion + calibration), peaks per ride.',
         states=[('rest', 'At rest', lambda: gmeter(0, 0, 0, 0, trail=False)),
                 ('braking', 'Hard braking', lambda: gmeter(0.05, -0.86, 0.86, 0.38)),
                 ('exit', 'Corner exit, left', lambda: gmeter(-0.52, 0.34, 0.86, 0.38))]),
    dict(id='pitch', name='Pitch: dive and wheelie',
         line='Side-view line art on a ground line; angle read out; peak dive and lift.',
         needs='Pitch angle (fusion + mounting calibration; nose-up sign depends on mounting).',
         states=[('level', 'Level', lambda: pitch(0, 0, 0)),
                 ('dive', 'Braking dive', lambda: pitch(-5, 5, 9)),
                 ('lift', 'Wheelie', lambda: pitch(21, 5, 21))]),
    dict(id='summary', name='Ride summary card',
         line='After the ride: max lean each side, max braking g, max acceleration g, ride time.',
         needs='Peaks over the whole ride (stored with the ride; needs all of the above).',
         states=[('ride', 'After a ride', lambda: summary(47, 41, 0.86, 0.38)),
                 ('missing', 'No motion data (dashes)', lambda: summary(0, 0, 0, 0, missing=True))]),
    dict(id='attitude', name='Calm attitude horizon',
         line='Dim horizon with a roll scale and a fixed bike mark; small readout. Quiet, for steady riding.',
         needs='Roll and pitch (fusion + mounting calibration).',
         states=[('level', 'Level', lambda: attitude(0, 0)),
                 ('lean', 'Left lean 24\u00b0, slight dive', lambda: attitude(-24, -2)),
                 ('missing', 'Sensor missing', lambda: attitude(0, 0, missing=True))]),
    dict(id='hybrid', name='Speed and RPM with lean',
         line='The gen3 Speed and RPM face; the charge meter is swapped for a lean needle with peak ticks.',
         needs='Roll angle as for Lean, plus the existing speed and RPM. Loses the charge meter here.',
         states=[('upright', 'Upright cruise', lambda: hybrid(62, 2900, 0, 0, 0)),
                 ('left', 'Left corner', lambda: hybrid(48, 3400, -38, 47, 41)),
                 ('missing', 'Lean missing, speed and RPM live', lambda: hybrid(62, 2900, 0, 0, 0, missing=True))]),
]


# ---------------------------------------------------------------------------------------------------------------
for _id, _name, _line, _trade, _fn in C8:
    CONCEPTS.append(dict(id=_id, name=_name, line=_line + ' Trade-off: ' + _trade,
                         needs='Roll angle and longitudinal acceleration with gravity removed, plus per-ride peaks; fusion and mounting calibration do not exist yet.',
                         states=states8(_fn)))


def find_browser(cli):
    for p in [cli, os.environ.get('MFD_BROWSER'),
              r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe',
              r'C:\Program Files\Microsoft\Edge\Application\msedge.exe',
              r'C:\Program Files\Google\Chrome\Application\chrome.exe',
              shutil.which('msedge'), shutil.which('google-chrome'), shutil.which('chromium')]:
        if p and os.path.exists(p):
            return p
    return None


def png_size(path):
    with open(path, 'rb') as fh:
        d = fh.read(24)
    return struct.unpack('>II', d[16:24])


def render_png(browser, svg_path, png_path, tmp):
    prof = tempfile.mkdtemp(dir=tmp)
    cmd = [browser, '--headless', '--disable-gpu', '--hide-scrollbars', '--force-device-scale-factor=1',
           f'--user-data-dir={prof}', f'--window-size={SIZE},{SIZE}', f'--screenshot={png_path}',
           'file:///' + os.path.abspath(svg_path).replace(os.sep, '/')]
    if os.path.exists(png_path):
        os.remove(png_path)
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    # Edge can return before the screenshot is on disk: wait for it to appear and stop growing.
    last = -1
    for _ in range(300):
        if os.path.exists(png_path):
            size = os.path.getsize(png_path)
            if size > 0 and size == last:
                break
            last = size
        time.sleep(0.1)
    if not os.path.exists(png_path):
        raise SystemExit(f'browser wrote no PNG (exit {r.returncode}): {r.stderr[-400:]}')
    if png_size(png_path) != (SIZE, SIZE):
        raise SystemExit(f'{png_path}: got {png_size(png_path)}, expected {SIZE}x{SIZE}')


GALLERY_HEAD = '''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>IMU display concepts: render gallery</title>
<!--
Generated by render.py. Design exercise only: no firmware, no sensor connected to a display. Every value drawn is
ILLUSTRATIVE. Lean and pitch need sensor fusion and a mounting calibration that do not exist yet.
-->
<style>
body { margin: 0; padding: 32px; background: #151513; color: #ECE9E1; font-family: Arial, "Liberation Sans", sans-serif; }
h1 { margin: 0 0 8px; font-size: 30px; }
h2 { margin: 0 0 6px; font-size: 24px; }
p { margin: 0 0 8px; max-width: 980px; color: #A9A59A; font-size: 15px; line-height: 21px; }
p b { color: #ECE9E1; }
section { margin: 0 0 44px; }
.note { border-left: 3px solid #E49C62; padding-left: 12px; margin-bottom: 28px; }
.row { display: flex; flex-wrap: wrap; gap: 24px; align-items: flex-start; }
figure { margin: 0; }
figcaption { font-size: 15px; line-height: 20px; margin-top: 8px; color: #A9A59A; max-width: 466px; }
figcaption b { color: #ECE9E1; display: block; font-size: 17px; }
.px img { width: 466px; height: 466px; display: block; }
/* 1.43 in across the 466 px circle, at CSS inches (96 CSS px per inch). A screen's real size varies; see README. */
.phys { display: flex; gap: 14px; align-items: flex-end; margin-top: 14px; flex-wrap: wrap; }
.phys img { width: 1.43in; height: 1.43in; display: block; }
.phys span { font-size: 12px; color: #A9A59A; display: block; text-align: center; }
.cmp { display: grid; grid-template-columns: 150px repeat(3, 308px); gap: 14px; align-items: center; }
.cmp b { color: #ECE9E1; font-size: 15px; text-align: center; }
.cmp img { width: 308px; height: 308px; display: block; }
.rl { color: #ECE9E1; font-size: 16px; font-weight: 700; }
a { color: #E49C62; }
</style>
</head>
<body>
<h1>IMU display concepts</h1>
<div class="note">
<p><b>Design only.</b> No firmware, no build option, nothing flashed or drawn by LVGL. All numbers on the faces are <b>illustrative</b>, not measurements and not from a ride log. Lean, pitch and g-force from the raw QMI8658 need sensor fusion and a mounting calibration that do not exist yet. Labels are placeholders.</p>
<p>The thin ring is the panel edge, drawn in these images only. The panel is 466 &times; 466 px; the face is clipped to its inscribed circle, as in the gen3 gallery. Night palette only; the day palette is not drawn.</p>
<p><b>Physical size:</b> the small images use CSS <code>1.43in</code>, which browsers fix at 96 CSS px per inch, so the on-screen size is approximate and depends on the display's scaling. 1.43 in is taken as the panel diameter, 466 px across (about 326 px per inch on the panel).</p>
</div>
'''


def gallery():
    h = [GALLERY_HEAD]
    h.append('<section><h2>Lean and longitudinal g together: comparison</h2><p>Rows are concepts 8a to 8f, columns the same three states: level cruise, hard braking (upright), corner exit (left 30\u00b0). Shown at about 0.66 scale; full size below. Illustrative values. Peaks drawn: lean 47 L / 41 R, braking 0.86 g, acceleration 0.38 g.</p><div class="cmp">')
    h.append('<div></div><b>Level cruise</b><b>Hard braking</b><b>Corner exit</b>')
    for c in GALLERY_ORDER:
        if c['id'].startswith('c8'):
            h.append(f'<div class="rl">{c["name"]}</div>')
            for sid in ('cruise', 'braking', 'exit'):
                h.append(f'<img src="png/{c["id"]}-{sid}.png" alt="{c["name"]}, {sid}">')
    h.append('</div></section>')
    h.append('<section><h2>All concepts at physical size</h2><div class="phys">')
    for c in GALLERY_ORDER:
        for sid, label, _ in c['states']:
            h.append(f'<div><img src="png/{c["id"]}-{sid}.png" alt="{c["name"]}, {label}"><span>{c["id"]} / {sid}</span></div>')
    h.append('</div></section>')
    for c in GALLERY_ORDER:
        n = CONCEPTS.index(c) + 1
        title = c['name'] if c['id'].startswith('c8') else f'{n}. {c["name"]}'
        h.append(f'<section><h2>{title}</h2><p>{c["line"]}</p><p><b>Needs:</b> {c["needs"]}</p><div class="row">')
        for sid, label, _ in c['states']:
            h.append(f'<figure class="px"><img src="png/{c["id"]}-{sid}.png" width="466" height="466" alt="{c["name"]}, {label}">'
                     f'<figcaption><b>{label}</b>illustrative values &middot; <a href="svg/{c["id"]}-{sid}.svg">svg</a> &middot; '
                     f'<a href="png/{c["id"]}-{sid}.png">png</a></figcaption></figure>')
        h.append('</div></section>')
    h.append('</body></html>\n')
    return '\n'.join(h)


GALLERY_ORDER = [c for c in CONCEPTS if c['id'].startswith('c8')] + [c for c in CONCEPTS if not c['id'].startswith('c8')]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--no-png', action='store_true')
    ap.add_argument('--browser')
    a = ap.parse_args()
    os.makedirs(os.path.join(HERE, 'svg'), exist_ok=True)
    os.makedirs(os.path.join(HERE, 'png'), exist_ok=True)
    jobs = []
    for c in CONCEPTS:
        for sid, _, fn in c['states']:
            p = os.path.join(HERE, 'svg', f'{c["id"]}-{sid}.svg')
            with open(p, 'w', encoding='utf-8', newline='\n') as fh:
                fh.write(fn() + '\n')
            jobs.append((p, os.path.join(HERE, 'png', f'{c["id"]}-{sid}.png')))
    with open(os.path.join(HERE, 'gallery.html'), 'w', encoding='utf-8', newline='\n') as fh:
        fh.write(gallery())
    print(f'{len(jobs)} SVGs and gallery.html written')
    if a.no_png:
        return
    browser = find_browser(a.browser)
    if not browser:
        sys.exit('No Edge/Chrome found: pass --browser PATH or use --no-png')
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        for svg, png in jobs:
            render_png(browser, svg, png, tmp)
            print('png', os.path.basename(png))


if __name__ == '__main__':
    main()
