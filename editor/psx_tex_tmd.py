#!/usr/bin/env python3
"""
PS1 .TEX VRAM Decoder, Textured 0x42 .TMD Atlas Builder & .OBJ -> .TMD Converter
for Thousand Arms Studio.
"""
from __future__ import annotations

import io
import struct
from typing import Any
from PIL import Image


# ---------------------------------------------------------------------------
# .TEX Decoder -> Virtual 1024x512 16-bit PS1 VRAM
# ---------------------------------------------------------------------------
def decode_tex_blocks(blob: bytes) -> list[dict[str, Any]]:
    if len(blob) < 4 or blob[0] != 0x0D:
        return []
    n_blocks = struct.unpack_from("<H", blob, 2)[0]
    pos = 4
    blocks: list[dict[str, Any]] = []
    for bidx in range(n_blocks):
        if pos + 12 > len(blob):
            break
        hdr = struct.unpack_from("<I", blob, pos)[0]
        sz = hdr & 0x00FFFFFF
        fl = (hdr >> 24) & 0xFF
        vx, vy, vw, vh = struct.unpack_from("<HHHH", blob, pos + 4)
        payload = blob[pos + 12 : pos + 12 + sz]
        blocks.append({
            "bidx": bidx, "fl": fl, "vx": vx, "vy": vy, "vw": vw, "vh": vh, "payload": payload
        })
        pos += 12 + ((sz + 3) & ~3)
    return blocks


def decompress_tex_block(b: dict[str, Any]) -> bytes:
    fl, vw, vh, payload = b["fl"], b["vw"], b["vh"], b["payload"]
    mode = fl & 0x0C
    total = vw * vh * 2
    if total <= 0:
        return b""
    if mode == 4:
        return payload[:total].ljust(total, b"\x00")
    if mode == 0:
        buf = bytearray()
        i = 0
        end = max(0, len(payload) - 1)
        while i < end and len(buf) < total:
            c = struct.unpack_from("<b", payload, i)[0]
            i += 1
            if c < 0:
                cnt = -c
                buf.extend(payload[i : i + cnt])
                i += cnt
            elif c > 0:
                v = payload[i] if i < len(payload) else 0
                i += 1
                buf.extend(bytes([v]) * c)
        return bytes(buf[:total]).ljust(total, b"\x00")
    # Column-major RLE
    stride = vw * 2
    buf = bytearray(stride * vh)
    t1 = 1
    rem_h = vh
    i = 0
    end = max(0, len(payload) - 1)
    t0 = 0
    while i < end and t1 <= stride:
        c = struct.unpack_from("<b", payload, i)[0]
        i += 1
        if c < 0:
            v1 = c
            while True:
                if t0 < len(buf) and i < len(payload):
                    buf[t0] = payload[i]
                rem_h -= 1
                if rem_h > 0:
                    t0 += stride
                else:
                    rem_h = vh
                    t0 = t1
                    t1 += 1
                v1 += 1
                i += 1
                if v1 >= 0:
                    break
        elif c > 0:
            v1 = c
            val = payload[i] if i < len(payload) else 0
            while True:
                if t0 < len(buf):
                    buf[t0] = val
                rem_h -= 1
                if rem_h > 0:
                    t0 += stride
                else:
                    rem_h = vh
                    t0 = t1
                    t1 += 1
                v1 -= 1
                if v1 <= 0:
                    break
            i += 1
    return bytes(buf)


def build_vram_from_tex(tex_blob: bytes) -> bytearray:
    """Returns a 1024x512x2 byte buffer representing PS1 VRAM populated with .TEX blocks."""
    vram = bytearray(1024 * 512 * 2)
    for b in decode_tex_blocks(tex_blob):
        raw = decompress_tex_block(b)
        vx, vy, vw, vh = b["vx"], b["vy"], b["vw"], b["vh"]
        row_bytes = vw * 2
        for y in range(vh):
            dy = (vy + y) & 511
            dst_off = (dy * 1024 + (vx & 1023)) * 2
            src_off = y * row_bytes
            chunk = raw[src_off : src_off + row_bytes]
            if dst_off + len(chunk) <= len(vram):
                vram[dst_off : dst_off + len(chunk)] = chunk
    return vram


