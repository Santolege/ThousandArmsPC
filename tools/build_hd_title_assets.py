"""
Build HD Title Screen assets for Thousand Arms PC:
  - assets/title_hd/title_bg_hd.png       (16:9 HD redrawn crossed swords background)
  - assets/title_hd/title_logo_hd.png     (transparent RGBA HD Thousand Arms PC logo)
  - assets/title_hd/title_text_<lang>.png (HD 11-language menu/subtitle/footer text atlases)
"""
import pathlib
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = pathlib.Path(r"C:\Users\santo\.gemini\antigravity\scratch\ThousandArmsPC")
BRAIN = pathlib.Path(r"C:\Users\santo\.gemini\antigravity\brain\0317853f-0383-49e1-a2b2-1c15da031f98")
OUT_DIR = ROOT / "assets" / "title_hd"
OUT_DIR.mkdir(parents=True, exist_ok=True)

BG_SRC = BRAIN / "title_swords_hd_v3_1797842633583.jpg"
LOGO_SRC = BRAIN / "title_logo_chroma_1797842538573.jpg"
MEMCARD_SRC = BRAIN / "title_memcard_bg_hd_1797844248589.jpg"
MC_ICON_SRC = BRAIN / "hd_ps1_memcard_realistic_chroma_v2_1797846633691.jpg"
ATLUS_LOGO_SRC = BRAIN / "scratch" / "wiki_atlus86.png"
RED_LOGO_SRC = BRAIN / "scratch" / "wiki_red.png"


def build_hd_bg() -> Image.Image:
    im = Image.open(BG_SRC).convert("RGBA")
    # Keep high-res 16:9 (cap at 1920x1080 if larger, preserve sharpness)
    if im.width > 1920:
        im = im.resize((1920, int(im.height * 1920 / im.width)), Image.Resampling.LANCZOS)
    im.save(OUT_DIR / "title_bg_hd.png", optimize=True)
    print(f"Saved title_bg_hd.png ({im.size})")
    return im


def build_hd_memcard_bg() -> Image.Image:
    im = Image.open(MEMCARD_SRC).convert("RGBA")
    if im.width > 1920:
        im = im.resize((1920, int(im.height * 1920 / im.width)), Image.Resampling.LANCZOS)
    im.save(OUT_DIR / "title_memcard_bg_hd.png", optimize=True)
    print(f"Saved title_memcard_bg_hd.png ({im.size})")
    return im


def build_hd_memcard_icons() -> tuple[Image.Image, Image.Image]:
    """Chroma-key the artistic HD PS1 Memory Card icon into active & empty-slot RGBA PNGs."""
    im = Image.open(MC_ICON_SRC).convert("RGBA")
    w, h = im.size
    px = im.load()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            rb_max = max(r, b)
            g_excess = g - rb_max
            if g > 110 and g_excess > 45:
                px[x, y] = (0, 0, 0, 0)
            elif g > 85 and g_excess > 16:
                t = max(0.0, min(1.0, (45.0 - g_excess) / 29.0))
                ng = min(g, rb_max + 4)
                px[x, y] = (r, ng, b, int(a * t))
            elif g_excess > 10 and g > 70:
                px[x, y] = (r, rb_max + 6, b, a)

    bbox = im.getbbox()
    if bbox:
        x0 = max(0, bbox[0] - 6)
        y0 = max(0, bbox[1] - 6)
        x1 = min(w, bbox[2] + 6)
        y1 = min(h, bbox[3] + 6)
        im = im.crop((x0, y0, x1, y1))

    # Resize to crisp 260px height with soft drop shadow
    target_h = 260
    target_w = int(im.width * target_h / im.height)
    im = im.resize((target_w, target_h), Image.Resampling.LANCZOS)

    pad = 24
    active = Image.new("RGBA", (target_w + pad * 2, target_h + pad * 2), (0, 0, 0, 0))
    alpha_ch = im.split()[3]
    sh = Image.new("RGBA", (target_w, target_h), (6, 10, 26, 190))
    sh.putalpha(alpha_ch.point(lambda v: int(v * 0.7)))
    sh_c = Image.new("RGBA", active.size, (0, 0, 0, 0))
    sh_c.paste(sh, (pad, pad + 8))
    sh_c = sh_c.filter(ImageFilter.GaussianBlur(radius=7))
    active = Image.alpha_composite(active, sh_c)
    active.paste(im, (pad, pad), im)
    active.save(OUT_DIR / "mc_card_active.png", optimize=True)

    # Empty / absent slot: sleek translucent dark-sapphire ghost silhouette (no ugly black box!)
    empty = Image.new("RGBA", active.size, (0, 0, 0, 0))
    ghost = im.copy()
    gpx = ghost.load()
    for y in range(ghost.height):
        for x in range(ghost.width):
            r, g, b, a = gpx[x, y]
            if a > 0:
                lum = int(0.299 * r + 0.587 * g + 0.114 * b)
                gpx[x, y] = (int(lum * 0.28 + 14), int(lum * 0.30 + 18), int(lum * 0.44 + 34), int(a * 0.42))
    empty.paste(ghost, (pad, pad), ghost)
    empty.save(OUT_DIR / "mc_card_empty.png", optimize=True)
    print(f"Saved mc_card_active.png & mc_card_empty.png ({active.size})")
    return active, empty


