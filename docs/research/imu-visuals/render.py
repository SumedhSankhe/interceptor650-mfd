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
# 7. HUD: the attitude horizon with a vertical g tape on the right
# ---------------------------------------------------------------------------------------------------------------
BAR_X = 396
BAR_HALF = 84  # px each side of centre; kept short so the bar sits inside the round mask


def hud(roll, pitch_deg, g=None, peak=None, mode='lon', missing=False):
    """mode 'lon': longitudinal g, zero-centred, acceleration up, braking down, scale +-1 g.
    mode 'load': load factor, centred on 1.0, scale 0.5 to 1.5 (steady-turn value is 1/cos(lean))."""
    if mode == 'lon':
        lo, mid, hi, ticks, label = -1.0, 0.0, 1.0, [(-1, '%s1'), (-0.5, '.5'), (0, '0'), (0.5, '.5'), (1, '+1')], 'LON'
        ticks = [(-1, '%s1' % MINUS_), (-0.5, ''), (0, '0'), (0.5, ''), (1, '+1')]
    else:
        lo, mid, hi, label = 0.5, 1.0, 1.5, 'LOAD'
        ticks = [(0.5, '.5'), (0.75, ''), (1.0, '1'), (1.25, ''), (1.5, '1.5')]
    k = BAR_HALF / (hi - mid)

    def yy(v):
        return CY - (v - mid) * k

    o = ''
    o += f'<line x1="{BAR_X}" y1="{yy(lo)}" x2="{BAR_X}" y2="{yy(hi)}" stroke="{C["s"]}" stroke-width="2"/>'
    for v, lab in ticks:
        major = abs(v - mid) < 1e-9 or abs(abs(v - mid) - (hi - mid)) < 1e-9
        w = 16 if major else 9
        o += (f'<line x1="{BAR_X - w}" y1="{f(yy(v))}" x2="{BAR_X}" y2="{f(yy(v))}" '
              f'stroke="{C["p"] if abs(v - mid) < 1e-9 else C["s"]}" stroke-width="{3 if abs(v - mid) < 1e-9 else 2}"/>')
        if lab:
            o += T(BAR_X - 22, yy(v) + 6, lab, 16, C['s'], anchor='end')
    o += T(BAR_X, yy(hi) - 18, label, 15, C['s'], ls=1.5)
    if missing or g is None:
        o += T(BAR_X, yy(lo) + 34, chr(0x2014), 24, C['s'])
        return attitude(roll, pitch_deg, missing=True, extra=o) if missing else attitude(roll, pitch_deg, extra=o)
    gc = max(lo, min(hi, g))
    o += (f'<rect x="{BAR_X + 4}" y="{f(min(yy(mid), yy(gc)))}" width="8" height="{f(abs(yy(gc) - yy(mid)))}" '
          f'fill="{C["ac"]}" opacity="0.9"/>')
    o += f'<path d="M{BAR_X - 4} {f(yy(gc))}L{BAR_X - 24} {f(yy(gc) - 9)}L{BAR_X - 24} {f(yy(gc) + 9)}Z" fill="{C["p"]}"/>'
    if peak is not None:
        o += f'<path d="M{BAR_X + 18} {f(yy(peak))}l12 -7v14Z" fill="{C["ac"]}"/>'
    txt = f'{g:+.2f}'.replace('-', MINUS_) if mode == 'lon' else f'{g:.2f}'
    o += T(BAR_X, yy(lo) + 34, txt, 26, C['p'])
    return attitude(roll, pitch_deg, extra=o)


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
# 7a to 7f: HUD variants. Same three states each; longitudinal g, acceleration up/right, braking down/left.
# Rule for all of them: the horizon never crosses a g scale or a number (clip, backing plate or placement).
# ---------------------------------------------------------------------------------------------------------------
DEGC = chr(0xb0)
DASHC = chr(0x2014)


def gtext(g):
    return f'{g:+.2f}'.replace('-', MINUS_)