def psx15_to_rgba(c16: int) -> tuple[int, int, int, int]:
    if c16 == 0:
        return (0, 0, 0, 0)
    r = ((c16 & 0x1F) * 255) // 31
    g = (((c16 >> 5) & 0x1F) * 255) // 31
    b = (((c16 >> 10) & 0x1F) * 255) // 31
    return (r, g, b, 255)


def decode_vram_region_rgba(vram: bytearray, tp_word: int, clut_word: int,
                            u0: int, v0: int, w: int, h: int) -> Image.Image:
    tp_x = (tp_word & 0x0F) * 64
    tp_y = ((tp_word >> 4) & 0x01) * 256
    bpp = (tp_word >> 7) & 0x03  # 0=4bpp, 1=8bpp, 2=15bpp
    cx = (clut_word & 0x3F) * 16
    cy = (clut_word >> 6) & 0x1FF

    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    px = img.load()

    if bpp == 0:
        # 16-color CLUT
        clut_off = (cy * 1024 + cx) * 2
        pal = [psx15_to_rgba(struct.unpack_from("<H", vram, clut_off + i * 2)[0]) for i in range(16)]
        for y in range(h):
            vy = (tp_y + ((v0 + y) & 255)) & 511
            row_off = vy * 2048
            for x in range(w):
                uu = (u0 + x) & 255
                vx = (tp_x + (uu >> 2)) & 1023
                w16 = struct.unpack_from("<H", vram, row_off + vx * 2)[0]
                idx = (w16 >> ((uu & 3) * 4)) & 0xF
                px[x, y] = pal[idx]
    elif bpp == 1:
        # 256-color CLUT
        clut_off = (cy * 1024 + cx) * 2
        pal = [psx15_to_rgba(struct.unpack_from("<H", vram, (clut_off + i * 2) % len(vram))[0]) for i in range(256)]
        for y in range(h):
            vy = (tp_y + ((v0 + y) & 255)) & 511
            row_off = vy * 2048
            for x in range(w):
                uu = (u0 + x) & 255
                vx = (tp_x + (uu >> 1)) & 1023
                w16 = struct.unpack_from("<H", vram, row_off + vx * 2)[0]
                idx = (w16 >> ((uu & 1) * 8)) & 0xFF
                px[x, y] = pal[idx]
    else:
        for y in range(h):
            vy = (tp_y + ((v0 + y) & 255)) & 511
            row_off = vy * 2048
            for x in range(w):
                vx = (tp_x + ((u0 + x) & 255)) & 1023
                w16 = struct.unpack_from("<H", vram, row_off + vx * 2)[0]
                px[x, y] = psx15_to_rgba(w16)
    return img


def render_tex_block_preview_png(vram: bytearray, b: dict[str, Any]) -> bytes:
    """Render a single .TEX block as a readable PNG (4bpp grayscale or 15bpp CLUT)."""
    vx, vy, vw, vh = b["vx"], b["vy"], b["vw"], b["vh"]
    if vh <= 2 and vw <= 256:
        # Likely a CLUT strip — render 15bpp stretched vertically so it's visible!
        img = Image.new("RGBA", (max(1, vw), 24), (0, 0, 0, 255))
        px = img.load()
        for x in range(vw):
            off = ((vy & 511) * 1024 + ((vx + x) & 1023)) * 2
            c = psx15_to_rgba(struct.unpack_from("<H", vram, off)[0])
            for y in range(24):
                px[x, y] = (c[0], c[1], c[2], 255)
    else:
        # Render as 4bpp grayscale preview (4 pixels per 16-bit word)
        pw = max(1, vw * 4)
        ph = max(1, vh)
        img = Image.new("RGBA", (pw, ph), (0, 0, 0, 255))
        px = img.load()
        for y in range(ph):
            row_off = (((vy + y) & 511) * 1024) * 2
            for wx in range(vw):
                w16 = struct.unpack_from("<H", vram, row_off + ((vx + wx) & 1023) * 2)[0]
                for nib in range(4):
                    g = ((w16 >> (nib * 4)) & 0xF) * 17
                    px[wx * 4 + nib, y] = (g, g, g, 255)
    bio = io.BytesIO()
    img.save(bio, format="PNG")
    return bio.getvalue()


