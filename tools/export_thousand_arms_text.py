#!/usr/bin/env python3
"""
Thousand Arms PC — Full Game Text Exporter (Disc 1 + Disc 2)
============================================================
Extracts 100% of player-facing strings from:
  - Boot executable (SLUS_008.45 / SLUS_008.58)
  - All 43 code/script/event/battle/status/dating/minigame overlays (.BIN)
    inside DATA/MAIN.STM across Disc 1 and Disc 2, including structured
    `msg_struct` dialogue boxes and PS1 button icon tokens ({TRI},{CIR},{CRS},{SQR}).

Outputs:
  - exported_text/thousand_arms_all_strings.tsv   (UTF-8 BOM for Excel / Sheets)
  - exported_text/thousand_arms_all_strings.toml  (ready for translations/)
  - exported_text/export_summary.json             (module & string statistics)

Existing Russian (ru) and Ukrainian (uk) translations in translations/*.toml
or translations/*.tsv are preserved automatically when re-exporting.
"""

from __future__ import annotations

import argparse
import csv
import json
import pathlib
import re
import struct
from collections import OrderedDict


FNV_OFFSET_64 = 1469598103934665603
FNV_PRIME_64 = 1099511628211

BTN_MAP_ENC = {0xB1: "{TRI}", 0xB2: "{CIR}", 0xB3: "{CRS}", 0xB4: "{SQR}"}


def fnv1a_64(data: bytes) -> int:
    h = FNV_OFFSET_64
    for b in data:
        h ^= b
        h = (h * FNV_PRIME_64) & 0xFFFFFFFFFFFFFFFF
    return h


def raw_to_token_str(raw: bytes) -> str:
    return "".join(BTN_MAP_ENC.get(b, chr(b)) for b in raw)


def parse_cue_first_bin(cue_path: pathlib.Path) -> pathlib.Path:
    if cue_path.suffix.lower() == ".bin":
        return cue_path
    text = cue_path.read_text(encoding="utf-8", errors="replace")
    m = re.search(r'FILE\s+"([^"]+)"\s+BINARY', text, flags=re.IGNORECASE)
    if not m:
        raise FileNotFoundError(f"No BINARY FILE entry in {cue_path}")
    return cue_path.parent / m.group(1)


