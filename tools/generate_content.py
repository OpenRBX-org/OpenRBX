#!/usr/bin/env python3
"""Generate the libre replacement content bundled with OpenRBX.

Every asset the engine loads through ``rbxasset://`` (see
``ContentProvider::findAsset``) is produced here, procedurally, from
original code written for this project. No assets are copied from any
Roblox client. Generated files are dedicated to the public domain
(CC0 1.0) so the game can run plug-and-play without proprietary files.

Usage:
    python3 tools/generate_content.py            # (re)write content/ and icons
    python3 tools/generate_content.py --check    # validate existing files

Standard library only.
"""

import math
import random
import struct
import sys
import wave
import zlib
from pathlib import Path
from xml.etree import ElementTree
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parent.parent
CONTENT = ROOT / "content"
RES = ROOT / "Client" / "win" / "res"

# ---------------------------------------------------------------------------
# PNG writer (the engine's GImage loader reads these back)

def png_bytes(rows, color_type):
    """rows: list of rows; each row is bytes-like of packed pixels."""
    def chunk(tag, data):
        out = tag + data
        return struct.pack(">I", len(data)) + out + struct.pack(">I", zlib.crc32(out) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", len(rows[0]) // {0: 1, 2: 3, 6: 4}[color_type],
                        len(rows), 8, color_type, 0, 0, 0)
    raw = b"".join(b"\x00" + bytes(r) for r in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

def write_png(path, rows, color_type):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png_bytes(rows, color_type))