# ---------------------------------------------------------------------------
# Textured 0x42 .TMD Parser + Packed RGBA Texture Atlas
# ---------------------------------------------------------------------------
def parse_tmd_textured(tmd_blob: bytes, tex_blob: bytes | None, max_tris: int = 45000) -> tuple[dict[str, Any], bytes | None]:
    if len(tmd_blob) < 12:
        return {"error": "TMD too small"}, None
    tmd_id, flags, nobj = struct.unpack_from("<III", tmd_blob, 0)
    if tmd_id not in (0x41, 0x42) or nobj == 0 or nobj > 4096:
        return {"error": f"Unsupported TMD 0x{tmd_id:X}"}, None

    vram = build_vram_from_tex(tex_blob) if tex_blob else None
    base = 12 if flags == 0 else 0

    # Pass 1: collect all triangles + used (tpage, clut) UV bounds
    raw_tris: list[tuple[list[tuple[float, float, float]], list[tuple[float, float, float]], tuple[int, int] | None, list[tuple[int, int]]]] = []
    tile_bounds: dict[tuple[int, int], list[int]] = {}  # (tp, clut) -> [umin, vmin, umax, vmax]
    min_b = [1e9, 1e9, 1e9]
    max_b = [-1e9, -1e9, -1e9]

    for oi in range(nobj):
        hdr_off = 12 + oi * 28
        if hdr_off + 28 > len(tmd_blob):
            break
        vo, vn, _no, _nn, po, pn, _scale = struct.unpack_from("<IIIIIIi", tmd_blob, hdr_off)
        v_base = base + vo
        p = base + po
        if v_base + vn * 8 > len(tmd_blob) or p >= len(tmd_blob):
            continue

        def get_v(idx: int) -> tuple[float, float, float]:
            if idx < 0 or idx >= vn:
                return (0.0, 0.0, 0.0)
            x, y, z, _ = struct.unpack_from("<hhhh", tmd_blob, v_base + idx * 8)
            wx, wy, wz = float(x), float(-y), float(-z)
            if wx < min_b[0]: min_b[0] = wx
            if wy < min_b[1]: min_b[1] = wy
            if wz < min_b[2]: min_b[2] = wz
            if wx > max_b[0]: max_b[0] = wx
            if wy > max_b[1]: max_b[1] = wy
            if wz > max_b[2]: max_b[2] = wz
            return (wx, wy, wz)

        for _ in range(pn):
            if p + 4 > len(tmd_blob) or len(raw_tris) >= max_tris:
                break
            hdr_word = struct.unpack_from("<I", tmd_blob, p)[0]
            code = (hdr_word >> 24) & 0xFF
            if (code & 0xE0) != 0x20:
                break
            is_gouraud = (code & 0x10) != 0
            is_quad = (code & 0x08) != 0
            is_tex = (code & 0x04) != 0
            nv = 4 if is_quad else 3
            n_uv = nv if is_tex else 0
            n_col = nv if is_gouraud else 1
            total_words = 1 + n_uv + n_col + 2
            if p + total_words * 4 > len(tmd_blob):
                break

            uvs: list[tuple[int, int]] = [(0, 0)] * nv
            tile_key: tuple[int, int] | None = None
            if is_tex and vram is not None:
                uv_words = struct.unpack_from(f"<{nv}I", tmd_blob, p + 4)
                clut_w = (uv_words[0] >> 16) & 0xFFFF
                tpage_w = (uv_words[1] >> 16) & 0x19F
                tile_key = (tpage_w, clut_w)
                uvs = [(w & 0xFF, (w >> 8) & 0xFF) for w in uv_words]
                tb = tile_bounds.get(tile_key)
                if tb is None:
                    tb = [255, 255, 0, 0]
                    tile_bounds[tile_key] = tb
                for u, v in uvs:
                    if u < tb[0]: tb[0] = u
                    if v < tb[1]: tb[1] = v
                    if u > tb[2]: tb[2] = u
                    if v > tb[3]: tb[3] = v

            col_off = p + (1 + n_uv) * 4
            cols: list[tuple[float, float, float]] = []
            for ci in range(n_col):
                cw = struct.unpack_from("<I", tmd_blob, col_off + ci * 4)[0]
                r = cw & 0xFF
                g = (cw >> 8) & 0xFF
                b = (cw >> 16) & 0xFF
                if is_tex and vram is not None:
                    # PS1 modulation: 0x80 = 1.0x neutral brightness
                    r_f = min(1.35, (r if r > 8 else 128) / 115.0)
                    g_f = min(1.35, (g if g > 8 else 128) / 115.0)
                    b_f = min(1.35, (b if b > 8 else 128) / 115.0)
                else:
                    if r == 0 and g == 0 and b == 0:
                        r_f, g_f, b_f = 0.5, 0.56, 0.65
                    else:
                        r_f = min(1.0, (r * 1.45 + 28) / 255.0)
                        g_f = min(1.0, (g * 1.45 + 28) / 255.0)
                        b_f = min(1.0, (b * 1.45 + 28) / 255.0)
                cols.append((r_f, g_f, b_f))
            if not is_gouraud:
                cols = [cols[0]] * nv

            vi_off = col_off + n_col * 4
            w0, w1 = struct.unpack_from("<II", tmd_blob, vi_off)
            vidx = [w0 & 0xFFFF, (w0 >> 16) & 0xFFFF, w1 & 0xFFFF]
            if is_quad:
                vidx.append((w1 >> 16) & 0xFFFF)
            pts = [get_v(i) for i in vidx]

            raw_tris.append(([pts[0], pts[1], pts[2]], [cols[0], cols[1], cols[2]], tile_key, [uvs[0], uvs[1], uvs[2]]))
            if is_quad and len(raw_tris) < max_tris:
                raw_tris.append(([pts[1], pts[3], pts[2]], [cols[1], cols[3], cols[2]], tile_key, [uvs[1], uvs[3], uvs[2]]))
            p += total_words * 4

    # Pass 2: pack used (tpage, clut) regions into a single RGBA Texture Atlas
    atlas_png: bytes | None = None
    tile_rects: dict[tuple[int, int], tuple[int, int, int, int]] = {}  # key -> (ax, ay, u0, v0)
    atlas_w, atlas_h = 1024, 1024
    if vram is not None and tile_bounds:
        # Shelf-pack each tight region (+1px margin) into a power-of-two atlas
        # Reserve top-left 4x4 white pixel at (0,0) for untextured polygons!
        rects_to_pack = []
        for key, (u0, v0, u1, v1) in tile_bounds.items():
            rw = max(2, min(256, (u1 - u0) + 2))
            rh = max(2, min(256, (v1 - v0) + 2))
            rects_to_pack.append((rh, rw, key, u0, v0))
        rects_to_pack.sort(reverse=True)

        atlas_w = 1024
        cur_x, cur_y, shelf_h = 8, 2, 8
        placements = []
        for rh, rw, key, u0, v0 in rects_to_pack:
            if cur_x + rw + 2 > atlas_w:
                cur_x = 2
                cur_y += shelf_h + 2
                shelf_h = 0
            placements.append((cur_x, cur_y, rw, rh, key, u0, v0))
            tile_rects[key] = (cur_x, cur_y, u0, v0)
            cur_x += rw + 2
            if rh > shelf_h:
                shelf_h = rh
        need_h = cur_y + shelf_h + 4
        atlas_h = 256
        while atlas_h < need_h and atlas_h < 4096:
            atlas_h *= 2

        atlas = Image.new("RGBA", (atlas_w, atlas_h), (255, 255, 255, 255))
        for ax, ay, rw, rh, (tp_w, clut_w), u0, v0 in placements:
            patch = decode_vram_region_rgba(vram, tp_w, clut_w, u0, v0, rw, rh)
            atlas.paste(patch, (ax, ay))
        bio = io.BytesIO()
        atlas.save(bio, format="PNG")
        atlas_png = bio.getvalue()

    positions: list[float] = []
    colors: list[float] = []
    texcoords: list[float] = []
    for pts, cols, tkey, uvs in raw_tris:
        tr = tile_rects.get(tkey) if tkey is not None else None
        for i in range(3):
            positions.extend(pts[i])
            colors.extend(cols[i])
            if tr is not None:
                ax, ay, u0, v0 = tr
                texcoords.append((ax + (uvs[i][0] - u0) + 0.5) / atlas_w)
                texcoords.append((ay + (uvs[i][1] - v0) + 0.5) / atlas_h)
            else:
                # Sample the solid white pixel at (2, 2)
                texcoords.append(2.0 / atlas_w)
                texcoords.append(2.0 / atlas_h)

    if not raw_tris:
        min_b = [-100.0, -100.0, -100.0]
        max_b = [100.0, 100.0, 100.0]

    return {
        "tmd_id": f"0x{tmd_id:02X}",
        "objects": nobj,
        "triangles": len(raw_tris),
        "has_textures": atlas_png is not None,
        "atlas_size": [atlas_w, atlas_h] if atlas_png else [0, 0],
        "bounds_min": min_b,
        "bounds_max": max_b,
        "positions": positions,
        "colors": colors,
        "uvs": texcoords,
    }, atlas_png


