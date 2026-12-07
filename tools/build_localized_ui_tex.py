#!/usr/bin/env python3
"""
Thousand Arms PC — Localized In-Game Graphical UI Sprite & Title Pack Generator
===============================================================================
1. Generates localized Russian (`assets/ui_tex_ru/*.tex`) and Ukrainian
   (`assets/ui_tex_uk/*.tex`) `.TEX` sheets from legal Disc 1:
   - `status_emb.tex` (Memory Card FileNo/SLOT/Empty File, Camp/Status/Config
     stone buttons, EXP./LV/Stats, Confirm/Cancel prompts, 14 Chapter titles)
   - `togaki.tex` (Black-screen narration & location cards across Disc 1 & 2)
   - `btrslt_emb.tex` (Battle result Field/Time/Character names)
   - `gameover_emb.tex` (GAME OVER)
   - `font.tex` (Now Loading, PAUSE, Front, Back, O/X ACTION, COIN)
   - `taitoru.tex` (Controller help screen labels)
   - `prikura2.tex` (PRINT CLUB)
2. Generates `assets/title_pc_pack_{en,ru,uk}.bin` for the animated
   `Thousand Arms PC` + `by Santolege (2026\\2027)` Title Screen logo and
   unified `Georgia Bold` menu items (`PRESS START`, `START`, `CONTINUE`,
   `EXIT GAME`) in EN, RU, and UK.
"""
from __future__ import annotations
import ctypes
from ctypes import wintypes
import pathlib, struct, sys
from PIL import Image

PROJECT_ROOT = pathlib.Path(r"C:\Users\santo\.gemini\antigravity\scratch\ThousandArmsPC")
LOGO_JPG_PATH = pathlib.Path(r"C:\Users\santo\.gemini\antigravity\brain\9d136a4a-16c4-4069-996e-c7607e2519b3\.user_uploaded\media_1795977857200_d2ce0c8e.jpg")
SCRATCH_DIR = pathlib.Path(r"C:\Users\santo\.gemini\antigravity\brain\9d136a4a-16c4-4069-996e-c7607e2519b3\scratch")

sys.path.insert(0, str(PROJECT_ROOT / "tools"))
from export_thousand_arms_text import PsxIsoReader, parse_cue_first_bin, fnv1a_64