class Canvas:
    """RGBA pixel canvas with a few drawing primitives."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = [(0, 0, 0, 0)] * (w * h)

    def set(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y * self.w + x] = c

    def get(self, x, y):
        return self.px[y * self.w + x]

    def fill(self, c):
        self.px = [c] * (self.w * self.h)

    def rect(self, x0, y0, x1, y1, c):
        for y in range(max(0, y0), min(self.h, y1)):
            row = y * self.w
            for x in range(max(0, x0), min(self.w, x1)):
                self.px[row + x] = c

    def ellipse(self, cx, cy, rx, ry, c):
        for y in range(int(cy - ry - 1), int(cy + ry + 2)):
            for x in range(int(cx - rx - 1), int(cx + rx + 2)):
                if rx > 0 and ry > 0 and ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1.0:
                    self.set(x, y, c)

    def ring(self, cx, cy, rx, ry, thick, c):
        for y in range(int(cy - ry - thick - 1), int(cy + ry + thick + 2)):
            for x in range(int(cx - rx - thick - 1), int(cx + rx + thick + 2)):
                d = ((x - cx) / max(rx, 0.01)) ** 2 + ((y - cy) / max(ry, 0.01)) ** 2
                if 1.0 < d <= (1.0 + thick / max(rx, ry)) ** 2:
                    self.set(x, y, c)

    def line(self, x0, y0, x1, y1, thick, c):
        n = max(abs(x1 - x0), abs(y1 - y0), 1) * 2
        r = thick // 2
        for i in range(n + 1):
            x = round(x0 + (x1 - x0) * i / n)
            y = round(y0 + (y1 - y0) * i / n)
            self.rect(x - r, y - r, x - r + thick, y - r + thick, c)

    def polygon(self, points, c):
        xs = [p[0] for p in points]
        ys = [p[1] for p in points]
        for y in range(min(ys), max(ys) + 1):
            nodes = []
            for i in range(len(points)):
                x0, y0 = points[i]
                x1, y1 = points[(i + 1) % len(points)]
                if y0 == y1:
                    continue
                if (y0 <= y < y1) or (y1 <= y < y0):
                    nodes.append(x0 + (y - y0) * (x1 - x0) / (y1 - y0))
            nodes.sort()
            for i in range(0, len(nodes) - 1, 2):
                self.rect(math.ceil(nodes[i]), y, math.floor(nodes[i + 1]) + 1, y + 1, c)

    def save_png(self, path, rgb=False):
        rows = []
        for y in range(self.h):
            row = self.px[y * self.w:(y + 1) * self.w]
            if rgb:
                rows.append(bytearray(v for p in row for v in p[:3]))
            else:
                rows.append(bytearray(v for p in row for v in p))
        write_png(path, rows, 2 if rgb else 6)

def gray(v):
    v = max(0, min(255, int(round(v))))
    return (v, v, v, 255)

# ---------------------------------------------------------------------------
# JPEG writer: baseline DCT encoder with the standard Annex K tables.
# Tables below are the (unprotectable) standard quantization/Huffman tables
# from JPEG spec Annex K, reproduced as data.

Q_LUM_ZIG = [3,2,2,3,2,2,3,3,3,3,4,3,3,4,5,8,5,5,4,4,5,10,7,7,6,8,12,10,12,12,11,10,
             11,11,13,14,18,16,13,14,17,14,11,11,16,22,16,17,19,20,21,21,21,12,15,23,24,22,20,24,18,20,21,20]
Q_CHR_ZIG = [3,4,4,5,4,5,9,5,5,9,20,13,11,13,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,
             20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20,20]
DC_LUM_BITS = [0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0]
DC_LUM_SYMS = list(range(12))
AC_LUM_BITS = [0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125]
AC_LUM_SYMS = [1,2,3,0,4,17,5,18,33,49,65,6,19,81,97,7,34,113,20,50,129,145,161,8,35,66,177,193,21,82,209,240,36,51,98,114,130,9,10,22,23,24,25,26,37,38,39,40,41,42,52,53,54,55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,117,118,119,120,121,122,131,132,133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,225,226,227,228,229,230,231,232,233,234,241,242,243,244,245,246,247,248,249,250]
DC_CHR_BITS = [0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0]
DC_CHR_SYMS = list(range(12))
AC_CHR_BITS = [0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119]
AC_CHR_SYMS = [0,1,2,3,17,4,5,33,49,6,18,65,81,7,97,113,19,34,50,129,8,20,66,145,161,177,193,9,35,51,82,240,21,98,114,209,10,22,36,52,225,37,241,23,24,25,26,38,39,40,41,42,53,54,55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,117,118,119,120,121,122,130,131,132,133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,226,227,228,229,230,231,232,233,234,242,243,244,245,246,247,248,249,250]
ZIG = [0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
       35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63]

def _huff_codes(bits, syms):
    codes = {}
    code = 0
    i = 0
    for length in range(1, 17):
        for _ in range(bits[length - 1]):
            codes[syms[i]] = (code, length)
            i += 1
            code += 1
        code <<= 1
    return codes

class _BitWriter:
    def __init__(self):
        self.out = bytearray()
        self.acc = 0
        self.nbits = 0

    def write(self, code, length):
        self.acc = (self.acc << length) | code
        self.nbits += length
        while self.nbits >= 8:
            self.nbits -= 8
            byte = (self.acc >> self.nbits) & 0xFF
            self.out.append(byte)
            if byte == 0xFF:
                self.out.append(0)
        self.acc &= (1 << self.nbits) - 1 if self.nbits else 0

    def finish(self):
        if self.nbits:
            self.write((1 << (8 - self.nbits)) - 1, 8 - self.nbits)
        return bytes(self.out)

_COS = [[math.cos((2 * x + 1) * u * math.pi / 16) for x in range(8)] for u in range(8)]
_CU = [1 / math.sqrt(2)] + [1.0] * 7

def _dct_quant(block, qzig):
    # Separable 8x8 DCT: rows first, then columns.
    tmp = [0.0] * 64
    for y in range(8):
        base = y * 8
        for u in range(8):
            cu = _COS[u]
            s = 0.0
            for x in range(8):
                s += block[base + x] * cu[x]
            tmp[base + u] = 0.5 * _CU[u] * s
    out = [0] * 64
    for u in range(8):
        for v in range(8):
            cv = _COS[v]
            s = 0.0
            for y in range(8):
                s += tmp[y * 8 + u] * cv[y]
            val = 0.5 * _CU[v] * s
            idx = ZIG[v * 8 + u]
            out[idx] = int(round(val / qzig[idx]))
    return out

def _cat(v):
    v = abs(v)
    n = 0
    while v:
        n += 1
        v >>= 1
    return n

def write_jpeg(path, rows):
    """rows: list of lists of (r,g,b) tuples. Quality fixed tables above."""
    h = len(rows)
    w = len(rows[0])
    dcl = _huff_codes(DC_LUM_BITS, DC_LUM_SYMS)
    acl = _huff_codes(AC_LUM_BITS, AC_LUM_SYMS)
    dcc = _huff_codes(DC_CHR_BITS, DC_CHR_SYMS)
    acc = _huff_codes(AC_CHR_BITS, AC_CHR_SYMS)
    bw = _BitWriter()
    prev = [0, 0, 0]

    def encode_block(vals, vals_q, dc_table, ac_table, comp):
        diff = vals_q[0] - prev[comp]
        prev[comp] = vals_q[0]
        cat = _cat(diff)
        code, ln = dc_table[cat]
        bw.write(code, ln)
        if cat:
            v = diff if diff >= 0 else diff + (1 << cat) - 1
            bw.write(v, cat)
        run = 0
        for i in range(1, 64):
            v = vals_q[i]
            if v == 0:
                run += 1
                continue
            while run > 15:
                code, ln = ac_table[0xF0]
                bw.write(code, ln)
                run -= 16
            cat = _cat(v)
            code, ln = ac_table[(run << 4) | cat]
            bw.write(code, ln)
            mag = v if v >= 0 else v + (1 << cat) - 1
            bw.write(mag, cat)
            run = 0
        if run:
            code, ln = ac_table[0x00]
            bw.write(code, ln)

    for by in range(0, h, 8):
        for bx in range(0, w, 8):
            comps = [[], [], []]
            for y in range(8):
                for x in range(8):
                    yy = min(by + y, h - 1)
                    xx = min(bx + x, w - 1)
                    r, g, b = rows[yy][xx]
                    comps[0].append(0.299 * r + 0.587 * g + 0.114 * b - 128)
                    comps[1].append(-0.168736 * r - 0.331264 * g + 0.5 * b)
                    comps[2].append(0.5 * r - 0.418688 * g - 0.081312 * b)
            for ci in range(3):
                q = Q_LUM_ZIG if ci == 0 else Q_CHR_ZIG
                encode_block(None, _dct_quant(comps[ci], q),
                             dcl if ci == 0 else dcc, acl if ci == 0 else acc, ci)
    scan = bw.finish()

    def seg(marker, payload):
        return b"\xff" + bytes([marker]) + struct.pack(">H", len(payload) + 2) + payload

    out = bytearray(b"\xff\xd8")
    out += seg(0xE0, b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00")
    out += seg(0xDB, bytes([0]) + bytes(Q_LUM_ZIG))
    out += seg(0xDB, bytes([1]) + bytes(Q_CHR_ZIG))
    out += seg(0xC0, bytes([8]) + struct.pack(">HH", h, w) +
               bytes([3, 1, 0x11, 0, 2, 0x11, 1, 3, 0x11, 1]))
    for cls, ident, bits, syms in ((0, 0, DC_LUM_BITS, DC_LUM_SYMS), (1, 0, AC_LUM_BITS, AC_LUM_SYMS),
                                   (0, 1, DC_CHR_BITS, DC_CHR_SYMS), (1, 1, AC_CHR_BITS, AC_CHR_SYMS)):
        out += seg(0xC4, bytes([(cls << 4) | ident]) + bytes(bits) + bytes(syms))
    out += seg(0xDA, bytes([3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0]))
    out += scan
    out += b"\xff\xd9"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(bytes(out))

def canvas_to_rows_rgb(canvas):
    return [[canvas.get(x, y)[:3] for x in range(canvas.w)] for y in range(canvas.h)]

# ---------------------------------------------------------------------------
# WAV writer (16-bit PCM, mono)

SR = 22050

def write_wav(path, samples):
    path.parent.mkdir(parents=True, exist_ok=True)
    frames = b"".join(struct.pack("<h", max(-32767, min(32767, int(s * 32767)))) for s in samples)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SR)
        wf.writeframes(frames)

def tone(freq, dur, vol=0.6, decay=3.0, sweep=None, seed=1):
    rng = random.Random(seed)
    out = []
    n = int(dur * SR)
    for i in range(n):
        t = i / SR
        f = freq if sweep is None else freq + (sweep - freq) * i / max(n - 1, 1)
        env = math.exp(-decay * t / dur)
        out.append(vol * env * math.sin(2 * math.pi * f * t))
    return out

def noise(dur, vol=0.6, decay=3.0, seed=2, smooth=0):
    rng = random.Random(seed)
    out = []
    last = 0.0
    n = int(dur * SR)
    for i in range(n):
        t = i / SR
        v = rng.uniform(-1, 1)
        if smooth:
            last = last * smooth + v * (1 - smooth)
            v = last * 2.5
        out.append(vol * math.exp(-decay * t / dur) * max(-1.0, min(1.0, v)))
    return out

def mix(*tracks):
    n = max(len(t) for t in tracks)
    out = [0.0] * n
    for tr in tracks:
        for i, v in enumerate(tr):
            out[i] = max(-1.0, min(1.0, out[i] + v))
    return out

def seq(notes, note_dur=0.11, gap=0.02, vol=0.55):
    out = []
    for f in notes:
        seg = tone(f, note_dur, vol, decay=1.2)
        out += seg + [0.0] * int(gap * SR)
    return out

# ---------------------------------------------------------------------------
# Surface atlas (textures/surfaces.png + textures/SurfacesStrip.png)
# Layout follows the UVs computed in BrickMesh::meshFace: 32 colour
# columns; from v=0: studs (1/3), inlet (1/3), weld (1/6), glue (1/6).
# Pixel values are greyscale shades; TextureProxy::shadePixel maps 128
# to the untinted brick colour.

def draw_surfaces(canvas, cols):
    W, H = canvas.w, canvas.h
    canvas.fill(gray(128))
    band_studs = (0.0, H / 3)
    band_inlet = (H / 3, 2 * H / 3)
    band_weld = (2 * H / 3, 5 * H / 6)
    band_glue = (5 * H / 6, H)
    colw = W / cols
    for c in range(cols):
        x0 = c * colw
        # Studs: 2 x 4 studs per tile quad.
        for sy in range(4):
            for sx in range(2):
                cx = x0 + (sx + 0.5) * colw / 2
                cy = band_studs[0] + (sy + 0.5) * (band_studs[1] - band_studs[0]) / 4
                rx, ry = colw * 0.31, (band_studs[1] - band_studs[0]) * 0.31 / 4
                canvas.ellipse(cx, cy, rx * 1.18, ry * 1.18, gray(96))
                canvas.ellipse(cx, cy, rx, ry, gray(196))
                canvas.ellipse(cx - rx * 0.25, cy - ry * 0.25, rx * 0.55, ry * 0.55, gray(225))
        # Inlet: recessed sockets, 2 x 4 per quad.
        for sy in range(4):
            for sx in range(2):
                cx = x0 + (sx + 0.5) * colw / 2
                cy = band_inlet[0] + (sy + 0.5) * (band_inlet[1] - band_inlet[0]) / 4
                rx, ry = colw * 0.31, (band_inlet[1] - band_inlet[0]) * 0.31 / 4
                canvas.ellipse(cx, cy, rx * 1.18, ry * 1.18, gray(168))
                canvas.ellipse(cx, cy, rx, ry, gray(92))
                canvas.ellipse(cx, cy, rx * 0.55, ry * 0.55, gray(64))
        # Weld: one socket + cross seam in the centre of the 2x2 quad.
        wcx, wcy = x0 + colw / 2, (band_weld[0] + band_weld[1]) / 2
        wrx, wry = colw * 0.30, (band_weld[1] - band_weld[0]) * 0.30
        canvas.ellipse(wcx, wcy, wrx * 1.2, wry * 1.2, gray(96))
        canvas.ellipse(wcx, wcy, wrx, wry, gray(176))
        canvas.line(int(x0 + 2), int(wcy), int(x0 + colw - 3), int(wcy), 2, gray(104))
        canvas.line(int(wcx), int(band_weld[0] + 2), int(wcx), int(band_weld[1] - 3), 2, gray(104))
        # Glue: flat 128 (the FLAT face samples (1/64, 8/9), i.e. inside
        # this band, and must come out as the exact brick colour).
        canvas.rect(int(x0), int(band_glue[0]), int(x0 + colw), int(band_glue[1]), gray(128))
        canvas.rect(int(x0), int(band_glue[0]), int(x0 + colw), int(band_glue[0] + 2), gray(112))
        canvas.rect(int(x0), int(band_glue[1] - 2), int(x0 + colw), int(band_glue[1]), gray(112))

def make_surfaces():
    c = Canvas(1024, 768)
    draw_surfaces(c, 32)
    c.save_png(CONTENT / "textures" / "surfaces.png", rgb=True)
    c = Canvas(32, 768)
    draw_surfaces(c, 1)
    c.save_png(CONTENT / "textures" / "SurfacesStrip.png", rgb=True)
    # JohnTex: neutral checker used as the generic file-mesh texture.
    c = Canvas(64, 64)
    for y in range(64):
        for x in range(64):
            c.set(x, y, gray(176 if ((x // 8) + (y // 8)) % 2 else 128))
    c.save_png(CONTENT / "textures" / "JohnTex.png", rgb=True)

def make_explosion_and_face():
    c = Canvas(128, 128)
    rng = random.Random(42)
    for y in range(128):
        for x in range(128):
            dx, dy = x - 63.5, y - 63.5
            d = math.sqrt(dx * dx + dy * dy) / 62.0
            if d >= 1.0:
                continue
            jitter = rng.uniform(-0.12, 0.12)
            a = max(0.0, min(1.0, (1.0 - d) * 1.4 + jitter))
            hot = max(0.0, 1.0 - d * 2.2)
            c.set(x, y, (255, int(140 + 90 * hot), int(40 + 120 * hot), int(255 * a)))
    c.save_png(CONTENT / "textures" / "explosion.png")
    # Simple original face decal: two eyes and a smile, transparent ground.
    c = Canvas(128, 128)
    ink = (24, 24, 24, 255)
    c.ellipse(42, 52, 7, 10, ink)
    c.ellipse(86, 52, 7, 10, ink)
    for i in range(41):
        a = math.pi * (0.15 + 0.7 * i / 40)
        x = round(64 + 30 * math.cos(math.pi - a))
        y = round(66 + 24 * math.sin(a))
        c.rect(x - 2, y - 2, x + 3, y + 3, ink)
    c.save_png(CONTENT / "textures" / "face.png")

# ---------------------------------------------------------------------------
# Cursors and hopper/tool icons (32x32 RGBA, original simple glyphs)

WHITE = (245, 245, 245, 255)
BLACK = (20, 20, 20, 255)
RED = (200, 40, 40, 255)
BLUE = (50, 100, 200, 255)
GREEN = (50, 160, 60, 255)
ORANGE = (230, 140, 40, 255)
GREY = (130, 130, 130, 255)
DARK = (70, 70, 70, 255)

def cursor_canvas(kind):
    c = Canvas(32, 32)
    if kind in ("arrow", "arrowfar"):
        s = 0.62 if kind == "arrowfar" else 1.0
        pts = [(6, 3), (6, 24), (12, 18), (16, 27), (20, 25), (16, 16), (23, 16)]
        pts = [(round(4 + (x - 4) * s), round(3 + (y - 3) * s)) for x, y in pts]
        c.polygon(pts, BLACK)
        inner = [(round(4 + (x - 4) * s) + 1, round(3 + (y - 3) * s) + 1) for x, y in
                 [(7, 5), (7, 21), (12, 16), (16, 23), (18, 22), (15, 14), (20, 14)]]
        c.polygon(inner, WHITE)
    elif kind == "drag":
        c.line(16, 4, 16, 28, 3, BLACK)
        c.line(4, 16, 28, 16, 3, BLACK)
        for (x, y, dx, dy) in ((16, 3, 0, -1), (16, 29, 0, 1), (3, 16, -1, 0), (29, 16, 1, 0)):
            c.polygon([(x, y), (x + 4 + dx * 3, y + 4), (x - 4 + dx * 3, y + 4)], BLACK)
            c.polygon([(x, y + dy), (x + 3, y + 4), (x - 3, y + 4)], WHITE)
    elif kind == "resize":
        c.line(7, 25, 25, 7, 3, BLACK)
        c.polygon([(3, 21), (3, 29), (11, 29)], BLACK)
        c.polygon([(29, 11), (29, 3), (21, 3)], BLACK)
        c.polygon([(5, 22), (5, 27), (10, 27)], WHITE)
        c.polygon([(27, 10), (27, 5), (22, 5)], WHITE)
    elif kind == "anchor":
        c.ring(16, 7, 4, 4, 2, BLACK)
        c.line(16, 11, 16, 27, 3, BLACK)
        c.line(9, 13, 23, 13, 3, BLACK)
        for x in range(32):
            for y in range(32):
                d = math.hypot(x - 16, y - 21)
                if 8 <= d <= 10 and y >= 21:
                    c.set(x, y, BLACK)
        c.polygon([(7, 23), (12, 27), (6, 28)], BLACK)
        c.polygon([(25, 23), (20, 27), (26, 28)], BLACK)
    elif kind == "lock":
        c.rect(9, 15, 23, 28, BLACK)
        c.rect(11, 17, 21, 26, GREY)
        c.ring(16, 15, 5, 6, 3, BLACK)
        c.rect(13, 10, 20, 16, WHITE)
        c.ellipse(16, 21, 2, 3, BLACK)
    elif kind == "unlock":
        c.rect(9, 15, 23, 28, BLACK)
        c.rect(11, 17, 21, 26, GREY)
        c.ring(20, 13, 5, 6, 3, BLACK)
        c.rect(14, 9, 25, 17, WHITE)
        c.ellipse(16, 21, 2, 3, BLACK)
    elif kind == "gun":
        c.ring(16, 16, 7, 7, 2, BLACK)
        c.line(16, 4, 16, 10, 3, BLACK)
        c.line(16, 22, 16, 28, 3, BLACK)
        c.line(4, 16, 10, 16, 3, BLACK)
        c.line(22, 16, 28, 16, 3, BLACK)
        c.ellipse(16, 16, 2, 2, RED)
    elif kind == "gunwait":
        cursor_canvas_into(c, "gun")
        c.ellipse(23, 23, 6, 6, WHITE)
        c.ring(23, 23, 6, 6, 2, BLACK)
        c.line(23, 23, 23, 19, 2, BLACK)
        c.line(23, 23, 26, 24, 2, BLACK)
    elif kind == "hammer":
        c.line(10, 24, 20, 12, 5, ORANGE)
        c.line(10, 24, 20, 12, 3, (160, 100, 40, 255))
        c.rect(17, 4, 29, 11, BLACK)
        c.rect(18, 5, 28, 10, GREY)
    elif kind == "clone":
        c.rect(6, 10, 20, 26, BLACK)
        c.rect(8, 12, 18, 24, WHITE)
        c.rect(14, 4, 28, 20, BLACK)
        c.rect(16, 6, 26, 18, BLUE)
    elif kind == "script":
        c.rect(8, 4, 24, 28, BLACK)
        c.rect(10, 6, 22, 26, WHITE)
        for y in (11, 15, 19, 23):
            c.line(13, y, 20, y, 2, GREY)
    elif kind == "gametool":
        c.rect(4, 10, 28, 22, BLACK)
        c.rect(6, 12, 26, 20, BLUE)
        c.ellipse(10, 16, 2, 2, RED)
        c.line(19, 14, 24, 14, 2, WHITE)
        c.line(21, 16, 21, 18, 2, WHITE)
    elif kind == "grab":
        c.ring(16, 12, 7, 7, 4, BLACK)
        c.line(11, 17, 11, 26, 4, BLACK)
        c.line(21, 17, 21, 26, 4, BLACK)
        c.line(7, 14, 11, 18, 3, BLACK)
        c.line(25, 14, 21, 18, 3, BLACK)
    elif kind == "slingshot":
        c.line(16, 27, 16, 13, 4, (120, 70, 30, 255))
        c.line(16, 13, 6, 5, 4, (120, 70, 30, 255))
        c.line(16, 13, 26, 5, 4, (120, 70, 30, 255))
        c.line(6, 5, 26, 5, 2, RED)
        c.ellipse(16, 5, 3, 3, DARK)
    elif kind == "rocket":
        c.polygon([(16, 2), (22, 14), (10, 14)], RED)
        c.rect(11, 13, 21, 24, GREY)
        c.polygon([(11, 20), (5, 28), (11, 25)], RED)
        c.polygon([(21, 20), (27, 28), (21, 25)], RED)
        c.polygon([(13, 25), (19, 25), (16, 30)], ORANGE)
    elif kind == "laser":
        c.rect(5, 14, 22, 20, BLACK)
        c.rect(7, 15, 20, 19, GREY)
        c.rect(8, 20, 13, 25, BLACK)
        c.line(22, 17, 30, 17, 3, RED)
        c.ellipse(29, 17, 2, 2, RED)
    return c

def cursor_canvas_into(c, kind):
    tmp = cursor_canvas(kind)
    c.px = list(tmp.px)

CURSORS = {
    "ArrowCursor": "arrow", "ArrowFarCursor": "arrowfar", "DragCursor": "drag",
    "ResizeCursor": "resize", "AnchorCursor": "anchor", "GunCursor": "gun",
    "GunWaitCursor": "gunwait", "HammerCursor": "hammer", "CloneCursor": "clone",
}
TOOL_ICONS = {
    "GameTool": "gametool", "Grab": "grab", "Clone": "clone", "Hammer": "hammer",
    "Slingshot": "slingshot", "Rocket": "rocket", "Laser": "laser", "Script": "script",
}

def make_cursors_icons():
    out = CONTENT / "textures"
    for name, kind in CURSORS.items():
        cursor_canvas(kind).save_png(out / f"{name}.png")
    c = cursor_canvas("anchor")
    c.line(5, 27, 27, 5, 3, RED)
    c.save_png(out / "UnAnchorCursor.png")
    cursor_canvas("lock").save_png(out / "LockCursor.png")
    cursor_canvas("unlock").save_png(out / "UnlockCursor.png")
    c = cursor_canvas("hammer")
    c.ring(16, 16, 13, 13, 2, RED)
    c.save_png(out / "HammerOverCursor.png")
    c = cursor_canvas("clone")
    c.ring(16, 16, 14, 13, 2, RED)
    c.save_png(out / "CloneOverCursor.png")
    for name, kind in TOOL_ICONS.items():
        cursor_canvas(kind).save_png(out / f"{name}.png")

# ---------------------------------------------------------------------------
# Sky JPEGs

def gradient_canvas(w, h, top, bottom):
    c = Canvas(w, h)
    for y in range(h):
        t = y / max(h - 1, 1)
        col = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
        c.rect(0, y, w, y + 1, col)
    return c

def make_sky():
    faces = {
        "null_plainsky512_up.jpg": ((120, 170, 230), (150, 190, 238)),
        "null_plainsky512_dn.jpg": ((110, 130, 165), (90, 105, 140)),
        "null_plainsky512_ft.jpg": ((105, 165, 235), (205, 225, 245)),
        "null_plainsky512_bk.jpg": ((105, 165, 235), (205, 225, 245)),
        "null_plainsky512_lf.jpg": ((100, 160, 232), (200, 222, 244)),
        "null_plainsky512_rt.jpg": ((100, 160, 232), (200, 222, 244)),
    }
    for name, (top, bottom) in faces.items():
        c = gradient_canvas(512, 512, top, bottom)
        write_jpeg(CONTENT / "Sky" / name, canvas_to_rows_rgb(c))
    # Environment sphere map: sky above, hazy ground below.
    c = Canvas(512, 256)
    for y in range(256):
        t = y / 255
        if t < 0.5:
            top, bot, u = (90, 150, 225), (180, 210, 240), t * 2
        else:
            top, bot, u = (180, 210, 240), (120, 125, 110), (t - 0.5) * 2
        col = tuple(int(top[i] + (bot[i] - top[i]) * u) for i in range(3)) + (255,)
        c.rect(0, y, 512, y + 1, col)
    write_jpeg(CONTENT / "Sky" / "skyspheremap.jpg", canvas_to_rows_rgb(c))
    # Celestial bodies (loaded by G3DSky / RbxSky).
    rng = random.Random(7)
    c = Canvas(256, 256)
    c.fill((0, 0, 0, 255))
    for y in range(256):
        for x in range(256):
            d = math.hypot(x - 128, y - 128)
            if d < 62:
                shade = 205 + int(rng.uniform(-18, 18) * (1 - d / 62))
                c.set(x, y, (shade, shade, shade - 8, 255))
    write_jpeg(CONTENT / "Sky" / "moon.jpg", canvas_to_rows_rgb(c))
    c = Canvas(256, 256)
    c.fill((0, 0, 0, 255))
    c.ellipse(128, 128, 62, 62, (255, 255, 255, 255))
    write_jpeg(CONTENT / "Sky" / "moon-alpha.jpg", canvas_to_rows_rgb(c))
    c = Canvas(256, 256)
    c.fill((0, 0, 0, 255))
    for y in range(256):
        for x in range(256):
            d = math.hypot(x - 128, y - 128) / 120
            if d < 1:
                v = max(0.0, 1 - d)
                c.set(x, y, (255, int(190 + 65 * v), int(90 + 140 * v), 255))
    write_jpeg(CONTENT / "Sky" / "sun.jpg", canvas_to_rows_rgb(c))
    c = Canvas(256, 256)
    c.fill((0, 0, 0, 255))
    for y in range(256):
        for x in range(256):
            d = math.hypot(x - 128, y - 128) / 120
            if d < 1:
                v = (1 - d) ** 2
                c.set(x, y, (int(255 * v), int(200 * v), int(120 * v), 255))
    write_jpeg(CONTENT / "Sky" / "lensflare.jpg", canvas_to_rows_rgb(c))
    c = Canvas(256, 256)
    c.fill((0, 0, 0, 255))
    for y in range(256):
        for x in range(256):
            dx, dy = x - 128, y - 128
            d = math.hypot(dx, dy)
            if d < 124:
                rays = 0.5 + 0.5 * math.sin(math.atan2(dy, dx) * 12)
                v = max(0.0, (1 - d / 124)) * (0.25 + 0.75 * rays)
                c.set(x, y, (int(255 * v), int(180 * v), int(80 * v), 255))
    write_jpeg(CONTENT / "Sky" / "sun-rays.jpg", canvas_to_rows_rgb(c))

# ---------------------------------------------------------------------------
# Stock sounds (synthesised)

def make_sounds():
    d = CONTENT / "Sounds"
    write_wav(d / "bass.wav", tone(140, 0.45, 0.85, decay=2.0, sweep=55))
    write_wav(d / "collide.wav", mix(noise(0.3, 0.8, decay=2.5, seed=3, smooth=0.7),
                                     tone(70, 0.3, 0.8, decay=2.5)))
    glass = noise(0.5, 0.5, decay=4.0, seed=4)
    for f in (3200, 4700, 6100):
        glass = mix(glass, tone(f, 0.4, 0.22, decay=5.0))
    write_wav(d / "glassbreak.wav", glass)
    write_wav(d / "switch.wav", mix(tone(1250, 0.07, 0.6, decay=6.0), noise(0.03, 0.7, decay=8.0, seed=5)))
    clicks = []
    for i in range(6):
        clicks += noise(0.02, 0.7, decay=1.0, seed=10 + i) + [0.0] * int(0.05 * SR)
    write_wav(d / "clickfast.wav", clicks)
    twang = []
    for i in range(int(0.35 * SR)):
        t = i / SR
        f = 300 + 700 * math.sin(2 * math.pi * 9 * t) * math.exp(-6 * t)
        twang.append(0.6 * math.exp(-4 * t) * math.sin(2 * math.pi * f * t))
    write_wav(d / "Rubber band sling shot.wav", twang)
    page = []
    rng = random.Random(6)
    last = 0.0
    for i in range(int(0.4 * SR)):
        t = i / (0.4 * SR)
        coeff = 0.55 + 0.4 * t
        last = last * coeff + rng.uniform(-1, 1) * (1 - coeff)
        page.append(0.55 * math.sin(math.pi * t) * last * 3)
    write_wav(d / "pageturn.wav", page)
    write_wav(d / "electronicpingshort.wav", tone(880, 0.28, 0.6, decay=3.0))
    write_wav(d / "snap.wav", noise(0.05, 0.85, decay=10.0, seed=7))
    write_wav(d / "splat.wav", noise(0.25, 0.75, decay=3.0, seed=8, smooth=0.92))
    write_wav(d / "SWITCH3.wav", mix(tone(900, 0.04, 0.5, decay=8.0), noise(0.03, 0.6, decay=8.0, seed=9)))
    write_wav(d / "flashbulb.wav", mix(tone(2400, 0.05, 0.4, decay=9.0), noise(0.02, 0.7, decay=10.0, seed=11)))
    swoosh = []
    rng = random.Random(12)
    last = 0.0
    for i in range(int(0.45 * SR)):
        t = i / (0.45 * SR)
        coeff = 0.25 + 0.7 * math.sin(math.pi * t)
        last = last * coeff + rng.uniform(-1, 1) * (1 - coeff)
        swoosh.append(0.6 * math.sin(math.pi * t) * last * 3)
    write_wav(d / "swoosh.wav", swoosh)
    write_wav(d / "victory.wav", seq([523.25, 659.25, 783.99, 1046.5], note_dur=0.16, gap=0.01))

# ---------------------------------------------------------------------------
# Fonts

# Original 5x7 bitmap glyphs (# = ink), defined for this project.
GLYPHS = {
 'A': [".###.","#...#","#...#","#####","#...#","#...#","#...#"],
 'B': ["####.","#...#","#...#","####.","#...#","#...#","####."],
 'C': [".####","#....","#....","#....","#....","#....",".####"],
 'D': ["###..","#..#.","#...#","#...#","#...#","#..#.","###.."],
 'E': ["#####","#....","#....","####.","#....","#....","#####"],
 'F': ["#####","#....","#....","####.","#....","#....","#...."],
 'G': [".####","#....","#....","#.###","#...#","#...#",".###."],
 'H': ["#...#","#...#","#...#","#####","#...#","#...#","#...#"],
 'I': [".###.","..#..","..#..","..#..","..#..","..#..",".###."],
 'J': ["..###","...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."],
 'K': ["#...#","#..#.","#.#..","##...","#.#..","#..#.","#...#"],
 'L': ["#....","#....","#....","#....","#....","#....","#####"],
 'M': ["#...#","##.##","#.#.#","#.#.#","#...#","#...#","#...#"],
 'N': ["#...#","##..#","##..#","#.###","#..##","#..##","#...#"],
 'O': [".###.","#...#","#...#","#...#","#...#","#...#",".###."],
 'P': ["####.","#...#","#...#","####.","#....","#....","#...."],
 'Q': [".###.","#...#","#...#","#...#","#.#.#","#..#.",".##.#"],
 'R': ["####.","#...#","#...#","####.","#.#..","#..#.","#...#"],
 'S': [".####","#....","#....",".###.","....#","....#","####."],
 'T': ["#####","..#..","..#..","..#..","..#..","..#..","..#.."],
 'U': ["#...#","#...#","#...#","#...#","#...#","#...#",".###."],
 'V': ["#...#","#...#","#...#","#...#","#...#",".#.#.","..#.."],
 'W': ["#...#","#...#","#...#","#.#.#","#.#.#","##.##","#...#"],
 'X': ["#...#",".#.#.","..#..","..#..","..#..",".#.#.","#...#"],
 'Y': ["#...#","#...#",".#.#.","..#..","..#..","..#..","..#.."],
 'Z': ["#####","....#","...#.","..#..",".#...","#....","#####"],
 'a': [".....",".....",".####","....#",".####","#...#",".####"],
 'b': ["#....","#....","####.","#...#","#...#","#...#","####."],
 'c': [".....",".....",".####","#....","#....","#....",".####"],
 'd': ["....#","....#",".####","#...#","#...#","#...#",".####"],
 'e': [".....",".....",".###.","#...#","#####","#....",".###."],
 'f': ["..##.",".#...","#####",".#...",".#...",".#...",".#..."],
 'g': [".....",".####","#...#","#...#",".####","....#",".###."],
 'h': ["#....","#....","####.","#...#","#...#","#...#","#...#"],
 'i': ["..#..",".....",".##..","..#..","..#..","..#..",".###."],
 'j': ["...#.",".....","..##.","...#.","...#.","...#.","##.#."],
 'k': ["#....","#....","#..#.","#.#..","##...","#.#..","#..#."],
 'l': [".##..","..#..","..#..","..#..","..#..","..#..",".###."],
 'm': [".....",".....","##.#.","#.#.#","#.#.#","#.#.#","#.#.#"],
 'n': [".....",".....","####.","#...#","#...#","#...#","#...#"],
 'o': [".....",".....",".###.","#...#","#...#","#...#",".###."],
 'p': [".....",".....","####.","#...#","####.","#....","#...."],
 'q': [".....",".....",".####","#...#",".####","....#","....#"],
 'r': [".....",".....","#.##.","##..#","#....","#....","#...."],
 's': [".....",".....",".####","#....",".###.","....#","####."],
 't': [".#...",".#...","####.",".#...",".#...",".#...","..##."],
 'u': [".....",".....","#...#","#...#","#...#","#..##",".##.#"],
 'v': [".....",".....","#...#","#...#","#...#",".#.#.","..#.."],
 'w': [".....",".....","#...#","#...#","#.#.#","#.#.#",".#.#."],
 'x': [".....",".....","#...#",".#.#.","..#..",".#.#.","#...#"],
 'y': [".....",".....","#...#","#...#",".####","....#",".###."],
 'z': [".....",".....","#####","...#.","..#..",".#...","#####"],
 '0': [".###.","#...#","#..##","#.#.#","##..#","#...#",".###."],
 '1': ["..#..",".##..","..#..","..#..","..#..","..#..",".###."],
 '2': [".###.","#...#","....#","...#.","..#..",".#...","#####"],
 '3': [".###.","#...#","....#","..##.","....#","#...#",".###."],
 '4': ["...#.","..##.",".#.#.","#..#.","#####","...#.","...#."],
 '5': ["#####","#....","####.","....#","....#","#...#",".###."],
 '6': [".###.","#....","#....","####.","#...#","#...#",".###."],
 '7': ["#####","....#","...#.","..#..",".#...",".#...",".#..."],
 '8': [".###.","#...#","#...#",".###.","#...#","#...#",".###."],
 '9': [".###.","#...#","#...#",".####","....#","....#",".###."],
 '!': ["..#..","..#..","..#..","..#..","..#..",".....","..#.."],
 '?': [".###.","#...#","....#","...#.","..#..",".....","..#.."],
 '.': [".....",".....",".....",".....",".....",".##..",".##.."],
 ',': [".....",".....",".....",".....",".##..",".##..",".#..."],
 ':': [".....",".##..",".##..",".....",".##..",".##..","....."],
 ';': [".....",".##..",".##..",".....",".##..",".##..",".#..."],
 "'": ["..#..","..#..",".#...",".....",".....",".....","....."],
 '"': [".#.#.",".#.#.",".#.#.",".....",".....",".....","....."],
 '-': [".....",".....",".....",".###.",".....",".....","....."],
 '_': [".....",".....",".....",".....",".....",".....","#####"],
 '(': ["...#.","..#..",".#...",".#...",".#...","..#..","...#."],
 ')': [".#...","..#..","...#.","...#.","...#.","..#..",".#..."],
 '[': [".###.",".#...",".#...",".#...",".#...",".#...",".###."],
 ']': [".###.","...#.","...#.","...#.","...#.","...#.",".###."],
 '/': ["....#","...#.","...#.","..#..",".#...",".#...","#...."],
 '\\': ["#....",".#...",".#...","..#..","...#.","...#.","....#"],
 '@': [".###.","#...#","#.###","#.#.#","#.###","#....",".###."],
 '#': [".#.#.",".#.#.","#####",".#.#.","#####",".#.#.",".#.#."],
 '$': ["..#..",".####","#.#..",".###.","..#.#","####.","..#.."],
 '%': ["##..#","##.#.","....#","...#.","..#..",".#...","#..##"],
 '^': ["..#..",".#.#.","#...#",".....",".....",".....","....."],
 '&': [".#...","#.#..","#.#..",".#...","#.#.#","#..#.",".##.#"],
 '*': [".....",".#.#.","..#..","#####","..#..",".#.#.","....."],
 '+': [".....","..#..","..#..",".###.","..#..","..#..","....."],
 '=': [".....",".....","#####",".....","#####",".....","....."],
 '<': ["...#.","..#..",".#...","#....",".#...","..#..","...#."],
 '>': [".#...","..#..","...#.","....#","...#.","..#..",".#..."],
 '|': ["..#..","..#..","..#..","..#..","..#..","..#..","..#.."],
 '~': [".....",".....",".##.#","#..##",".....",".....","....."],
 '`': ["..#..","..#..",".#...",".....",".....",".....","....."],
}

def make_font():
    cell = 16
    tex_w = cell * 16          # read back as charWidth = texWidth/16
    width, height = tex_w, cell * 8
    atlas = bytearray(width * height)
    widths = []
    for code in range(128):
        ch = chr(code)
        glyph = GLYPHS.get(ch)
        advance = 8 if ch == " " else 12
        if glyph:
            ink_cols = [any(row[x] == "#" for row in glyph) for x in range(5)]
            advance = 0
            for x in range(5):
                advance += 2
                if ink_cols[x]:
                    advance += 2
            advance += 2
            advance = max(4, min(cell, advance))
            row0, col0 = code >> 4, code & 15
            for gy in range(7):
                for gx in range(5):
                    if glyph[gy][gx] != "#":
                        continue
                    for dy in range(2):
                        for dx in range(2):
                            x = col0 * cell + 2 + gx * 2 + dx
                            y = row0 * cell + 2 + gy * 2 + dy
                            atlas[y * width + x] = 255
        widths.append(advance)
    out = bytearray()
    out += struct.pack("<i", 1)
    out += struct.pack("<128H", *widths)
    out += struct.pack("<HH", 14, tex_w)   # baseline, texWidth
    out += atlas
    p = CONTENT / "fonts" / "comics.fnt"
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(bytes(out))

PROFANITY = """\
ass
asshole
bastard
bitch
bullshit
cock
cuda
cunt
damn
dick
dildo
dyke
fag
faggot
fuck
fucker
fucking
goddamn
hell
homo
jerk
kike
nigger
nigga
penis
piss
porn
pussy
sex
shit
slut
tits
twat
vagina
whore
""".splitlines()

def make_wordlist_and_safechat():
    d = CONTENT / "fonts"
    d.mkdir(parents=True, exist_ok=True)
    (d / "diogenes.fnt").write_text("\n".join(PROFANITY) + "\n", encoding="utf-8")
    tree = [
        ("Hello!", [("How are you?", []), ("Nice to meet you.", []), ("Good game!", [])]),
        ("Thanks!", [("Thank you very much.", []), ("No problem.", [])]),
        ("Sorry.", [("Oops, my mistake.", []), ("Sorry about that.", [])]),
        ("Follow me!", [("This way.", []), ("Over here.", [])]),
        ("Watch out!", [("Behind you!", []), ("Look out below!", [])]),
        ("Goodbye!", [("See you later.", []), ("Bye for now!", [])]),
    ]
    def emit(nodes, depth, lines):
        for text, kids in nodes:
            pad = "  " * depth
            if kids:
                lines.append(f"{pad}<utterance>{escape(text)}")
                emit(kids, depth + 1, lines)
                lines.append(f"{pad}</utterance>")
            else:
                lines.append(f"{pad}<utterance>{escape(text)}</utterance>")
    lines = ["<SafeChat>"]
    emit(tree, 1, lines)
    lines.append("</SafeChat>")
    (d / "safechat.xml").write_text("\n".join(lines) + "\n", encoding="utf-8")

# ---------------------------------------------------------------------------
# LDraw colour/part map (fonts\\LDraw2RobloxMap.xml)

LDRAW_COLORS = [
    (0, "Black", 26), (1, "Blue", 23), (2, "Green", 28), (3, "Dark Turquoise", 107),
    (4, "Red", 21), (5, "Magenta", 22), (6, "Brown", 25), (7, "Light Gray", 2),
    (8, "Dark Gray", 27), (9, "Light Blue", 45), (10, "Bright Green", 37),
    (14, "Yellow", 24), (15, "White", 1), (19, "Tan", 5),
]
# (ldraw filename, description, shape, form_factor, size, y_offset)
LDRAW_PARTS = [
    ("3001.dat", "Brick 2 x 4", "block", "brick", "4, 1.2, 2", "0.6"),
    ("3003.dat", "Brick 2 x 2", "block", "brick", "2, 1.2, 2", "0.6"),
    ("3004.dat", "Brick 2 x 1", "block", "brick", "1, 1.2, 2", "0.6"),
    ("3010.dat", "Brick 1 x 4", "block", "brick", "4, 1.2, 1", "0.6"),
    ("3622.dat", "Brick 1 x 3", "block", "brick", "3, 1.2, 1", "0.6"),
    ("3005.dat", "Brick 1 x 1", "block", "brick", "1, 1.2, 1", "0.6"),
    ("3020.dat", "Plate 2 x 4", "block", "brick", "4, 0.4, 2", "0.2"),
    ("3021.dat", "Plate 2 x 3", "block", "brick", "3, 0.4, 2", "0.2"),
    ("3022.dat", "Plate 2 x 2", "block", "brick", "2, 0.4, 2", "0.2"),
    ("3023.dat", "Plate 1 x 2", "block", "brick", "2, 0.4, 1", "0.2"),
    ("3024.dat", "Plate 1 x 1", "block", "brick", "1, 0.4, 1", "0.2"),
    ("3710.dat", "Plate 1 x 4", "block", "brick", "4, 0.4, 1", "0.2"),
]

def make_ldraw_map():
    lines = ["<LDraw2RobloxMap>", "  <schema_version>1</schema_version>", "  <color_map>"]
    for code, name, target in LDRAW_COLORS:
        lines.append("    <color>")
        lines.append(f"      <name>{escape(name)}</name>")
        lines.append(f"      <ldraw_code>{code}</ldraw_code>")
        lines.append(f"      <roblox_code>{target}</roblox_code>")
        lines.append("    </color>")
    lines.append("  </color_map>")
    lines.append("  <part_map>")
    for fname, desc, shape, ff, size, yoff in LDRAW_PARTS:
        lines.append("    <part>")
        lines.append(f"      <name>{escape(desc)}</name>")
        lines.append(f"      <description>{escape(desc)}</description>")
        lines.append(f"      <ldraw_filename>{escape(fname)}</ldraw_filename>")
        lines.append("      <mapping_fidelity>close</mapping_fidelity>")
        lines.append("      <roblox_part>")
        lines.append(f"        <shape>{shape}</shape>")
        lines.append(f"        <form_factor>{ff}</form_factor>")
        lines.append(f"        <size_vect3>{escape(size)}</size_vect3>")
        lines.append(f"        <y_offset>{yoff}</y_offset>")
        lines.append("      </roblox_part>")
        lines.append("    </part>")
    lines.append("  </part_map>")
    lines.append("</LDraw2RobloxMap>")
    (CONTENT / "fonts" / "LDraw2RobloxMap.xml").write_text("\n".join(lines) + "\n", encoding="utf-8")

# ---------------------------------------------------------------------------
# RBXM models (Roblox XML schema v4, as read by SerializerV2)

def _num(v):
    return ("%g" % v)

def prop_string(name, text):
    return f'<string name="{name}">{escape(str(text))}</string>'

def prop_float(name, v):
    return f'<float name="{name}">{_num(v)}</float>'

def prop_bool(name, v):
    return f'<bool name="{name}">{"true" if v else "false"}</bool>'

def prop_int(name, v, tag="int"):
    return f'<{tag} name="{name}">{int(v)}</{tag}>'

def prop_enum(name, text, tag):
    return f'<{tag} name="{name}">{escape(text)}</{tag}>'

def prop_vector3(name, v):
    return (f'<Vector3 name="{name}"><X>{_num(v[0])}</X><Y>{_num(v[1])}</Y>'
            f'<Z>{_num(v[2])}</Z></Vector3>')

def prop_cframe(name, pos, rot=((1, 0, 0), (0, 1, 0), (0, 0, 1))):
    vals = "".join(f"<R{r}{c}>{_num(rot[r][c])}</R{r}{c}>" for r in range(3) for c in range(3))
    return (f'<CoordinateFrame name="{name}"><X>{_num(pos[0])}</X><Y>{_num(pos[1])}</Y>'
            f'<Z>{_num(pos[2])}</Z>{vals}</CoordinateFrame>')

def prop_content(name, url):
    return f'<Content name="{name}"><url>{escape(url)}</url></Content>'

def item(cls, name, props=(), children=()):
    lines = [f'<Item class="{cls}">', "  <Properties>", f'    {prop_string("Name", name)}']
    lines += [f"    {p}" for p in props]
    lines.append("  </Properties>")
    for ch in children:
        lines += ["  " + ln for ln in ch.splitlines()]
    lines.append("</Item>")
    return "\n".join(lines)

def document(items):
    body = "\n".join("\n".join("  " + ln for ln in it.splitlines()) for it in items)
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<roblox xmlns:xmime="http://www.w3.org/2005/05/xmlmime" '
            'xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" '
            'xsi:noNamespaceSchemaLocation="http://www.roblox.com/roblox.xsd" version="4">\n'
            + body + "\n</roblox>\n")

def part_props(size, brick_color, pos, shape="Block", anchored=False, can_collide=True):
    return [
        prop_cframe("CFrame", pos),
        prop_vector3("size", size),
        prop_int("BrickColor", brick_color),
        prop_enum("shape", shape, "PartType"),
        prop_float("Transparency", 0),
        prop_float("Reflectance", 0),
        prop_bool("Anchored", anchored),
        prop_bool("CanCollide", can_collide),
        prop_bool("Locked", False),
    ]

def special_mesh(mesh_type):
    return item("SpecialMesh", "SpecialMesh", [
        prop_enum("MeshType", mesh_type, "MeshType"),
        prop_vector3("Scale", (1, 1, 1)),
    ])

ANIMATE_SCRIPT = """\
local character = script.Parent
if not character then return end
local humanoid = character:FindFirstChild("Humanoid")
local torso = character:FindFirstChild("Torso")
if not humanoid or not torso then return end
local joints = {}
for _, jointName in ipairs({"Right Shoulder", "Left Shoulder", "Right Hip", "Left Hip", "Neck"}) do
    local joint = torso:FindFirstChild(jointName)
    if joint then joints[jointName] = joint end
