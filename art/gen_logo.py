#!/usr/bin/env python3
"""art/gen_logo.py - erzeugt das EE4Mac-Symbol als SVG (eigene Zeichnung, keine Spielgrafik, keine Schrift).

Motiv: Steintafel mit Fase (Bevel wie in Spielmenüs um 2001), darauf ein Bronze-Ring mit zwölf eingeschlagenen
Marken (Zifferblatt = Zeitalter), darin eine Erdkugel in Patina-Grün mit Kontinenten aus groben Pixeln
(Europa/Afrika-Ansicht, von Hand gesetzt) und einem geneigten Gradnetz.

  python3 art/gen_logo.py            # schreibt art/logo.svg (ab 64 px) und art/logo-small.svg (16/32 px)
Nur Formen, Verläufe und clipPath: rendert mit macOS-CoreSVG (art/render.swift) und im Browser gleich.
"""
import math
import os
import random

HERE = os.path.dirname(os.path.abspath(__file__))

# Palette (eingeschränkt, warm)
STONE_HI, STONE_LO = "#5A4C3D", "#2B231C"
STONE_EDGE_HI, STONE_EDGE_LO = "#8C7A62", "#120E0A"
BRONZE_HI, BRONZE_MID, BRONZE_LO = "#E9C07A", "#B98543", "#6E4520"
BRONZE_DARK = "#3A2410"
SEA_HI, SEA_LO = "#3F7E79", "#1D4743"
LAND, LAND_EDGE = "#D9C58E", "#9C8550"
PARCH = "#EADBB2"

# Kontinente, Europa/Afrika-Ansicht, 24x24 Raster über dem Globus (# = Land)
MASK = """
........................
...........##.#######...
..........###.########..
.......#..##.##########.
......##.##.###########.
.......#.###############
........##############..
......######.#.#######..
.....###..#.#..######...
......#.......########..
.....#######..##.####...
....##########..#####...
...############.####....
...#############.##.....
....############........
.....############.......
..........#######.......
..........######..#.....
...........#####.##.....
...........####..#......
...........####.........
............##..........
........................
........................
""".strip().splitlines()

# grobe Fassung für 16/32 px
MASK_SMALL = """
........
...###..
..######
..####..
.####.#.
..####..
...##...
........
""".strip().splitlines()


def f(x):
    return f"{x:.1f}".rstrip("0").rstrip(".")


def tile(out, inset_edge=22, rx=185, small=False):
    """macOS-Raster: Fläche 824x824 bei (100,100). Steintafel mit Fase."""
    out.append(f'<rect x="100" y="100" width="824" height="824" rx="{rx}" fill="url(#edge)"/>')
    i = inset_edge
    out.append(f'<rect x="{100+i}" y="{100+i}" width="{824-2*i}" height="{824-2*i}" rx="{rx-i}" fill="url(#stone)"/>')
    if not small:
        # Körnung: kleine helle/dunkle Quadrate (deterministisch), auf die Innenfläche beschnitten
        rnd = random.Random(2001)
        out.append('<g clip-path="url(#inner)">')
        for _ in range(900):
            x, y = rnd.uniform(110, 914), rnd.uniform(110, 914)
            s = rnd.choice((4, 4, 6, 8))
            light = rnd.random() < 0.45
            op = rnd.uniform(0.05, 0.13)
            out.append(f'<rect x="{f(x)}" y="{f(y)}" width="{s}" height="{s}" fill="{"#FFF3DC" if light else "#000"}" opacity="{op:.2f}"/>')
        out.append('</g>')
    if not small:
        # eingravierte Zierlinie (dunkel, darunter hell versetzt)
        out.append(f'<rect x="150" y="152" width="724" height="724" rx="{rx-50}" fill="none" stroke="#F3DDB0" stroke-opacity="0.16" stroke-width="3"/>')
        out.append(f'<rect x="150" y="150" width="724" height="724" rx="{rx-50}" fill="none" stroke="#000" stroke-opacity="0.45" stroke-width="3"/>')
    # dunkle Haarlinie außen
    out.append(f'<rect x="101" y="101" width="822" height="822" rx="{rx-1}" fill="none" stroke="#0B0806" stroke-width="2"/>')