# ---------------------------------------------------------------------------
# Crisp Pixel-Art Font (5x7 / 4x7 / 3x7 proportional) for 8..16px PS1 UI sprites
# Note: All standard uppercase letters (including 'Й' and 'Є') sit on rows 0..5
# so baselines align to the exact pixel; '.' is a crisp 1px dot on row 5!
# ---------------------------------------------------------------------------
PX_FONT_7 = {
    ' ': [""] * 7,
    '.': ["", "", "", "", "", "#", ""],
    ',': ["", "", "", "", "", "#", ".#"],
    ':': ["", "#", "", "", "", "#", ""],
    '!': ["#", "#", "#", "#", "", "#", ""],
    '?': [".##.", "#..#", "...#", "..#.", "", "..#.", ""],
    '-': ["", "", "", "###", "", "", ""],
    '~': ["", "", ".#.#", "#.#.", "", "", ""],
    '/': ["...#", "..#.", "..#.", ".#..", ".#..", "#...", ""],
    '\'': ["#", "#", "", "", "", "", ""],
    '№': ["#.#.##", "###.##", "#.###.", "#.#...", "#.#.##", "", ""],
    '0': [".##.", "#..#", "#.##", "##.#", "#..#", ".##.", ""],
    '1': [".#.", "##.", ".#.", ".#.", ".#.", "###", ""],
    '2': [".##.", "#..#", "...#", "..#.", ".#..", "####", ""],
    '3': ["###.", "...#", ".##.", "...#", "#..#", ".##.", ""],
    '4': ["..#.", ".##.", "#.#.", "####", "..#.", "..#.", ""],
    '5': ["####", "#...", "###.", "...#", "#..#", ".##.", ""],
    '6': [".##.", "#...", "###.", "#..#", "#..#", ".##.", ""],
    '7': ["####", "...#", "..#.", ".#..", ".#..", ".#..", ""],
    '8': [".##.", "#..#", ".##.", "#..#", "#..#", ".##.", ""],
    '9': [".##.", "#..#", ".###", "...#", "#..#", ".##.", ""],
    'S': [".###", "#...", ".##.", "...#", "...#", "###.", ""],
    'T': ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", ""],
    'A': [".##.", "#..#", "#..#", "####", "#..#", "#..#", ""],
    'R': ["###.", "#..#", "###.", "#.#.", "#..#", "#..#", ""],
    # Russian & Ukrainian Uppercase (consistent baseline at row 5)
    'А': [".##.", "#..#", "#..#", "####", "#..#", "#..#", ""],
    'Б': ["####", "#...", "###.", "#..#", "#..#", "###.", ""],
    'В': ["###.", "#..#", "###.", "#..#", "#..#", "###.", ""],
    'Г': ["####", "#...", "#...", "#...", "#...", "#...", ""],
    'Ґ': ["####", "#..#", "#...", "#...", "#...", "#...", ""],
    'Д': [".##.", ".#.#", ".#.#", ".#.#", ".#.#", "#####", "#...#"],
    'Е': ["####", "#...", "###.", "#...", "#...", "####", ""],
    'Ё': ["#.#.", "####", "#...", "###.", "#...", "####", ""],
    'Є': [".###", "#...", "###.", "#...", "#...", ".###", ""],
    'Ж': ["#.#.#", "#.#.#", ".###.", "#.#.#", "#.#.#", "#.#.#", ""],
    'З': [".##.", "#..#", "..#.", "...#", "#..#", ".##.", ""],
    'И': ["#..#", "#.##", "##.#", "#..#", "#..#", "#..#", ""],
    'Й': [".##.", "#..#", "#.##", "##.#", "#..#", "#..#", ""],
    'І': ["###", ".#.", ".#.", ".#.", ".#.", "###", ""],
    'Ї': ["#.#", "###", ".#.", ".#.", ".#.", "###", ""],
    'К': ["#..#", "#.#.", "##..", "#.#.", "#..#", "#..#", ""],
    'Л': [".###", ".#.#", ".#.#", ".#.#", "#..#", "#..#", ""],
    'М': ["#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#", ""],
    'Н': ["#..#", "#..#", "####", "#..#", "#..#", "#..#", ""],
    'О': [".##.", "#..#", "#..#", "#..#", "#..#", ".##.", ""],
    'П': ["####", "#..#", "#..#", "#..#", "#..#", "#..#", ""],
    'Р': ["###.", "#..#", "###.", "#...", "#...", "#...", ""],
    'С': [".###", "#...", "#...", "#...", "#...", ".###", ""],
    'Т': ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", ""],
    'У': ["#..#", "#..#", ".###", "...#", "#..#", ".##.", ""],
    'Ф': [".###.", "#.#.#", "#.#.#", ".###.", "..#..", "..#..", ""],
    'Х': ["#..#", ".##.", ".##.", ".##.", "#..#", "#..#", ""],
    'Ц': ["#..#.", "#..#.", "#..#.", "#..#.", "#..#.", "#####", "....#"],
    'Ч': ["#..#", "#..#", ".###", "...#", "...#", "...#", ""],
    'Ш': ["#.#.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "#####", ""],
    'Щ': ["#.#.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "######", ".....#"],
    'Ъ': ["##..", ".#..", ".##.", ".#.#", ".#.#", ".##.", ""],
    'Ы': ["#...#", "#...#", "###.#", "#.#.#", "#.#.#", "###.#", ""],
    'Ь': ["#...", "#...", "###.", "#..#", "#..#", "###.", ""],
    'Э': [".##.", "#..#", "..##", "...#", "#..#", ".##.", ""],
    'Ю': ["#.##.", "#.#.#", "###.#", "#.#.#", "#.#.#", "#.##.", ""],
    'Я': [".###", "#..#", ".###", ".#.#", "#..#", "#..#", ""],
    # Lowercase (consistent baseline at row 5)
    'а': ["", ".###", "...#", ".###", "#..#", ".###", ""],
    'б': [".###", "#...", "###.", "#..#", "#..#", ".##.", ""],
    'в': ["", "###.", "#..#", "###.", "#..#", "###.", ""],
    'г': ["", "###.", "#...", "#...", "#...", "#...", ""],
    'ґ': [".#.#", "###.", "#...", "#...", "#...", "#...", ""],
    'д': ["", ".##.", ".#.#", ".#.#", ".#.#", "####", "#..#"],
    'е': ["", ".##.", "#..#", "####", "#...", ".###", ""],
    'ё': ["#.#.", ".##.", "#..#", "####", "#...", ".###", ""],
    'є': ["", ".###", "#...", "###.", "#...", ".###", ""],
    'ж': ["", "#.#.#", ".###.", ".###.", "#.#.#", "#.#.#", ""],
    'з': ["", "###.", "...#", ".##.", "...#", "###.", ""],
    'и': ["", "#..#", "#.##", "##.#", "#..#", "#..#", ""],
    'й': [".##.", "#..#", "#.##", "##.#", "#..#", "#..#", ""],
    'і': [".#.", "", ".#.", ".#.", ".#.", ".#.", ""],
    'ї': ["#.#", "", ".#.", ".#.", ".#.", ".#.", ""],
    'к': ["", "#..#", "#.#.", "##..", "#.#.", "#..#", ""],
    'л': ["", ".###", ".#.#", ".#.#", "#..#", "#..#", ""],
    'м': ["", "#...#", "##.##", "#.#.#", "#...#", "#...#", ""],
    'н': ["", "#..#", "#..#", "####", "#..#", "#..#", ""],
    'о': ["", ".##.", "#..#", "#..#", "#..#", ".##.", ""],
    'п': ["", "####", "#..#", "#..#", "#..#", "#..#", ""],
    'р': ["", "###.", "#..#", "#..#", "###.", "#...", "#..."],
    'с': ["", ".###", "#...", "#...", "#...", ".###", ""],
    'т': ["", "#####", "..#..", "..#..", "..#..", "..#..", ""],
    'у': ["", "#..#", "#..#", ".###", "...#", ".##.", ""],
    'ф': ["..#..", ".###.", "#.#.#", "#.#.#", ".###.", "..#..", ""],
    'х': ["", "#..#", ".##.", ".##.", "#..#", "#..#", ""],
    'ц': ["", "#..#.", "#..#.", "#..#.", "#..#.", "#####", "....#"],
    'ч': ["", "#..#", "#..#", ".###", "...#", "...#", ""],
    'ш': ["", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "#####", ""],
    'щ': ["", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "######", ".....#"],
    'ъ': ["", "##..", ".#..", ".##.", ".#.#", ".##.", ""],
    'ы': ["", "#...#", "###.#", "#.#.#", "#.#.#", "###.#", ""],
    'ь': ["", "#...", "###.", "#..#", "#..#", "###.", ""],
    'э': ["", "###.", "...#", ".###", "...#", "###.", ""],
    'ю': ["", "#.##.", "###.#", "#.#.#", "#.#.#", "#.##.", ""],
    'я': ["", ".###", "#..#", ".###", ".#.#", "#..#", ""],
}

def render_px_string_mask(text: str, target_w: int, target_h: int, align: str = "center", bold: bool = False, y_override: int | None = None) -> list[list[int]]:
    glyph_bitmaps = []
    for ch in text:
        if ch == ' ':
            glyph_bitmaps.append((2, [[0]*2 for _ in range(7)]))
            continue
        rows = PX_FONT_7.get(ch) or PX_FONT_7.get(ch.upper()) or PX_FONT_7['?']
        gw = max((len(r) for r in rows), default=3)
        bm = []
        for ry in range(7):
            r = rows[ry] if ry < len(rows) else ""
            row_px = [1 if (rx < len(r) and r[rx] == '#') else 0 for rx in range(gw)]
            if bold:
                widened = [0] * (gw + 1)
                for rx in range(gw):
                    if row_px[rx]:
                        widened[rx] = 1
                        widened[rx + 1] = 1
                row_px = widened
            bm.append(row_px)
        glyph_bitmaps.append((len(bm[0]), bm))

    gap = 1
    raw_w = sum(gw for gw, _ in glyph_bitmaps) + max(0, len(glyph_bitmaps) - 1) * gap
    raw_h = 7
    raw_grid = [[0] * max(1, raw_w) for _ in range(raw_h)]
    cx = 0
    for gw, bm in glyph_bitmaps:
        for ry in range(raw_h):
            for rx in range(gw):
                if bm[ry][rx]:
                    raw_grid[ry][cx + rx] = 1
        cx += gw + gap

    out = [[0] * target_w for _ in range(target_h)]
    avail_w = max(1, target_w - 2)
    y_off = y_override if y_override is not None else max(0, (target_h - 6) // 2)

    if raw_w <= avail_w:
        if align == "left":
            x_off = 1
        elif align == "right":
            x_off = max(0, target_w - raw_w - 1)
        else:
            x_off = (target_w - raw_w) // 2
        for ry in range(min(raw_h, target_h - y_off)):
            for rx in range(raw_w):
                if raw_grid[ry][rx] and 0 <= x_off + rx < target_w:
                    out[y_off + ry][x_off + rx] = 1
    else:
        for ry in range(min(raw_h, target_h - y_off)):
            for tx in range(avail_w):
                sx0 = (tx * raw_w) // avail_w
                sx1 = max(sx0 + 1, ((tx + 1) * raw_w) // avail_w)
                if any(raw_grid[ry][sx] for sx in range(sx0, min(raw_w, sx1))):
                    out[y_off + ry][1 + tx] = 1
    return out


# ---------------------------------------------------------------------------
# Win32 GDI High-Quality Display Font Renderer
# ---------------------------------------------------------------------------
gdi32 = ctypes.windll.gdi32

class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG), ("biHeight", wintypes.LONG),
        ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG), ("biYPelsPerMeter", wintypes.LONG),
        ("biClrUsed", wintypes.DWORD), ("biClrImportant", wintypes.DWORD),
    ]

def render_gdi_gray(text: str, w: int, h: int, font_name: str = "Georgia", weight: int = 700,
                    italic: int = 0, fixed_font_h_2x: int | None = None, allow_condense: bool = True) -> list[list[int]]:
    sw, sh = w * 2, h * 2
    hdc = gdi32.CreateCompatibleDC(0)
    bmi = BITMAPINFOHEADER()
    bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.biWidth = sw
    bmi.biHeight = -sh
    bmi.biPlanes = 1
    bmi.biBitCount = 32
    bits = ctypes.c_void_p()
    hbmp = gdi32.CreateDIBSection(hdc, ctypes.byref(bmi), 0, ctypes.byref(bits), None, 0)
    old_bmp = gdi32.SelectObject(hdc, hbmp)

    font_h = fixed_font_h_2x if fixed_font_h_2x is not None else int(sh * 0.82)
    widths = [0] + (list(range(max(4, font_h // 2), 2, -1)) if allow_condense else [])
    for idx_try, try_w in enumerate(widths):
        hf = gdi32.CreateFontW(
            -font_h, try_w, 0, 0, weight, italic, 0, 0, 1, 0, 0, 4, 0, font_name
        )
        old_f = gdi32.SelectObject(hdc, hf)
        sz = wintypes.SIZE()
        gdi32.GetTextExtentPoint32W(hdc, text, len(text), ctypes.byref(sz))
        if sz.cx <= sw - 6 or idx_try == len(widths) - 1:
            ctypes.memset(bits, 0, sw * sh * 4)
            gdi32.SetBkMode(hdc, 1)
            gdi32.SetTextColor(hdc, 0x00FFFFFF)
            tx = max(2, (sw - sz.cx) // 2)
            ty = max(0, (sh - sz.cy) // 2)
            gdi32.TextOutW(hdc, tx, ty, text, len(text))
            gdi32.SelectObject(hdc, old_f)
            gdi32.DeleteObject(hf)
            break
        gdi32.SelectObject(hdc, old_f)
        gdi32.DeleteObject(hf)

    raw = (ctypes.c_ubyte * (sw * sh * 4)).from_address(bits.value)
    gray = [[0] * w for _ in range(h)]
    for y in range(h):
        for x in range(w):
            s = 0
            for dy in range(2):
                for dx in range(2):
                    idx = ((y * 2 + dy) * sw + (x * 2 + dx)) * 4
                    s += raw[idx]
            gray[y][x] = s // 4

    gdi32.SelectObject(hdc, old_bmp)
    gdi32.DeleteObject(hbmp)
    gdi32.DeleteDC(hdc)
    return gray


# ---------------------------------------------------------------------------
# .TEX Decoder & Re-Encoder
# ---------------------------------------------------------------------------
def decode_tex_raw_blocks(blob: bytes):
    assert blob[0] == 0x0D
    n_blocks = struct.unpack_from("<H", blob, 2)[0]
    pos = 4
    blocks = []
    for bidx in range(n_blocks):
        hdr = struct.unpack_from("<I", blob, pos)[0]
        sz = hdr & 0x00FFFFFF
        fl = (hdr >> 24) & 0xFF
        vx, vy, vw, vh = struct.unpack_from("<HHHH", blob, pos + 4)
        payload = blob[pos + 12 : pos + 12 + sz]
        blocks.append({"bidx": bidx, "fl": fl, "vx": vx, "vy": vy, "vw": vw, "vh": vh, "payload": payload})
        pos += 12 + ((sz + 3) & ~3)
    return blob[:4], blocks

def decompress_block_bytes(b: dict) -> bytes:
    fl, vw, vh, payload = b["fl"], b["vw"], b["vh"], b["payload"]
    mode = fl & 0x0C
    total = vw * vh * 2
    if mode == 4:
        return payload[:total]
    elif mode == 0:
        buf = bytearray(); i = 0; end = max(0, len(payload) - 1)
        while i < end and len(buf) < total:
            c = struct.unpack_from("<b", payload, i)[0]; i += 1
            if c < 0: cnt = -c; buf.extend(payload[i:i+cnt]); i += cnt
            elif c > 0: v = payload[i]; i += 1; buf.extend(bytes([v]) * c)
        return bytes(buf[:total])
    else:
        stride = vw * 2; buf = bytearray(stride * vh); t1 = 1; rem_h = vh; i = 0; end = max(0, len(payload) - 1); t0 = 0
        while i < end and t1 <= stride:
            c = struct.unpack_from("<b", payload, i)[0]; i += 1
            if c < 0:
                v1 = c
                while True:
                    if t0 < len(buf) and i < len(payload): buf[t0] = payload[i]
                    rem_h -= 1
                    if rem_h > 0: t0 += stride
                    else: rem_h = vh; t0 = t1; t1 += 1
                    v1 += 1; i += 1
                    if v1 >= 0: break
            elif c > 0:
                v1 = c; val = payload[i] if i < len(payload) else 0
                while True:
                    if t0 < len(buf): buf[t0] = val
                    rem_h -= 1
                    if rem_h > 0: t0 += stride
                    else: rem_h = vh; t0 = t1; t1 += 1
                    v1 -= 1
                    if v1 <= 0: break
                i += 1
        return bytes(buf)

def decompress_block_4bpp(b: dict) -> list[list[int]]:
    dec = decompress_block_bytes(b)
    vw, vh = b["vw"], b["vh"]
    grid = []
    for y in range(vh):
        row = []
        for wx in range(vw):
            w16 = struct.unpack_from("<H", dec, (y * vw + wx) * 2)[0]
            for nib in range(4):
                row.append((w16 >> (nib * 4)) & 0xF)
        grid.append(row)
    return grid

def pack_rle_row_major(raw_bytes: bytes) -> bytes:
    out = bytearray()
    n = len(raw_bytes)
    i = 0
    while i < n:
        run = 1
        while i + run < n and run < 127 and raw_bytes[i + run] == raw_bytes[i]:
            run += 1
        if run >= 3:
            out.append(run)
            out.append(raw_bytes[i])
            i += run
        else:
            lit_start = i
            while i < n and (i - lit_start) < 127:
                if i + 2 < n and raw_bytes[i] == raw_bytes[i+1] == raw_bytes[i+2]:
                    break
                i += 1
            cnt = i - lit_start
            out.append((256 - cnt) & 0xFF)
            out.extend(raw_bytes[lit_start:i])
    out.append(0)
    return bytes(out)

def grid_4bpp_to_vram_bytes(grid: list[list[int]], vw: int, vh: int) -> bytes:
    raw = bytearray(vw * vh * 2)
    for y in range(vh):
        for wx in range(vw):
            w16 = 0
            for nib in range(4):
                w16 |= (grid[y][wx * 4 + nib] & 0xF) << (nib * 4)
            struct.pack_into("<H", raw, (y * vw + wx) * 2, w16)
    return bytes(raw)

def set_block_4bpp(b: dict, grid: list[list[int]]) -> None:
    raw = grid_4bpp_to_vram_bytes(grid, b["vw"], b["vh"])
    b["fl"] = (b["fl"] & 0xF3) | 0x00
    b["payload"] = pack_rle_row_major(raw)

def serialize_tex(head4: bytes, blocks: list[dict]) -> bytes:
    out = bytearray(head4)
    struct.pack_into("<H", out, 2, len(blocks))
    for b in blocks:
        sz = len(b["payload"])
        hdr = (sz & 0x00FFFFFF) | ((b["fl"] & 0xFF) << 24)
        out.extend(struct.pack("<IHHHH", hdr, b["vx"], b["vy"], b["vw"], b["vh"]))
        out.extend(b["payload"])
        pad = ((sz + 3) & ~3) - sz
        if pad:
            out.extend(b"\x00" * pad)
    return bytes(out)


# ---------------------------------------------------------------------------
# Sprite Style Painters
# ---------------------------------------------------------------------------
def paint_plain_white(b: dict, text: str, align: str = "center", bold: bool = False, y_override: int | None = None):
    pw, ph = b["vw"] * 4, b["vh"]
    mask = render_px_string_mask(text, pw, ph, align=align, bold=bold, y_override=y_override)
    grid = [[1 if mask[y][x] else 0 for x in range(pw)] for y in range(ph)]
    set_block_4bpp(b, grid)

def paint_outlined(b: dict, text: str, fg_idx: int, out_idx: int, x_start: int = 0, keep_left: bool = False, bold: bool = True):
    pw, ph = b["vw"] * 4, b["vh"]
    orig = decompress_block_4bpp(b) if keep_left else [[0] * pw for _ in range(ph)]
    sub_w = pw - x_start
    mask = render_px_string_mask(text, sub_w, ph, align="center", bold=bold)
    for y in range(ph):
        for x in range(x_start, pw):
            orig[y][x] = 0
    for y in range(ph):
        for sx in range(sub_w):
            if mask[y][sx]:
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        ny, nx = y + dy, x_start + sx + dx
                        if 0 <= ny < ph and x_start <= nx < pw:
                            orig[ny][nx] = out_idx
    for y in range(ph):
        for sx in range(sub_w):
            if mask[y][sx]:
                orig[y][x_start + sx] = fg_idx
    set_block_4bpp(b, orig)

def paint_stone_button(b: dict, text: str):
    pw, ph = b["vw"] * 4, b["vh"]
    grid = decompress_block_4bpp(b)
    # Clean ALL old engraved text & shadow pixels (including index 1 at x=1 and index 14/0xE!)
    # inside the stone button interior while preserving the 2px beveled stone border!
    stone_pat = (9, 9, 8, 9, 12, 9, 8, 12)
    for y in range(2, ph - 2):
        x_lo = 1 if y >= 3 and y < ph - 3 else 2
        x_hi = pw - 2
        for x in range(x_lo, x_hi):
            if grid[y][x] not in (8, 9, 12, 13):
                grid[y][x] = stone_pat[(x * 3 + y * 5) & 7]
    sub_w = pw - 6
    mask = render_px_string_mask(text, sub_w, ph - 2, align="center", bold=False)
    for y in range(ph - 2):
        for sx in range(sub_w):
            if mask[y][sx]:
                gy, gx = y + 1, sx + 3
                grid[gy][gx] = 1
                if gy + 1 < ph - 2 and grid[gy + 1][gx] in (8, 9, 12, 13) and (y + 1 >= ph - 2 or not mask[y + 1][sx]):
                    grid[gy + 1][gx] = 12
                if gx - 1 >= 3 and grid[gy][gx - 1] in (8, 9, 12, 13) and (sx == 0 or not mask[y][sx - 1]):
                    grid[gy][gx - 1] = 6
    set_block_4bpp(b, grid)

def paint_togaki_card(b: dict, text: str, align: str = "center"):
    # TOGAKI CLUT #0 & #3: 0=transparent, 1=black outline (8,8,8), 2..15=monotonic grey->white ramp (248,248,248)
    pw, ph = b["vw"] * 4, b["vh"]
    gray = render_gdi_gray(text, pw - 4, ph - 2, font_name="Georgia", weight=700, italic=1, fixed_font_h_2x=24)
    min_x, max_x = pw, -1
    for y in range(ph - 2):
        for x in range(pw - 4):
            if gray[y][x] >= 36:
                if x < min_x: min_x = x
                if x > max_x: max_x = x
    if max_x >= min_x:
        tw = max_x - min_x + 1
        dst_x0 = max(2, pw - tw - 4) if align == "right" else max(2, (pw - tw) // 2)
    else:
        min_x = 0
        dst_x0 = 2
    grid = [[0] * pw for _ in range(ph)]
    # First pass: crisp 1px dark outline (index 1) around any stroke pixel >= 36
    for y in range(ph - 2):
        for x in range(min_x, (max_x + 1) if max_x >= min_x else (pw - 4)):
            if gray[y][x] >= 36:
                gx = dst_x0 + (x - min_x)
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        ny, nx = y + 1 + dy, gx + dx
                        if 0 <= ny < ph and 0 <= nx < pw:
                            grid[ny][nx] = 1
    # Second pass: smooth antialiased white interior using indices 3..15
    for y in range(ph - 2):
        for x in range(min_x, (max_x + 1) if max_x >= min_x else (pw - 4)):
            v = gray[y][x]
            if v >= 40:
                gx = dst_x0 + (x - min_x)
                if 0 <= gx < pw:
                    idx = 3 + ((v - 40) * 12) // 215
                    grid[y + 1][gx] = max(3, min(15, idx))
    set_block_4bpp(b, grid)

def render_title_unified_4bpp(text: str, pw: int, ph: int, is_grey: bool, font_h_2x: int = 22, font_name: str = "Georgia") -> bytes:
    gray = render_gdi_gray(text, pw, ph, font_name=font_name, weight=700, italic=0,
                           fixed_font_h_2x=font_h_2x, allow_condense=True)
    grid = [[0] * pw for _ in range(ph)]
    for y in range(ph):
        for x in range(pw):
            v = gray[y][x]
            if v < 35:
                grid[y][x] = 0
            elif not is_grey:
                # TAITORU CLUT #13 (320,250): 9=black, 3=dark, 6=mid, 11=light edge
                if v >= 180: grid[y][x] = 9
                elif v >= 115: grid[y][x] = 3
                elif v >= 65: grid[y][x] = 6
                else: grid[y][x] = 11
            else:
                # TAITORU CLUT #32 (352,249): 1=darkest grey, 5=mid-dark, 10=mid-light, 14=light
                if v >= 180: grid[y][x] = 1
                elif v >= 115: grid[y][x] = 5
                elif v >= 65: grid[y][x] = 10
                else: grid[y][x] = 14
    return grid_4bpp_to_vram_bytes(grid, pw // 4, ph)

def paint_now_loading(b: dict, text: str):
    pw, ph = b["vw"] * 4, b["vh"]
    gray = render_gdi_gray(text, pw - 6, ph - 4, font_name="Times New Roman", weight=700, italic=1)
    grid = [[0] * pw for _ in range(ph)]
    fg = [[1 if gray[y][x] >= 110 else 0 for x in range(pw - 6)] for y in range(ph - 4)]
    for y in range(ph - 4):
        for x in range(pw - 6):
            if fg[y][x]:
                for dy in range(-2, 3):
                    for dx in range(-2, 4):
                        ny, nx = y + 2 + dy, x + 2 + dx
                        if 0 <= ny < ph and 0 <= nx < pw:
                            grid[ny][nx] = 7
    for y in range(ph - 4):
        for x in range(pw - 6):
            if fg[y][x]:
                grid[y + 2][x + 2] = 15
            elif gray[y][x] >= 55 and grid[y + 2][x + 2] == 7:
                grid[y + 2][x + 2] = 2
    set_block_4bpp(b, grid)

def paint_gameover_word(b: dict, text: str):
    pw, ph = b["vw"] * 4, b["vh"]
    gray = render_gdi_gray(text, pw - 4, ph - 2, font_name="Times New Roman", weight=700, italic=1)
    grid = [[0] * pw for _ in range(ph)]
    fg = [[1 if gray[y][x] >= 100 else 0 for x in range(pw - 4)] for y in range(ph - 2)]
    for y in range(ph - 2):
        for x in range(pw - 4):
            if fg[y][x]:
                for dy in range(-1, 4):
                    for dx in range(-1, 5):
                        ny, nx = y + 1 + dy, x + 1 + dx
                        if 0 <= ny < ph and 0 <= nx < pw:
                            grid[ny][nx] = 2
    red_ramp = [15, 13, 12, 11, 10, 9, 7, 5, 7, 10, 13, 15]
    for y in range(ph - 2):
        ridx = red_ramp[(y * len(red_ramp)) // max(1, ph - 2)]
        for x in range(pw - 4):
            if fg[y][x]:
                grid[y + 1][x + 1] = ridx
    set_block_4bpp(b, grid)

def paint_print_club_word(b: dict, text: str):
    pw, ph = b["vw"] * 4, b["vh"]
    gray = render_gdi_gray(text, pw - 4, ph - 2, font_name="Times New Roman", weight=700, italic=0)
    grid = [[0] * pw for _ in range(ph)]
    for y in range(ph - 2):
        for x in range(pw - 4):
            if gray[y][x] >= 100:
                idx = 3 + ((x + y) * 11) // max(1, pw + ph)
                grid[y + 1][x + 2] = min(15, max(2, idx))
            elif gray[y][x] >= 45:
                grid[y + 1][x + 2] = 1
    set_block_4bpp(b, grid)

def paint_blue_nav_pill(b: dict, text: str):
    pw, ph = b["vw"] * 4, b["vh"]
    grid = [[0] * pw for _ in range(ph)]
    for y in range(1, ph - 1):
        x0 = 2 if y in (1, ph - 2) else 1
        for x in range(x0, pw - x0):
            grid[y][x] = 7
    mask = render_px_string_mask(text, pw - 2, ph, align="center", bold=False)
    for y in range(ph):
        for sx in range(pw - 2):
            if mask[y][sx]:
                grid[y][1 + sx] = 15
    set_block_4bpp(b, grid)


# ---------------------------------------------------------------------------
# Full RU & UK Label Dictionaries for All 7 UI .TEX Sheets
# ---------------------------------------------------------------------------
STATUS_BUTTONS = {
    1:   ("ВСЕ",          "УСІ"),
    2:   ("ОСМОТР",       "ОГЛЯД"),
    3:   ("ИСПОЛЬЗ.",     "ВИКОРИСТ."),
    4:   ("ВЫБРОС",       "ВИКИНУТИ"),
    5:   ("ЛЕЧЕНИЕ",      "ЛІКУВАННЯ"),
    6:   ("ДЛЯ БОЯ",      "БОЙОВІ"),
    7:   ("АКСЕССУАР",    "АКСЕСУАР"),
    8:   ("СВИДАНИЯ",     "ПОБАЧЕННЯ"),
    9:   ("РАЗНОЕ",       "РІЗНЕ"),
    10:  ("НАЗАД",        "НАЗАД"),
    131: ("ЗВУК",         "ЗВУК"),
    132: ("ВИБРАЦИЯ",     "ВІБРАЦІЯ"),
    133: ("СКОРОСТЬ ТЕКСТА", "ШВИДКІСТЬ ТЕКСТУ"),
    235: ("СТАТУС",       "СТАТУС"),
    236: ("ПРЕДМЕТЫ",     "ПРЕДМЕТИ"),
    237: ("МАГИЯ",        "МАГІЯ"),
    238: ("ОТРЯД",        "ЗАГІН"),
    239: ("ТЕЛЕПОРТ",     "ТЕЛЕПОРТ"),
    240: ("НАСТРОЙКИ",    "НАЛАШТУВАННЯ"),
    241: ("СОХРАНИТЬ",    "ЗБЕРЕГТИ"),
    242: ("МАГИЯ",        "МАГІЯ"),
    243: ("НАВЫКИ",       "НАВИЧКИ"),
    244: ("ДУХ СТИХИЙ",   "ДУХ СТИХІЙ"),
    245: ("КОСТЮМ",       "КОСТЮМ"),
    246: ("ОРУЖИЕ",       "ЗБРОЯ"),
    247: ("АКСЕССУАР",    "АКСЕСУАР"),
    248: ("НАЗАД",        "НАЗАД"),
    286: ("ФОТОАЛЬБОМ",   "ФОТОАЛЬБОМ"),
    288: ("КАРТА МИРА",   "КАРТА СВІТУ"),
}

STATUS_PLAIN = {
    12: ("ГЛ.10",   "ГЛ.10",   "left"),
    15: ("ГЛ.8",    "ГЛ.8",    "left"),
    16: ("ГЛ.9",    "ГЛ.9",    "left"),
    17: ("УР",      "РВ",      "left"),
    18: ("ГЛ.11",   "ГЛ.11",   "left"),
    19: ("ГЛ.12",   "ГЛ.12",   "left"),
    20: ("ГЛ.13",   "ГЛ.13",   "left"),
    26: ("Мейс",    "Мейс",    "left"),
    77: ("УР",      "РВ",      "left"),
    80: ("ГЛ.1",    "ГЛ.1",    "left"),
    81: ("ГЛ.2",    "ГЛ.2",    "left"),
    82: ("ГЛ.3",    "ГЛ.3",    "left"),
    83: ("ГЛ.4",    "ГЛ.4",    "left"),
    84: ("ГЛ.5",    "ГЛ.5",    "left"),
    85: ("ГЛ.6",    "ГЛ.6",    "left"),
    86: ("ГЛ.7",    "ГЛ.7",    "left"),
    92: ("ГЛ.14",   "ГЛ.14",   "left"),
    27: ("Муза",    "Муза",    "left"),
    28: ("Соуши",   "Соуші",   "left"),
    29: ("Содина",  "Содіна",  "left"),
    31: ("Вайна",   "Вайна",   "left"),
    32: ("Кайлин",  "Кайлін",  "left"),
    33: ("Нельша",  "Нельша",  "left"),
    35: ("Файл №",  "Файл №",  "left"),
    37: ("ДАЛЕЕ",   "ДАЛІ",    "left"),
    42: ("АКСЕССУАР",       "АКСЕСУАР",       "left"),
    43: ("ШАНС КРИТА",      "ШАНС КРИТУ",     "left"),
    45: ("УРОВЕНЬ",         "РІВЕНЬ",         "left"),
    46: ("ХАРИЗМА",         "ХАРИЗМА",        "left"),
    47: ("УКЛОНЕНИЕ",       "УХИЛЕННЯ",       "left"),
    48: ("ОПЫТ",            "ДОСВІД",         "left"),
    51: ("СИЛА СТИХИЙ",     "СИЛА СТИХІЙ",    "left"),
    53: ("СТИХИЯ",          "СТИХІЯ",         "left"),
    54: ("ОРУЖИЕ",          "ЗБРОЯ",          "left"),
    55: ("МУЛЬТИ-АТАКА",    "МУЛЬТИ-АТАКА",   "left"),
    65: ("Место",   "Місце",   "left"),
    66: ("Время",   "Час",     "left"),
    68: ("Мейс",    "Мейс",    "left"),
    70: ("Муза",    "Муза",    "left"),
    71: ("Соуши",   "Соуші",   "left"),
    72: ("Содина",  "Содіна",  "left"),
    73: ("Вайна",   "Вайна",   "left"),
    74: ("Кайлин",  "Кайлін",  "left"),
    75: ("Нельша",  "Нельша",  "left"),
    89: ("АТАКА",   "АТАКА",   "left"),
    90: ("СКОРОСТЬ", "ШВИДКІСТЬ", "left"),
    91: ("ЗАЩИТА",  "ЗАХИСТ",  "left"),
    93: ("ИМЯ",     "ІМ'Я",    "left"),
    # 14 Save File Chapter Titles
    95:  ("Библиотека Мискатонии",     "Бібліотека Міскатонії",     "left"),
    96:  ("Нельша и Древняя",          "Нельша та Стародавня",      "left"),
    97:  ("королевская семья.",        "королівська родина.",       "left"),
    98:  ("Разгадка тайны",            "Розгадка таємниці",         "left"),
    99:  ("Первородного Пламени.",     "Первісного Полум'я.",       "left"),
    100: ("Печаль Тьмы! Последняя",    "Смуток Темряви! Остання",   "left"),
    101: ("битва Повелителя Тьмы!",    "битва Володаря Темряви!",   "left"),
    102: ("В погоню за Императором!",  "У погоню за Імператором!",  "left"),
    103: ("Сразись с тенью владыки!",  "Здолай тінь володаря!",     "left"),
    104: ("Первородное Пламя погасло", "Первісне Полум'я згасло",   "left"),
    105: ("Любовь в Традгульде",       "Кохання в Традґульді",      "left"),
    106: ("? Тренировка Мейса!",       "? Тренування Мейса!",       "left"),
    107: ("Таинственные кузнецы:",     "Таємничі ковалі:",          "left"),
    108: (" Джабил и Шмидт!",          " Джабіл і Шмідт!",          "left"),
    109: ("Вайна! Дочь пирата",        "Вайна! Донька пірата",      "left"),
    110: ("Граппла.",                  "Ґраппла.",                  "left"),
    111: ("Роковая встреча!",          "Фатальна зустріч!",         "left"),
    112: (" Адепт Тьмы.",              " Адепт Темряви.",           "left"),
    113: ("Пустынные равнины и",       "Пустельні рівнини та",      "left"),
    114: ("чудаковатый изобретатель.", "вакуватий винахідник.",     "left"),
    115: ("Встреча с Соуши! Заговор",  "Зустріч із Соуші! Змова",   "left"),
    116: ("тёмного меча.",             "темного меча.",             "left"),
    117: ("Кайлин и зло",              "Кайлін і зло",              "left"),
    118: ("внутри Шарана.",            "всередині Шарана.",         "left"),
    119: ("Прошлое Мейса...",          "Минуле Мейса...",           "left"),
    120: ("Конец Императора!",         "Кінець Імператора!",        "left"),
    322: ("Найди Священный алтарь!",   "Знайди Священний вівтар!",  "left"),
    323: ("Зажги его пламя!",          "Запали його полум'я!",      "left"),
}

TOGAKI_CARDS = {
    4: ("Кант",                      "Кант"),
    5: ("Тем временем...",           "Тим часом..."),
    6: ("в поместье Трайумфов...",   "у маєтку Трайумфів..."),
    8: ("Несколько дней назад",      "Кілька днів тому"),
    9: ("Несколько недель назад",    "Кілька тижнів тому"),
}

BTRSLT_PLAIN = {
    58: ("Место",  "Місце"),
    59: ("Время",  "Час"),
    68: ("Мейс",   "Мейс"),
    69: ("Муза",   "Муза"),
    70: ("Соуши",  "Соуші"),
    71: ("Содина", "Содіна"),
    72: ("Вайна",  "Вайна"),
    73: ("Кайлин", "Кайлін"),
    74: ("Нельша", "Нельша"),
    75: ("Мейс",   "Мейс"),
    76: ("Муза",   "Муза"),
    77: ("Соуши",  "Соуші"),
    78: ("Содина", "Содіна"),
    79: ("Вайна",  "Вайна"),
    80: ("Кайлин", "Кайлін"),
    81: ("Нельша", "Нельша"),
}

TAITORU_HELP = {
    44: ("Отмена действия напарника.",     "Скасування дії напарника."),
    45: ("Отмена действия лидера.",        "Скасування дії лідера."),
    46: ("Действие напарника в тылу.",     "Дія напарника в тилу."),
    47: ("Действие персонажа впереди.",    "Дія персонажа попереду."),
    48: ("Поворот камеры влево.",          "Поворот камери вліво."),
    49: ("Поворот камеры вправо.",         "Поворот камери вправо."),
    50: ("Пауза в игре.",                  "Пауза у грі."),
    51: ("подтверждение выбора и",         "підтвердження вибору та"),
    52: ("ускорение вывода текста,",       "прискорення виводу тексту,"),
    53: ("переход к следующему окну.",     "перехід до наступного вікна."),
    54: ("Исп.",                           "Вик."),
}


# ---------------------------------------------------------------------------
# Title Screen `Thousand Arms PC` + `by Santolege (2026\2027)` + Unified Menu Pack
# ---------------------------------------------------------------------------
def build_pc_plaque_8bpp(taitoru_blob: bytes) -> tuple[bytes, list[tuple[int, int, int]]]:
    _, blks = decode_tex_raw_blocks(taitoru_blob)
    by_id = {b["bidx"]: b for b in blks}
    clut_raw = by_id[34]["payload"]
    clut_rgb = []
    for i in range(256):
        c = struct.unpack_from("<H", clut_raw, i * 2)[0]
        r = (c & 31) * 255 // 31
        g = ((c >> 5) & 31) * 255 // 31
        b = ((c >> 10) & 31) * 255 // 31
        clut_rgb.append((r, g, b))

    img = Image.open(LOGO_JPG_PATH).convert("RGB")
    crop = img.crop((80, 100, 948, 510))
    # Match PS1 Title logo aspect (868->262 horiz, 310->103 vert => 410->136 total height!)
    scaled = crop.resize((262, 136), Image.Resampling.LANCZOS)
    spx = scaled.load()

    # Sub-region x=90..173 (84px = 42 VRAM words), y=96..135 (40px), drawn right behind Anim 1's bottom edge!
    pw, ph = 84, 40
    x0, y0 = 90, 96

    # Flood-fill outer white/shadow background from left/right/bottom borders of the 84x40 patch
    bg = [[False] * pw for _ in range(ph)]
    stack = [(0, y) for y in range(ph)] + [(pw - 1, y) for y in range(ph)] + [(x, ph - 1) for x in range(pw)]
    while stack:
        cx, cy = stack.pop()
        if not (0 <= cx < pw and 0 <= cy < ph) or bg[cy][cx]:
            continue
        r, g, b = spx[x0 + cx, y0 + cy]
        lum = (r + g + b) // 3
        sat = max(r, g, b) - min(r, g, b)
        if lum >= 165 and sat <= 28:
            bg[cy][cx] = True
            for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                stack.append((cx + dx, cy + dy))

    b35 = decompress_block_bytes(by_id[35])
    out = bytearray(pw * ph)
    for y in range(ph):
        for x in range(pw):
            if bg[y][x]:
                out[y * pw + x] = 0
                continue
            # Let #35's blue 'A' tail (at b35 x = 90+x, y = 84+y) show cleanly on top!
            by35 = 84 + y
            bx35 = 90 + x
            if 0 <= by35 < 103 and 0 <= bx35 < 232:
                ci35 = b35[by35 * 232 + bx35]
                if ci35 != 0:
                    cr35, cg35, cb35 = clut_rgb[ci35]
                    if cb35 > cr35 + 24:
                        out[y * pw + x] = 0
                        continue
            r, g, b = spx[x0 + x, y0 + y]
            if y < 5 and r > 110 and g > 110 and b > 110:
                r, g, b = 24, 12, 12
            # Nearest color in CLUT #34 indices 1..255
            best_i = 1
            best_d = 1 << 30
            for ci in range(1, 256):
                cr, cg, cb = clut_rgb[ci]
                d = (r - cr) * (r - cr) + (g - cg) * (g - cg) + (b - cb) * (b - cb)
                if d < best_d:
                    best_d = d
                    best_i = ci
                    if d == 0:
                        break
            out[y * pw + x] = best_i
    return bytes(out), clut_rgb

def build_title_packs(taitoru_blob: bytes, out_assets: pathlib.Path) -> None:
    pc_8bpp, clut34_rgb = build_pc_plaque_8bpp(taitoru_blob)
    credit_4bpp = render_title_unified_4bpp(r"by Santolege (2026\2027)", 176, 14, is_grey=False, font_h_2x=16)

    TITLE_STRINGS = {
        "en":    ("PRESS START BUTTON",     "NEW GAME",       "CONTINUE",   "EXIT GAME",      "Georgia"),
        "ru":    ("НАЖМИТЕ КНОПКУ START",   "СТАРТ",          "ПРОДОЛЖИТЬ", "ВЫХОД ИЗ ИГРЫ",  "Georgia"),
        "uk":    ("НАТИСНІТЬ КНОПКУ START", "СТАРТ",          "ПРОДОВЖИТИ", "ВИХІД З ГРИ",    "Georgia"),
        "fr":    ("APPUYEZ SUR START",      "NOUVELLE PARTIE","CONTINUER",  "QUITTER LE JEU", "Georgia"),
        "de":    ("DRÜCKE START",           "NEUES SPIEL",    "FORTSETZEN", "SPIEL BEENDEN",  "Georgia"),
        "it":    ("PREMI IL TASTO START",   "NUOVA PARTITA",  "CONTINUA",   "ESCI DAL GIOCO", "Georgia"),
        "es":    ("PULSA EL BOTÓN START",   "NUEVA PARTIDA",  "CONTINUAR",  "SALIR DEL JUEGO","Georgia"),
        "pl":    ("NACIŚNIJ PRZYCISK START","NOWA GRA",       "KONTYNUUJ",  "WYJDŹ Z GRY",    "Georgia"),
        "zh_tw": ("請按 START 鍵",          "開始新遊戲",      "繼續遊戲",    "退出遊戲",        "Microsoft YaHei"),
        "zh_cn": ("请按 START 键",          "开始新游戏",      "继续游戏",    "退出游戏",        "Microsoft YaHei"),
        "ko":    ("START 버튼을 누르세요",   "새 게임",         "이어하기",    "게임 종료",       "Malgun Gothic"),
    }

    # Pack format (`TAPC`, little-endian):
    #   magic[4] = b"TAPC", u32 count
    #   followed by `count` records: u16 vx, vy, vw, vh; u32 byte_len; raw[byte_len]
    # All placed cleanly inside unused TPage (11, 1) -> vx=704, vy=256..415!
    for lang, (s_press, s_start, s_cont, s_exit, fname) in TITLE_STRINGS.items():
        fh = 22 if fname == "Georgia" else 24
        recs = [
            (704, 256, 42, 40, pc_8bpp),                                                         # 8bpp PC plaque (84x40)
            (704, 298, 44, 14, credit_4bpp),                                                     # 4bpp credit (176x14)
            (704, 314, 60, 16, render_title_unified_4bpp(s_press, 240, 16, False, 21, fname)),   # 4bpp PRESS START (240x16)
            (704, 332, 44, 16, render_title_unified_4bpp(s_start, 176, 16, False, fh, fname)),   # 4bpp START black
            (704, 348, 44, 16, render_title_unified_4bpp(s_start, 176, 16, True,  fh, fname)),   # 4bpp START grey
            (704, 364, 44, 16, render_title_unified_4bpp(s_cont,  176, 16, False, fh, fname)),   # 4bpp CONTINUE black
            (704, 380, 44, 16, render_title_unified_4bpp(s_cont,  176, 16, True,  fh, fname)),   # 4bpp CONTINUE grey
            (704, 396, 44, 16, render_title_unified_4bpp(s_exit,  176, 16, False, fh, fname)),   # 4bpp EXIT GAME black
            (704, 412, 44, 16, render_title_unified_4bpp(s_exit,  176, 16, True,  fh, fname)),   # 4bpp EXIT GAME grey
        ]
        blob = bytearray(b"TAPC")
        blob.extend(struct.pack("<I", len(recs)))
        for vx, vy, vw, vh, raw in recs:
            assert len(raw) == vw * vh * 2
            blob.extend(struct.pack("<HHHHI", vx, vy, vw, vh, len(raw)))
            blob.extend(raw)
        out_p = out_assets / f"title_pc_pack_{lang}.bin"
        out_p.write_bytes(bytes(blob))
        print(f"  [title_pack] {out_p.name} -> {len(blob):,} bytes")

    # Save visual preview of the assembled `Thousand Arms PC` + `by Santolege (2026\2027)` + RU unified menu!
    SCRATCH_DIR.mkdir(parents=True, exist_ok=True)
    _, blks = decode_tex_raw_blocks(taitoru_blob)
    by_id = {b["bidx"]: b for b in blks}
    b35 = decompress_block_bytes(by_id[35])
    b36 = decompress_block_bytes(by_id[36])
    prev = Image.new("RGB", (320, 240), (245, 245, 245))
    ppx = prev.load()
    # Draw #35 & #36 at y = -112 (screen y = 8..110), then PC plaque ON TOP (with 'A' tail cutout)!
    for y in range(103):
        for x in range(232):
            ci = b35[y * 232 + x]
            if ci: ppx[29 + x, 8 + y] = clut34_rgb[ci]
        for x in range(32):
            ci = b36[y * 32 + x]
            if ci and 259 + x < 320: ppx[259 + x, 8 + y] = clut34_rgb[ci]
    for y in range(40):
        for x in range(84):
            ci = pc_8bpp[y * 84 + x]
            if ci: ppx[119 + x, 92 + y] = clut34_rgb[ci]
    # Draw credit & RU menu rows using CLUT #13 / #32
    def blit_4bpp(raw4: bytes, pw: int, ph: int, sx: int, sy: int, clut_id: int):
        craw = by_id[clut_id]["payload"]
        crgb = [(((struct.unpack_from("<H", craw, i*2)[0]) & 31)*8,
                 (((struct.unpack_from("<H", craw, i*2)[0]) >> 5) & 31)*8,
                 (((struct.unpack_from("<H", craw, i*2)[0]) >> 10) & 31)*8) for i in range(16)]
        vw = pw // 4
        for y in range(ph):
            for wx in range(vw):
                w16 = struct.unpack_from("<H", raw4, (y * vw + wx) * 2)[0]
                for nib in range(4):
                    ci = (w16 >> (nib * 4)) & 0xF
                    if ci and 0 <= sx + wx*4 + nib < 320 and 0 <= sy + y < 240:
                        ppx[sx + wx*4 + nib, sy + y] = crgb[ci]

    blit_4bpp(credit_4bpp, 176, 14, 160 - 88, 120 + 13, 13)
    blit_4bpp(render_title_unified_4bpp("СТАРТ", 176, 16, False, 22), 176, 16, 160 - 88, 120 + 28, 13)
    blit_4bpp(render_title_unified_4bpp("ПРОДОЛЖИТЬ", 176, 16, True, 22), 176, 16, 160 - 88, 120 + 43, 32)
    blit_4bpp(render_title_unified_4bpp("ВЫХОД ИЗ ИГРЫ", 176, 16, True, 22), 176, 16, 160 - 88, 120 + 58, 32)
    prev.save(SCRATCH_DIR / "preview_title_pc_ru.png")


def build_for_lang(lang: str, orig_blobs: dict[str, bytes], out_dir: pathlib.Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    li = 0 if lang == "ru" else 1

    # 1. STATUS_EMB
    h4, blks = decode_tex_raw_blocks(orig_blobs["status_emb.tex"])
    by_id = {b["bidx"]: b for b in blks}
    for bid, pair in STATUS_BUTTONS.items():
        paint_stone_button(by_id[bid], pair[li])
    for bid, info in STATUS_PLAIN.items():
        paint_plain_white(by_id[bid], info[li], align=info[2], bold=False)
    # #320 ~EMPTY FILE~: bold & y_override=0 (paired with fy=12 in STATUS.ANI so it sits dead-center!)
    paint_plain_white(by_id[320], "~ПУСТОЙ ФАЙЛ~" if li == 0 else "~ПОРОЖНІЙ ФАЙЛ~",
                      align="center", bold=True, y_override=0)
    # #44 SLOT: white fill (1) + blue outline (14)
    paint_outlined(by_id[44], "СЛОТ", fg_idx=1, out_idx=14, x_start=0, keep_left=False, bold=True)
    # #316 (X):CONFIRM & #318 (△):CANCEL — x_start=23 cleans the vertical stripe at x=23!
    paint_outlined(by_id[316], "ПРИНЯТЬ" if li == 0 else "ПРИЙНЯТИ", fg_idx=1, out_idx=15, x_start=23, keep_left=True, bold=False)
    paint_outlined(by_id[318], "ОТМЕНА" if li == 0 else "ВІДМІНА", fg_idx=1, out_idx=14, x_start=23, keep_left=True, bold=False)
    (out_dir / "status_emb.tex").write_bytes(serialize_tex(h4, blks))

    # 2. TOGAKI.TEX (Black-screen narration & location cards)
    h4, blks = decode_tex_raw_blocks(orig_blobs["togaki.tex"])
    by_id = {b["bidx"]: b for b in blks}
    for bid, pair in TOGAKI_CARDS.items():
        paint_togaki_card(by_id[bid], pair[li], align="center")
    # Blank out detached oversized "..." sprite (#7) since compact "..." is rendered inline on #6
    if 7 in by_id:
        b7 = by_id[7]
        set_block_4bpp(b7, [[0] * (b7["vw"] * 4) for _ in range(b7["vh"])])
    (out_dir / "togaki.tex").write_bytes(serialize_tex(h4, blks))

    # 3. BTRSLT_EMB
    h4, blks = decode_tex_raw_blocks(orig_blobs["btrslt_emb.tex"])
    by_id = {b["bidx"]: b for b in blks}
    for bid, pair in BTRSLT_PLAIN.items():
        paint_plain_white(by_id[bid], pair[li], align="left", bold=False)
    (out_dir / "btrslt_emb.tex").write_bytes(serialize_tex(h4, blks))

    # 4. GAMEOVER_EMB
    h4, blks = decode_tex_raw_blocks(orig_blobs["gameover_emb.tex"])
    by_id = {b["bidx"]: b for b in blks}
    paint_gameover_word(by_id[4], "КОНЕЦ" if li == 0 else "КІНЕЦЬ")
    paint_gameover_word(by_id[3], "ИГРЫ" if li == 0 else "ГРИ")
    (out_dir / "gameover_emb.tex").write_bytes(serialize_tex(h4, blks))

    # 5. FONT.TEX
    h4, blks = decode_tex_raw_blocks(orig_blobs["font.tex"])
    by_id = {b["bidx"]: b for b in blks}
    paint_blue_nav_pill(by_id[22], "Тыл" if li == 0 else "Тил")
    paint_blue_nav_pill(by_id[219], "Аванг." if li == 0 else "Перед")
    paint_outlined(by_id[182], "ПАУЗА", fg_idx=13, out_idx=1, x_start=0, keep_left=False, bold=True)
    paint_now_loading(by_id[230], "Загрузка..." if li == 0 else "Завантаження...")
    paint_outlined(by_id[232], "ДЕЙСТВ." if li == 0 else "ДІЯ", fg_idx=3, out_idx=1, x_start=12, keep_left=True, bold=False)
    paint_outlined(by_id[234], "ДЕЙСТВ." if li == 0 else "ДІЯ", fg_idx=5, out_idx=1, x_start=12, keep_left=True, bold=False)
    paint_plain_white(by_id[44], "МОН." if li == 0 else "МОН.", align="center", bold=False)
    (out_dir / "font.tex").write_bytes(serialize_tex(h4, blks))

    # 6. TAITORU.TEX (Controller help screen labels; Title menu rows use unified `title_pc_pack_*.bin`)
    h4, blks = decode_tex_raw_blocks(orig_blobs["taitoru.tex"])
    by_id = {b["bidx"]: b for b in blks}
    for bid, pair in TAITORU_HELP.items():
        paint_outlined(by_id[bid], pair[li], fg_idx=15, out_idx=8, x_start=0, keep_left=False, bold=False)
    (out_dir / "taitoru.tex").write_bytes(serialize_tex(h4, blks))

    # 7. PRIKURA2.TEX
    h4, blks = decode_tex_raw_blocks(orig_blobs["prikura2.tex"])
    by_id = {b["bidx"]: b for b in blks}
    paint_print_club_word(by_id[3], "ФОТО")
    paint_print_club_word(by_id[4], "КЛУБ")
    (out_dir / "prikura2.tex").write_bytes(serialize_tex(h4, blks))


def main():
    iso = PsxIsoReader(parse_cue_first_bin(pathlib.Path(r"D:\Games\Emu\PSX\Thousand Arms (USA) (Disc 1).cue")))
    bins = iso.unpack_stm_bins("DATA/MAIN.STM")
    d_lba, d_len, _ = iso.list_dir(iso.root_lba, iso.root_len)["DATA"]

    def extract_from_stm(stm_name: str, wanted: set[str]) -> dict[str, bytes]:
        s_lba, s_len, _ = iso.list_dir(d_lba, d_len)[stm_name]
        mtoc = b"".join(iso.read_sector_user(s_lba + i)[32:] for i in range(12))
        found = {}
        pos = 0
        while pos + 20 <= len(mtoc):
            fn_b, sz, sec_off = struct.unpack_from("<12sII", mtoc, pos)
            if fn_b[0] == 0: break
            fn = fn_b.split(b"\x00")[0].decode("ascii", "replace")
            if fn in wanted:
                n_sec = (sz + 2015) // 2016
                found[fn] = b"".join(iso.read_sector_user(s_lba + sec_off + i)[32:] for i in range(n_sec))[:sz]
            pos += 20
        return found

    tex_files = extract_from_stm("MAIN.STM", {"FONT.TEX", "TAITORU.TEX", "PRIKURA2.TEX"})
    lang_files = extract_from_stm("LANG.STM", {"TOGAKI.TEX"})
    iso.close()

    orig_blobs = {
        "status_emb.tex":   bins["STATUS.BIN"][63596 : 63596 + 72948],
        "togaki.tex":       lang_files["TOGAKI.TEX"],
        "btrslt_emb.tex":   bins["BTRSLT.BIN"][15692 : 15692 + 17040],
        "gameover_emb.tex": bins["GAMEOVER.BIN"][2172 : 2172 + 8948],
        "font.tex":         tex_files["FONT.TEX"],
        "taitoru.tex":      tex_files["TAITORU.TEX"],
        "prikura2.tex":     tex_files["PRIKURA2.TEX"],
    }

    for k, v in orig_blobs.items():
        print(f"  {k:18s}: orig_size={len(v):7d}, head64_fnv=0x{fnv1a_64(v[:64]):016X}ULL")

    for lang in ("ru", "uk"):
        out_d = PROJECT_ROOT / "assets" / f"ui_tex_{lang}"
        build_for_lang(lang, orig_blobs, out_d)
        for k in orig_blobs:
            sz = (out_d / k).stat().st_size
            print(f"  [{lang}] {k:18s} -> {sz:,} bytes")

    build_title_packs(orig_blobs["taitoru.tex"], PROJECT_ROOT / "assets")

if __name__ == "__main__":
    main()