end
local baseC0 = {}
for jointName, joint in pairs(joints) do baseC0[jointName] = joint.C0 end
local function findSound(soundName)
    local sound = character:FindFirstChild(soundName)
    if sound then return sound end
    return nil
end
local jumpSound = findSound("Jump")
local stepSound = findSound("Step")
local speed = 0
local jumping = false
local falling = false
humanoid.Running:connect(function(newSpeed) speed = newSpeed or 0 end)
humanoid.Jumping:connect(function(active)
    jumping = active and true or false
    if active and jumpSound then jumpSound:Play() end
end)
humanoid.FreeFalling:connect(function(active) falling = active and true or false end)
local function setPose(jointName, angleX, angleZ)
    local joint = joints[jointName]
    if joint and baseC0[jointName] then
        joint.C0 = baseC0[jointName] * CFrame.fromEulerAnglesXYZ(angleX or 0, 0, angleZ or 0)
    end
end
local phase = 0
local lastStepPhase = 0
while character.Parent do
    wait(0.03)
    local moving = speed > 0.5 and not jumping and not falling
    local swing = 0
    if moving then
        phase = phase + 0.03 * speed * 1.4
        swing = math.sin(phase) * 0.85
        if phase - lastStepPhase >= math.pi then
            lastStepPhase = phase
            if stepSound then stepSound:Play() end
        end
    end
    if humanoid.Sit then
        setPose("Right Hip", -1.57, 0)
        setPose("Left Hip", -1.57, 0)
        setPose("Right Shoulder", 0, 0)
        setPose("Left Shoulder", 0, 0)
    elseif jumping then
        setPose("Right Shoulder", -2.4, 0.3)
        setPose("Left Shoulder", -2.4, -0.3)
        setPose("Right Hip", 0.5, 0)
        setPose("Left Hip", 0.3, 0)
    elseif falling then
        setPose("Right Shoulder", -0.4, 0.9)
        setPose("Left Shoulder", -0.4, -0.9)
        setPose("Right Hip", 0.2, 0)
        setPose("Left Hip", 0.2, 0)
    else
        setPose("Right Shoulder", swing, 0)
        setPose("Left Shoulder", -swing, 0)
        setPose("Right Hip", -swing, 0)
        setPose("Left Hip", swing, 0)
    end
    setPose("Neck", moving and math.sin(phase * 2) * 0.06 or 0, 0)
