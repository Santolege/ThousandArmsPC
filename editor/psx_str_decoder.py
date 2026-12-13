#!/usr/bin/env python3
"""
Fast PS1 .STR (MDEC v2/v3) Video Decoder for Thousand Arms Studio.
Uses compiled native psx_str_native.dll (<1 ms/frame) for smooth real-time playback.
"""
from __future__ import annotations

import ctypes
import io
import pathlib
import struct
from typing import Any
from PIL import Image

_DLL_PATH = pathlib.Path(__file__).resolve().parent / "psx_str_native.dll"
_NATIVE = None
if _DLL_PATH.is_file():
    try:
        _NATIVE = ctypes.CDLL(str(_DLL_PATH))
        _NATIVE.decode_psx_bs_frame.argtypes = [
            ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_char_p
        ]
        _NATIVE.decode_psx_bs_frame.restype = ctypes.c_int
        _NATIVE.decode_xa_adpcm_sectors.argtypes = [
            ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p
        ]
        _NATIVE.decode_xa_adpcm_sectors.restype = ctypes.c_int
    except Exception as _exc:
        print(f"[Studio] psx_str_native.dll load warning: {_exc}")
        _NATIVE = None


def scan_str_frames(disc_reader: Any, str_path: str) -> dict[str, Any]:
    """Scan all video frame locations inside a PS1 .STR file."""
    entry = disc_reader.find_file(str_path)
    if not entry:
        return {"error": f"{str_path} not found"}
    start_lba = entry["lba"]
    n_sec = entry["size"] // 2048
    frames: list[dict[str, Any]] = []
    width, height = 320, 240
    cur_frame_no = -1
    cur_chunks: list[int] = []
    cur_chunk_cnt = 0

    for i in range(n_sec):
        sec = disc_reader.read_sector(start_lba + i)
        magic = struct.unpack_from("<I", sec, 0)[0]
        if magic != 0x80010160:
            continue
        chunk_idx, chunk_cnt, frame_no, _frame_bytes, w, h = struct.unpack_from("<HHIIHH", sec, 4)
        if chunk_idx == 0:
            if cur_chunks and len(cur_chunks) == cur_chunk_cnt:
                frames.append({"frame_no": cur_frame_no, "lbas": cur_chunks, "w": width, "h": height})
            cur_frame_no = frame_no
            cur_chunk_cnt = chunk_cnt
            cur_chunks = [start_lba + i]
            if 16 <= w <= 640 and 16 <= h <= 480:
                width, height = w, h
        elif frame_no == cur_frame_no:
            cur_chunks.append(start_lba + i)
    if cur_chunks and len(cur_chunks) == cur_chunk_cnt:
        frames.append({"frame_no": cur_frame_no, "lbas": cur_chunks, "w": width, "h": height})
    return {"path": str_path, "width": width, "height": height, "fps": 15, "frame_count": len(frames), "frames": frames}


def decode_str_frame_jpeg(disc_reader: Any, frame_info: dict[str, Any]) -> bytes:
    """Decode a single PS1 MDEC v2/v3 frame to RGB JPEG bytes (<1ms via native DLL)."""
    lbas = frame_info["lbas"]
    w = frame_info["w"]
    h = frame_info["h"]
    raw = b"".join(disc_reader.read_sector(lba)[32:] for lba in lbas)
    if _NATIVE is not None and len(raw) >= 10:
        buf = ctypes.create_string_buffer(w * h * 3)
        if _NATIVE.decode_psx_bs_frame(raw, len(raw), w, h, buf):
            img = Image.frombytes("RGB", (w, h), buf.raw)
            bio = io.BytesIO()
            img.save(bio, format="JPEG", quality=86)
            return bio.getvalue()
    img = Image.new("RGB", (w, h), (16, 20, 30))
    bio = io.BytesIO()
    img.save(bio, format="JPEG", quality=82)
    return bio.getvalue()


def decode_str_audio_wav(disc_reader: Any, str_path: str) -> bytes | None:
    """Extract & decode interleaved XA-ADPCM audio sectors from a PS1 .STR into a 16-bit Stereo WAV."""
    if _NATIVE is None:
        return None
    entry = disc_reader.find_file(str_path)
    if not entry:
        return None
    start_lba = entry["lba"]
    n_sec = entry["size"] // 2048

    xa_chunks = bytearray()
    sample_rate = 37800
    stereo = 1
    n_xa = 0

    with disc_reader._lock:
        for i in range(n_sec):
            disc_reader.fp.seek((start_lba + i) * 2352)
            raw2352 = disc_reader.fp.read(2352)
            if len(raw2352) < 2352:
                break
            submode = raw2352[18]
            coding = raw2352[19]
            # Form 2 (0x20) + Audio (0x04)
            if (submode & 0x24) == 0x24:
                if n_xa == 0:
                    stereo = 1 if (coding & 0x01) else 0
                    sample_rate = 18900 if (coding & 0x04) else 37800
                xa_chunks.extend(raw2352[24 : 24 + 2324])
                n_xa += 1

    if n_xa == 0:
        return None

    # Each XA sector produces 18*4*28 = 2016 stereo frames (or 4032 mono->stereo frames)
    max_frames = n_xa * (2016 if stereo else 4032)
    pcm_buf = (ctypes.c_int16 * (max_frames * 2))()
    frames = _NATIVE.decode_xa_adpcm_sectors(bytes(xa_chunks), n_xa, stereo, pcm_buf)
    if frames <= 0:
        return None

    pcm_bytes = ctypes.string_at(pcm_buf, frames * 4)
    data_sz = len(pcm_bytes)
    wav_hdr = struct.pack(
        "<4sI4s4sIHHIIHH4sI",
        b"RIFF", 36 + data_sz, b"WAVE",
        b"fmt ", 16, 1, 2, sample_rate, sample_rate * 4, 4, 16,
        b"data", data_sz,
    )
    return wav_hdr + pcm_bytes