def rose(out, cx, cy, R, small=False):
    """Kompassrose hinter dem Ring: vier lange, vier kurze Spitzen, je zweiflächig (hell/dunkel = Fase)."""
    pts = [(0, 1.36, 0.30), (90, 1.36, 0.30), (180, 1.36, 0.30), (270, 1.36, 0.30)]
    if not small:
        pts += [(45, 1.19, 0.24), (135, 1.19, 0.24), (225, 1.19, 0.24), (315, 1.19, 0.24)]
    for ang, L, w in sorted(pts, key=lambda p: -p[1]):
        a = math.radians(ang - 90)
        tip = (cx + R * L * math.cos(a), cy + R * L * math.sin(a))
        sh = R * 0.6
        left = (cx + sh * math.cos(a - w), cy + sh * math.sin(a - w))
        right = (cx + sh * math.cos(a + w), cy + sh * math.sin(a + w))
        c = (cx, cy)
        # Licht von oben links: die Fläche, die nach oben/links zeigt, ist hell
        nl = (math.cos(a - math.pi / 2), math.sin(a - math.pi / 2))
        light_left = (nl[0] + nl[1]) < 0.01
        for poly, lit in ((( c, left, tip), light_left), ((c, right, tip), not light_left)):
            d = " ".join(f"{f(x)},{f(y)}" for x, y in poly)
            out.append(f'<polygon points="{d}" fill="{BRONZE_HI if lit else BRONZE_LO}" stroke="{BRONZE_DARK}" stroke-width="{f(R*0.012)}" stroke-linejoin="round"/>')


def medallion(out, cx, cy, R, small=False):
    if not small:
        rose(out, cx, cy, R, small)
    ring_w = R * 0.15
    r_in = R - ring_w
    # Schlagschatten (hart, versetzt - kein Weichzeichner)
    out.append(f'<circle cx="{cx+R*0.03}" cy="{cy+R*0.05}" r="{R}" fill="#000" opacity="0.38"/>')
    # Ring: außen erhaben (hell oben), innen vertieft (hell unten)
    out.append(f'<circle cx="{cx}" cy="{cy}" r="{R}" fill="url(#bronze)" stroke="{BRONZE_DARK}" stroke-width="{f(R*0.018)}"/>')
    out.append(f'<circle cx="{cx}" cy="{cy}" r="{f(R-ring_w*0.22)}" fill="none" stroke="#FFF1C8" stroke-opacity="0.35" stroke-width="{f(R*0.012)}"/>')
    out.append(f'<circle cx="{cx}" cy="{cy}" r="{f(r_in+ring_w*0.1)}" fill="url(#bronzeIn)"/>')
    if not small:
        # zwölf Marken (Zifferblatt); die vier Hauptmarken als Rauten
        for k in range(12):
            a = math.radians(k * 30 - 90)
            rm = R - ring_w * 0.5
            x, y = cx + rm * math.cos(a), cy + rm * math.sin(a)
            rot = k * 30
            if k % 3 == 0:
                s = ring_w * 0.30
                pts = f"{f(x)},{f(y-s)} {f(x+s*0.62)},{f(y)} {f(x)},{f(y+s)} {f(x-s*0.62)},{f(y)}"
                out.append(f'<polygon points="{pts}" transform="rotate({rot} {f(x)} {f(y)})" fill="{BRONZE_DARK}"/>')
                out.append(f'<polygon points="{pts}" transform="translate(0 {f(R*0.008)}) rotate({rot} {f(x)} {f(y)})" fill="none" stroke="#FFE7B0" stroke-opacity="0.35" stroke-width="{f(R*0.006)}"/>')
            else:
                w, h = ring_w * 0.12, ring_w * 0.36
                out.append(f'<rect x="{f(x-w/2)}" y="{f(y-h/2)}" width="{f(w)}" height="{f(h)}" transform="rotate({rot} {f(x)} {f(y)})" fill="{BRONZE_DARK}" opacity="0.85"/>')
    # Globus
    rg = r_in - ring_w * 0.12
    out.append(f'<circle cx="{cx}" cy="{cy}" r="{f(rg)}" fill="url(#sea)"/>')
    out.append(f'<g clip-path="url(#globe)">')
    mask = MASK_SMALL if small else MASK
    n = len(mask)
    cell = 2 * rg / n
    x0, y0 = cx - rg, cy - rg
    step = 1
    land = [(i, j) for j in range(n) for i in range(n) if mask[j][i] == "#"]
    # Pixel-Kontinente: erst dunkle Kante (1 px nach unten rechts versetzt), dann Fläche
    off = cell * 0.14
    for i, j in land:
        out.append(f'<rect x="{f(x0+i*cell+off)}" y="{f(y0+j*cell+off)}" width="{f(cell*step+0.6)}" height="{f(cell*step+0.6)}" fill="{LAND_EDGE}"/>')
    for i, j in land:
        out.append(f'<rect x="{f(x0+i*cell)}" y="{f(y0+j*cell)}" width="{f(cell*step+0.6)}" height="{f(cell*step+0.6)}" fill="{LAND}"/>')
    # Gradnetz, um die Erdachse geneigt
    sw = rg * (0.016 if not small else 0.035)
    out.append(f'<g transform="rotate(-18 {cx} {cy})" fill="none" stroke="{BRONZE_DARK}" stroke-opacity="0.55" stroke-width="{f(sw)}">')
    mer = (0, 35, 65) if not small else (0, 55)
    for d in mer:
        rx_ = rg * math.cos(math.radians(d))
        if d == 0:
            out.append(f'<line x1="{cx}" y1="{f(cy-rg*1.1)}" x2="{cx}" y2="{f(cy+rg*1.1)}"/>')
        else:
            out.append(f'<ellipse cx="{cx}" cy="{cy}" rx="{f(rx_)}" ry="{f(rg)}"/>')
    lats = (-50, -25, 0, 25, 50) if not small else (0,)
    for d in lats:
        yy = cy + rg * math.sin(math.radians(d))
        hw = rg * math.cos(math.radians(d)) * 1.05
        out.append(f'<line x1="{f(cx-hw)}" y1="{f(yy)}" x2="{f(cx+hw)}" y2="{f(yy)}"/>')
    out.append('</g>')
    # Kugel-Schattierung: dunkle Sichel unten rechts (kein Glanzpunkt)
    out.append(f'<circle cx="{cx}" cy="{cy}" r="{f(rg)}" fill="url(#shade)"/>')
    out.append('</g>')
    out.append(f'<circle cx="{cx}" cy="{cy}" r="{f(rg)}" fill="none" stroke="{BRONZE_DARK}" stroke-width="{f(R*0.02)}"/>')