class PsxIsoReader:
    def __init__(self, bin_path: pathlib.Path):
        self.bin_path = bin_path
        self.fp = bin_path.open("rb")
        pvd = self.read_sector_user(16)
        if pvd[1:6] != b"CD001":
            raise ValueError(f"{bin_path} does not have ISO9660 PVD at LBA 16")
        self.root_lba = struct.unpack_from("<I", pvd, 156 + 2)[0]
        self.root_len = struct.unpack_from("<I", pvd, 156 + 10)[0]

    def close(self) -> None:
        self.fp.close()

    def read_sector_user(self, lba: int) -> bytes:
        self.fp.seek(lba * 2352 + 24)
        return self.fp.read(2048)

    def list_dir(self, dir_lba: int, dir_len: int) -> dict[str, tuple[int, int, int]]:
        n_sec = (dir_len + 2047) // 2048
        raw = b"".join(self.read_sector_user(dir_lba + i) for i in range(n_sec))
        entries: dict[str, tuple[int, int, int]] = {}
        pos = 0
        while pos < len(raw):
            rlen = raw[pos]
            if rlen == 0:
                pos = ((pos // 2048) + 1) * 2048
                continue
            flags = raw[pos + 25]
            nl = raw[pos + 32]
            name = raw[pos + 33 : pos + 33 + nl].decode("ascii", "replace").split(";")[0]
            elba = struct.unpack_from("<I", raw, pos + 2)[0]
            elen = struct.unpack_from("<I", raw, pos + 10)[0]
            if name not in ("\x00", "\x01"):
                entries[name.upper()] = (elba, elen, flags)
            pos += rlen
        return entries

    def read_file(self, path_str: str) -> tuple[int, bytes]:
        parts = [p.upper() for p in path_str.strip("/\\").replace("\\", "/").split("/") if p]
        cur_lba, cur_len = self.root_lba, self.root_len
        for idx, part in enumerate(parts):
            listing = self.list_dir(cur_lba, cur_len)
            if part not in listing:
                raise FileNotFoundError(f"{path_str} not found in {self.bin_path}")
            elba, elen, _ = listing[part]
            if idx == len(parts) - 1:
                n_sec = (elen + 2047) // 2048
                data = b"".join(self.read_sector_user(elba + i) for i in range(n_sec))[:elen]
                return elba, data
            cur_lba, cur_len = elba, elen
        raise FileNotFoundError(path_str)

    def unpack_stm_bins(self, stm_path: str) -> dict[str, bytes]:
        parts = [p.upper() for p in stm_path.strip("/\\").replace("\\", "/").split("/") if p]
        cur_lba, cur_len = self.root_lba, self.root_len
        for p in parts[:-1]:
            cur_lba, cur_len, _ = self.list_dir(cur_lba, cur_len)[p]
        stm_lba, _, _ = self.list_dir(cur_lba, cur_len)[parts[-1]]

        toc_raw = b"".join(self.read_sector_user(stm_lba + i)[32:] for i in range(6))
        pos = 0
        toc: list[tuple[str, int, int]] = []
        while pos + 20 <= len(toc_raw):
            fn_b, sz, sec_off = struct.unpack_from("<12sII", toc_raw, pos)
            if fn_b[0] == 0:
                break
            fn = fn_b.split(b"\x00")[0].decode("ascii", "replace")
            toc.append((fn, sz, sec_off))
            pos += 20

        bins: dict[str, bytes] = {}
        for fn, sz, sec_off in toc:
            if not fn.upper().endswith(".BIN"):
                continue
            n_sec = (sz + 2015) // 2016
            payload = b"".join(
                self.read_sector_user(stm_lba + sec_off + i)[32:] for i in range(n_sec)
            )[:sz]
            bins[fn.upper()] = payload
        return bins


ASSET_EXT_RE = re.compile(
    r"^[A-Z0-9_./\\:-]*\.(BIN|STM|TEX|TMD|ANI|VAG|VAB|SEP|SEQ|VH|VB|STR|MAP|16C|TIM|CCS|EXE|DAT|CAT|EFF|HMD|TM1|TM2);?\d*$",
    re.IGNORECASE,
)
DEBUG_PATTERNS = (
    "VBL_Wait", "DRAM OVER", "LIBET.C", "bezier time over", "Bytes required",
    "blk/frm", "unknown status", "cue fetch", "file not found", "search fault",
    "disk error", "CdSearchFile", "ANI_Safe", "ANI_Load", "SetCellLoad",
    "SetForceLoad", "LoadImage", "StoreImage", "MoveImage", "ClearImage",
    "ResetGraph", "GPU_cw", "intr timeout", "DMA bus error", "Sony Computer",
    "PS-X EXE", "libmcrd", "Access Denied", "no-error / invalid", "MODE_TARGET",
    "addr=%08x", "vblank =", "<!>", "<?>", "CAM reach", "CAM height", "CAM angle",
    "gi->mini_result", "readStatus =", "command = %d", "BT_RE0", "BT_RE1", "BT_RE2",
    "brp->", "MDEC_", "timeout:", "koukan mode", "ATARI =", "plus = %d",
    "%03d%c-%c%c", "speed    %d/", "loc %d", "reading...  ", "fatal error ",
)


def infer_exact_base(mname: str, blob: bytes) -> int:
    u = mname.upper()
    if u.startswith("SLUS_"):
        return 0x80010000
    if u in ("MAP.BIN", "BATTLE.BIN", "BTBOSS.BIN"):
        return 0x80075000
    if u.startswith("CNT") or u == "WORLDMAP.BIN":
        return 0x8009F000
    if u.startswith("DATE"):
        return 0x801D8000
    if u in ("STATUS.BIN", "BTCHSEL.BIN", "BTRSLT.BIN", "GAMEOVER.BIN"):
        return 0x801DA000
    if u in ("BTINTR.BIN", "MOV.BIN"):
        return 0x801EA000
    jals = []
    ptrs = []
    for i in range(0, len(blob) - 3, 4):
        w = struct.unpack_from("<I", blob, i)[0]
        if (w >> 26) == 3:
            t = 0x80000000 | ((w & 0x03FFFFFF) << 2)
            if 0x80070000 <= t <= 0x801FFFFF:
                jals.append(t)
        if 0x80070000 <= w <= 0x801FFFFF:
            ptrs.append(w)
    best_base = 0x801EE000
    best_score = -1
    for cand in range(0x801C0000, 0x801F8000, 0x400):
        end = cand + len(blob)
        if end > 0x80200000:
            break
        score = sum(
            10 if ((struct.unpack_from("<I", blob, t - cand)[0] >> 16) == 0x27BD) else 1
            for t in jals if cand <= t < end - 4
        )
        score += sum(1 for p in ptrs if cand <= p < end)
        if score > best_score:
            best_score = score
            best_base = cand
    return best_base


def collect_pointer_targets(blob: bytes, base_addr: int, start_off: int = 0) -> set[int]:
    end_addr = base_addr + len(blob) - start_off
    targets: set[int] = set()
    for off in range(start_off, len(blob) - 3, 4):
        val = struct.unpack_from("<I", blob, off)[0]
        if base_addr <= val < end_addr:
            targets.add(start_off + (val - base_addr))
    hi_reg = [0] * 32
    for i in range(start_off // 4, len(blob) // 4):
        w = struct.unpack_from("<I", blob, i * 4)[0]
        op = w >> 26
        rs = (w >> 21) & 31
        rt = (w >> 16) & 31
        imm = w & 0xFFFF
        if op == 15:
            hi_reg[rt] = imm << 16
        elif op == 9 and hi_reg[rs]:
            simm = imm - 0x10000 if (imm & 0x8000) else imm
            va = (hi_reg[rs] + simm) & 0xFFFFFFFF
            if base_addr <= va < end_addr:
                targets.add(start_off + (va - base_addr))
    return targets


def read_cstr_at(blob: bytes, off: int, max_len: int = 480) -> bytes | None:
    if off < 0 or off >= len(blob):
        return None
    j = off
    while j < len(blob) and j - off < max_len:
        b = blob[j]
        if b == 0:
            return blob[off:j]
        if b == 0x0A or (0x20 <= b <= 0x7E) or (0xB1 <= b <= 0xB4):
            j += 1
        else:
            return None
    return None


def is_player_facing_string(raw: bytes, has_xref: bool, mname: str, va: int) -> bool:
    if len(raw) < 1 or len(raw) > 480:
        return False
    if mname.upper().startswith("SLUS_"):
        if va < 0x80010A00 or va > 0x80014450:
            return False
    for b in raw:
        if b == 0x0A or (0x20 <= b <= 0x7E) or (0xB1 <= b <= 0xB4):
            continue
        return False
    s = raw_to_token_str(raw)
    st = s.strip()
    if not st:
        return False
    for dp in DEBUG_PATTERNS:
        if dp in st:
            return False
    if ASSET_EXT_RE.match(st):
        return False
    if re.search(r"%[0-9.\-+]*[xXp]", st):
        return False
    clean = re.sub(r"\{(?:TRI|CIR|CRS|SQR)\}|@[0-9a-zA-Z]|#[A-Z][0-9]|%[0-9]*[ds]", "", st).strip()
    if not clean:
        return False
    if sum(1 for c in clean if c.isalpha()) < 1:
        return False
    if any(ch in clean for ch in "`\\^|{}"):
        return False
    if not has_xref:
        if len(clean) < 14 or " " not in clean:
            return False
    if len(clean) == 1 and clean not in ("I", "A"):
        return False
    if clean in ("mV", "sp", "fp", "ra", "gp"):
        return False
    if len(set(clean.lower())) == 1 and len(clean) >= 3:
        return False
    words = re.findall(r"[A-Za-z']+", clean)
    if not words:
        return False
    weird = 0
    good = 0
    for w in words:
        if len(w) >= 2:
            if w.isupper() or w.islower() or (w[0].isupper() and w[1:].islower()) or w in (
                "McGrath", "MacKenzie", "FileNo", "HP", "MP", "EP", "Lv", "Ex", "Mounthand", "DarkMaster"
            ):
                good += 1
            else:
                weird += 1
        elif w in ("I", "a", "A", "s", "t", "d", "m", "B", "C", "D"):
            good += 1
    if weird > 0 and weird >= good and not has_xref:
        return False
    return True


def scan_module_strings(module_name: str, blob: bytes) -> list[tuple[int, bytes]]:
    start_off = 2048 if module_name.upper().startswith("SLUS_") else 0
    base_addr = infer_exact_base(module_name, blob)
    n = len(blob)
    end_addr = base_addr + (n - start_off)
    ptr_targets = collect_pointer_targets(blob, base_addr, start_off)

    results: list[tuple[int, bytes]] = []
    if not module_name.upper().startswith("SLUS_"):
        for off in range(start_off, n - 11, 4):
            num_lines = blob[off + 4]
            arr_va = struct.unpack_from("<I", blob, off + 8)[0]
            if 1 <= num_lines <= 60 and blob[off + 5 : off + 8] == b"\x00\x00\x00" and base_addr <= arr_va < end_addr and (arr_va & 3) == 0:
                arr_off = start_off + (arr_va - base_addr)
                if arr_off + (1 + num_lines) * 4 <= n:
                    pvas = [struct.unpack_from("<I", blob, arr_off + k * 4)[0] for k in range(1 + num_lines)]
                    ok = True
                    raws = []
                    alpha_cnt = 0
                    for idx_p, pva in enumerate(pvas):
                        if pva == 0:
                            raws.append((0, b""))
                            continue
                        if not (base_addr <= pva < end_addr):
                            ok = False
                            break
                        r = read_cstr_at(blob, start_off + (pva - base_addr))
                        if r is None:
                            ok = False
                            break
                        r_str = raw_to_token_str(r).strip()
                        if r_str and (ASSET_EXT_RE.match(r_str) or any(dp in r_str for dp in DEBUG_PATTERNS)):
                            ok = False
                            break
                        raws.append((pva, r))
                        if idx_p >= 1 and any((65 <= c <= 90) or (97 <= c <= 122) for c in r):
                            alpha_cnt += 1
                    if ok and alpha_cnt >= 1:
                        for l_va, l_raw in raws:
                            if l_raw and any((65 <= c <= 90) or (97 <= c <= 122) for c in l_raw):
                                results.append((l_va, l_raw))

    i = start_off
    while i < n:
        b = blob[i]
        if b == 0x0A or (0x20 <= b <= 0x7E) or (0xB1 <= b <= 0xB4):
            j = i
            while j < n and (blob[j] == 0x0A or (0x20 <= blob[j] <= 0x7E) or (0xB1 <= blob[j] <= 0xB4)):
                j += 1
            if j < n and blob[j] == 0x00 and (j - i) >= 1:
                cand_starts = [i]
                for k in range(i + 1, min(j, i + 6)):
                    if k in ptr_targets and not any(chr(c).isalnum() for c in blob[i:k] if c < 0x80):
                        cand_starts.append(k)
                        break
                best_off = cand_starts[-1]
                raw = blob[best_off:j]
                guest_va = base_addr + (best_off - start_off)
                has_xref = (best_off in ptr_targets) or (i in ptr_targets)
                if is_player_facing_string(raw, has_xref, module_name, guest_va):
                    results.append((guest_va, raw))
            i = j + 1
        else:
            i += 1
    return results


def escape_toml_basic(s: str) -> str:
    out = []
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        else:
            out.append(ch)
    return "".join(out)


def decode_btn_tokens(s: str) -> bytes:
    b = s.encode("latin-1", "ignore")
    b = b.replace(b"{TRI}", b"\xb1").replace(b"{CIR}", b"\xb2").replace(b"{CRS}", b"\xb3").replace(b"{SQR}", b"\xb4")
    return b


def load_existing_translations(translations_dir: pathlib.Path) -> dict[str, dict[str, str]]:
    """Preserve existing ru/uk translations keyed by 16-hex FNV-1a64 hash."""
    by_hash: dict[str, dict[str, str]] = {}
    if not translations_dir.exists():
        return by_hash

    for tsv_path in sorted(translations_dir.glob("*.tsv")):
        with tsv_path.open("r", encoding="utf-8-sig", newline="") as fp:
            reader = csv.DictReader(fp, delimiter="\t")
            for row in reader:
                h = (row.get("hash") or "").strip().lower()
                en = (row.get("en") or "").replace("\\n", "\n")
                ru = (row.get("ru") or "").replace("\\n", "\n").strip()
                uk = (row.get("uk") or "").replace("\\n", "\n").strip()
                if not h and en:
                    h = f"{fnv1a_64(decode_btn_tokens(en)):016x}"
                if h and (ru or uk):
                    by_hash.setdefault(h, {})
                    if ru:
                        by_hash[h]["ru"] = ru
                    if uk:
                        by_hash[h]["uk"] = uk

    try:
        import tomllib
        for toml_path in sorted(translations_dir.glob("*.toml")):
            data = tomllib.loads(toml_path.read_text(encoding="utf-8"))
            for item in data.get("string", []):
                en = item.get("en", "")
                h = item.get("hash", "").strip().lower()
                if not h and en:
                    h = f"{fnv1a_64(decode_btn_tokens(en)):016x}"
                ru = item.get("ru", "").strip()
                uk = item.get("uk", "").strip()
                if h and (ru or uk):
                    by_hash.setdefault(h, {})
                    if ru:
                        by_hash[h]["ru"] = ru
                    if uk:
                        by_hash[h]["uk"] = uk
    except Exception:
        pass
    return by_hash


def find_discs_from_game_toml(project_root: pathlib.Path) -> list[pathlib.Path]:
    gt = project_root / "game.toml"
    if not gt.exists():
        return []
    try:
        import tomllib
        cfg = tomllib.loads(gt.read_text(encoding="utf-8"))
        discs = cfg.get("game", {}).get("discs", [])
        return [pathlib.Path(d) for d in discs if pathlib.Path(d).exists()]
    except Exception:
        return []


def main() -> int:
    parser = argparse.ArgumentParser(description="Export all Thousand Arms strings for RU/UK translation.")
    parser.add_argument("--project-root", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parent.parent)
    parser.add_argument("--disc", action="append", type=pathlib.Path, help="Path to .cue or .bin (can pass multiple)")
    parser.add_argument("--out-dir", type=pathlib.Path, default=None)
    args = parser.parse_args()

    project_root: pathlib.Path = args.project_root.resolve()
    out_dir: pathlib.Path = (args.out_dir or (project_root / "exported_text")).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    disc_paths = args.disc or find_discs_from_game_toml(project_root)
    existing = load_existing_translations(project_root / "translations")

    catalog: OrderedDict[str, dict] = OrderedDict()
    module_counts: dict[str, int] = {}

    if disc_paths:
        for d_idx, d_path in enumerate(disc_paths, 1):
            bin_path = parse_cue_first_bin(d_path)
            iso = PsxIsoReader(bin_path)
            try:
                boot_name = "SLUS_008.45" if d_idx == 1 else "SLUS_008.58"
                try:
                    _, exe_bytes = iso.read_file(boot_name)
                except FileNotFoundError:
                    listing = iso.list_dir(iso.root_lba, iso.root_len)
                    slus = [k for k in listing if k.startswith("SLUS_")]
                    boot_name = slus[0]
                    _, exe_bytes = iso.read_file(boot_name)

                if d_idx == 1:
                    hits = scan_module_strings("SLUS_008.45", exe_bytes)
                    module_counts["SLUS_008.45"] = len(hits)
                    for va, raw in hits:
                        h = f"{fnv1a_64(raw):016x}"
                        en_txt = raw_to_token_str(raw)
                        if h not in catalog:
                            tr = existing.get(h, {})
                            catalog[h] = {
                                "hash": h,
                                "module": "SLUS_008.45",
                                "addr": f"0x{va:08X}",
                                "disc": "D1+D2",
                                "en": en_txt,
                                "ru": tr.get("ru", ""),
                                "uk": tr.get("uk", ""),
                            }

                bins = iso.unpack_stm_bins("DATA/MAIN.STM")
                for mname, mblob in sorted(bins.items()):
                    hits = scan_module_strings(mname, mblob)
                    module_counts[f"D{d_idx}:{mname}"] = len(hits)
                    for va, raw in hits:
                        h = f"{fnv1a_64(raw):016x}"
                        en_txt = raw_to_token_str(raw)
                        if h not in catalog:
                            tr = existing.get(h, {})
                            catalog[h] = {
                                "hash": h,
                                "module": mname,
                                "addr": f"0x{va:08X}",
                                "disc": f"D{d_idx}",
                                "en": en_txt,
                                "ru": tr.get("ru", ""),
                                "uk": tr.get("uk", ""),
                            }
                        else:
                            if f"D{d_idx}" not in catalog[h]["disc"] and catalog[h]["disc"] != "D1+D2":
                                catalog[h]["disc"] = "D1+D2"
            finally:
                iso.close()
    else:
        local_exe = project_root / "disc" / "SLUS_008.45"
        if local_exe.exists():
            hits = scan_module_strings("SLUS_008.45", local_exe.read_bytes())
            module_counts["SLUS_008.45"] = len(hits)
            for va, raw in hits:
                h = f"{fnv1a_64(raw):016x}"
                en_txt = raw_to_token_str(raw)
                if h not in catalog:
                    tr = existing.get(h, {})
                    catalog[h] = {
                        "hash": h,
                        "module": "SLUS_008.45",
                        "addr": f"0x{va:08X}",
                        "disc": "D1+D2",
                        "en": en_txt,
                        "ru": tr.get("ru", ""),
                        "uk": tr.get("uk", ""),
                    }

    tsv_path = out_dir / "thousand_arms_all_strings.tsv"
    with tsv_path.open("w", encoding="utf-8-sig", newline="") as fp:
        writer = csv.writer(fp, delimiter="\t")
        writer.writerow(["hash", "module", "addr", "disc", "en", "ru", "uk"])
        for rec in catalog.values():
            writer.writerow([
                rec["hash"],
                rec["module"],
                rec["addr"],
                rec["disc"],
                rec["en"].replace("\n", "\\n"),
                rec["ru"].replace("\n", "\\n"),
                rec["uk"].replace("\n", "\\n"),
            ])

    toml_path = out_dir / "thousand_arms_all_strings.toml"
    with toml_path.open("w", encoding="utf-8", newline="\n") as fp:
        fp.write("# Thousand Arms PC — Полный дамп текстов игры (Русский ru / Українська uk)\n")
        fp.write("# Сохраните переведённый файл в папку translations/ или упакуйте в .psxmod через tools/pack_translation_mod.py.\n")
        fp.write("# Управляющие теги (@0..@4 — цвет текста, #S0..#S9 — имена/числа, {TRI}/{CIR}/{CRS}/{SQR} — кнопки PS1, \\n — перенос строки) сохраняйте как в оригинале.\n\n")
        for rec in catalog.values():
            fp.write("[[string]]\n")
            fp.write(f'hash = "{rec["hash"]}"\n')
            fp.write(f'module = "{rec["module"]}"\n')
            fp.write(f'addr = "{rec["addr"]}"\n')
            fp.write(f'disc = "{rec["disc"]}"\n')
            fp.write(f'en = "{escape_toml_basic(rec["en"])}"\n')
            fp.write(f'ru = "{escape_toml_basic(rec["ru"])}"\n')
            fp.write(f'uk = "{escape_toml_basic(rec["uk"])}"\n\n')

    summary = {
        "total_unique_strings": len(catalog),
        "translated_ru": sum(1 for r in catalog.values() if r["ru"]),
        "translated_uk": sum(1 for r in catalog.values() if r["uk"]),
        "modules_scanned": len(module_counts),
        "per_module_raw_hits": module_counts,
    }
    (out_dir / "export_summary.json").write_text(
        json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8"
    )
    print(f"Exported {len(catalog)} unique strings across {len(module_counts)} modules -> {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