end
"""

HEALTH_SCRIPT = """\
local character = script.Parent
if not character then return end
local humanoid = character:FindFirstChild("Humanoid")
if not humanoid then return end
while character.Parent do
    wait(1)
    if humanoid.Health > 0 and humanoid.Health < humanoid.MaxHealth then
        humanoid.Health = math.min(humanoid.MaxHealth, humanoid.Health + 2)
    end
end
"""

ROCKET_SCRIPT = """\
local part = script.Parent
if not part then return end
wait()
local mover = part:FindFirstChild("BodyVelocity")
if mover then
    mover.velocity = part.CFrame.lookVector * 55
end
local exploded = false
part.Touched:connect(function(hit)
    if exploded then return end
    exploded = true
    local explosion = Instance.new("Explosion")
    explosion.BlastRadius = 10
    explosion.Position = part.Position
    explosion.Parent = part.Parent
    part:Remove()
end)
"""

def script_item(name, source):
    return item("Script", name, [prop_string("Source", source.rstrip("\n")), prop_bool("Disabled", False)])

def make_character():
    face = item("Decal", "Decal", [
        prop_enum("Face", "Front", "NormalId"),
        prop_content("Texture", "rbxasset://textures/face.png"),
        prop_float("Specular", 0),
        prop_float("Shiny", 20),
    ])
    bright_yellow = 24
    bright_blue = 23
    yellowish_green = 119
    head = item("Part", "Head",
                part_props((1.2, 1.2, 1.2), bright_yellow, (0, 1.5, 0)),
                [special_mesh("Head"), face])
    torso = item("Part", "Torso",
                 part_props((2, 2, 1), bright_blue, (0, 0, 0)),
                 [special_mesh("Torso")])
    right_arm = item("Part", "Right Arm", part_props((1, 2, 1), bright_yellow, (1.5, 0, 0)))
    left_arm = item("Part", "Left Arm", part_props((1, 2, 1), bright_yellow, (-1.5, 0, 0)))
    right_leg = item("Part", "Right Leg", part_props((1, 2, 1), yellowish_green, (0.5, -2, 0)))
    left_leg = item("Part", "Left Leg", part_props((1, 2, 1), yellowish_green, (-0.5, -2, 0)))
    humanoid = item("Humanoid", "Humanoid", [
        prop_float("Health", 100), prop_float("MaxHealth", 100),
    ])
    model = item("Model", "Character", [], [head, torso, right_arm, left_arm, right_leg, left_leg, humanoid])
    (CONTENT / "fonts" / "character.rbxm").write_text(document([model]), encoding="utf-8")

def make_humanoid_extras():
    def sound(name, url):
        return item("Sound", name, [
            prop_content("SoundId", url),
            prop_float("Volume", 0.6),
            prop_int("PlayCount", 0),
            prop_bool("Looped", False),
        ])
    sounds = [
        sound("Jump", "rbxasset://sounds/swoosh.wav"),
        sound("Step", "rbxasset://sounds/SWITCH3.wav"),
        sound("Land", "rbxasset://sounds/collide.wav"),
    ]
    (CONTENT / "fonts" / "humanoidSound.rbxm").write_text(document(sounds), encoding="utf-8")
    health = script_item("Health", HEALTH_SCRIPT)
    (CONTENT / "fonts" / "humanoidHealth.rbxm").write_text(document([health]), encoding="utf-8")
    animate = script_item("Animate", ANIMATE_SCRIPT)
    (CONTENT / "fonts" / "humanoidAnimate.rbxm").write_text(document([animate]), encoding="utf-8")

def make_projectiles():
    pellet = item("Part", "Pellet", part_props((0.5, 0.5, 0.5), 26, (0, 0, 0), shape="Ball"))
    (CONTENT / "fonts" / "SlingshotPellet.rbxm").write_text(document([pellet]), encoding="utf-8")
    mover = item("BodyVelocity", "BodyVelocity", [
        prop_float("P", 1250),
        prop_vector3("maxForce", (40000, 40000, 40000)),
    ])
    rocket_script = script_item("Rocket", ROCKET_SCRIPT)
    # Cylinder parts run along X; size = length, diameter, diameter.
    rocket = item("Part", "Rocket",
                  part_props((2.4, 1, 1), 21, (0, 0, 0), shape="Cylinder"), [mover, rocket_script])
    (CONTENT / "fonts" / "Rocket.rbxm").write_text(document([rocket]), encoding="utf-8")

# ---------------------------------------------------------------------------
# Application icons (Client/win/res/icon_*.ico), original brick motif

def make_icon_canvas(hue):
    s = 256
    c = Canvas(s, s)
    c.fill((0, 0, 0, 0))
    c.rect(28, 84, 228, 212, (0, 0, 0, 255))
    c.rect(32, 88, 224, 208, hue + (255,))
    for cx in (80, 176):
        c.ellipse(cx, 84, 34, 20, (0, 0, 0, 255))
        c.ellipse(cx, 82, 30, 17, tuple(min(255, v + 40) for v in hue) + (255,))
    c.ellipse(128, 148, 34, 34, (255, 255, 255, 255))
    c.ellipse(128, 148, 24, 24, hue + (255,))
    return c

def icon_png(canvas, size):
    rows = []
    for y in range(size):
        row = bytearray()
        for x in range(size):
            row += bytes(canvas.get(x * canvas.w // size, y * canvas.h // size))
        rows.append(row)
    return png_bytes(rows, 6)

def write_ico(path, canvas, sizes):
    entries = []
    payloads = []
    offset = 6 + 16 * len(sizes)
    for size in sizes:
        data = icon_png(canvas, size)
        payloads.append(data)
        entries.append(struct.pack("<BBBBHHII", size if size < 256 else 0,
                                   size if size < 256 else 0, 0, 0, 1, 32, len(data), offset))
        offset += len(data)
    out = struct.pack("<HHH", 0, 1, len(sizes)) + b"".join(entries) + b"".join(payloads)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(out)

def make_icons():
    write_ico(RES / "icon_128.ico", make_icon_canvas((196, 40, 28)), [16, 32, 48, 256])
    write_ico(RES / "icon_129.ico", make_icon_canvas((35, 90, 180)), [16, 32, 48, 256])
    write_ico(RES / "icon_185.ico", make_icon_canvas((120, 120, 120)), [16, 32, 48])

# ---------------------------------------------------------------------------
# Validation (--check) and driver

def jpeg_size(path):
    data = path.read_bytes()
    if data[:2] != b"\xff\xd8" or data[-2:] != b"\xff\xd9":
        raise ValueError(f"{path}: bad JPEG markers")
    i = 2
    while i < len(data) - 1:
        if data[i] != 0xFF:
            i += 1
            continue
        marker = data[i + 1]
        if marker in (0xD8, 0xD9) or 0xD0 <= marker <= 0xD7:
            i += 2
            continue
        ln = struct.unpack(">H", data[i + 2:i + 4])[0]
        if marker == 0xC0:
            h, w = struct.unpack(">HH", data[i + 5:i + 9])
            return w, h
        i += 2 + ln
    raise ValueError(f"{path}: no SOF0")

def png_size(path):
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: bad PNG signature")
    w, h = struct.unpack(">II", data[16:24])
    return w, h

REQUIRED = [
    "textures/surfaces.png", "textures/SurfacesStrip.png", "textures/JohnTex.png",
    "textures/explosion.png", "textures/face.png",
    "textures/ArrowCursor.png", "textures/ArrowFarCursor.png", "textures/DragCursor.png",
    "textures/ResizeCursor.png", "textures/AnchorCursor.png", "textures/UnAnchorCursor.png",
    "textures/LockCursor.png", "textures/UnlockCursor.png", "textures/GunCursor.png",
    "textures/GunWaitCursor.png", "textures/HammerCursor.png", "textures/HammerOverCursor.png",
    "textures/CloneCursor.png", "textures/CloneOverCursor.png",
    "textures/GameTool.png", "textures/Grab.png", "textures/Clone.png", "textures/Hammer.png",
    "textures/Slingshot.png", "textures/Rocket.png", "textures/Laser.png", "textures/Script.png",
    "Sky/null_plainsky512_up.jpg", "Sky/null_plainsky512_lf.jpg", "Sky/null_plainsky512_rt.jpg",
    "Sky/null_plainsky512_bk.jpg", "Sky/null_plainsky512_ft.jpg", "Sky/null_plainsky512_dn.jpg",
    "Sky/skyspheremap.jpg", "Sky/moon.jpg", "Sky/moon-alpha.jpg", "Sky/sun.jpg",
    "Sky/lensflare.jpg", "Sky/sun-rays.jpg",
    "Sounds/bass.wav", "Sounds/collide.wav", "Sounds/glassbreak.wav", "Sounds/switch.wav",
    "Sounds/clickfast.wav", "Sounds/Rubber band sling shot.wav", "Sounds/pageturn.wav",
    "Sounds/electronicpingshort.wav", "Sounds/snap.wav", "Sounds/splat.wav",
    "Sounds/SWITCH3.wav", "Sounds/flashbulb.wav", "Sounds/swoosh.wav", "Sounds/victory.wav",
    "fonts/comics.fnt", "fonts/diogenes.fnt", "fonts/safechat.xml", "fonts/LDraw2RobloxMap.xml",
    "fonts/character.rbxm", "fonts/humanoidSound.rbxm", "fonts/humanoidHealth.rbxm",
    "fonts/humanoidAnimate.rbxm", "fonts/SlingshotPellet.rbxm", "fonts/Rocket.rbxm",
]

def find_case_insensitive(rel):
    parts = rel.replace("\\", "/").split("/")
    cur = CONTENT
    for part in parts:
        if not cur.is_dir():
            return None
        match = None
        for entry in cur.iterdir():
            if entry.name.lower() == part.lower():
                match = entry
                break
        if match is None:
            return None
        cur = match
    return cur

def check():
    errors = []
    for rel in REQUIRED:
        p = find_case_insensitive(rel)
        if p is None or not p.is_file() or p.stat().st_size == 0:
            errors.append(f"missing {rel}")
            continue
        if rel.endswith(".png"):
            try:
                w, h = png_size(p)
                expected = {"textures/surfaces.png": (1024, 768),
                            "textures/surfacesstrip.png": (32, 768)}.get(rel.lower())
                if expected and (w, h) != expected:
                    errors.append(f"{rel}: size {(w, h)} != {expected}")
                data = p.read_bytes()
                if b"IDAT" not in data or b"IEND" not in data:
                    errors.append(f"{rel}: missing PNG chunks")
            except Exception as e:
                errors.append(str(e))
        elif rel.endswith(".jpg"):
            try:
                jpeg_size(p)
            except Exception as e:
                errors.append(str(e))
        elif rel.endswith(".wav"):
            with wave.open(str(p), "rb") as wf:
                if wf.getnframes() == 0 or wf.getnchannels() != 1:
                    errors.append(f"{rel}: bad WAV")
        elif rel.endswith(".xml") or rel.endswith(".rbxm"):
            try:
                root = ElementTree.parse(p).getroot()
                if rel.endswith(".rbxm") and root.tag != "roblox":
                    errors.append(f"{rel}: root tag is {root.tag}")
            except Exception as e:
                errors.append(f"{rel}: XML error {e}")
    # Font file size must match G3DFont's expected layout.
    font = find_case_insensitive("fonts/comics.fnt")
    if font:
        data = font.read_bytes()
        ver, = struct.unpack_from("<i", data, 0)
        tex_w, = struct.unpack_from("<H", data, 4 + 128 * 2 + 2)
        cell = tex_w // 16
        expect = 4 + 128 * 2 + 4 + (cell * 16) * (cell * 8)
        if ver != 1 or len(data) != expect:
            errors.append(f"comics.fnt: ver={ver} size={len(data)} expected {expect}")
    # Character model must contain the six body parts and a Humanoid.
    char = find_case_insensitive("fonts/character.rbxm")
    if char:
        text = char.read_text(encoding="utf-8")
        for needle in ('class="Model"', 'class="Humanoid"', ">Head<", ">Torso<", ">Right Arm<",
                       ">Left Arm<", ">Right Leg<", ">Left Leg<"):
            if needle not in text:
                errors.append(f"character.rbxm: missing {needle}")
        # The (intentionally simple) text parser cannot cope with a raw
        # '<' inside script text; scripts ride in the other models.
    for rel in ("fonts/humanoidAnimate.rbxm", "fonts/humanoidHealth.rbxm", "fonts/Rocket.rbxm"):
        p = find_case_insensitive(rel)
        if p and "<string name=\"Source\">" not in p.read_text(encoding="utf-8"):
            errors.append(f"{rel}: missing Script Source")
    if errors:
        print("CHECK FAILED:")
        for e in errors:
            print(" -", e)
        return 1
    print(f"check ok: {len(REQUIRED)} required assets present and well-formed")
    return 0

def generate():
    (CONTENT / "fonts").mkdir(parents=True, exist_ok=True)
    make_surfaces()
    make_explosion_and_face()
    make_cursors_icons()
    make_sky()
    make_sounds()
    make_font()
    make_wordlist_and_safechat()
    make_ldraw_map()
    make_character()
    make_humanoid_extras()
    make_projectiles()
    make_icons()
    print(f"wrote {len(REQUIRED)} assets under {CONTENT} (+ app icons under {RES})")

if __name__ == "__main__":
    if "--check" in sys.argv:
        sys.exit(check())
    generate()
    sys.exit(check())