def defs(cx, cy, R, rg):
    return f'''<defs>
  <linearGradient id="edge" x1="0" y1="0" x2="1" y2="1">
    <stop offset="0" stop-color="{STONE_EDGE_HI}"/><stop offset="0.5" stop-color="#4A3E31"/><stop offset="1" stop-color="{STONE_EDGE_LO}"/>
  </linearGradient>
  <linearGradient id="stone" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="{STONE_HI}"/><stop offset="1" stop-color="{STONE_LO}"/>
  </linearGradient>
  <linearGradient id="bronze" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="{BRONZE_HI}"/><stop offset="0.55" stop-color="{BRONZE_MID}"/><stop offset="1" stop-color="{BRONZE_LO}"/>
  </linearGradient>
  <linearGradient id="bronzeIn" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="{BRONZE_LO}"/><stop offset="1" stop-color="{BRONZE_HI}"/>
  </linearGradient>
  <linearGradient id="sea" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="{SEA_HI}"/><stop offset="1" stop-color="{SEA_LO}"/>
  </linearGradient>
  <radialGradient id="shade" cx="{cx-rg*0.35}" cy="{cy-rg*0.4}" r="{rg*1.55}" gradientUnits="userSpaceOnUse">
    <stop offset="0.55" stop-color="#000" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity="0.55"/>
  </radialGradient>
  <clipPath id="inner"><rect x="122" y="122" width="780" height="780" rx="163"/></clipPath>
  <clipPath id="globe"><circle cx="{cx}" cy="{cy}" r="{rg}"/></clipPath>
</defs>'''


def build(small):
    cx = cy = 512
    R = 290 if not small else 330
    ring_w = R * 0.15
    rg = R - ring_w - ring_w * 0.12
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024">',
           f'<!-- EE4Mac App-Symbol{" (vereinfacht für 16/32 px)" if small else ""}: erzeugt von art/gen_logo.py. Eigene Zeichnung, keine Spielgrafik. -->',
           defs(cx, cy, R, rg)]
    tile(out, inset_edge=22 if not small else 40, small=small)
    medallion(out, cx, cy, R, small=small)
    out.append('</svg>')
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    for name, small in (("logo.svg", False), ("logo-small.svg", True)):
        with open(os.path.join(HERE, name), "w") as fh:
            fh.write(build(small))
        print(os.path.join("art", name))