# ---------------------------------------------------------------------------
# .OBJ -> Thousand Arms 0x42 .TMD Converter (for custom 3D locations!)
# ---------------------------------------------------------------------------
def obj_to_tmd_0x42(obj_text: str) -> bytes:
    """Convert a Wavefront .OBJ file into a valid Thousand Arms 0x42 .TMD binary."""
    verts: list[tuple[int, int, int]] = []
    tris: list[tuple[int, int, int]] = []
    for line in obj_text.splitlines():
        s = line.strip()
        if s.startswith("v "):
            parts = s.split()
            if len(parts) >= 4:
                x = max(-32767, min(32767, int(round(float(parts[1])))))
                y = max(-32767, min(32767, int(round(-float(parts[2])))))
                z = max(-32767, min(32767, int(round(-float(parts[3])))))
                verts.append((x, y, z))
        elif s.startswith("f "):
            parts = s.split()[1:]
            idxs = []
            for p in parts:
                vi = int(p.split("/")[0])
                idxs.append(vi - 1 if vi > 0 else len(verts) + vi)
            for k in range(1, len(idxs) - 1):
                tris.append((idxs[0], idxs[k], idxs[k + 1]))

    if not verts or not tris:
        raise ValueError("OBJ contains no vertices or faces")

    # Build 1-object 0x42 TMD: header(12) + obj_hdr(28) + prims + verts
    prim_buf = bytearray()
    for a, b, c in tris:
        # 0x21018000 = flat unlit triangle (4 words)
        prim_buf += struct.pack("<IIII", 0x21018000, 0x21808080, (a & 0xFFFF) | ((b & 0xFFFF) << 16), c & 0xFFFF)

    vert_buf = bytearray()
    for x, y, z in verts:
        vert_buf += struct.pack("<hhhh", x, y, z, 0)

    p_off = 28
    v_off = p_off + len(prim_buf)
    n_off = v_off + len(vert_buf)
    hdr = struct.pack("<III", 0x42, 0, 1)
    obj_hdr = struct.pack("<IIIIIIi", v_off, len(verts), n_off, 0, p_off, len(tris), 0)
    return bytes(hdr + obj_hdr + prim_buf + vert_buf)