def lean_text(roll):
    side = 'L' if roll < -0.5 else ('R' if roll > 0.5 else '')
    return f'{side} {abs(roll):.0f}{DEGC}'.strip()


def hz(roll, pitch_deg, scale=False, op=1.0):
    """The horizon only: ground, line and pitch ladder, turned opposite to the lean. Optional rotating roll scale."""
    g = (f'<g transform="rotate({f(-roll)} {CX} {CY})"><g transform="translate(0 {f(pitch_deg * PITCH_PX)})" opacity="{op}">'
         f'<rect x="-200" y="{CY}" width="900" height="900" fill="{GROUND}"/>'
         f'<line x1="-200" y1="{CY}" x2="700" y2="{CY}" stroke="{C["s"]}" stroke-width="3"/>')
    for p in (-10, -5, 5, 10):
        half = 34 if abs(p) == 10 else 20
        y = CY - p * PITCH_PX
        g += f'<line x1="{CX - half}" y1="{f(y)}" x2="{CX + half}" y2="{f(y)}" stroke="{C["dim"]}" stroke-width="3"/>'
    g += '</g>'
    if scale:
        for a in (-45, -30, -15, 0, 15, 30, 45):
            if abs(a - roll) > 58:
                continue
            x1, y1 = pt(CX, CY, 202, -90 + a)
            x2, y2 = pt(CX, CY, 222 if a % 30 == 0 else 214, -90 + a)
            g += (f'<line x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}" '
                  f'stroke="{C["p"] if a == 0 else C["s"]}" stroke-width="{4 if a == 0 else 3}"/>')
    return g + '</g>'


def mark(cy=CY, inner=34, outer=92, col=None, wing_dy=0):
    col = col or C['ac']
    return (f'<g stroke="{col}" stroke-width="7" stroke-linecap="round" fill="none">'
            f'<path d="M{CX - outer} {cy}H{CX - inner}M{CX + inner} {cy}H{CX + outer}"/></g>'
            f'<circle cx="{CX}" cy="{cy}" r="7" fill="{col}"/>')


def plate(cx, cy, w, h, op=0.94):
    return f'<rect x="{f(cx - w / 2)}" y="{f(cy - h / 2)}" width="{w}" height="{h}" rx="9" fill="{C["g"]}" opacity="{op}"/>'


def pointer_top():
    return f'<path d="M{CX - 12} 30L{CX + 12} 30L{CX} 52Z" fill="{C["ac"]}"/>'


