# Thousand Arms PC

**A native Windows x64 static recompilation port of the PlayStation 1 classic *Thousand Arms* (Atlus / Red Entertainment, 1998), enhanced with modern visuals, Dual Audio (English / Japanese Undub), a PlayStation-style Trophy System, PS5-style 100-second Rewind, and 11-language localization support.**

> **By Santolege (2026/2027)**  
> Supports **Disc 1 (`SLUS-00845`)** and **Disc 2 (`SLUS-00858`)** — USA release (plus optional Japan Disc 1 `SLPS_017.80` & Disc 2 `SLPS_017.81` for Japanese voice acting).  
> **Download Ready-to-Play Windows x64 Build:** [Latest Release (`v1.1.0`)](https://github.com/Santolege/ThousandArmsPC/releases/latest)

---

## Highlights & Features

### Native PC Port & Modern Visuals
- **Native Windows 11 x64 Executable** — Statically recompiled from the original PS1 binaries via `psxrecomp` + `recomp-ui` for fast boot times, native SDL3/OpenGL3 rendering, and full modern controller + keyboard support.
- **PGXP & Perspective-Correct Texturing** — Eliminates classic PS1 polygon wobble and texture warping while keeping 2D pixel sprites razor-sharp.
- **Widescreen & Ultrawide Support** — Switch seamlessly between **4:3 (Original)**, **16:9**, **16:10**, **21:9**, **32:9**, **16:9 (3D Only, 4:3 Menus)**, and **Adaptive (Fit Window)** directly from the Launcher or in-game (`F10`).
- **Smooth 24-bit FMV Playback** — Hardware-accelerated OpenGL MDEC video decoding with bicubic filtering and chroma smoothing (no flicker or tearing).
- **7 Built-in Post-Processing Shaders** (`shaders/*.pfx`) — *AMD CAS Sharp*, *Vibrant Anime*, *CRT Trinitron Royale*, *Retro LCD Grid*, *Warm 90s Film*, *Vintage Sepia*, and *Noir Monochrome*.
- **Custom Animated Title Screen** — Updated animated **Thousand Arms PC** logo (`by Santolege`) with a unified menu font and a native **EXIT GAME** option on the title screen.

### PlayStation-Style Trophy System (116 RetroAchievements + Platinum)
- **Full 116-Trophy Set** based on [RetroAchievements #11372](https://retroachievements.org/game/11372) across **Bronze (66)**, **Silver (43)**, **Gold (7)**, plus a **Platinum** mastery trophy when all 116 are unlocked.
- **HD In-Game Unlock Popups** — PlayStation-inspired top-left notification card with crisp HD tier cup icons, localized tier headers, and trophy names.
- **PlayStation-Style Launcher Trophies Tab** — Features a Trophy Level shield badge, circular completion ring, total trophy count, 4-tier cup breakdown, game progress bar, search/filter controls, and per-trophy unlock timestamps.
- **Global Profile Storage** — Trophy progress is saved in `saves/trophies.json` independently of individual memory card slots.

### PS5-Style 100-Second Time Rewind
- **Instant Time Rewind** — Open the bottom-screen rewind strip during gameplay to browse up to **100 seconds** of captured gameplay frames with live thumbnails, scrub to any moment, and resume playing immediately.

### Dual Audio (English / Japanese Voice Acting — Undub)
- **Instant Voice Switcher in the Launcher** — Switch between **English** and **Japanese** voice acting directly from the **Voice audio** card on the Launcher Dashboard (`voice_config.toml`).
- **Non-Destructive Runtime CD-ROM Redirect** — Simply place your own legally dumped Japanese **Disc 1 (`SLPS_017.80`)** and **Disc 2 (`SLPS_017.81`)** `.cue`/`.bin` images in the same folder as your USA discs. The port automatically detects them (`JP Disc 1 & 2 ready`) and redirects all **~12,700 in-game `.VAG` voice clips** (story, dating, mini-games, battles) and **`MOVIE/S00..S10.STR` anime cutscenes** on the fly — with zero disc patching required.

### 11-Language Localization Support
- **Supported Languages:** **English**, **Russian**, **Ukrainian**, **French**, **German**, **Italian**, **Spanish**, **Polish**, **Traditional Chinese (`繁體中文`)**, **Simplified Chinese (`简体中文`)**, and **Korean (`한국어`)**.
- **Two Ways to Switch Language in the Launcher** — Pick any language via the **11 Flag Buttons** strip on the Dashboard or the **Language Dropdown** in the top bar (plus live in-game switching via **`F10` -> System -> Language**).
- **Custom Proportional VWF & Full Unicode/CJK/Hangul Engine** — Crisp Cyrillic & Latin variable-width font with dynamic Win32 GDI glyph caching for European diacritics, Traditional/Simplified Chinese, and Korean Hangul so dialogue lines never clip or overflow.
- **Translation Coverage Note:**
  - **English (Original), Russian (`ru`), and Ukrainian (`uk`)**: **100% full localization** — all 16,745 strings, Title Screen, Launcher UI, and all in-game graphical `.TEX` UI sprites (camp/status/config menus, memory card screens, battle results, loading/pause/game over, and black-screen intertitles).
  - **French, German, Italian, Spanish, Polish, Traditional Chinese, Simplified Chinese, and Korean**: **Translated dialogues & game text (all 16,745 strings), Launcher UI, and Title Screen (Main Menu)** only — graphical in-game `.TEX` menu sprites remain in English.

### Hidden `Secrets` Menu (`Ctrl+Shift+T`)
- Press **`Ctrl + Shift + T`** inside the Launcher to reveal the hidden **Secrets** tab featuring:
  - Built-in **Game Cheats** (saved to `cheats.toml`).
  - **Manual Trophy Unlock / Reset** controls for testing or transferring progress.

---

## Requirements

To run **Thousand Arms PC**, you need:
1. **Windows 10 / Windows 11 (64-bit)** with an OpenGL 3.3+ capable GPU.
2. **Your own legally obtained PlayStation 1 disc images** (USA version, `.cue` + `.bin`):
   - `Thousand Arms (USA) (Disc 1).cue` (`SLUS-00845`)
   - `Thousand Arms (USA) (Disc 2).cue` (`SLUS-00858`)

> **Legal Notice:** This repository does **not** include any copyrighted PlayStation 1 game data, `.bin`/`.cue` disc images, or Sony BIOS files. You must dump and provide your own legal copies of *Thousand Arms* (Disc 1 & Disc 2).

---

## How to Run

1. Launch **`Thousand Arms PC.exe`** (from the Release package or after building from source).
2. In the **Launcher**:
   - Select your **Disc 1** (`SLUS-00845`) and **Disc 2** (`SLUS-00858`) `.cue` files under **Disc Selection**.
   - *(Optional — Japanese Voices / Undub)* Place your legally dumped Japanese **Disc 1 (`SLPS_017.80`)** and **Disc 2 (`SLPS_017.81`)** `.cue`/`.bin` files in the same folder as the USA discs. The Launcher will show **`JP Disc 1 & 2 ready`**, letting you toggle **Voice audio: `English` / `Japanese`**.
   - Choose your preferred language using either the **11 Flag Buttons** or the **Language Dropdown** at the top of the Launcher.
   - Configure aspect ratio, PGXP, shaders, and controller bindings under **Settings** if desired.
3. Click **PLAY** (`ГРАТИ` / `ИГРАТЬ`) to start the game!

### Switching Discs
- When prompted to swap to Disc 2, press **`F10`** (or **`Ctrl+L`**) to open the in-game overlay menu, switch to **Disc 2**, and resume.

---

## Controls & Hotkeys

| Action | Keyboard | Gamepad |
| :--- | :--- | :--- |
| **In-Game Menu (Settings / Language / Discs / Saves)** | `F10` or `Ctrl + L` | `Select + L3` |
| **Time Rewind Menu (100s Timeline)** | Configured in Settings -> Rewind | Configured in Settings -> Rewind |
| **Unlock Hidden `Secrets` Tab (Cheats & Trophies)** | `Ctrl + Shift + T` (in Launcher) | — |
| **Quick Save / Quick Load** | Via `F10` Menu / Hotkeys | Via In-Game Menu |

Both **Digital** and **Analog / DualShock** controller modes are supported and can be customized per-button in **Launcher -> Controller**.

---

## Building from Source

This project builds on top of the [`psxrecomp`](https://github.com/) static recompilation runtime and `recomp-ui` launcher framework.

### Prerequisites
- **CMake 3.20+**, **Ninja**, **Clang / LLVM** (Windows x64)
- **Python 3.10+** with `Pillow` (only required if rebuilding localized `.TEX` UI sprites or trophy icons)
- Local checkouts of `psxrecomp` and `recomp-ui`
- Your legal `SLUS_008.45` executable recompiled into `generated/` via `psxrecomp` using `game.toml` and `seeds/ghidra_funcs.txt`

### Build Commands (Windows PowerShell)
```powershell
cmake -S . -B build-release -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DPSX_DEBUG_TOOLS=OFF `
  -DPSXRECOMP_ROOT="<path-to-psxrecomp>" `
  -DRECOMP_UI_ROOT="<path-to-recomp-ui>"

cmake --build build-release -j 8
```

After compilation, the staged binary and assets (`assets/`, `translations/`, `shaders/`, `ThousandArmsPC_Translation_RU_UK.psxmod`) are placed in `build-release/`.

### Rebuilding Localized UI Textures & Translation Mod
```powershell
python tools/build_localized_ui_tex.py
```

---

## Project Structure

- `src/tapc_plugin.cpp` — Runtime hooks, VWF proportional font engine, dynamic dialogue auto-fit, live `.TEX` sprite replacement, animated title logo & exit menu.
- `src/tapc_trophies_cheats.cpp` & `src/tapc_trophies_data.inc` — 116 RetroAchievements trophy triggers, global JSON persistence, PlayStation tier toast dispatcher, and cheat engine.
- `translations/` — Complete RU/UK localization tables (`full_ru_uk.tsv`, `starter_ru_uk.toml`).
- `exported_text/` — Full editable text dump of all 16,745 game strings (`.tsv` / `.toml`).
- `assets/` — Localized `.TEX` sprites (`ui_tex_ru/`, `ui_tex_uk/`), HD PlayStation trophy icons (`trophies/`), and app icon.
- `tools/` — Localization & `.TEX` build scripts (`build_localized_ui_tex.py`, etc.).
- `shaders/` — Post-processing shader presets (`.pfx`).
- `game.toml` — Default PGXP, widescreen, video, localization, and disc verification settings.

---

## Credits

- **Port, Localization Integration, Trophy System & Enhancements:** **Santolege**
- **Original Game:** *Thousand Arms* © Atlus / Red Entertainment (1998)
- **Trophy List Reference:** [RetroAchievements — Thousand Arms (#11372)](https://retroachievements.org/game/11372)
- **Static Recompilation Runtime & Launcher UI:** `psxrecomp` / `recomp-ui`

---

*For Russian documentation, see [`README_RU.md`](README_RU.md).*  
*For Ukrainian documentation, see [`README_UK.md`](README_UK.md).*