# ---------------------------------------------------------------------------
# Character Sprite Extractor (MAIN.STM -> CHR00.TEX..CHR0D.TEX)
# ---------------------------------------------------------------------------
def extract_char_sprite_png(tex_blob: bytes, scale: int = 3) -> bytes:
    """Decode Block 0 (16-color CLUT) + Block 1 (front-facing 4bpp sprite) directly
    without overlaying other animation frames that share the same VRAM slot."""
    blocks = decode_tex_blocks(tex_blob)
    if len(blocks) < 2:
        img = Image.new("RGBA", (32 * scale, 32 * scale), (0, 0, 0, 0))
        bio = io.BytesIO(); img.save(bio, format="PNG"); return bio.getvalue()

    clut_b = next((b for b in blocks if b["vh"] == 1 and b["vw"] >= 16), blocks[0])
    spr_b = next((b for b in blocks if b is not clut_b and b["vh"] >= 16 and b["vw"] >= 4), blocks[1])

    clut_raw = decompress_tex_block(clut_b)
    pal = []
    for i in range(16):
        c16 = struct.unpack_from("<H", clut_raw, i * 2)[0] if i * 2 + 2 <= len(clut_raw) else 0
        pal.append((0, 0, 0, 0) if (i == 0 or c16 == 0) else psx15_to_rgba(c16))

    spr_raw = decompress_tex_block(spr_b)
    vw, vh = spr_b["vw"], spr_b["vh"]
    pw, ph = vw * 4, vh
    img = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
    px = img.load()
    for y in range(ph):
        for wx in range(vw):
            off = (y * vw + wx) * 2
            w16 = struct.unpack_from("<H", spr_raw, off)[0] if off + 2 <= len(spr_raw) else 0
            for nib in range(4):
                px[wx * 4 + nib, y] = pal[(w16 >> (nib * 4)) & 0xF]

    bbox = img.getbbox()
    if bbox:
        img = img.crop(bbox)
    if scale > 1:
        img = img.resize((img.width * scale, img.height * scale), Image.Resampling.NEAREST)
    bio = io.BytesIO()
    img.save(bio, format="PNG")
    return bio.getvalue()