def v7a(roll, pitch, g, peak):
    """Curved rim tape: the horizon lives in an inner disc; the g scale is an arc on the right of the rim."""
    R = 172
    o = f'<defs><clipPath id="d"><circle cx="{CX}" cy="{CY}" r="{R}"/></clipPath></defs>'
    o += f'<g clip-path="url(#d)">{hz(roll, pitch)}</g>' + mark(CY, 30, 80)
    o += f'<circle cx="{CX}" cy="{CY}" r="{R + 2}" fill="none" stroke="{C["dim"]}" stroke-width="2"/>'
    K = 40  # degrees of arc per g

    def A(v):
        return -K * v
    r0 = 204
    x1, y1 = pt(CX, CY, r0, A(1))
    x2, y2 = pt(CX, CY, r0, A(-1))
    o += f'<path d="M{f(x1)} {f(y1)}A{r0} {r0} 0 0 1 {f(x2)} {f(y2)}" fill="none" stroke="{C["off"]}" stroke-width="4"/>'
    for v in (-1, -0.5, 0, 0.5, 1):
        xa, ya = pt(CX, CY, r0 - (14 if v in (-1, 0, 1) else 8), A(v))
        xb, yb = pt(CX, CY, r0 + (14 if v in (-1, 0, 1) else 8), A(v))
        o += f'<line x1="{f(xa)}" y1="{f(ya)}" x2="{f(xb)}" y2="{f(yb)}" stroke="{C["p"] if v == 0 else C["s"]}" stroke-width="{3 if v == 0 else 2}"/>'
    xp, yp = pt(CX, CY, r0, A(1) - 9)
    xm, ym = pt(CX, CY, r0, A(-1) + 9)
    o += T(xp, yp + 6, '+', 20, C['s']) + T(xm, ym + 6, MINUS_, 20, C['s'])
    gc = max(-1, min(1, g))
    if abs(gc) > 0.005:
        xa, ya = pt(CX, CY, r0, 0)
        xb, yb = pt(CX, CY, r0, A(gc))
        o += (f'<path d="M{f(xa)} {f(ya)}A{r0} {r0} 0 0 {1 if gc < 0 else 0} {f(xb)} {f(yb)}" fill="none" '
              f'stroke="{C["ac"]}" stroke-width="10"/>')
    xt, yt = pt(CX, CY, r0 - 20, A(gc))
    xu, yu = pt(CX, CY, r0 - 4, A(gc) - 4)
    xv, yv = pt(CX, CY, r0 - 4, A(gc) + 4)
    o += f'<path d="M{f(xt)} {f(yt)}L{f(xu)} {f(yu)}L{f(xv)} {f(yv)}Z" fill="{C["p"]}"/>'
    if peak is not None:
        xk, yk = pt(CX, CY, r0 + 18, A(peak))
        o += f'<circle cx="{f(xk)}" cy="{f(yk)}" r="4.5" fill="{C["ac"]}"/>'
    # roll: fixed scale at the top of the rim with a moving pointer
    for a in (-30, -15, 0, 15, 30):
        xa, ya = pt(CX, CY, 190, -90 + a)
        xb, yb = pt(CX, CY, 212 if a % 30 == 0 else 204, -90 + a)
        o += f'<line x1="{f(xa)}" y1="{f(ya)}" x2="{f(xb)}" y2="{f(yb)}" stroke="{C["s"]}" stroke-width="3"/>'
    xa, ya = pt(CX, CY, 178, -90 + max(-45, min(45, roll)))
    xb, yb = pt(CX, CY, 198, -90 + max(-45, min(45, roll)) - 3)
    xc, yc = pt(CX, CY, 198, -90 + max(-45, min(45, roll)) + 3)
    o += f'<path d="M{f(xa)} {f(ya)}L{f(xb)} {f(yb)}L{f(xc)} {f(yc)}Z" fill="{C["ac"]}"/>'
    o += T(138, 396, lean_text(roll) if abs(roll) > 0.5 else '0' + DEGC, 38, C['p'])
    o += T(290, 396, gtext(g), 38, C['p'])
    return face(o)


def v7b(roll, pitch, g, peak):
    """Centre ladder: a black capsule over the horizon's centre holds the bike mark and a short vertical g ladder."""
    o = hz(roll, pitch, scale=True)
    o += pointer_top()
    X0, X1, Y0, Y1 = 163, 303, 160, 306
    o += f'<rect x="{X0}" y="{Y0}" width="{X1 - X0}" height="{Y1 - Y0}" rx="16" fill="{C["g"]}" stroke="{C["dim"]}" stroke-width="2"/>'
    cy = (Y0 + Y1) // 2
    o += (f'<g stroke="{C["ac"]}" stroke-width="6" stroke-linecap="round" fill="none"><path d="M{X0 + 10} {cy}h30M{X0 + 70} {cy}h14"/></g>'
          f'<circle cx="{X0 + 55}" cy="{cy}" r="6" fill="{C["ac"]}"/>')
    tx, half = 276, 52
    o += f'<line x1="{tx}" y1="{cy - half}" x2="{tx}" y2="{cy + half}" stroke="{C["s"]}" stroke-width="2"/>'
    for v in (-1, -0.5, 0, 0.5, 1):
        w = 14 if v in (-1, 0, 1) else 8
        o += f'<line x1="{tx - w}" y1="{f(cy - v * half)}" x2="{tx}" y2="{f(cy - v * half)}" stroke="{C["p"] if v == 0 else C["s"]}" stroke-width="{3 if v == 0 else 2}"/>'
    gc = max(-1, min(1, g))
    yy = cy - gc * half
    o += f'<path d="M{tx - 16} {f(yy)}L{tx - 34} {f(yy - 8)}L{tx - 34} {f(yy + 8)}Z" fill="{C["p"]}"/>'
    if abs(gc) > 0.005:
        o += f'<rect x="{tx + 4}" y="{f(min(yy, cy))}" width="7" height="{f(abs(yy - cy))}" fill="{C["ac"]}"/>'
    if peak is not None:
        o += f'<path d="M{tx + 14} {f(cy - peak * half)}l-9 -6v12Z" fill="{C["ac"]}"/>'
    o += plate(CX, 338, 150, 40) + T(CX, 350, gtext(g), 34, C['p'])
    o += plate(CX, 392, 190, 46) + T(CX, 404, lean_text(roll) if abs(roll) > 0.5 else '0' + DEGC, 40, C['p'])
    return face(o)


