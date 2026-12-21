#!/usr/bin/env python3
"""
Thousand Arms Studio — Game Editor Backend Server (v2: Full Textured 3D + NPC/Triggers + .TEX + Items + .OBJ->.TMD)
====================================================================================================================
Pure Python 3.13 + Pillow local API & web server for editing and extending Thousand Arms PC.
"""

from __future__ import annotations

import base64
import csv
import io
import json
import mimetypes
import os
import pathlib
import re
import struct
import subprocess
import sys
import threading
import urllib.parse
import webbrowser
import zipfile
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any

EDITOR_DIR = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(EDITOR_DIR))
import psx_tex_tmd as pt
import psx_str_decoder as sd

ROOT_DIR = EDITOR_DIR.parent
WEB_DIR = EDITOR_DIR / "web"
MOD_DIR = ROOT_DIR / "mods" / "editor_project"
MOVIES_DIR = MOD_DIR / "movies"
OVERRIDES_DIR = MOD_DIR / "overrides"
TEX_OVERRIDES_DIR = MOD_DIR / "tex_overrides"

for _d in (MOD_DIR, MOVIES_DIR, OVERRIDES_DIR, TEX_OVERRIDES_DIR):
    _d.mkdir(parents=True, exist_ok=True)


class DiscReader:
    def __init__(self, bin_path: pathlib.Path):
        self.bin_path = bin_path
        self._lock = threading.Lock()
        self.fp = bin_path.open("rb")
        pvd = self.read_sector(16)
        if pvd[1:6] != b"CD001":
            raise ValueError(f"Not an ISO9660 image: {bin_path}")
        self.root_lba = struct.unpack_from("<I", pvd, 156 + 2)[0]
        self.root_len = struct.unpack_from("<I", pvd, 156 + 10)[0]
        self._files_cache: list[dict[str, Any]] | None = None
        self._stm_toc_cache: dict[int, list[dict[str, Any]]] = {}

    def read_sector(self, lba: int) -> bytes:
        with self._lock:
            self.fp.seek(lba * 2352 + 24)
            return self.fp.read(2048)

    def list_files(self) -> list[dict[str, Any]]:
        if self._files_cache is not None:
            return self._files_cache
        out: list[dict[str, Any]] = []

        def walk(dir_lba: int, dir_len: int, prefix: str = "") -> None:
            nsec = (dir_len + 2047) // 2048
            data = b"".join(self.read_sector(dir_lba + i) for i in range(nsec))
            pos = 0
            while pos < dir_len:
                rlen = data[pos]
                if rlen == 0:
                    pos = ((pos // 2048) + 1) * 2048
                    continue
                elba = struct.unpack_from("<I", data, pos + 2)[0]
                esize = struct.unpack_from("<I", data, pos + 10)[0]
                flags = data[pos + 25]
                nlen = data[pos + 32]
                name = data[pos + 33 : pos + 33 + nlen].decode("ascii", "ignore").split(";")[0]
                if name not in ("\x00", "\x01", ""):
                    full = f"{prefix}/{name}" if prefix else name
                    if flags & 2:
                        walk(elba, esize, full)
                    else:
                        out.append({"path": full, "lba": elba, "size": esize})
                pos += rlen

        walk(self.root_lba, self.root_len)
        self._files_cache = out
        return out

    def find_file(self, rel_path: str) -> dict[str, Any] | None:
        want = rel_path.strip("/").upper()
        for f in self.list_files():
            if f["path"].upper() == want:
                return f
        return None

    def list_stm(self, stm_path: str) -> list[dict[str, Any]]:
        entry = self.find_file(stm_path)
        if not entry:
            return []
        stm_lba = entry["lba"]
        if stm_lba in self._stm_toc_cache:
            return self._stm_toc_cache[stm_lba]
        toc_raw = b"".join(self.read_sector(stm_lba + i)[32:] for i in range(6))
        items: list[dict[str, Any]] = []
        pos = 0
        while pos + 20 <= len(toc_raw):
            fn_b, sz, sec_off = struct.unpack_from("<12sII", toc_raw, pos)
            if fn_b[0] == 0:
                break
            fn = fn_b.split(b"\x00")[0].decode("ascii", "replace")
            ext = pathlib.Path(fn).suffix.upper()
            items.append({"name": fn, "size": sz, "sec_off": sec_off, "ext": ext})
            pos += 20
        self._stm_toc_cache[stm_lba] = items
        return items

    def extract_stm_file(self, stm_path: str, filename: str) -> bytes | None:
        # Check custom override first!
        safe_stm = stm_path.replace("/", "_").replace("\\", "_").upper()
        ov = OVERRIDES_DIR / safe_stm / filename.upper()
        if ov.is_file():
            return ov.read_bytes()

        entry = self.find_file(stm_path)
        if not entry:
            return None
        stm_lba = entry["lba"]
        want = filename.upper()
        for it in self.list_stm(stm_path):
            if it["name"].upper() == want:
                sz = it["size"]
                sec_off = it["sec_off"]
                n_sec = (sz + 2015) // 2016
                raw = b"".join(self.read_sector(stm_lba + sec_off + i)[32:] for i in range(n_sec))
                return raw[:sz]
        return None

    def find_matching_tex(self, stm_path: str, tmd_name: str) -> str | None:
        items = self.list_stm(stm_path)
        texes = [it["name"] for it in items if it["ext"] == ".TEX"]
        if not texes:
            return None
        stem = pathlib.Path(tmd_name).stem.upper()
        # Exact match (e.g. TR-B-00.TMD -> TR-B-00.TEX)
        for t in texes:
            if pathlib.Path(t).stem.upper() == stem:
                return t
        # Prefix match (e.g. TR-B-01A.TMD -> TR-B-01.TEX)
        for t in texes:
            ts = pathlib.Path(t).stem.upper()
            if stem.startswith(ts) or ts.startswith(stem[:6]):
                return t
        return texes[0]


def tmd_to_obj(mesh: dict[str, Any]) -> str:
    pos = mesh.get("positions", [])
    lines = ["# Exported from Thousand Arms Studio"]
    n_v = len(pos) // 3
    for i in range(n_v):
        lines.append(f"v {pos[i*3]:.3f} {pos[i*3+1]:.3f} {pos[i*3+2]:.3f}")
    for t in range(0, n_v, 3):
        lines.append(f"f {t+1} {t+2} {t+3}")
    return "\n".join(lines) + "\n"


# ---------------------------------------------------------------------------
# Seed Data (with real NPCs & Triggers positioned on location geometry!)
# ---------------------------------------------------------------------------
VANILLA_LOCATIONS = [
    {
        "id": "loc_kant", "name": "Kant", "stm": "DATA/LANG.STM", "default_tmd": "", "map_id": 1, "disc": 1,
        "type": "town", "custom": False, "spawn": [0, 0, 0], "ambient": "#8ec5ff",
        "description": "Meis's hometown — the starting location of the game.",
        "npcs": [
            {"name": "Meis's Father (Jackett)", "x": 240, "y": 0, "z": -320, "dialogue_hash": ""},
            {"name": "Kant Villager", "x": -420, "y": 0, "z": 180, "dialogue_hash": ""},
        ],
        "triggers": [
            {"name": "Exit to World Map", "x": 0, "y": 0, "z": 900, "target": "worldmap"},
            {"name": "Blacksmith Entrance", "x": 380, "y": 0, "z": -450, "target": "loc_kant_forge"},
        ],
    },
    {
        "id": "loc_boiz", "name": "Boyzby", "stm": "DATA/BOIZ.STM", "default_tmd": "TR-B-00.TMD", "map_id": 2, "disc": 1,
        "type": "town", "custom": False, "spawn": [1680, 0, 4690], "ambient": "#ffd89b",
        "description": "The port town of Boyzby, where Meis meets Sodina.",
        "npcs": [
            {"name": "Sodina", "x": 1420, "y": -40, "z": 3950, "dialogue_hash": ""},
            {"name": "Boyzby Blacksmith", "x": 2250, "y": -40, "z": 4120, "dialogue_hash": ""},
            {"name": "Item Merchant", "x": 960, "y": -40, "z": 4450, "dialogue_hash": ""},
            {"name": "Port Guard", "x": 1840, "y": -40, "z": 5180, "dialogue_hash": ""},
        ],
        "triggers": [
            {"name": "Exit to World Map", "x": 1680, "y": -20, "z": 5650, "target": "worldmap"},
            {"name": "Inn Entrance", "x": 1150, "y": -20, "z": 3600, "target": "loc_boiz_inn"},
            {"name": "Event: Meeting Sodina", "x": 1520, "y": -20, "z": 4200, "target": "quest_welcome"},
        ],
    },
    {
        "id": "loc_trad", "name": "Tradnor", "stm": "DATA/TRAD.STM", "default_tmd": "", "map_id": 3, "disc": 1,
        "type": "town", "custom": False, "spawn": [0, 0, 0], "ambient": "#c9e4ff",
        "description": "A major trading city with a forge and shrine.",
        "npcs": [
            {"name": "Wyna", "x": 300, "y": 0, "z": -200, "dialogue_hash": ""},
            {"name": "Forge Master", "x": -350, "y": 0, "z": 250, "dialogue_hash": ""},
        ],
        "triggers": [
            {"name": "To Tradnor II", "x": 0, "y": 0, "z": -900, "target": "loc_trad2"},
            {"name": "Exit to World Map", "x": 0, "y": 0, "z": 950, "target": "worldmap"},
        ],
    },
    {"id": "loc_trad2", "name": "Tradnor District 2", "stm": "DATA/TRAD2.STM", "default_tmd": "", "map_id": 4, "disc": 1, "type": "town", "custom": False, "spawn": [0, 0, 0], "ambient": "#c9e4ff", "description": "Second district of Tradnor.", "npcs": [{"name": "Rare Mineral Merchant", "x": 200, "y": 0, "z": -150, "dialogue_hash": ""}], "triggers": [{"name": "Back to Tradnor I", "x": 0, "y": 0, "z": 600, "target": "loc_trad"}]},
    {"id": "loc_jual", "name": "Jual", "stm": "DATA/JUAL.STM", "default_tmd": "", "map_id": 5, "disc": 1, "type": "town", "custom": False, "spawn": [0, 0, 0], "ambient": "#ffb6c1", "description": "The resort town of Jual.", "npcs": [{"name": "Milia", "x": 180, "y": 0, "z": -120, "dialogue_hash": ""}], "triggers": [{"name": "Exit to World Map", "x": 0, "y": 0, "z": 800, "target": "worldmap"}]},
    {"id": "loc_shalan", "name": "Shalan", "stm": "DATA/SHALAN.STM", "default_tmd": "", "map_id": 6, "disc": 1, "type": "town", "custom": False, "spawn": [0, 0, 0], "ambient": "#d4f0c0", "description": "The city of Shalan.", "npcs": [{"name": "Shalan Elder", "x": -140, "y": 0, "z": -220, "dialogue_hash": ""}], "triggers": [{"name": "Exit to World Map", "x": 0, "y": 0, "z": 800, "target": "worldmap"}]},
    {"id": "loc_wano", "name": "Wano", "stm": "DATA/WANO.STM", "default_tmd": "", "map_id": 7, "disc": 1, "type": "town", "custom": False, "spawn": [0, 0, 0], "ambient": "#f5d0a9", "description": "The eastern town of Wano.", "npcs": [{"name": "Soushi", "x": 220, "y": 0, "z": -260, "dialogue_hash": ""}], "triggers": [{"name": "Exit to World Map", "x": 0, "y": 0, "z": 800, "target": "worldmap"}]},
    {"id": "loc_mori", "name": "Mori Forest", "stm": "DATA/MORI.STM", "default_tmd": "", "map_id": 8, "disc": 1, "type": "dungeon", "custom": False, "spawn": [0, 0, 0], "ambient": "#76c893", "description": "Forest dungeon.", "npcs": [{"name": "Treasure Chest #1", "x": 320, "y": 0, "z": -420, "dialogue_hash": ""}], "triggers": [{"name": "Forest Boss Arena", "x": 0, "y": 0, "z": -1100, "target": "battle_boss"}]},
    {"id": "loc_myst", "name": "Mystic Ruins", "stm": "DATA/MYST.STM", "default_tmd": "", "map_id": 9, "disc": 1, "type": "dungeon", "custom": False, "spawn": [0, 0, 0], "ambient": "#a5b4fc", "description": "Mysterious ancient ruins.", "npcs": [], "triggers": [{"name": "Ruins Altar", "x": 0, "y": 0, "z": -600, "target": "quest_welcome"}]},
    {"id": "loc_fear", "name": "Fear Fortress", "stm": "DATA/FEAR.STM", "default_tmd": "", "map_id": 10, "disc": 1, "type": "dungeon", "custom": False, "spawn": [0, 0, 0], "ambient": "#9d4edd", "description": "Dark fortress dungeon.", "npcs": [{"name": "Dark Knight", "x": 0, "y": 0, "z": -500, "dialogue_hash": ""}], "triggers": [{"name": "Throne Room", "x": 0, "y": 0, "z": -1000, "target": "loc_dianova"}]},
    {"id": "loc_sear", "name": "Sear Shrine", "stm": "DATA/SEAR.STM", "default_tmd": "", "map_id": 11, "disc": 1, "type": "dungeon", "custom": False, "spawn": [0, 0, 0], "ambient": "#48cae4", "description": "Coastal shrine location.", "npcs": [], "triggers": []},
    {"id": "loc_point", "name": "Point Region", "stm": "DATA/POINT.STM", "default_tmd": "", "map_id": 12, "disc": 1, "type": "dungeon", "custom": False, "spawn": [0, 0, 0], "ambient": "#f4a261", "description": "Southern continent Point towns and story zones.", "npcs": [], "triggers": []},
    {"id": "loc_dianova", "name": "Dianova", "stm": "DATA/DIANOVA.STM", "default_tmd": "", "map_id": 13, "disc": 1, "type": "special", "custom": False, "spawn": [0, 0, 0], "ambient": "#e0aaff", "description": "Special story arena of Dianova.", "npcs": [{"name": "Final Boss", "x": 0, "y": 0, "z": -600, "dialogue_hash": ""}], "triggers": []},
]

VANILLA_WORLDMAP_PINS = [
    # Exact entrance coordinates extracted directly from DATA/MAIN.STM -> WORLDMAP.BIN (0x800B24F0 & 0x800B2790)
    {"id": "pin_kant",      "name": "Kant",                         "location_id": "loc_kant",    "x":  2824, "y": 51, "z": -1968, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_boiz",      "name": "Boyzby",                       "location_id": "loc_boiz",    "x":  2288, "y": 50, "z": -1525, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_tradguld",  "name": "Tradguld",                     "location_id": "loc_trad",    "x":  3070, "y": 50, "z": -1683, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_fort_teve", "name": "Fort Teve",                    "location_id": "loc_trad",    "x":  2038, "y": 55, "z": -2275, "type": "dungeon", "unlocked": True,  "flag": 0},
    {"id": "pin_lucent",    "name": "Lucent Cave",                  "location_id": "loc_trad",    "x":  1488, "y": 47, "z": -1588, "type": "dungeon", "unlocked": True,  "flag": 0},
    {"id": "pin_trad_ruin", "name": "Tradguld Ruins",               "location_id": "loc_trad",    "x":  2138, "y": 76, "z":  -840, "type": "dungeon", "unlocked": True,  "flag": 0},
    {"id": "pin_sear_port", "name": "Sear Port",                    "location_id": "loc_sear",    "x":   955, "y": 40, "z": -1275, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_sear_isle", "name": "Volcanic Island (Sear)",       "location_id": "loc_sear",    "x":  3435, "y": 73, "z": -1010, "type": "dungeon", "unlocked": False, "flag": 15},
    {"id": "pin_tokio_pt",  "name": "Tokio Point",                  "location_id": "loc_point",   "x":  1960, "y": 44, "z":   363, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_juke_pt",   "name": "Juke Point",                   "location_id": "loc_point",   "x":  3450, "y": 52, "z":  1388, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_bukuro_pt", "name": "Bukuro Point",                 "location_id": "loc_point",   "x":  1413, "y": 50, "z":  2088, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_sinaga_pt", "name": "Sinaga Point",                 "location_id": "loc_point",   "x":  -338, "y": 44, "z":  2213, "type": "town",    "unlocked": True,  "flag": 0},
    {"id": "pin_west_pt",   "name": "West Point",                   "location_id": "loc_point",   "x":   138, "y": 49, "z":   238, "type": "trigger", "unlocked": True,  "flag": 0},
    {"id": "pin_canyon_pt", "name": "Point Canyon",                 "location_id": "loc_point",   "x":  1013, "y": 55, "z":  1085, "type": "dungeon", "unlocked": False, "flag": 20},
    {"id": "pin_plat_pt",   "name": "Point Plateau",                "location_id": "loc_point",   "x":   888, "y": 48, "z":   735, "type": "dungeon", "unlocked": False, "flag": 20},
    {"id": "pin_lang_dock", "name": "Langoud Port (Trigger)",       "location_id": "loc_point",   "x":  2123, "y": 37, "z":   238, "type": "trigger", "unlocked": True,  "flag": 0},
    {"id": "pin_fear",      "name": "Fear Fortress",                "location_id": "loc_fear",    "x": -2525, "y": 45, "z":  1323, "type": "dungeon", "unlocked": False, "flag": 25},
    {"id": "pin_mori_s",    "name": "Mori Forest (South)",          "location_id": "loc_mori",    "x": -2165, "y": 53, "z":   725, "type": "dungeon", "unlocked": True,  "flag": 0},
    {"id": "pin_mori_n",    "name": "Mori Forest (North)",          "location_id": "loc_mori",    "x": -2185, "y": 48, "z":   -93, "type": "dungeon", "unlocked": True,  "flag": 0},
    {"id": "pin_myst",      "name": "Mystic Ruins",                 "location_id": "loc_myst",    "x": -2335, "y": 55, "z":  -593, "type": "dungeon", "unlocked": False, "flag": 10},
    {"id": "pin_dianova",   "name": "Dianova",                      "location_id": "loc_dianova", "x": -1538, "y": 51, "z": -1428, "type": "town",    "unlocked": False, "flag": 30},
    {"id": "pin_fortress",  "name": "Floating Fortress (Dark Fort)","location_id": "loc_dianova", "x":  -497, "y": 65, "z": -1578, "type": "special", "unlocked": False, "flag": 30},
]

VANILLA_CHARACTERS = [
    {"id": "char_meis", "slot": 0, "sprite_id": 0, "name": "Meis Triumph", "role": "party", "level": 1, "hp": 120, "max_hp": 120, "ep": 40, "max_ep": 40, "atk": 24, "def": 18, "spd": 20, "intimacy": 0, "override_ram": False, "bio": "Main protagonist and aspiring Spirit Blacksmith."},
    {"id": "char_sodina", "slot": 1, "sprite_id": 1, "name": "Sodina Dawnfried", "role": "heroine", "level": 1, "hp": 95, "max_hp": 95, "ep": 65, "max_ep": 65, "atk": 18, "def": 16, "spd": 22, "intimacy": 5, "override_ram": False, "bio": "Main heroine, healer, and Spirit Forging partner."},
    {"id": "char_wyna", "slot": 2, "sprite_id": 3, "name": "Wyna Grapple", "role": "heroine", "level": 5, "hp": 140, "max_hp": 140, "ep": 55, "max_ep": 55, "atk": 28, "def": 22, "spd": 19, "intimacy": 3, "override_ram": False, "bio": "Strong melee warrior and heroine."},
    {"id": "char_kyle", "slot": 3, "sprite_id": 6, "name": "Kyle", "role": "party", "level": 6, "hp": 160, "max_hp": 160, "ep": 45, "max_ep": 45, "atk": 32, "def": 25, "spd": 17, "intimacy": 0, "override_ram": False, "bio": "Silver-armored knight and loyal companion of Meis."},
    {"id": "char_muza", "slot": 4, "sprite_id": 8, "name": "Muza", "role": "party", "level": 8, "hp": 185, "max_hp": 185, "ep": 50, "max_ep": 50, "atk": 36, "def": 28, "spd": 18, "intimacy": 0, "override_ram": False, "bio": "Mysterious silver-haired swordsman."},
    {"id": "char_soushi", "slot": 5, "sprite_id": 5, "name": "Soushi", "role": "party", "level": 10, "hp": 170, "max_hp": 170, "ep": 70, "max_ep": 70, "atk": 34, "def": 24, "spd": 28, "intimacy": 0, "override_ram": False, "bio": "Ninja from Wano."},
    {"id": "char_nelsha", "slot": 6, "sprite_id": 13, "name": "Nelsha", "role": "heroine", "level": 12, "hp": 150, "max_hp": 150, "ep": 90, "max_ep": 90, "atk": 26, "def": 22, "spd": 24, "intimacy": 3, "override_ram": False, "bio": "Mysterious green-cloaked mage."},
    {"id": "char_milia", "slot": 7, "sprite_id": 10, "name": "Milia", "role": "heroine", "level": 4, "hp": 90, "max_hp": 90, "ep": 75, "max_ep": 75, "atk": 16, "def": 14, "spd": 25, "intimacy": 4, "override_ram": False, "bio": "Energetic heroine for dating and forging."},
    {"id": "char_jyabil", "slot": 8, "sprite_id": 7, "name": "Jyabil", "role": "heroine", "level": 9, "hp": 135, "max_hp": 135, "ep": 80, "max_ep": 80, "atk": 25, "def": 20, "spd": 23, "intimacy": 2, "override_ram": False, "bio": "Bold and independent heroine."},
    {"id": "char_kyleen", "slot": 9, "sprite_id": 2, "name": "Kyleen", "role": "heroine", "level": 4, "hp": 100, "max_hp": 100, "ep": 70, "max_ep": 70, "atk": 17, "def": 15, "spd": 21, "intimacy": 2, "override_ram": False, "bio": "Bespectacled scholar heroine."},
    {"id": "char_kyoka", "slot": 10, "sprite_id": 11, "name": "Kyoka", "role": "heroine", "level": 8, "hp": 125, "max_hp": 125, "ep": 85, "max_ep": 85, "atk": 22, "def": 19, "spd": 24, "intimacy": 2, "override_ram": False, "bio": "Kimono-clad heroine from Wano."},
]

VANILLA_ITEMS = [
    {"id": 0, "name": "Potion", "category": "item", "power": 50, "price": 10, "qty": 5, "give_in_ram": False, "desc": "Restores HP."},
    {"id": 9, "name": "Elixir", "category": "item", "power": 30, "price": 50, "qty": 3, "give_in_ram": False, "desc": "Restores EP."},
    {"id": 53, "name": "Diary", "category": "key", "power": 0, "price": 2, "qty": 1, "give_in_ram": False, "desc": "Increases the Intimacy Level."},
    {"id": 55, "name": "Red Feather", "category": "key", "power": 0, "price": 2, "qty": 1, "give_in_ram": False, "desc": "Increases the Intimacy Level."},
    {"id": 182, "name": "S.Knight", "category": "weapon", "power": 180, "price": 0, "qty": 1, "give_in_ram": False, "desc": "Vintage weapon, Sodine Knight."},
    {"id": 183, "name": "GreatAxe", "category": "weapon", "power": 195, "price": 0, "qty": 1, "give_in_ram": False, "desc": "Vintage weapon, Great Axe."},
    {"id": 184, "name": "Misame", "category": "weapon", "power": 190, "price": 0, "qty": 1, "give_in_ram": False, "desc": "Vintage weapon, Misame-No-Ouzuka."},
    {"id": 185, "name": "A.Heart", "category": "weapon", "power": 175, "price": 0, "qty": 1, "give_in_ram": False, "desc": "Vintage weapon, Angel Heart."},
    {"id": 186, "name": "GaiaMaul", "category": "weapon", "power": 210, "price": 0, "qty": 1, "give_in_ram": False, "desc": "Vintage weapon, Gaia Maul."},
    {"id": 187, "name": "GaleEpee", "category": "weapon", "power": 185, "price": 0, "qty": 1, "give_in_ram": False, "desc": "Vintage weapon, Gale Epee."},
    {"id": 188, "name": "School Girl", "category": "weapon", "power": 220, "price": 0, "qty": 1, "give_in_ram": False, "desc": "Vintage weapon, a school girl uniform."},
    {"id": 200, "name": "Heal", "category": "spell", "power": 30, "price": 11, "qty": 1, "give_in_ram": False, "desc": "Minor HP recovery; damages undead"},
]

DEFAULT_QUESTS = [
    {
        "id": "quest_welcome",
        "title": "Sample Quest: Secret of Boyzby",
        "enabled": False,
        "trigger_type": "hotkey",
        "trigger_value": "F11",
        "location_id": "loc_boiz",
        "description": "Press F11 in-game to display a custom message and grant 500 GP.",
        "actions": [
            {"type": "show_osd", "param": "New Quest: Secret of Boyzby activated! (+500 GP)"},
            {"type": "give_gp", "param": "500"},
        ],
    }
]


class StudioState:
    def __init__(self) -> None:
        self.discs: dict[int, DiscReader] = {}
        self.dialogues: list[dict[str, Any]] = []
        self.dialogue_index: dict[str, int] = {}
        self.atlas_cache: dict[str, bytes] = {}
        self.sprite_cache: dict[int, bytes] = {}
        self.str_info_cache: dict[str, dict[str, Any]] = {}
        self.str_frame_cache: dict[str, bytes] = {}
        self.str_audio_cache: dict[str, bytes] = {}
        self.worldmap_3d_cache: dict[str, Any] | None = None
        self._load_discs()
        self._ensure_project_files()
        self._load_dialogues()

    @staticmethod
    def _resolve_bin_path(raw_path: str | pathlib.Path) -> pathlib.Path | None:
        if not raw_path:
            return None
        p = pathlib.Path(str(raw_path).strip().strip('"').strip("'"))
        if not p.is_absolute():
            for base in (ROOT_DIR, ROOT_DIR / "build-release"):
                cand = (base / p).resolve()
                if cand.is_file():
                    p = cand
                    break
        if not p.is_file():
            return None
        ext = p.suffix.lower()
        if ext in (".bin", ".img", ".iso"):
            return p
        if ext == ".cue":
            try:
                for line in p.read_text(encoding="utf-8", errors="ignore").splitlines():
                    up = line.upper()
                    if "FILE" in up and "BINARY" in up:
                        m = re.search(r'"([^"]+)"', line)
                        fname = m.group(1) if m else (line.split()[1] if len(line.split()) >= 2 else "")
                        if fname:
                            cand = p.parent / fname
                            if cand.is_file():
                                return cand
            except Exception:
                pass
        return None

    def _try_mount_disc(self, bin_path: pathlib.Path, hint_idx: int | None = None) -> int | None:
        try:
            dr = DiscReader(bin_path)
            names = {f["path"].upper() for f in dr.list_files()}
            if "SLUS_008.45" in names:
                idx = 1
            elif "SLUS_008.58" in names:
                idx = 2
            elif hint_idx in (1, 2) and "SLPS_017.80" not in names and "SLPS_017.81" not in names:
                idx = hint_idx
            else:
                return None
            if idx not in self.discs:
                self.discs[idx] = dr
                print(f"[Studio] Mounted Disc {idx}: {bin_path}")
            return idx
        except Exception as exc:
            print(f"[Studio] Disc open skipped ({bin_path}): {exc}")
            return None

    def _scan_dir_for_discs(self, directory: pathlib.Path) -> None:
        if not directory or not directory.is_dir():
            return
        if 1 in self.discs and 2 in self.discs:
            return
        seen_bins: set[pathlib.Path] = {dr.bin_path.resolve() for dr in self.discs.values()}
        for pat in ("*.cue", "*.bin"):
            for entry in sorted(directory.glob(pat)):
                if 1 in self.discs and 2 in self.discs:
                    return
                bp = self._resolve_bin_path(entry)
                if not bp:
                    continue
                rbp = bp.resolve()
                if rbp in seen_bins:
                    continue
                seen_bins.add(rbp)
                self._try_mount_disc(rbp)

    def _load_discs(self) -> None:
        self.discs.clear()
        scan_dirs: list[pathlib.Path] = []

        # 1. Explicit Editor config (`mods/editor_project/disc_paths.json`)
        cfg_p = MOD_DIR / "disc_paths.json"
        if cfg_p.is_file():
            try:
                cfg = json.loads(cfg_p.read_text(encoding="utf-8", errors="ignore"))
                for idx, key in [(1, "disc1"), (2, "disc2")]:
                    bp = self._resolve_bin_path(cfg.get(key, ""))
                    if bp:
                        self._try_mount_disc(bp, idx)
                        scan_dirs.append(bp.parent)
            except Exception as exc:
                print(f"[Studio] disc_paths.json skipped: {exc}")

        # 2. Launcher `settings.toml` (`[disc] path = "..."`) in ROOT_DIR or build-release/
        for base in (ROOT_DIR, ROOT_DIR / "build-release"):
            st_p = base / "settings.toml"
            if not st_p.is_file():
                continue
            try:
                in_disc = False
                for line in st_p.read_text(encoding="utf-8", errors="ignore").splitlines():
                    s = line.strip()
                    if s.startswith("["):
                        in_disc = (s.lower() == "[disc]")
                        continue
                    if in_disc and "=" in s:
                        k, v = s.split("=", 1)
                        if k.strip().lower() in ("path", "disc1", "disc2"):
                            bp = self._resolve_bin_path(v)
                            if bp:
                                self._try_mount_disc(bp)
                                scan_dirs.append(bp.parent)
            except Exception as exc:
                print(f"[Studio] settings.toml skipped: {exc}")

        # 3. `disc_set.json` in ROOT_DIR or build-release/
        for base in (ROOT_DIR, ROOT_DIR / "build-release"):
            ds_p = base / "disc_set.json"
            if not ds_p.is_file():
                continue
            try:
                ds = json.loads(ds_p.read_text(encoding="utf-8", errors="ignore"))
                for item in ds.get("discs", []):
                    bp = self._resolve_bin_path(item.get("cue_path", ""))
                    if bp:
                        self._try_mount_disc(bp, item.get("index"))
                        scan_dirs.append(bp.parent)
            except Exception:
                pass

        # 4. Legacy `disc_probe.json` / `disc_probe.2.json`
        for idx, probe_name in [(1, "disc_probe.json"), (2, "disc_probe.2.json")]:
            p = ROOT_DIR / probe_name
            if not p.is_file():
                continue
            try:
                d = json.loads(p.read_text(encoding="utf-8", errors="ignore"))
                bin_path = pathlib.Path(d["cue_path"]).parent / d["bin_name"]
                if bin_path.is_file():
                    self._try_mount_disc(bin_path, idx)
                    scan_dirs.append(bin_path.parent)
            except Exception:
                pass

        # 5. Scan discovered disc folders + local `disc/` and ROOT_DIR for any missing disc
        for d in scan_dirs + [ROOT_DIR / "disc", ROOT_DIR]:
            self._scan_dir_for_discs(d)

    def _read_json(self, name: str, default: Any) -> Any:
        p = MOD_DIR / name
        if p.exists():
            try:
                return json.loads(p.read_text(encoding="utf-8"))
            except Exception:
                pass
        self._write_json(name, default)
        return default

    def _write_json(self, name: str, data: Any) -> None:
        (MOD_DIR / name).write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")

    def _extract_full_items_and_spells(self) -> list[dict[str, Any]]:
        """Extract all 200 items/weapons/key items/gifts + all 73 spells directly from SLUS_008.45."""
        dr = self.discs.get(1)
        if not dr:
            return list(VANILLA_ITEMS)
        f = dr.find_file("SLUS_008.45")
        if not f:
            return list(VANILLA_ITEMS)
        n_sec = (f["size"] + 2047) // 2048
        exe = b"".join(dr.read_sector(f["lba"] + i) for i in range(n_sec))[: f["size"]]
        if len(exe) < 0x43000:
            return list(VANILLA_ITEMS)
        BASE = 0x80010000

        def read_str(va: int) -> str:
            if va < BASE or va >= BASE + len(exe) - 0x800:
                return ""
            off = va - BASE + 0x800
            end = exe.find(b"\x00", off)
            if end < 0 or end - off > 160:
                return ""
            return exe[off:end].decode("ascii", errors="replace").strip()

        out: list[dict[str, Any]] = []
        # 1. All 200 items, weapons, accessories, key items & dating gifts (0x418B4, stride 20)
        for idx in range(200):
            off = 0x418B4 + idx * 20
            price = struct.unpack_from("<H", exe, off)[0]
            type_b = exe[off + 3]
            power = exe[off + 4]
            name = read_str(struct.unpack_from("<I", exe, off + 12)[0])
            desc = read_str(struct.unpack_from("<I", exe, off + 16)[0])
            if not name:
                continue
            if type_b == 0:
                cat = "weapon"
            elif type_b in (3, 6):
                cat = "key"
            else:
                cat = "item"
            out.append({
                "id": idx,
                "name": name,
                "category": cat,
                "power": int(power),
                "price": int(price),
                "qty": 1,
                "give_in_ram": False,
                "desc": desc,
            })

        # 2. All 73 spells & magic skills (0x410F8, stride 16)
        for sp_idx in range(73):
            off = 0x410F8 + sp_idx * 16
            name = read_str(struct.unpack_from("<I", exe, off)[0])
            desc = read_str(struct.unpack_from("<I", exe, off + 4)[0])
            if not name:
                break
            pwr = struct.unpack_from("<H", exe, off + 10)[0]
            ep_cost = int(exe[off + 13])
            out.append({
                "id": 200 + sp_idx,
                "name": name,
                "category": "spell",
                "power": int(pwr),
                "price": ep_cost,
                "qty": 1,
                "give_in_ram": False,
                "desc": f"{desc} (EP: {ep_cost})" if desc else f"EP: {ep_cost}",
            })
        return out if len(out) > 20 else list(VANILLA_ITEMS)

    def _ensure_project_files(self) -> None:
        proj = self._read_json("project.json", {
            "name": "Thousand Arms Custom Mod", "author": "Santolege",
            "version": "1.0.0", "enabled": True, "notes": "Created in Thousand Arms Studio",
            "seed_v": 2,
        })
        need_en_seed = proj.get("seed_v", 0) < 2
        if need_en_seed:
            if proj.get("notes") == "Создано в Thousand Arms Studio":
                proj["notes"] = "Created in Thousand Arms Studio"
            proj["seed_v"] = 2
            self._write_json("project.json", proj)

        locs = self._read_json("locations.json", VANILLA_LOCATIONS)
        if need_en_seed:
            by_id = {v["id"]: v for v in VANILLA_LOCATIONS}
            locs = [by_id[loc["id"]] if (not loc.get("custom") and loc.get("id") in by_id) else loc for loc in locs]
            self._write_json("locations.json", locs)

        wm_data = self._read_json("worldmap.json", {"coords_v": 5, "pins": VANILLA_WORLDMAP_PINS, "tile_prefix": "AA.TMD"})
        if wm_data.get("coords_v", 0) < 5:
            wm_data["coords_v"] = 5
            wm_data["pins"] = VANILLA_WORLDMAP_PINS
            self._write_json("worldmap.json", wm_data)

        chars = self._read_json("characters.json", VANILLA_CHARACTERS)
        if need_en_seed:
            c_by_id = {c["id"]: c for c in VANILLA_CHARACTERS}
            for c in chars:
                seed = c_by_id.get(c.get("id"))
                if seed:
                    c["sprite_id"] = seed["sprite_id"]
                    c["bio"] = seed["bio"]
            self._write_json("characters.json", chars)

        items = self._read_json("items_weapons.json", VANILLA_ITEMS)
        if (len(items) <= 15 or need_en_seed) and 1 in self.discs:
            full_items = self._extract_full_items_and_spells()
            if len(full_items) > len(items):
                self._write_json("items_weapons.json", full_items)

        quests = self._read_json("quests_events.json", DEFAULT_QUESTS)
        if need_en_seed and len(quests) == 1 and quests[0].get("id") == "quest_welcome":
            self._write_json("quests_events.json", DEFAULT_QUESTS)
        self._read_json("cutscenes.json", self._scan_vanilla_cutscenes())
        self._read_json("custom_dialogues.json", [])

    def _scan_vanilla_cutscenes(self) -> list[dict[str, Any]]:
        out: list[dict[str, Any]] = []
        for disc_num, dr in self.discs.items():
            for f in dr.list_files():
                if f["path"].upper().endswith(".STR"):
                    out.append({
                        "id": f"str_d{disc_num}_{pathlib.Path(f['path']).stem.lower()}",
                        "name": pathlib.Path(f["path"]).name,
                        "path": f["path"], "disc": disc_num, "lba": f["lba"], "size": f["size"],
                        "custom": False, "replacement_file": "", "linked_event": "",
                        "notes": f"Оригинальный STR-ролик (Disc {disc_num})",
                    })
        return out

    def _load_dialogues(self) -> None:
        tsv = ROOT_DIR / "exported_text" / "thousand_arms_all_strings.tsv"
        ru_map, uk_map, ov_map = {}, {}, {}
        ru_uk_tsv = ROOT_DIR / "translations" / "full_ru_uk.tsv"
        if ru_uk_tsv.exists():
            try:
                with ru_uk_tsv.open("r", encoding="utf-8-sig", newline="") as f:
                    for row in csv.DictReader(f, delimiter="\t"):
                        h = (row.get("hash") or "").strip()
                        if h:
                            if row.get("ru"): ru_map[h] = row["ru"]
                            if row.get("uk"): uk_map[h] = row["uk"]
            except Exception:
                pass
        ov_path = MOD_DIR / "dialogues_override.tsv"
        if ov_path.exists():
            try:
                with ov_path.open("r", encoding="utf-8-sig", newline="") as f:
                    for row in csv.DictReader(f, delimiter="\t"):
                        h = (row.get("hash") or "").strip()
                        if h: ov_map[h] = dict(row)
            except Exception:
                pass

        items: list[dict[str, Any]] = []
        if tsv.exists():
            try:
                with tsv.open("r", encoding="utf-8-sig", newline="") as f:
                    for row in csv.DictReader(f, delimiter="\t"):
                        h = (row.get("hash") or "").strip()
                        if not h: continue
                        en = row.get("en") or row.get("text") or ""
                        ru = ru_map.get(h, row.get("ru") or "")
                        uk = uk_map.get(h, row.get("uk") or "")
                        mod = row.get("module") or row.get("source") or "MAIN"
                        edited = h in ov_map
                        if edited:
                            en = ov_map[h].get("en", en)
                            ru = ov_map[h].get("ru", ru)
                            uk = ov_map[h].get("uk", uk)
                        self.dialogue_index[h] = len(items)
                        items.append({"hash": h, "module": mod, "en": en, "ru": ru, "uk": uk, "edited": edited, "custom": False})
            except Exception as exc:
                print(f"[Studio] Dialogue TSV warning: {exc}")

        for cd in self._read_json("custom_dialogues.json", []):
            h = cd["hash"]
            self.dialogue_index[h] = len(items)
            items.append({"hash": h, "module": cd.get("module", "CUSTOM"), "en": cd.get("en", ""), "ru": cd.get("ru", ""), "uk": cd.get("uk", ""), "edited": True, "custom": True})
        self.dialogues = items
        print(f"[Studio] Loaded {len(self.dialogues)} dialogues, {len(self.discs)} disc(s).")

    def save_dialogue_override(self, item: dict[str, Any]) -> None:
        h = item["hash"]
        if h in self.dialogue_index:
            idx = self.dialogue_index[h]
            self.dialogues[idx].update({"en": item.get("en", ""), "ru": item.get("ru", ""), "uk": item.get("uk", ""), "module": item.get("module", self.dialogues[idx]["module"]), "edited": True})
        else:
            self.dialogue_index[h] = len(self.dialogues)
            entry = {"hash": h, "module": item.get("module", "CUSTOM"), "en": item.get("en", ""), "ru": item.get("ru", ""), "uk": item.get("uk", ""), "edited": True, "custom": True}
            self.dialogues.append(entry)
            customs = self._read_json("custom_dialogues.json", [])
            customs.append(entry)
            self._write_json("custom_dialogues.json", customs)

        ov_path = MOD_DIR / "dialogues_override.tsv"
        with ov_path.open("w", encoding="utf-8-sig", newline="") as f:
            w = csv.DictWriter(f, fieldnames=["hash", "module", "en", "ru", "uk"], delimiter="\t")
            w.writeheader()
            for d in self.dialogues:
                if d.get("edited"):
                    w.writerow({k: d.get(k, "") for k in ("hash", "module", "en", "ru", "uk")})


STATE = StudioState()


class StudioHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt: str, *args: Any) -> None:
        pass

    def _send_json(self, obj: Any, status: int = 200) -> None:
        raw = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(raw)

    def _send_bytes(self, data: bytes, ctype: str, filename: str | None = None) -> None:
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        if filename:
            self.send_header("Content-Disposition", f'attachment; filename="{filename}"')
        self.end_headers()
        self.wfile.write(data)

    def _read_body_json(self) -> Any:
        n = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(n) if n > 0 else b"{}"
        return json.loads(raw.decode("utf-8"))

    def do_GET(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)

        if path == "/api/status":
            exe_ok = (ROOT_DIR / "Thousand Arms PC.exe").exists() or (ROOT_DIR / "build-release" / "Thousand Arms PC.exe").exists()
            self._send_json({
                "discs": sorted(STATE.discs.keys()),
                "disc_paths": {str(k): str(v.bin_path) for k, v in STATE.discs.items()},
                "dialogue_count": len(STATE.dialogues),
                "mod_dir": str(MOD_DIR),
                "exe_exists": exe_ok,
                "project": STATE._read_json("project.json", {}),
            })
            return

        if path == "/api/project":
            self._send_json({
                "project": STATE._read_json("project.json", {}),
                "locations": STATE._read_json("locations.json", VANILLA_LOCATIONS),
                "worldmap": STATE._read_json("worldmap.json", {"pins": VANILLA_WORLDMAP_PINS}),
                "characters": STATE._read_json("characters.json", VANILLA_CHARACTERS),
                "items_weapons": STATE._read_json("items_weapons.json", VANILLA_ITEMS),
                "quests_events": STATE._read_json("quests_events.json", DEFAULT_QUESTS),
                "cutscenes": STATE._read_json("cutscenes.json", []),
            })
            return

        if path == "/api/disc/files":
            disc = int(qs.get("disc", ["1"])[0])
            dr = STATE.discs.get(disc)
            self._send_json({"disc": disc, "files": dr.list_files() if dr else []})
            return

        if path == "/api/stm/list":
            disc = int(qs.get("disc", ["1"])[0])
            stm = qs.get("stm", ["DATA/BOIZ.STM"])[0]
            dr = STATE.discs.get(disc)
            self._send_json({"disc": disc, "stm": stm, "items": dr.list_stm(stm) if dr else []})
            return

        if path == "/api/tmd/mesh":
            disc = int(qs.get("disc", ["1"])[0])
            stm = qs.get("stm", ["DATA/BOIZ.STM"])[0]
            name = qs.get("name", ["TR-B-00.TMD"])[0]
            dr = STATE.discs.get(disc)
            if not dr:
                self._send_json({"error": "Disc not mounted"}, 404)
                return
            tmd_blob = dr.extract_stm_file(stm, name)
            if not tmd_blob:
                self._send_json({"error": f"{name} not found in {stm}"}, 404)
                return
            tex_name = dr.find_matching_tex(stm, name)
            tex_blob = dr.extract_stm_file(stm, tex_name) if tex_name else None
            mesh, atlas_png = pt.parse_tmd_textured(tmd_blob, tex_blob)
            mesh["stm"] = stm
            mesh["name"] = name
            mesh["tex_name"] = tex_name or ""
            mesh["floor_points"] = pt.sample_mesh_floor_points(mesh, 12)
            key = f"{disc}:{stm}:{name}"
            if atlas_png:
                STATE.atlas_cache[key] = atlas_png
                mesh["atlas_url"] = f"/api/tmd/atlas?key={urllib.parse.quote(key)}"
            self._send_json(mesh)
            return

        if path == "/api/worldmap/full3d":
            dr = STATE.discs.get(1)
            if not dr:
                self._send_json({"error": "Disc 1 not mounted"}, 404)
                return
            if STATE.worldmap_3d_cache is None:
                wm, atlas_png = pt.build_full_worldmap_3d(dr)
                if atlas_png:
                    STATE.atlas_cache["worldmap_full3d"] = atlas_png
                    wm["atlas_url"] = "/api/tmd/atlas?key=worldmap_full3d"
                STATE.worldmap_3d_cache = wm
            self._send_json(STATE.worldmap_3d_cache)
            return

        if path == "/api/char/sprite":
            slot = int(qs.get("slot", ["0"])[0])
            if slot not in STATE.sprite_cache:
                dr = STATE.discs.get(1)
                hex_idx = f"{slot:02X}"
                tname = f"CHR{hex_idx}.TEX"
                blob = dr.extract_stm_file("DATA/MAIN.STM", tname) if dr else None
                if not blob and dr:
                    blob = dr.extract_stm_file("DATA/MAIN.STM", "CHR00.TEX")
                STATE.sprite_cache[slot] = pt.extract_char_sprite_png(blob, scale=3) if blob else b""
            png = STATE.sprite_cache.get(slot, b"")
            if not png:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(png, "image/png")
            return

        if path == "/api/str/info":
            disc = int(qs.get("disc", ["1"])[0])
            spath = qs.get("path", ["MOVIE/LOGO.STR"])[0]
            dr = STATE.discs.get(disc)
            if not dr:
                self._send_json({"error": "Disc not mounted"}, 404)
                return
            ckey = f"{disc}:{spath.upper()}"
            if ckey not in STATE.str_info_cache:
                STATE.str_info_cache[ckey] = sd.scan_str_frames(dr, spath)
            info = STATE.str_info_cache[ckey]
            self._send_json({
                "path": info.get("path", spath),
                "width": info.get("width", 320),
                "height": info.get("height", 240),
                "fps": info.get("fps", 15),
                "frame_count": info.get("frame_count", 0),
                "error": info.get("error"),
            })
            return

        if path == "/api/str/frame":
            disc = int(qs.get("disc", ["1"])[0])
            spath = qs.get("path", ["MOVIE/LOGO.STR"])[0]
            fidx = int(qs.get("frame", ["0"])[0])
            dr = STATE.discs.get(disc)
            if not dr:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            ckey = f"{disc}:{spath.upper()}"
            if ckey not in STATE.str_info_cache:
                STATE.str_info_cache[ckey] = sd.scan_str_frames(dr, spath)
            info = STATE.str_info_cache[ckey]
            frames = info.get("frames", [])
            if not frames or fidx < 0 or fidx >= len(frames):
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            fkey = f"{ckey}:{fidx}"
            if fkey not in STATE.str_frame_cache:
                if len(STATE.str_frame_cache) > 120:
                    STATE.str_frame_cache.clear()
                STATE.str_frame_cache[fkey] = sd.decode_str_frame_jpeg(dr, frames[fidx])
            self._send_bytes(STATE.str_frame_cache[fkey], "image/jpeg")
            return

        if path == "/api/str/audio":
            disc = int(qs.get("disc", ["1"])[0])
            spath = qs.get("path", ["MOVIE/S00.STR"])[0]
            dr = STATE.discs.get(disc)
            if not dr:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            akey = f"{disc}:{spath.upper()}"
            if akey not in STATE.str_audio_cache:
                wav = sd.decode_str_audio_wav(dr, spath)
                STATE.str_audio_cache[akey] = wav if wav else b""
            wav = STATE.str_audio_cache[akey]
            if not wav:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(wav, "audio/wav")
            return

        if path == "/api/tmd/atlas":
            key = qs.get("key", [""])[0]
            png = STATE.atlas_cache.get(key)
            if not png:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(png, "image/png")
            return

        if path == "/api/tmd/export_obj":
            disc = int(qs.get("disc", ["1"])[0])
            stm = qs.get("stm", ["DATA/BOIZ.STM"])[0]
            name = qs.get("name", ["TR-B-00.TMD"])[0]
            dr = STATE.discs.get(disc)
            blob = dr.extract_stm_file(stm, name) if dr else None
            if not blob:
                self._send_json({"error": "Not found"}, 404)
                return
            mesh, _ = pt.parse_tmd_textured(blob, None, max_tris=120000)
            self._send_bytes(tmd_to_obj(mesh).encode("utf-8"), "text/plain; charset=utf-8", f"{pathlib.Path(name).stem}.obj")
            return

        if path == "/api/tex/blocks":
            disc = int(qs.get("disc", ["1"])[0])
            stm = qs.get("stm", ["DATA/BOIZ.STM"])[0]
            name = qs.get("name", ["TR-B-00.TEX"])[0]
            dr = STATE.discs.get(disc)
            blob = dr.extract_stm_file(stm, name) if dr else None
            if not blob:
                self._send_json({"error": "TEX not found"}, 404)
                return
            blocks = pt.decode_tex_blocks(blob)
            self._send_json({
                "stm": stm, "name": name,
                "blocks": [{"bidx": b["bidx"], "vx": b["vx"], "vy": b["vy"], "vw": b["vw"], "vh": b["vh"], "fl": b["fl"]} for b in blocks],
            })
            return

        if path == "/api/tex/block_png":
            disc = int(qs.get("disc", ["1"])[0])
            stm = qs.get("stm", ["DATA/BOIZ.STM"])[0]
            name = qs.get("name", ["TR-B-00.TEX"])[0]
            bidx = int(qs.get("bidx", ["0"])[0])
            dr = STATE.discs.get(disc)
            blob = dr.extract_stm_file(stm, name) if dr else None
            if not blob:
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            blocks = pt.decode_tex_blocks(blob)
            if bidx < 0 or bidx >= len(blocks):
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            vram = pt.build_vram_from_tex(blob)
            self._send_bytes(pt.render_tex_block_preview_png(vram, blocks[bidx]), "image/png")
            return

        if path == "/api/stm/extract":
            disc = int(qs.get("disc", ["1"])[0])
            stm = qs.get("stm", ["DATA/BOIZ.STM"])[0]
            name = qs.get("name", [""])[0]
            dr = STATE.discs.get(disc)
            blob = dr.extract_stm_file(stm, name) if dr else None
            if not blob:
                self._send_json({"error": "Not found"}, 404)
                return
            self._send_bytes(blob, "application/octet-stream", name)
            return

        if path == "/api/dialogues":
            q = (qs.get("q", [""])[0]).lower().strip()
            mod_f = (qs.get("module", [""])[0]).upper().strip()
            only_edited = qs.get("edited", ["0"])[0] == "1"
            page = max(1, int(qs.get("page", ["1"])[0]))
            limit = min(100, max(10, int(qs.get("limit", ["40"])[0])))
            filtered = []
            for d in STATE.dialogues:
                if only_edited and not d.get("edited"): continue
                if mod_f and d["module"].upper() != mod_f: continue
                if q and q not in d["en"].lower() and q not in d["ru"].lower() and q not in d["uk"].lower() and q not in d["hash"].lower():
                    continue
                filtered.append(d)
            total = len(filtered)
            start = (page - 1) * limit
            modules = sorted({d["module"] for d in STATE.dialogues})
            self._send_json({"total": total, "page": page, "limit": limit, "modules": modules[:80], "items": filtered[start : start + limit]})
            return

        if path == "/api/mod/export_package":
            buf = io.BytesIO()
            with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as zf:
                if MOD_DIR.exists():
                    for fpath in sorted(MOD_DIR.rglob("*")):
                        if fpath.is_file():
                            rel_p = fpath.relative_to(MOD_DIR).as_posix()
                            zf.write(fpath, rel_p)
            proj = STATE._read_json("project.json", {})
            mod_name = re.sub(r"[^A-Za-z0-9._-]+", "_", str(proj.get("name") or "ThousandArms_Mod")).strip("_") or "ThousandArms_Mod"
            self._send_bytes(buf.getvalue(), "application/zip", f"{mod_name}.tapcmod")
            return

        if path == "/api/dating/list":
            girls = [
                {"id": "sodina", "name": "Sodina", "name_ru": "Содина", "name_uk": "Содіна", "stm": "DATE/DATE00.STM", "ram_idx": 0},
                {"id": "wyna",   "name": "Wyna",   "name_ru": "Вайна",  "name_uk": "Вайна",  "stm": "DATE/DATE01.STM", "ram_idx": 1},
                {"id": "kyleen", "name": "Kyleen", "name_ru": "Кайлин", "name_uk": "Кайлін", "stm": "DATE/DATE02.STM", "ram_idx": 2},
                {"id": "nelsha", "name": "Nelsha", "name_ru": "Нельша", "name_uk": "Нельша", "stm": "DATE/DATE03.STM", "ram_idx": 3},
                {"id": "muza",   "name": "Muza",   "name_ru": "Муза",   "name_uk": "Муза",   "stm": "DATE/DATE04.STM", "ram_idx": 4},
                {"id": "marion", "name": "Marion", "name_ru": "Марион", "name_uk": "Маріон", "stm": "DATE/DATE05.STM", "ram_idx": 5},
                {"id": "milene", "name": "Milene", "name_ru": "Милена", "name_uk": "Мілена", "stm": "DATE/DATE08.STM", "ram_idx": 6},
            ]
            saved_dating = STATE._read_json("dating.json", {})
            date_dialogues = [d for d in STATE.dialogues if d.get("module", "").upper().startswith("DATE") or "DATE" in d.get("module", "").upper()]
            for g in girls:
                gid = g["id"]
                g["portrait_url"] = f"/api/dating/portrait?girl={gid}"
                stm_prefix = pathlib.Path(g["stm"]).stem.upper()
                g_lines = [d for d in date_dialogues if stm_prefix in d.get("module", "").upper()]
                if not g_lines:
                    g_lines = [d for d in STATE.dialogues if g["name"].lower() in d.get("en", "").lower()][:25]
                g["dialogues"] = g_lines[:40]
                g["custom"] = saved_dating.get(gid, {"start_intimacy": 1, "date_bonus": 1, "notes": ""})
            self._send_json({"girls": girls})
            return

        if path == "/api/dating/portrait":
            gid = re.sub(r"[^a-z0-9_]", "", (qs.get("girl", ["sodina"])[0]).lower())
            hd_path = ROOT_DIR / "assets" / "portraits_hd" / f"{gid}.png"
            if hd_path.is_file():
                self._send_bytes(hd_path.read_bytes(), "image/png")
                return
            self.send_error(HTTPStatus.NOT_FOUND)
            return

        if path.startswith("/movies/"):
            fname = pathlib.Path(urllib.parse.unquote(path[len("/movies/"):])).name
            fp = MOVIES_DIR / fname
            if fp.exists() and fp.is_file():
                ctype, _ = mimetypes.guess_type(str(fp))
                self._send_bytes(fp.read_bytes(), ctype or "application/octet-stream")
                return
            self.send_error(HTTPStatus.NOT_FOUND)
            return

        rel = "index.html" if path in ("/", "") else path.lstrip("/")
        target = (WEB_DIR / rel).resolve()
        if str(target).startswith(str(WEB_DIR.resolve())) and target.is_file():
            ctype, _ = mimetypes.guess_type(str(target))
            self._send_bytes(target.read_bytes(), ctype or "application/octet-stream")
            return
        self.send_error(HTTPStatus.NOT_FOUND)

    def do_POST(self) -> None:
        path = urllib.parse.urlparse(self.path).path
        try:
            body = self._read_body_json()
        except Exception as exc:
            self._send_json({"error": f"Invalid JSON: {exc}"}, 400)
            return

        save_map = {
            "/api/save/project": "project.json",
            "/api/save/locations": "locations.json",
            "/api/save/worldmap": "worldmap.json",
            "/api/save/characters": "characters.json",
            "/api/save/items": "items_weapons.json",
            "/api/save/quests_events": "quests_events.json",
            "/api/save/cutscenes": "cutscenes.json",
            "/api/save/dating": "dating.json",
        }
        if path in save_map:
            STATE._write_json(save_map[path], body)
            self._send_json({"ok": True})
            return

        if path == "/api/mod/import_package":
            try:
                raw = base64.b64decode(body.get("data_b64", ""))
                buf = io.BytesIO(raw)
                extracted = 0
                MOD_DIR.mkdir(parents=True, exist_ok=True)
                mod_root = MOD_DIR.resolve()
                with zipfile.ZipFile(buf, "r") as zf:
                    for info in zf.infolist():
                        if info.is_dir():
                            continue
                        rel = pathlib.PurePosixPath(info.filename.replace("\\", "/"))
                        if rel.is_absolute() or ".." in rel.parts:
                            continue
                        dest = (mod_root / pathlib.Path(*rel.parts)).resolve()
                        if not str(dest).startswith(str(mod_root)):
                            continue
                        dest.parent.mkdir(parents=True, exist_ok=True)
                        dest.write_bytes(zf.read(info.filename))
                        extracted += 1
                STATE._ensure_project_files()
                self._send_json({"ok": True, "files": extracted})
            except Exception as exc:
                self._send_json({"ok": False, "error": str(exc)}, 400)
            return

        if path == "/api/save/dialogue":
            if not body.get("hash"):
                raw = (body.get("en") or body.get("ru") or "custom").encode("utf-8")
                h = 1469598103934665603
                for b in raw:
                    h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
                body["hash"] = f"0x{h:016X}"
            STATE.save_dialogue_override(body)
            self._send_json({"ok": True, "item": body})
            return

        if path == "/api/tmd/import_obj":
            stm = body.get("stm", "DATA/BOIZ.STM")
            tmd_name = body.get("name", "TR-B-00.TMD")
            obj_text = body.get("obj_text", "")
            try:
                tmd_bytes = pt.obj_to_tmd_0x42(obj_text)
                safe_stm = stm.replace("/", "_").replace("\\", "_").upper()
                out_dir = OVERRIDES_DIR / safe_stm
                out_dir.mkdir(parents=True, exist_ok=True)
                out_p = out_dir / tmd_name.upper()
                out_p.write_bytes(tmd_bytes)
                self._send_json({"ok": True, "bytes": len(tmd_bytes), "saved_to": str(out_p)})
            except Exception as exc:
                self._send_json({"ok": False, "error": str(exc)}, 400)
            return

        if path == "/api/tex/upload_override":
            stm = body.get("stm", "DATA/BOIZ.STM").replace("/", "_").upper()
            tex_name = body.get("name", "TR-B-00.TEX").upper()
            bidx = int(body.get("bidx", 0))
            raw = base64.b64decode(body.get("data_b64", ""))
            out_dir = TEX_OVERRIDES_DIR / stm / tex_name
            out_dir.mkdir(parents=True, exist_ok=True)
            out_p = out_dir / f"block_{bidx:03d}.png"
            out_p.write_bytes(raw)
            self._send_json({"ok": True, "saved_to": str(out_p)})
            return

        if path == "/api/upload/movie":
            fname = re.sub(r"[^A-Za-z0-9._-]", "_", pathlib.Path(body.get("filename", "custom.mp4")).name)
            raw = base64.b64decode(body.get("data_b64", ""))
            (MOVIES_DIR / fname).write_bytes(raw)
            self._send_json({"ok": True, "filename": fname, "size": len(raw), "url": f"/movies/{fname}"})
            return

        if path == "/api/set_discs":
            d1 = str(body.get("disc1", "")).strip()
            d2 = str(body.get("disc2", "")).strip()
            STATE._write_json("disc_paths.json", {"disc1": d1, "disc2": d2})
            STATE.atlas_cache.clear()
            STATE.sprite_cache.clear()
            STATE.str_info_cache.clear()
            STATE.worldmap_3d_cache = None
            STATE._load_discs()
            STATE._ensure_project_files()
            self._send_json({
                "ok": True,
                "discs": sorted(STATE.discs.keys()),
                "disc_paths": {str(k): str(v.bin_path) for k, v in STATE.discs.items()},
            })
            return

        if path == "/api/launch_game":
            exe = ROOT_DIR / "Thousand Arms PC.exe"
            if not exe.exists():
                exe = ROOT_DIR / "build-release" / "Thousand Arms PC.exe"
            if not exe.exists():
                self._send_json({"ok": False, "error": f"Executable not found: {exe}"}, 404)
                return
            subprocess.Popen([str(exe)], cwd=str(exe.parent))
            self._send_json({"ok": True, "launched": str(exe)})
            return

        self._send_json({"error": f"Unknown endpoint {path}"}, 404)


def main() -> None:
    port = int(os.environ.get("TAPC_STUDIO_PORT", "8765"))
    no_browser = "--no-browser" in sys.argv
    server = ThreadingHTTPServer(("127.0.0.1", port), StudioHandler)
    url = f"http://127.0.0.1:{port}/"
    print(f"======================================================")
    print(f"  Thousand Arms Studio v2 running at {url}")
    print(f"  Mod project folder: {MOD_DIR}")
    print(f"======================================================")
    if not no_browser:
        threading.Timer(0.6, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n[Studio] Shutting down.")


if __name__ == "__main__":
    main()