def build_ornate_panel(w: int, h: int, selected: bool, out_name: str) -> Image.Image:
    """Create an ornate translucent obsidian-sapphire glass card with golden filigree borders."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    m = 10  # outer glow margin

    if selected:
        # Soft luminous golden-cyan outer glow
        glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        gd = ImageDraw.Draw(glow)
        gd.rounded_rectangle((m - 3, m - 3, w - m + 3, h - m + 3), radius=14,
                             fill=(0, 0, 0, 0), outline=(120, 215, 255, 220), width=6)
        glow = glow.filter(ImageFilter.GaussianBlur(radius=5))
        im = Image.alpha_composite(im, glow)
        d = ImageDraw.Draw(im)

    # Rich vertical gradient fill inside the card
    card = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    cd = ImageDraw.Draw(card)
    for y in range(m, h - m):
        t = (y - m) / max(1, (h - 2 * m - 1))
        if selected:
            r = int(26 + 18 * (1.0 - t))
            g = int(34 + 28 * (1.0 - t))
            b = int(76 + 44 * (1.0 - t))
            a = 228
        else:
            r = int(16 + 12 * (1.0 - t))
            g = int(18 + 14 * (1.0 - t))
            b = int(42 + 24 * (1.0 - t))
            a = 205
        cd.line([(m, y), (w - m, y)], fill=(r, g, b, a))

    # Rounded mask for card interior
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((m, m, w - m, h - m), radius=12, fill=255)
    card.putalpha(Image.composite(card.split()[3], Image.new("L", (w, h), 0), mask))
    im = Image.alpha_composite(im, card)
    d = ImageDraw.Draw(im)

    # Subtle top glass highlight line
    d.line([(m + 14, m + 3), (w - m - 14, m + 3)],
           fill=(220, 235, 255, 110 if selected else 55), width=2)

    # Outer golden-bronze filigree border + inner fine hairline
    outer_col = (245, 208, 128, 255) if selected else (188, 152, 92, 225)
    inner_col = (140, 220, 255, 220) if selected else (112, 128, 178, 130)
    d.rounded_rectangle((m, m, w - m, h - m), radius=12, outline=outer_col, width=3)
    d.rounded_rectangle((m + 5, m + 5, w - m - 5, h - m - 5), radius=8, outline=inner_col, width=1)

    # Ornate golden corner diamonds
    for cx, cy in [(m + 10, m + 10), (w - m - 10, m + 10), (m + 10, h - m - 10), (w - m - 10, h - m - 10)]:
        d.polygon([(cx, cy - 4), (cx + 4, cy), (cx, cy + 4), (cx - 4, cy)], fill=outer_col)

    im.save(OUT_DIR / out_name, optimize=True)
    return im


def build_hd_memcard_panels():
    p_file = build_ornate_panel(1040, 126, False, "mc_panel_file.png")
    p_file_sel = build_ornate_panel(1040, 126, True, "mc_panel_file_sel.png")
    p_prompt = build_ornate_panel(1120, 132, True, "mc_panel_prompt.png")
    build_ornate_panel(240, 250, True, "mc_panel_slot_sel.png")
    print("Saved mc_panel_file.png, mc_panel_file_sel.png, mc_panel_prompt.png, mc_panel_slot_sel.png")
    return p_file, p_file_sel, p_prompt


def build_hd_logo() -> Image.Image:
    im = Image.open(LOGO_SRC).convert("RGBA")
    w, h = im.size
    px = im.load()

    # Clean chroma-key removal for pure #00FF00 background with smooth edge feather & green despill
    for y in range(h):
        for x in range(w):
            r, g, b, _ = px[x, y]
            # Greenness metric: how much green exceeds max(r, b)
            rb_max = r if r > b else b
            green_excess = g - rb_max
            if green_excess > 85 and g > 140:
                px[x, y] = (0, 0, 0, 0)
            elif green_excess > 25 and g > 90:
                # Semi-transparent anti-aliased edge pixel: compute smooth alpha and despill green
                alpha = int(max(0, min(255, (85 - green_excess) * 255 / 60)))
                new_g = min(g, rb_max)
                px[x, y] = (r, new_g, b, alpha)
            elif green_excess > 8 and g > 60:
                # Subtle green spill suppression right on the outer dark outline
                px[x, y] = (r, min(g, rb_max + 4), b, 255)

    # Trim transparent margins with small padding
    bbox = im.getbbox()
    if bbox:
        pad = 16
        x0 = max(0, bbox[0] - pad)
        y0 = max(0, bbox[1] - pad)
        x1 = min(w, bbox[2] + pad)
        y1 = min(h, bbox[3] + pad)
        im = im.crop((x0, y0, x1, y1))

    # Add a soft subtle drop shadow so the logo pops cleanly against the bright watercolor swords
    sw, sh = im.size
    canvas = Image.new("RGBA", (sw + 32, sh + 32), (0, 0, 0, 0))
    alpha_ch = im.split()[3]
    shadow = Image.new("RGBA", (sw, sh), (12, 18, 36, 155))
    shadow.putalpha(alpha_ch.point(lambda a: int(a * 0.55)))
    shadow_canvas = Image.new("RGBA", (sw + 32, sh + 32), (0, 0, 0, 0))
    shadow_canvas.paste(shadow, (16, 22))
    shadow_canvas = shadow_canvas.filter(ImageFilter.GaussianBlur(radius=7))
    canvas = Image.alpha_composite(canvas, shadow_canvas)
    canvas.paste(im, (16, 12), im)

    canvas.save(OUT_DIR / "title_logo_hd.png", optimize=True)
    print(f"Saved title_logo_hd.png ({canvas.size})")
    return canvas


# Localized Title Screen strings for all 11 languages
LANG_STRINGS = {
    "en": ("by Santolege (2026/2027)", "PRESS START BUTTON", "NEW GAME", "CONTINUE", "EXIT GAME"),
    "ru": ("от Santolege (2026/2027)", "НАЖМИТЕ START", "НОВАЯ ИГРА", "ПРОДОЛЖИТЬ", "ВЫХОД ИЗ ИГРЫ"),
    "uk": ("від Santolege (2026/2027)", "НАТИСНІТЬ START", "НОВА ГРА", "ПРОДОВЖИТИ", "ВИХІД З ГРИ"),
    "fr": ("par Santolege (2026/2027)", "APPUYEZ SUR START", "NOUVELLE PARTIE", "CONTINUER", "QUITTER"),
    "de": ("von Santolege (2026/2027)", "START DRÜCKEN", "NEUES SPIEL", "FORTSETZEN", "BEENDEN"),
    "it": ("di Santolege (2026/2027)", "PREMI START", "NUOVA PARTITA", "CONTINUA", "ESCI"),
    "es": ("por Santolege (2026/2027)", "PULSA START", "NUEVA PARTIDA", "CONTINUAR", "SALIR"),
    "pl": ("od Santolege (2026/2027)", "NACIŚNIJ START", "NOWA GRA", "KONTYNUUJ", "WYJŚCIE"),
    "zh_tw": ("by Santolege (2026/2027)", "請按 START 鍵", "新遊戲", "繼續遊戲", "離開遊戲"),
    "zh_cn": ("by Santolege (2026/2027)", "请按 START 键", "新游戏", "继续游戏", "退出游戏"),
    "ko": ("by Santolege (2026/2027)", "START 버튼을 누르세요", "새 게임", "이어하기", "게임 종료"),
}


def pick_font(lang: str, size: int) -> ImageFont.FreeTypeFont:
    win_fonts = pathlib.Path(r"C:\Windows\Fonts")
    if lang == "zh_tw":
        cands = ["msjhbd.ttc", "msjh.ttc", "mingliub.ttc"]
    elif lang == "zh_cn":
        cands = ["msyhbd.ttc", "msyh.ttc", "simhei.ttf"]
    elif lang == "ko":
        cands = ["malgunbd.ttf", "malgun.ttf"]
    else:
        cands = ["georgiab.ttf", "segoeuib.ttf", "arialbd.ttf"]
    for c in cands:
        p = win_fonts / c
        if p.is_file():
            try:
                return ImageFont.truetype(str(p), size)
            except Exception:
                pass
    return ImageFont.load_default()


def draw_crisp_text(atlas: Image.Image, row_idx: int, text: str, font: ImageFont.FreeTypeFont,
                    fill: tuple[int, int, int, int], halo: tuple[int, int, int, int],
                    shadow: tuple[int, int, int, int] | None = None) -> None:
    # Each row is 1024 x 64 inside a 1024 x 576 atlas (9 rows)
    row_h = 64
    layer = Image.new("RGBA", (1024, row_h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    bbox = d.textbbox((0, 0), text, font=font)
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]
    x = (1024 - tw) // 2 - bbox[0]
    y = (row_h - th) // 2 - bbox[1]

    # Soft bright white halo for effortless readability over the watercolor swords
    if halo[3] > 0:
        hl = Image.new("RGBA", (1024, row_h), (0, 0, 0, 0))
        hd = ImageDraw.Draw(hl)
        for ox, oy in [(-2,0),(2,0),(0,-2),(0,2),(-2,-2),(2,-2),(-2,2),(2,2)]:
            hd.text((x + ox, y + oy), text, font=font, fill=halo)
        hl = hl.filter(ImageFilter.GaussianBlur(radius=3))
        layer = Image.alpha_composite(layer, hl)

    if shadow:
        sh = Image.new("RGBA", (1024, row_h), (0, 0, 0, 0))
        sd = ImageDraw.Draw(sh)
        sd.text((x + 2, y + 3), text, font=font, fill=shadow)
        sh = sh.filter(ImageFilter.GaussianBlur(radius=2))
        layer = Image.alpha_composite(layer, sh)

    d = ImageDraw.Draw(layer)
    d.text((x, y), text, font=font, fill=fill)
    atlas.paste(layer, (0, row_idx * row_h), layer)


def load_official_logo_badge(path: pathlib.Path, target_h: int) -> Image.Image:
    """Load an official transparent company logo PNG, scale cleanly to target_h, and add a crisp white halo."""
    im = Image.open(path).convert("RGBA")
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    w = max(1, int(round(im.width * target_h / im.height)))
    im = im.resize((w, target_h), Image.Resampling.LANCZOS)
    pad = 4
    canvas = Image.new("RGBA", (w + pad * 2, target_h + pad * 2), (0, 0, 0, 0))
    alpha_ch = im.split()[3]
    halo = Image.new("RGBA", (w, target_h), (255, 255, 255, 255))
    halo.putalpha(alpha_ch)
    hc = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    for ox, oy in [(-2,0),(2,0),(0,-2),(0,2),(-1,-1),(1,-1),(-1,1),(1,1)]:
        hc.paste(halo, (pad + ox, pad + oy), halo)
    hc = hc.filter(ImageFilter.GaussianBlur(radius=1.5))
    canvas = Image.alpha_composite(canvas, hc)
    canvas.paste(im, (pad, pad), im)
    return canvas


def draw_copyright_row_with_logos(atlas: Image.Image, row_idx: int, font: ImageFont.FreeTypeFont,
                                  fill: tuple[int, int, int, int], halo: tuple[int, int, int, int]) -> None:
    row_h = 64
    layer = Image.new("RGBA", (1024, row_h), (0, 0, 0, 0))
    d_meas = ImageDraw.Draw(layer)

    atlus_img = load_official_logo_badge(ATLUS_LOGO_SRC, 24)
    red_img = load_official_logo_badge(RED_LOGO_SRC, 26)

    t1 = "© 1998 ATLUS"
    t2 = " / "
    t3 = "RED COMPANY"
    t4 = "  ·  THOUSAND ARMS PC"

    def text_w(s: str) -> int:
        bb = d_meas.textbbox((0, 0), s, font=font)
        return bb[2] - bb[0]

    gap = 6
    total_w = atlus_img.width + gap + text_w(t1) + text_w(t2) + red_img.width + gap + text_w(t3) + text_w(t4)
    x = (1024 - total_w) // 2

    def draw_seg(s: str, sx: int) -> int:
        bb = d_meas.textbbox((0, 0), s, font=font)
        tw, th = bb[2] - bb[0], bb[3] - bb[1]
        ty = (row_h - th) // 2 - bb[1]
        hl = Image.new("RGBA", (1024, row_h), (0, 0, 0, 0))
        hd = ImageDraw.Draw(hl)
        for ox, oy in [(-2,0),(2,0),(0,-2),(0,2),(-2,-2),(2,-2),(-2,2),(2,2)]:
            hd.text((sx + ox, ty + oy), s, font=font, fill=halo)
        hl = hl.filter(ImageFilter.GaussianBlur(radius=3))
        nonlocal layer
        layer = Image.alpha_composite(layer, hl)
        ImageDraw.Draw(layer).text((sx, ty), s, font=font, fill=fill)
        return sx + tw

    # Paste official ATLUS logo + "© 1998 ATLUS / "
    layer.paste(atlus_img, (x, (row_h - atlus_img.height) // 2), atlus_img)
    x += atlus_img.width + gap
    x = draw_seg(t1, x)
    x = draw_seg(t2, x)

    # Paste official RED logo + "RED COMPANY  ·  THOUSAND ARMS PC"
    layer.paste(red_img, (x, (row_h - red_img.height) // 2), red_img)
    x += red_img.width + gap
    x = draw_seg(t3, x)
    draw_seg(t4, x)

    atlas.paste(layer, (0, row_idx * row_h), layer)


def build_all_text_atlases() -> dict[str, Image.Image]:
    atlases = {}
    for lang, (sub, press, s0, s1, s2) in LANG_STRINGS.items():
        atlas = Image.new("RGBA", (1024, 9 * 64), (0, 0, 0, 0))
        f_sub = pick_font(lang, 24)
        f_press = pick_font(lang, 34)
        f_menu_sel = pick_font(lang, 36)
        f_menu_unsel = pick_font(lang, 32)
        f_copy = pick_font("en", 20)

        white_halo = (255, 255, 255, 255)
        soft_shadow = (12, 20, 48, 135)
        sel_fill = (12, 24, 68, 255)       # Deep royal navy-ink for selected row
        sel_halo = (175, 225, 255, 255)    # Crisp ice-blue glow around selected row
        unsel_fill = (52, 64, 88, 240)     # Clean dark slate for unselected row

        # Row 0: Subtitle
        draw_crisp_text(atlas, 0, sub, f_sub, (22, 32, 60, 250), white_halo, soft_shadow)
        # Row 1: PRESS START BUTTON
        draw_crisp_text(atlas, 1, press, f_press, (14, 24, 68, 255), white_halo, soft_shadow)
        # Rows 2..7: Menu items (selected / unselected pairs)
        draw_crisp_text(atlas, 2, s0, f_menu_sel, sel_fill, sel_halo, soft_shadow)
        draw_crisp_text(atlas, 3, s0, f_menu_unsel, unsel_fill, white_halo, None)
        draw_crisp_text(atlas, 4, s1, f_menu_sel, sel_fill, sel_halo, soft_shadow)
        draw_crisp_text(atlas, 5, s1, f_menu_unsel, unsel_fill, white_halo, None)
        draw_crisp_text(atlas, 6, s2, f_menu_sel, sel_fill, sel_halo, soft_shadow)
        draw_crisp_text(atlas, 7, s2, f_menu_unsel, unsel_fill, white_halo, None)
        # Row 8: Copyright footer with ATLUS & RED COMPANY badges
        draw_copyright_row_with_logos(atlas, 8, f_copy, (38, 46, 68, 245), white_halo)

        atlas.save(OUT_DIR / f"title_text_{lang}.png", optimize=True)
        atlases[lang] = atlas
    print(f"Saved {len(atlases)} localized HD text atlases (1024x576 RGBA)")
    return atlases


if __name__ == "__main__":
    bg = build_hd_bg()
    mc_bg = build_hd_memcard_bg()
    mc_act, mc_emp = build_hd_memcard_icons()
    p_file, p_file_sel, p_prompt = build_hd_memcard_panels()
    logo = build_hd_logo()
    atlases = build_all_text_atlases()

    # Composite a 1280x720 preview to visually verify quality!
    prev = bg.resize((1280, 720), Image.Resampling.LANCZOS)
    lw = 700
    lh = int(logo.height * lw / logo.width)
    logo_r = logo.resize((lw, lh), Image.Resampling.LANCZOS)
    prev.paste(logo_r, ((1280 - lw) // 2, 58), logo_r)

    en_at = atlases["en"]
    def paste_row(row_idx, cy, scale=0.82):
        r = en_at.crop((0, row_idx * 64, 1024, (row_idx + 1) * 64))
        rw, rh = int(1024 * scale), int(64 * scale)
        r = r.resize((rw, rh), Image.Resampling.LANCZOS)
        prev.paste(r, ((1280 - rw) // 2, cy - rh // 2), r)

    paste_row(0, 418, 0.80)  # subtitle
    paste_row(2, 505, 0.88)  # NEW GAME (selected)
    paste_row(5, 558, 0.88)  # CONTINUE (unselected)
    paste_row(7, 610, 0.88)  # EXIT GAME (unselected)
    paste_row(8, 682, 0.78)  # copyright

    p_out = BRAIN / "scratch" / "hd_title_preview.png"
    prev.save(p_out)
    print("Saved visual preview:", p_out)