def v7c(roll, pitch, g, peak):
    """Split frame: the horizon in a rounded window above, a horizontal g bar below, readouts in the lower band."""
    X0, X1, Y0, Y1 = 66, 400, 62, 270
    o = (f'<defs><clipPath id="w"><rect x="{X0}" y="{Y0}" width="{X1 - X0}" height="{Y1 - Y0}" rx="26"/></clipPath></defs>'
         f'<g clip-path="url(#w)"><g transform="translate(0 {Y0 + (Y1 - Y0) // 2 - CY})">{hz(roll, pitch)}</g></g>')
    cy = (Y0 + Y1) // 2
    o += mark(cy, 30, 80)
    o += f'<rect x="{X0}" y="{Y0}" width="{X1 - X0}" height="{Y1 - Y0}" rx="26" fill="none" stroke="{C["dim"]}" stroke-width="2"/>'
    o += f'<path d="M{CX - 11} {Y0 + 2}h22l-11 16Z" fill="{C["ac"]}"/>'
    by, half = 310, 112  # horizontal bar: braking left, accelerating right
    o += f'<line x1="{CX - half}" y1="{by}" x2="{CX + half}" y2="{by}" stroke="{C["s"]}" stroke-width="2"/>'
    for v in (-1, -0.5, 0, 0.5, 1):
        h = 16 if v in (-1, 0, 1) else 9
        o += f'<line x1="{f(CX + v * half)}" y1="{by - h}" x2="{f(CX + v * half)}" y2="{by}" stroke="{C["p"] if v == 0 else C["s"]}" stroke-width="{3 if v == 0 else 2}"/>'
    o += T(CX - half, by + 22, MINUS_ + '1', 15, C['s']) + T(CX + half, by + 22, '+1', 15, C['s'])
    gc = max(-1, min(1, g))
    xx = CX + gc * half
    if abs(gc) > 0.005:
        o += f'<rect x="{f(min(xx, CX))}" y="{by - 12}" width="{f(abs(xx - CX))}" height="8" fill="{C["ac"]}"/>'
    o += f'<path d="M{f(xx)} {by + 1}l-8 14h16Z" fill="{C["p"]}"/>'
    if peak is not None:
        o += f'<path d="M{f(CX + peak * half)} {by - 22}l-6 -9h12Z" fill="{C["ac"]}"/>'
    o += T(150, 402, lean_text(roll) if abs(roll) > 0.5 else '0' + DEGC, 40, C['p'])
    o += T(316, 402, gtext(g), 40, C['p'])
    return face(o)


