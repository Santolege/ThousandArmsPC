#!/usr/bin/env python3
"""
Thousand Arms PC — Translation Mod Packager (.tsv / .toml -> translations/ + .psxmod)
=====================================================================================
Takes an edited TSV (thousand_arms_all_strings.tsv) or TOML translation file and:
  1. Writes a live-reloadable TSV table into `translations/custom_ru_uk.tsv`
     (unless `--mod-only` is passed when `translations/full_ru_uk.tsv` is already present).
  2. Builds an installable `ThousandArmsPC_Translation_RU_UK.psxmod` package
     containing the full RU/UK string table AND localized UI `.TEX` sprite sheets
     (`assets/ui_tex_ru/*.tex`, `assets/ui_tex_uk/*.tex`).
"""

from __future__ import annotations

import argparse
import csv
import pathlib
import zipfile


def load_rows(input_path: pathlib.Path) -> list[dict[str, str]]:
    rows: list[dict[str, str]] = []
    if input_path.suffix.lower() == ".tsv":
        with input_path.open("r", encoding="utf-8-sig", newline="") as fp:
            reader = csv.DictReader(fp, delimiter="\t")
            for r in reader:
                ru = (r.get("ru") or "").replace("\\n", "\n").rstrip("\r\n")
                uk = (r.get("uk") or "").replace("\\n", "\n").rstrip("\r\n")
                if not ru.strip() and not uk.strip():
                    continue
                rows.append({
                    "hash": (r.get("hash") or "").strip().lower(),
                    "en": (r.get("en") or "").replace("\\n", "\n"),
                    "ru": ru,
                    "uk": uk,
                })
    else:
        import tomllib
        data = tomllib.loads(input_path.read_text(encoding="utf-8"))
        for r in data.get("string", []):
            ru = (r.get("ru") or "").strip()
            uk = (r.get("uk") or "").strip()
            if not ru and not uk:
                continue
            rows.append({
                "hash": (r.get("hash") or "").strip().lower(),
                "en": r.get("en") or "",
                "ru": ru,
                "uk": uk,
            })
    return rows


def render_tsv(rows: list[dict[str, str]]) -> bytes:
    lines = ["hash\ten\tru\tuk"]
    for r in rows:
        en = r["en"].replace("\n", "\\n").replace("\t", " ")
        ru = r["ru"].replace("\n", "\\n").replace("\t", " ")
        uk = r["uk"].replace("\n", "\\n").replace("\t", " ")
        lines.append(f"{r['hash']}\t{en}\t{ru}\t{uk}")
    return ("\ufeff" + "\n".join(lines) + "\n").encode("utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description="Compile RU/UK TSV or TOML into translations/ and .psxmod")
    ap.add_argument("input", type=pathlib.Path, help="Input .tsv or .toml file with ru/uk columns")
    ap.add_argument("--project-root", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parent.parent)
    ap.add_argument("--mod-out", type=pathlib.Path, default=None, help="Output .psxmod archive path")
    ap.add_argument("--mod-only", action="store_true", help="Only build .psxmod without writing translations/custom_ru_uk.tsv")
    args = ap.parse_args()

    project_root = args.project_root.resolve()
    rows = load_rows(args.input)
    tsv_bytes = render_tsv(rows)

    if not args.mod_only:
        trans_dir = project_root / "translations"
        trans_dir.mkdir(parents=True, exist_ok=True)
        live_out = trans_dir / "custom_ru_uk.tsv"
        live_out.write_bytes(tsv_bytes)
        print(f"Wrote {len(rows)} translated entries -> {live_out}")

    mod_out = args.mod_out or (project_root / "ThousandArmsPC_Translation_RU_UK.psxmod")
    manifest = f"""schema_version = 1

[package]
id = "tapc.full.translation.ru_uk"
name = "Thousand Arms PC — Полный перевод (Русский / Українська)"
version = "2.0.0"
authors = ["Thousand Arms PC Localization"]
description = "Полный перевод всех текстов ({len(rows)} строк) и графических надписей интерфейса Thousand Arms PC на русский и украинский языки."

[target]
game_ids = ["SLUS-00845", "SLUS-00858"]

[[features]]
id = "ru-uk-pack"
name = "Русский / Українська локализация (текст + графика интерфейса)"
description = "Подключает полную таблицу перевода и локализованные .TEX спрайты меню/карты памяти (выбор языка в F10 -> System -> Language)."
default_enabled = true
"""
    with zipfile.ZipFile(mod_out, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("manifest.toml", manifest)
        zf.writestr("translations/full_ru_uk.tsv", tsv_bytes)
        starter = project_root / "translations" / "starter_ru_uk.toml"
        if starter.exists():
            zf.write(starter, "translations/starter_ru_uk.toml")
        for lang in ("ru", "uk"):
            tex_dir = project_root / "assets" / f"ui_tex_{lang}"
            if tex_dir.is_dir():
                for tex_file in sorted(tex_dir.glob("*.tex")):
                    zf.write(tex_file, f"assets/ui_tex_{lang}/{tex_file.name}")
    print(f"Built installable mod archive ({len(rows)} strings + UI .TEX sheets) -> {mod_out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
