#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# FrameFive: draws the pictures for the Steam library into steam/. Needs rsvg-convert and the font Sora (OFL).
import os, subprocess
O, D, W, S = '#FF7A3D', '#1B1918', '#FFF6EF', '#E3622A'
def bril(x, y, s):
    return (f'<ellipse cx="{x+50*s}" cy="{y+92*s}" rx="{40*s}" ry="{4*s}" fill="{S}"/>' if s > 2.5 else '') + f'<g transform="translate({x} {y}) scale({s})"><rect x="0" y="38" width="14" height="20" rx="5" fill="{D}"/><rect x="86" y="38" width="14" height="20" rx="5" fill="{D}"/><path fill="{D}" d="M22 20H78a14 14 0 0 1 14 14V62a16 16 0 0 1-16 16H70c-5 0-8-2-10-6l-2-3c-3-5-13-5-16 0l-2 3c-2 4-5 6-10 6H24a16 16 0 0 1-16-16V34a14 14 0 0 1 14-14Z"/><path fill="none" stroke="{W}" stroke-width="7" stroke-linecap="round" stroke-linejoin="round" d="M60 29H42V41H53a7.5 7.5 0 0 1 0 15H41"/></g>'
def naam(x, y, g, an):
    return f'<text x="{x}" y="{y}" font-family="Sora" font-weight="700" font-size="{g}" letter-spacing="{-g*.03:.1f}" fill="{D}" text-anchor="{an}">FrameFive</text>'
def uit(n, w, h, body, vol=True):
    s = f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}">' + (f'<rect width="{w}" height="{h}" fill="{O}"/>' if vol else '') + body + '</svg>'
    subprocess.run(['rsvg-convert', '-o', f'steam/{n}.png'], input=s.encode(), check=True)
os.chdir(os.path.dirname(os.path.abspath(__file__))); os.makedirs('steam', exist_ok=True)
uit('cover', 600, 900, bril(80, 190, 4.4) + naam(300, 755, 98, 'middle'))
uit('banner', 920, 430, bril(60, 62, 3) + naam(405, 243, 98, 'start'))
uit('hero', 1920, 620, bril(1200, 30, 5.4))
uit('logo', 900, 220, bril(0, 8, 2.1) + naam(245, 150, 120, 'start'), False)