def v7d(roll, pitch, g, peak):
    """Minimal HUD: horizon and roll scale only; stems on the bike-mark wings show g; one small number."""
    o = hz(roll, pitch, scale=True) + pointer_top()
    inner, outer, cy = 34, 92, CY
    o += mark(cy, inner, outer)
    # stems hang down from the wing ends for braking, rise for acceleration: 56 px per g
    L = max(-1, min(1, g)) * 56
    if abs(L) > 2:
        for x in (CX - outer, CX + outer):
            o += f'<line x1="{x}" y1="{cy}" x2="{x}" y2="{f(cy - L)}" stroke="{C["ac"]}" stroke-width="7" stroke-linecap="round"/>'
    if peak is not None:
        for x in (CX - outer, CX + outer):
            o += f'<line x1="{x - 9}" y1="{f(cy - peak * 56)}" x2="{x + 9}" y2="{f(cy - peak * 56)}" stroke="{C["p"]}" stroke-width="3"/>'
    o += plate(CX, 330, 120, 36) + T(CX, 342, gtext(g), 30, C['p'])
    o += plate(CX, 392, 190, 46) + T(CX, 404, lean_text(roll) if abs(roll) > 0.5 else '0' + DEGC, 40, C['p'])
    return face(o)


def v7e(roll, pitch, g, peak):
    """Bold single readout: big g number and a thin bar on top; a dimmed horizon in a lower band."""
    o = T(CX, 172, gtext(g), 104, C['p'], font='Arial Black') + T(CX, 214, 'g', 24, C['s'])
    by, half = 244, 110
    o += f'<line x1="{CX - half}" y1="{by}" x2="{CX + half}" y2="{by}" stroke="{C["off"]}" stroke-width="4"/>'
    for v in (-1, 0, 1):
        o += f'<line x1="{CX + v * half}" y1="{by - 8}" x2="{CX + v * half}" y2="{by + 8}" stroke="{C["p"] if v == 0 else C["s"]}" stroke-width="{3 if v == 0 else 2}"/>'
    gc = max(-1, min(1, g))
    if abs(gc) > 0.005:
        o += f'<rect x="{f(min(CX, CX + gc * half))}" y="{by - 5}" width="{f(abs(gc) * half)}" height="10" fill="{C["ac"]}"/>'
    if peak is not None:
        o += f'<path d="M{f(CX + peak * half)} {by + 12}l-6 9h12Z" fill="{C["ac"]}"/>'
    Y0, Y1 = 268, 420
    cy = (Y0 + Y1) // 2
    o += (f'<defs><clipPath id="b"><rect x="0" y="{Y0}" width="466" height="{Y1 - Y0}"/></clipPath></defs>'
          f'<g clip-path="url(#b)"><g transform="translate(0 {cy - CY})" opacity="0.7">{hz(roll, pitch)}</g></g>')
    o += mark(cy, 24, 58, col=C['s'])
    o += plate(CX, 448, 150, 30, 0.0) + T(CX, 455, lean_text(roll) if abs(roll) > 0.5 else '0' + DEGC, 28, C['s'])
    return face(o)


def v7f(roll, pitch, g, peak):
    """Aircraft-style fixed tape on the left, on an opaque panel; the horizon is drawn behind the panel."""
    o = hz(roll, pitch, scale=True) + pointer_top() + mark(CY, 38, 96)
    X0, X1, Y0, Y1 = 34, 136, 112, 350
    o += f'<rect x="{X0}" y="{Y0}" width="{X1 - X0}" height="{Y1 - Y0}" rx="14" fill="{C["g"]}" stroke="{C["dim"]}" stroke-width="2"/>'
    tx, half, cy = 104, 74, 218
    o += f'<line x1="{tx}" y1="{cy - half}" x2="{tx}" y2="{cy + half}" stroke="{C["s"]}" stroke-width="2"/>'
    for v in (-1, -0.5, 0, 0.5, 1):
        w = 14 if v in (-1, 0, 1) else 8
        o += f'<line x1="{tx}" y1="{f(cy - v * half)}" x2="{tx + w}" y2="{f(cy - v * half)}" stroke="{C["p"] if v == 0 else C["s"]}" stroke-width="{3 if v == 0 else 2}"/>'
        if v in (-1, 0, 1):
            o += T(tx - 12, cy - v * half + 6, {-1: MINUS_ + '1', 0: '0', 1: '+1'}[v], 16, C['s'], anchor='end')
    gc = max(-1, min(1, g))
    yy = cy - gc * half
    o += f'<path d="M{tx + 18} {f(yy)}L{tx + 34} {f(yy - 8)}L{tx + 34} {f(yy + 8)}Z" fill="{C["p"]}" display="none"/>'
    if abs(gc) > 0.005:
        o += f'<rect x="{tx - 11}" y="{f(min(yy, cy))}" width="8" height="{f(abs(yy - cy))}" fill="{C["ac"]}"/>'
    o += f'<path d="M{tx + 2} {f(yy)}l-6 -7v14Z" fill="{C["p"]}" display="none"/>'
    o += f'<path d="M{tx + 4} {f(yy)}L{tx + 20} {f(yy - 8)}V{f(yy + 8)}Z" fill="{C["p"]}"/>'
    if peak is not None:
        o += f'<path d="M{tx - 20} {f(cy - peak * half)}l-8 -6v12Z" fill="{C["ac"]}" display="none"/>'
        o += f'<line x1="{tx - 30}" y1="{f(cy - peak * half)}" x2="{tx - 16}" y2="{f(cy - peak * half)}" stroke="{C["ac"]}" stroke-width="4"/>'
    o += T(85, Y0 + 22, 'LON', 15, C['s'], ls=1.5)
    o += T(85, Y1 - 14, gtext(g), 24, C['p'])
    o += plate(CX + 30, 400, 200, 46) + T(CX + 30, 412, lean_text(roll) if abs(roll) > 0.5 else '0' + DEGC, 40, C['p'])
    return face(o)