# ---------------------------------------------------------------------------
# Full 3D Stitched World Map (All 280 AA..NT tiles + WM_COM.TEX + WM_SYM.TEX)
# ---------------------------------------------------------------------------
def build_full_worldmap_3d(disc_reader: Any) -> tuple[dict[str, Any], bytes | None]:
    """Stitch all 14x20 WORLDMAP.STM .TMD tiles + both .TEX sheets into one textured 3D world."""
    vram = bytearray(1024 * 512 * 2)
    for tname in ("WM_COM.TEX", "WM_SYM.TEX"):
        tb = disc_reader.extract_stm_file("DATA/WORLDMAP.STM", tname)
        if tb:
            for b in decode_tex_blocks(tb):
                raw = decompress_tex_block(b)
                vx, vy, vw, vh = b["vx"], b["vy"], b["vw"], b["vh"]
                rb = vw * 2
                for y in range(vh):
                    dst = (((vy + y) & 511) * 1024 + (vx & 1023)) * 2
                    chunk = raw[y * rb : y * rb + rb]
                    if dst + len(chunk) <= len(vram):
                        vram[dst : dst + len(chunk)] = chunk

    items = disc_reader.list_stm("DATA/WORLDMAP.STM")
    tmds = [it["name"] for it in items if it["ext"] == ".TMD" and len(it["name"]) == 6]
    tm1s = [it["name"] for it in items if it["ext"] == ".TM1" and len(it["name"]) == 6]

    # Scale down world coords by 1/16 so WebGL stays super crisp (tile size = 400 units)
    TILE_STEP = 400.0
    COORD_SCALE = 1.0 / 16.0

    raw_tris = []
    tile_bounds: dict[tuple[int, int], list[int]] = {}
    min_b = [1e9, 1e9, 1e9]
    max_b = [-1e9, -1e9, -1e9]
    tile_heights: dict[tuple[int, int], float] = {}

    for tname in tmds:
        r_ch, c_ch = tname[0].upper(), tname[1].upper()
        if not ("A" <= r_ch <= "N" and "A" <= c_ch <= "T"):
            continue
        row = ord(r_ch) - ord("A")
        col = ord(c_ch) - ord("A")
        ox = (col - 9.5) * TILE_STEP
        oz = (row - 6.5) * TILE_STEP

        blob = disc_reader.extract_stm_file("DATA/WORLDMAP.STM", tname)
        if not blob or len(blob) < 12:
            continue
        tmd_id, flags, nobj = struct.unpack_from("<III", blob, 0)
        if tmd_id not in (0x41, 0x42):
            continue
        base = 12 if flags == 0 else 0
        max_tile_y = 0.0

        for oi in range(nobj):
            hdr_off = 12 + oi * 28
            if hdr_off + 28 > len(blob):
                break
            vo, vn, _no, _nn, po, pn, _sc = struct.unpack_from("<IIIIIIi", blob, hdr_off)
            v_base = base + vo
            p = base + po
            if v_base + vn * 8 > len(blob) or p >= len(blob):
                continue

            def get_v(idx: int) -> tuple[float, float, float]:
                nonlocal max_tile_y
                if idx < 0 or idx >= vn:
                    return (ox, 0.0, oz)
                x, y, z, _ = struct.unpack_from("<hhhh", blob, v_base + idx * 8)
                wx = ox + x * COORD_SCALE
                wy = (-y) * COORD_SCALE
                wz = oz + (-z) * COORD_SCALE
                if wy > max_tile_y: max_tile_y = wy
                if wx < min_b[0]: min_b[0] = wx
                if wy < min_b[1]: min_b[1] = wy
                if wz < min_b[2]: min_b[2] = wz
                if wx > max_b[0]: max_b[0] = wx
                if wy > max_b[1]: max_b[1] = wy
                if wz > max_b[2]: max_b[2] = wz
                return (wx, wy, wz)

            for _ in range(pn):
                if p + 4 > len(blob):
                    break
                hdr_word = struct.unpack_from("<I", blob, p)[0]
                code = (hdr_word >> 24) & 0xFF
                if (code & 0xE0) != 0x20:
                    break
                is_gouraud = (code & 0x10) != 0
                is_quad = (code & 0x08) != 0
                is_tex = (code & 0x04) != 0
                nv = 4 if is_quad else 3
                n_uv = nv if is_tex else 0
                n_col = nv if is_gouraud else 1
                total_words = 1 + n_uv + n_col + 2
                if p + total_words * 4 > len(blob):
                    break

                uvs = [(0, 0)] * nv
                tile_key = None
                if is_tex:
                    uv_words = struct.unpack_from(f"<{nv}I", blob, p + 4)
                    clut_w = (uv_words[0] >> 16) & 0xFFFF
                    tpage_w = (uv_words[1] >> 16) & 0x19F
                    tile_key = (tpage_w, clut_w)
                    uvs = [(w & 0xFF, (w >> 8) & 0xFF) for w in uv_words]
                    tb = tile_bounds.get(tile_key)
                    if tb is None:
                        tb = [255, 255, 0, 0]
                        tile_bounds[tile_key] = tb
                    for u, v in uvs:
                        if u < tb[0]: tb[0] = u
                        if v < tb[1]: tb[1] = v
                        if u > tb[2]: tb[2] = u
                        if v > tb[3]: tb[3] = v

                col_off = p + (1 + n_uv) * 4
                cols = []
                for ci in range(n_col):
                    cw = struct.unpack_from("<I", blob, col_off + ci * 4)[0]
                    r, g, b_c = cw & 0xFF, (cw >> 8) & 0xFF, (cw >> 16) & 0xFF
                    cols.append((min(1.3, (r if r > 8 else 128) / 115.0),
                                 min(1.3, (g if g > 8 else 128) / 115.0),
                                 min(1.3, (b_c if b_c > 8 else 128) / 115.0)))
                if not is_gouraud:
                    cols = [cols[0]] * nv

                vi_off = col_off + n_col * 4
                w0, w1 = struct.unpack_from("<II", blob, vi_off)
                vidx = [w0 & 0xFFFF, (w0 >> 16) & 0xFFFF, w1 & 0xFFFF]
                if is_quad:
                    vidx.append((w1 >> 16) & 0xFFFF)
                pts = [get_v(i) for i in vidx]
                raw_tris.append(([pts[0], pts[1], pts[2]], [cols[0], cols[1], cols[2]], tile_key, [uvs[0], uvs[1], uvs[2]]))
                if is_quad:
                    raw_tris.append(([pts[1], pts[3], pts[2]], [cols[1], cols[3], cols[2]], tile_key, [uvs[1], uvs[3], uvs[2]]))
                p += total_words * 4

        tile_heights[(row, col)] = max_tile_y

    # Pack worldmap RGBA atlas
    atlas_w, atlas_h = 1024, 1024
    tile_rects: dict[tuple[int, int], tuple[int, int, int, int]] = {}
    rects_to_pack = []
    for key, (u0, v0, u1, v1) in tile_bounds.items():
        rw = max(2, min(256, (u1 - u0) + 2))
        rh = max(2, min(256, (v1 - v0) + 2))
        rects_to_pack.append((rh, rw, key, u0, v0))
    rects_to_pack.sort(reverse=True)
    cur_x, cur_y, shelf_h = 8, 2, 8
    placements = []
    for rh, rw, key, u0, v0 in rects_to_pack:
        if cur_x + rw + 2 > atlas_w:
            cur_x = 2; cur_y += shelf_h + 2; shelf_h = 0
        placements.append((cur_x, cur_y, rw, rh, key, u0, v0))
        tile_rects[key] = (cur_x, cur_y, u0, v0)
        cur_x += rw + 2
        if rh > shelf_h: shelf_h = rh
    need_h = cur_y + shelf_h + 4
    atlas_h = 256
    while atlas_h < need_h and atlas_h < 4096:
        atlas_h *= 2
    atlas = Image.new("RGBA", (atlas_w, atlas_h), (255, 255, 255, 255))
    for ax, ay, rw, rh, (tp_w, clut_w), u0, v0 in placements:
        atlas.paste(decode_vram_region_rgba(vram, tp_w, clut_w, u0, v0, rw, rh), (ax, ay))
    bio = io.BytesIO()
    atlas.save(bio, format="PNG")
    atlas_png = bio.getvalue()

    positions, colors, texcoords = [], [], []
    for pts, cols, tkey, uvs in raw_tris:
        tr = tile_rects.get(tkey) if tkey is not None else None
        for i in range(3):
            positions.extend(pts[i])
            colors.extend(cols[i])
            if tr is not None:
                ax, ay, u0, v0 = tr
                texcoords.append((ax + (uvs[i][0] - u0) + 0.5) / atlas_w)
                texcoords.append((ay + (uvs[i][1] - v0) + 0.5) / atlas_h)
            else:
                texcoords.append(2.0 / atlas_w)
                texcoords.append(2.0 / atlas_h)

    landmarks = []
    for tm in tm1s:
        row = ord(tm[0].upper()) - ord("A")
        col = ord(tm[1].upper()) - ord("A")
        lx = round((col - 9.5) * TILE_STEP)
        lz = round((row - 6.5) * TILE_STEP)
        ly = round(tile_heights.get((row, col), 20.0))
        landmarks.append({"cell": tm[:2], "x": lx, "y": ly, "z": lz})

    return {
        "name": "WORLDMAP.STM (All 280 Tiles)",
        "tex_name": "WM_COM.TEX + WM_SYM.TEX",
        "objects": len(tmds),
        "triangles": len(raw_tris),
        "has_textures": True,
        "atlas_size": [atlas_w, atlas_h],
        "bounds_min": min_b,
        "bounds_max": max_b,
        "positions": positions,
        "colors": colors,
        "uvs": texcoords,
        "landmarks": landmarks,
    }, atlas_png