HUD_STATES = [('cruise', 'Level cruise, about 0 g', 0, 0, 0.0, None),
              ('braking', 'Hard braking, about −0.8 g, nose down', 0, -4, -0.80, -0.80),
              ('exit', 'Corner exit, left 30°, about +0.3 g', -30, 0, 0.30, -0.80)]


def hud_states(fn):
    return [(sid, label, (lambda fn=fn, r=r, p=p, g=g, k=k: fn(r, p, g, k))) for sid, label, r, p, g, k in HUD_STATES]


HUD_VARIANTS = [
    ('hud7a', '7a Curved rim tape', 'The g scale is an arc on the right of the rim; the horizon lives in an inner disc and cannot reach it. Roll is a fixed top scale with a moving pointer.',
     'Cleanest separation and reads like a gauge; the horizon disc is smaller (r 172 of 233) and the roll scale loses its 45° ticks.', v7a),
    ('hud7b', '7b Centre ladder', 'A black capsule over the horizon centre holds the bike mark and a short vertical g ladder with caret and bar.',
     'Everything is in one glance at the centre, like a flight-path caret; the horizon centre and pitch ladder are hidden and the ladder is small.', v7b),
    ('hud7c', '7c Split frame', 'Horizon in a rounded window on top, a horizontal g bar below (braking left, acceleration right), lean and g in the lower band.',
     'Zero overlap by construction and the biggest numbers; the horizon window is about 55 % of the circle and has no roll scale.', v7c),
    ('hud7d', '7d Minimal HUD', 'Horizon and roll scale only; stems on the bike-mark wings rise for acceleration and hang for braking, plus one small number.',
     'Calmest and lowest ink; g is read from stem length, which is less precise than a scale, and the number sits on a small backing.', v7d),
    ('hud7e', '7e Bold readout', 'A very large g number with a thin bar on top and a dimmed horizon band below.',
     'Best at a glance for g; the horizon is a strip about a third of the face, so attitude is secondary here.', v7e),
    ('hud7f', '7f Left panel tape', 'Concept 7 mirrored to the left: the scale, bar and readout sit on an opaque panel so the horizon never touches them.',
     'Closest to an aircraft HUD; the panel is a hard block on the left that hides part of the horizon.', v7f),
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
    dict(id='hud', name='Attitude horizon with g tape (HUD)',
         line='Concept 5 plus a vertical g tape on the right: thin scale, filled bar, pointer, readout and a peak marker.',
         needs='Roll and pitch as concept 5, plus longitudinal acceleration with gravity removed (or load factor). All need fusion and mounting calibration.',
         states=[('cruise', 'Level cruise, about 0 g', lambda: hud(0, 0, 0.0)),
                 ('braking', 'Hard braking, nose down', lambda: hud(0, -4, -0.80, peak=-0.80)),
                 ('exit', 'Corner exit, left 30\u00b0, +0.3 g', lambda: hud(-30, 0, 0.30, peak=-0.80)),
                 ('load', 'Alternative: load factor in the same turn', lambda: hud(-30, 0, 1.15, peak=1.30, mode='load')),
                 ('missing', 'Sensor missing', lambda: hud(0, 0, missing=True))]),
    dict(id='hybrid', name='Speed and RPM with lean',
         line='The gen3 Speed and RPM face; the charge meter is swapped for a lean needle with peak ticks.',
         needs='Roll angle as for Lean, plus the existing speed and RPM. Loses the charge meter here.',
         states=[('upright', 'Upright cruise', lambda: hybrid(62, 2900, 0, 0, 0)),
                 ('left', 'Left corner', lambda: hybrid(48, 3400, -38, 47, 41)),
                 ('missing', 'Lean missing, speed and RPM live', lambda: hybrid(62, 2900, 0, 0, 0, missing=True))]),
]


# ---------------------------------------------------------------------------------------------------------------
for _id, _name, _line, _trade, _fn in HUD_VARIANTS:
    CONCEPTS.append(dict(id=_id, name=_name, line=_line + ' Trade-off: ' + _trade,
                         needs='As concept 7 (default LON tape): roll, pitch and longitudinal acceleration with gravity removed; fusion and mounting calibration do not exist yet.',
                         states=hud_states(_fn)))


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


GALLERY_ORDER = None  # set after CONCEPTS: the HUD concept first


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
    h.append('<section><h2>Attitude horizon with g: comparison</h2><p>Rows are variants, columns the same three states: level cruise, hard braking, corner exit. Shown at about 0.66 scale; full size below. Illustrative values; longitudinal g throughout.</p><div class="cmp">')
    rows = [(c['id'], c['name']) for c in GALLERY_ORDER if c['id'] in HUD_IDS]
    h.append('<div></div><b>Level cruise</b><b>Hard braking</b><b>Corner exit</b>')
    for cid, cname in rows:
        h.append(f'<div class="rl">{"7 Current (right tape)" if cid == "hud" else cname}</div>')
        for sid in ('cruise', 'braking', 'exit'):
            h.append(f'<img src="png/{cid}-{sid}.png" alt="{cname}, {sid}">')
    h.append('</div></section>')
    h.append('<section><h2>All concepts at physical size</h2><div class="phys">')
    for c in GALLERY_ORDER:
        for sid, label, _ in c['states']:
            h.append(f'<div><img src="png/{c["id"]}-{sid}.png" alt="{c["name"]}, {label}"><span>{c["id"]} / {sid}</span></div>')
    h.append('</div></section>')
    for c in GALLERY_ORDER:
        n = CONCEPTS.index(c) + 1
        title = c['name'] if c['id'].startswith('hud7') else f'{n}. {c["name"]}'
        h.append(f'<section><h2>{title}</h2><p>{c["line"]}</p><p><b>Needs:</b> {c["needs"]}</p><div class="row">')
        for sid, label, _ in c['states']:
            h.append(f'<figure class="px"><img src="png/{c["id"]}-{sid}.png" width="466" height="466" alt="{c["name"]}, {label}">'
                     f'<figcaption><b>{label}</b>illustrative values &middot; <a href="svg/{c["id"]}-{sid}.svg">svg</a> &middot; '
                     f'<a href="png/{c["id"]}-{sid}.png">png</a></figcaption></figure>')
        h.append('</div></section>')
    h.append('</body></html>\n')
    return '\n'.join(h)


HUD_IDS = ['hud'] + [x[0] for x in HUD_VARIANTS]
GALLERY_ORDER = [c for c in CONCEPTS if c['id'] in HUD_IDS] + [c for c in CONCEPTS if c['id'] not in HUD_IDS]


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