def sample_mesh_floor_points(mesh: dict[str, Any], count: int = 8) -> list[list[int]]:
    """Find real walkable floor positions on the loaded .TMD mesh (in PS1 coords x,y,z)."""
    pos = mesh.get("positions", [])
    if len(pos) < 9:
        return [[0, 0, 0] for _ in range(count)]
    # Collect centroids of nearly-horizontal floor triangles (|ny| > 0.7)
    floor_pts: list[tuple[float, float, float]] = []
    for i in range(0, len(pos) - 8, 9):
        x0, y0, z0 = pos[i], pos[i+1], pos[i+2]
        x1, y1, z1 = pos[i+3], pos[i+4], pos[i+5]
        x2, y2, z2 = pos[i+6], pos[i+7], pos[i+8]
        ux, uy, uz = x1 - x0, y1 - y0, z1 - z0
        vx, vy, vz = x2 - x0, y2 - y0, z2 - z0
        nx = uy * vz - uz * vy
        ny = uz * vx - ux * vz
        nz = ux * vy - uy * vx
        nl = (nx*nx + ny*ny + nz*nz) ** 0.5
        if nl > 1e-3 and abs(ny) / nl > 0.72:
            cx, cy, cz = (x0+x1+x2)/3.0, (y0+y1+y2)/3.0, (z0+z1+z2)/3.0
            floor_pts.append((cx, cy, cz))
    if not floor_pts:
        bmin = mesh.get("bounds_min", [0,0,0])
        bmax = mesh.get("bounds_max", [0,0,0])
        cx, cy, cz = (bmin[0]+bmax[0])*0.5, bmin[1], (bmin[2]+bmax[2])*0.5
        return [[int(cx), int(-cy), int(-cz)] for _ in range(count)]

    # Sort by distance from median center so spawn/NPCs sit right on main streets/plaza!
    mx = sorted(p[0] for p in floor_pts)[len(floor_pts)//2]
    my = sorted(p[1] for p in floor_pts)[len(floor_pts)//2]
    mz = sorted(p[2] for p in floor_pts)[len(floor_pts)//2]
    floor_pts.sort(key=lambda p: (p[0]-mx)**2 + (p[2]-mz)**2 + ((p[1]-my)*4.0)**2)

    picked: list[list[int]] = []
    min_sep_sq = 240.0 * 240.0
    for cx, cy, cz in floor_pts:
        if all((cx - px)**2 + (cz - pz)**2 >= min_sep_sq for px, _, pz in picked):
            picked.append([cx, cy, cz])
            if len(picked) >= count:
                break
    while len(picked) < count:
        picked.append(picked[-1])
    # Convert WebGL (wx, wy, wz) back to PS1 (x=wx, y=-wy, z=-wz)
    return [[int(round(p[0])), int(round(-p[1])), int(round(-p[2]))] for p in picked]

