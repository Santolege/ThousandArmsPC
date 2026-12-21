<div align="center">

<img src="assets/title_hd/title_logo_hd.png" alt="Thousand Arms PC" width="520" />

# Thousand Arms PC

**Native Windows x64 Static Recompilation Port & Full Game Editor (*Thousand Arms Studio*) for the PlayStation 1 Classic *Thousand Arms* (Atlus / Red Entertainment, 1998)**

[![Version](https://img.shields.io/badge/Version-v2.0.0-2563EB?style=for-the-badge)](https://github.com/Santolege/ThousandArmsPC/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0078D6?style=for-the-badge&logo=windows)](#requirements)
[![Languages](https://img.shields.io/badge/Languages-11%20Supported-10B981?style=for-the-badge)](#11-language-localization-support)
[![Dual Audio](https://img.shields.io/badge/Audio-EN%20%2F%20JP%20Undub-8B5CF6?style=for-the-badge)](#dual-audio-english--japanese-voice-acting--undub)
[![Game Editor](https://img.shields.io/badge/Editor-Thousand%20Arms%20Studio-F59E0B?style=for-the-badge)](#thousand-arms-studio--built-in-game-editor)
[![Trophies](https://img.shields.io/badge/Trophies-116%20%2B%20Platinum-EAB308?style=for-the-badge)](#playstation-style-trophy-system-116-retroachievements--platinum)

**[English](README.md)** · **[Русский](README_RU.md)** · **[Українська](README_UK.md)**

> **By Santolege (2026/2027)**  
> Supports **Disc 1 (`SLUS-00845`)** and **Disc 2 (`SLUS-00858`)** — USA release (plus optional Japan Disc 1 `SLPS_017.80` & Disc 2 `SLPS_017.81` for Japanese voice acting).  
> **Download Ready-to-Play Windows x64 Build:** [Latest Release](https://github.com/Santolege/ThousandArmsPC/releases/latest)

</div>

---

## Table of Contents

- [Highlights & Features](#highlights--features)
  - [Thousand Arms Studio — Built-in Game Editor](#thousand-arms-studio--built-in-game-editor)
  - [Free Camera Mode & Full-Location Loading](#free-camera-mode--full-location-loading)
  - [Native PC Port & Modern Visuals](#native-pc-port--modern-visuals)
  - [Dual Audio (English / Japanese Voice Acting — Undub)](#dual-audio-english--japanese-voice-acting--undub)
  - [11-Language Localization Support](#11-language-localization-support)
  - [PlayStation-Style Trophy System](#playstation-style-trophy-system-116-retroachievements--platinum)
  - [PS5-Style 100-Second Time Rewind](#ps5-style-100-second-time-rewind)
  - [Hidden Secrets Menu](#hidden-secrets-menu-ctrlshiftt)
- [Requirements](#requirements)
- [How to Run the Game](#how-to-run-the-game)
- [How to Run Thousand Arms Studio (Editor)](#how-to-run-thousand-arms-studio-editor)
- [Controls & Hotkeys](#controls--hotkeys)
- [Building from Source](#building-from-source)
- [Project Structure](#project-structure)
- [Credits](#credits)

---

## Highlights & Features

### Thousand Arms Studio — Built-in Game Editor
A complete visual modding suite (`ThousandArmsEditor.bat`) backed by a **live C++ Runtime Mod Loader** (`src/tapc_editor_mod.cpp`) that applies your edits directly inside `Thousand Arms PC.exe`:

| Module | Capabilities |
| :--- | :--- |
| **Locations 3D (`.TMD` + `.TEX`)** | Textured WebGL 3D viewer for every `.STM` location, floor-snapped Spawn/NPCs/Triggers, toggleable **3D NPC sprite billboards**, smooth **WASD / Arrows / Q / E / Shift** fly camera, `.OBJ` export, and **`.OBJ → .TMD` custom 3D map import**. |
| **Full 3D World Map** | All **280 `.TMD` tiles** of `DATA/WORLDMAP.STM` stitched seamlessly with `WM_COM.TEX` / `WM_SYM.TEX` textures and all **22 exact entrances & triggers** extracted directly from `WORLDMAP.BIN`. Add, move, or edit entrances in 3D. |
| **Characters & Heroines** | Original PS1 `CHR00..CHR0D` sprites, stats (LVL, HP, EP, ATK, DEF, SPD, Intimacy), custom character creation, and **real-time RAM stat overrides**. |
| **Items, Weapons & Spells** | Edit power, price, category, descriptions, and grant custom items/weapons directly into player RAM inventory. |
| **Dialogues (16,745+ Lines)** | Instant search & filter across every game module in **EN / RU / UK**, live PS1 dialogue box preview, and custom dialogue creation. |
| **Quests & Events Builder** | Visual trigger/action builder (triggers: hotkey, location enter, story flag, min GP; actions: OSD toast, give GP, full party heal, intimacy, cutscene). |
| **Visual `.TEX` Texture Editor** | Inspect every PS1 VRAM texture block in any `.STM` archive, download as PNG, and upload custom PNG overrides. |
| **`.STR` Cutscene Player & Manager** | Native zero-artifact **PS1 MDEC v2/v3 video + 37.8 kHz stereo XA-ADPCM audio** playback (`editor/psx_str_native.dll`) with scrubbing, plus custom `.MP4`/`.WebM` replacement uploads. |
| **Dating Simulator & Intimacy Editor** | Live editor for all **7 heroines** (*Sodina, Wyna, Kyleen, Nelsha, Muza, Marion, Kyoka*): adjust Intimacy (0–255), mood, and date counters with real-time RAM sync. |
| **One-Click `.tapcmod` Sharing** | Export your entire Studio project (maps, dialogues, quests, textures, stats) into a single portable **`.tapcmod`** archive and import community mods with built-in zip-slip safety validation. |
| **Editor Localization (`EN / РУС / УКР`)** | Instant language switcher in the top bar (**English by default**, Russian, Ukrainian) persisted across sessions. |

---

### Free Camera Mode & Full-Location Loading
- **Free 3D Camera Everywhere** (`src/tapc_freecam.cpp`) — Unlock the camera during normal exploration **and during cutscenes** on any location to fly around freely and inspect scenes from any angle.
- **Full-Location Geometry Loading** — Forces the entire 3D location to stay loaded while Free Camera is active so distant rooms, props, and architecture never pop out.

---

### Native PC Port & Modern Visuals
- **Native Windows 10/11 x64 Executable** — Statically recompiled from the original PS1 binaries via `psxrecomp` + `recomp-ui` for instant boot times, native SDL3/OpenGL3 rendering, and full modern controller + keyboard support.
- **PGXP & Perspective-Correct Texturing** — Eliminates classic PS1 polygon wobble and texture warping while keeping 2D pixel sprites razor-sharp.
- **Widescreen & Ultrawide Support** — Switch seamlessly between **4:3 (Original)**, **16:9**, **16:10**, **21:9**, **32:9**, **16:9 (3D Only, 4:3 Menus)**, and **Adaptive (Fit Window)** directly from the Launcher or in-game (`F10`).
- **Smooth 24-bit FMV Playback** — Hardware-accelerated OpenGL MDEC video decoding with bicubic filtering and chroma smoothing.
- **7 Built-in Post-Processing Shaders** (`shaders/*.pfx`) — *AMD CAS Sharp*, *Vibrant Anime*, *CRT Trinitron Royale*, *Retro LCD Grid*, *Warm 90s Film*, *Vintage Sepia*, and *Noir Monochrome*.
- **Full HD Animated Title Screen** (`src/tapc_hd_title.cpp`) — Large artistic **Thousand Arms PC** HD logo with original slide-up animation, smooth floating motion, and a 5-second crystalline sheen shimmer; 1:1 HD redrawn watercolor crossed-swords background; crisp HD menu text across all 11 languages with a native **EXIT GAME** option; and authentic **ATLUS** & **RED Company** logos.
- **Full HD Memory Card & Load/Save Screen** — Completely redrawn artistic Spirit Blacksmith forge backdrop, ornate sapphire-and-gold glass cards (`File No.1..3`), realistic HD PlayStation 1 Memory Card icons (`SLOT 1 / SLOT 2`), and crisp antialiased HD TrueType UI text across all 11 languages.
- **HD 1998 Cel-Shaded Anime Portraits & Chapter Banners** (`assets/portraits_hd/`, `src/tapc_qol.cpp`) — Authentic 1998 cel-shaded anime HD heroine portraits (`Sodina`, `Wyna`, `Kyleen`, `Nelsha`, `Muza`, `Marion`, `Kyoka`, `Milene`) plus stylized HD location/chapter banners.
- **60 FPS Smooth Camera Interpolation & External HD FMV** (`src/tapc_freecam.cpp`, `src/tapc_hd_fmv.cpp`) — Toggle smooth 60 FPS camera interpolation (`Shift+F4`) and drop upscaled `.mp4`/`.webm` cutscenes into `movies_hd/` for automatic HD playback.
- **Quality-of-Life HUD & Gameplay Toggles** (`src/tapc_qol.cpp`) — Toggleable **HD Minimap & Compass (`F2`)**, **Heroine Intimacy HUD (`F3`)**, **Game Speed 1x / 2x / 3x (`Shift+F6`)**, **No Random Encounters (`Shift+F7`)**, **Conflict-Free Auto-Save (`Shift+F8`)**, **Native Controller Button Glyphs** (PlayStation / Xbox / Nintendo / Keyboard via `Shift+F2`), and **Async GitHub Update Checker** in the Launcher.
- **Smart GPU Resolution & Battery Mode (Fast)** — Automatically requests the discrete GPU (NVIDIA Optimus / AMD Switchable Graphics), opts out of Windows EcoQoS throttling, picks optimal default internal resolution (`2x` on integrated GPUs, `4x` on discrete GPUs), and offers a **Battery Mode (Fast)** toggle under **Settings → General** for smooth 60 FPS on laptops running on battery.

---

### Dual Audio (English / Japanese Voice Acting — Undub)
- **Instant Voice Switcher in the Launcher** — Switch between **English** and **Japanese** voice acting directly from the **Voice audio** card on the Launcher Dashboard (`voice_config.toml`).
- **Non-Destructive Runtime CD-ROM Redirect** — Place your own legally dumped Japanese **Disc 1 (`SLPS_017.80`)** and **Disc 2 (`SLPS_017.81`)** `.cue`/`.bin` images in the same folder as your USA discs. The port automatically detects them (`JP Disc 1 & 2 ready`) and redirects all **~12,700 in-game `.VAG` voice clips** and **`MOVIE/S00..S10.STR` anime cutscenes** on the fly — zero disc patching required.

---

### 11-Language Localization Support
- **Supported Languages:** **English**, **Russian**, **Ukrainian**, **French**, **German**, **Italian**, **Spanish**, **Polish**, **Traditional Chinese (`繁體中文`)**, **Simplified Chinese (`简体中文`)**, and **Korean (`한국어`)**.
- **Two Ways to Switch Language** — Pick any language via the **11 Flag Buttons** strip on the Dashboard or the **Language Dropdown** in the top bar (plus live in-game switching via **`F10` → System → Language**).
- **Custom Proportional VWF & Full Unicode/CJK/Hangul Engine** — Crisp Cyrillic & Latin variable-width font with dynamic Win32 GDI glyph caching for European diacritics, Traditional/Simplified Chinese, and Korean Hangul.
- **Translation Coverage:**
  - **English (Original), Russian (`ru`), and Ukrainian (`uk`)**: **100% full localization** — all 16,745 strings, Title Screen, Launcher UI, and all in-game graphical `.TEX` UI sprites.
  - **French, German, Italian, Spanish, Polish, Traditional Chinese, Simplified Chinese, and Korean**: **Translated dialogues & game text (all 16,745 strings), Launcher UI, and Title Screen (Main Menu)** — graphical in-game `.TEX` menu sprites remain in English.

---

### PlayStation-Style Trophy System & RetroAchievements Live Sync (116 Achievements + Platinum)
- **Live RetroAchievements Account Sync (Game `#11372`)** (`src/tapc_ra.cpp`) — Sign in with your RetroAchievements account directly on the Launcher's **Trophies** tab (Hardcore & Softcore modes supported; automatically uses Softcore when cheats are active; only the session token is saved in `ra_config.toml`).
- **Automatic Offline-to-RA Migration** — Trophies already earned in previous offline versions (`saves/trophies.json` and legacy `saves/*.trophies.json`) are **automatically transferred** to your RetroAchievements account on sign-in, and any cloud unlocks are merged locally so you never lose progress.
- **Full 116-Trophy Set** based on [RetroAchievements #11372](https://retroachievements.org/game/11372) across **Bronze (66)**, **Silver (43)**, **Gold (7)**, plus a **Platinum** mastery trophy.
- **HD In-Game Unlock Popups** & **PlayStation-Style Launcher Trophies Tab** with Trophy Level badge, completion ring, search/filter, and unlock timestamps (`saves/trophies.json`).

---

### PS5-Style 100-Second Time Rewind
- Open the bottom-screen rewind strip during gameplay to browse up to **100 seconds** of captured frames with live thumbnails, scrub to any moment, and resume playing immediately.

---

### Hidden `Secrets` Menu (`Ctrl+Shift+T`)
- Press **`Ctrl + Shift + T`** inside the Launcher to reveal the hidden **Secrets** tab with built-in **Game Cheats** (`cheats.toml`) and **Manual Trophy Unlock / Reset** controls.

---

## Requirements

1. **Windows 10 / Windows 11 (64-bit)** with an OpenGL 3.3+ capable GPU.
2. **Your own legally obtained PlayStation 1 disc images** (USA version, `.cue` + `.bin`):
   - `Thousand Arms (USA) (Disc 1).cue` (`SLUS-00845`)
   - `Thousand Arms (USA) (Disc 2).cue` (`SLUS-00858`)
3. *(For Thousand Arms Studio Editor only)* **Python 3.10+** with `Pillow` (`pip install pillow`).

> **Legal Notice:** This repository does **not** include any copyrighted PlayStation 1 game data, `.bin`/`.cue` disc images, or Sony BIOS files. You must dump and provide your own legal copies of *Thousand Arms* (Disc 1 & Disc 2).

---

## How to Run the Game

1. Launch **`Thousand Arms PC.exe`** (from the Release package or after building from source).
2. In the **Launcher**:
   - Select your **Disc 1** (`SLUS-00845`) and **Disc 2** (`SLUS-00858`) `.cue` files under **Disc Selection**.
   - *(Optional — Japanese Voices / Undub)* Place your Japanese **Disc 1 (`SLPS_017.80`)** and **Disc 2 (`SLPS_017.81`)** `.cue`/`.bin` files in the same folder as the USA discs, then toggle **Voice audio: `English` / `Japanese`**.
   - Pick your language via the **11 Flag Buttons** or **Language Dropdown**.
   - Configure aspect ratio, PGXP, shaders, and controller bindings under **Settings** if desired.
3. Click **PLAY** to start!
4. **Switching Discs:** Press **`F10`** (or **`Ctrl + L`**), select **Disc 2**, and resume.

---

## How to Run Thousand Arms Studio (Editor)

1. Run `Thousand Arms PC.exe` at least once so your disc path is saved in `settings.toml` (the Editor automatically reads `settings.toml` and scans the same folder for both Disc 1 & Disc 2 — or you can enter your `.cue`/`.bin` paths directly under **Archives & Mod** in the Editor).
2. Double-click **`ThousandArmsEditor.bat`** (or run `python editor/studio_server.py`).
3. Your browser will open **`http://127.0.0.1:8765`** automatically (default UI language: **EN**, switchable to **РУС** / **УКР** in the top-right corner).
4. Edit locations, 3D World Map, characters, items, dialogues, quests, `.TEX` textures, or `.STR` cutscenes, click **Save Project**, and click **Launch Game** to test your mod live in `Thousand Arms PC.exe`!

---

## Controls & Hotkeys

### In-Game & Launcher
| Action | Keyboard | Gamepad |
| :--- | :--- | :--- |
| **In-Game Menu (Settings / Language / Discs / Saves)** | `F10` or `Ctrl + L` | `Select + L3` |
| **Quick Save / Quick Load / Save Slot Menu** | `F5` / `F6` / `F7` | — |
| **Time Rewind Menu (PS5-Style 100s Timeline)** | `F8` | Configured in Settings → Hotkeys |
| **HD Minimap & Compass / Controller Icon Style** | `F2` / `Shift + F2` | — |
| **Heroine Intimacy HUD** | `F3` | — |
| **Free Camera Toggle / 60 FPS Smooth Camera** | `F4` / `Shift + F4` | — |
| **Free Camera Movement** | `WASD` / `Q` / `E` / `Arrows` / `Shift` | — |
| **Game Speed (1x / 2x / 3x)** | `Shift + F6` | — |
| **No Random Encounters Toggle** | `Shift + F7` | — |
| **Auto-Save Toggle (Conflict-Free)** | `Shift + F8` | — |
| **Scanlines Toggle** | `Shift + F5` | — |
| **Unlock Hidden `Secrets` Tab (Cheats & Trophies)** | `Ctrl + Shift + T` (in Launcher) | — |

### Thousand Arms Studio (3D Viewport)
| Action | Control |
| :--- | :--- |
| **Orbit / Pan / Zoom** | `LMB Drag` / `RMB Drag` / `Mouse Wheel` |
| **Free-Fly Camera** | `WASD` or `Arrow Keys` (`Q`/`E` height, `Shift` ×3 speed) |

---

## Building from Source

### Prerequisites
- **CMake 3.20+**, **Ninja**, **Clang / LLVM** (Windows x64)
- **Python 3.10+** with `Pillow`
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

### Rebuilding Localized UI Textures & Translation Mod
```powershell
python tools/build_localized_ui_tex.py
```

---

## Project Structure

- `src/tapc_plugin.cpp` — Runtime hooks, VWF proportional font engine, dynamic dialogue auto-fit, live `.TEX` sprite replacement, Dual Audio undub redirect, animated title logo & exit menu.
- `src/tapc_freecam.cpp` / `.h` — Free 3D Camera (gameplay & cutscenes), 60 FPS smooth camera interpolation, and full-location geometry loading.
- `src/tapc_qol.cpp` / `.h` & `src/tapc_hd_fmv.cpp` / `.h` — Quality-of-Life HUD (HD Minimap, Intimacy HUD, HD Portraits & Banners, Speed 1x/2x/3x, No Encounters, Auto-Save, Native Pad Glyphs, Battery Mode, Async Update Checker) and external `movies_hd/` playback.
- `src/tapc_editor_mod.cpp` / `.h` — Live C++ Runtime Mod Loader for **Thousand Arms Studio** projects (`mods/editor_project/`).
- `src/tapc_trophies_cheats.cpp`, `src/tapc_trophies_data.inc` & `src/tapc_ra.cpp` / `.h` — 116 RetroAchievements trophy triggers, native WinHTTP RetroAchievements live sync & offline trophy migration, PlayStation tier toast dispatcher, and cheat engine.
- `editor/` — **Thousand Arms Studio** web server (`studio_server.py`), PS1 `.TMD`/`.TEX` 3D & VRAM decoder (`psx_tex_tmd.py`), native C MDEC + XA-ADPCM `.STR` decoder (`psx_str_native.c` / `.dll`), and localized web UI (`web/{index.html,i18n.js,app.js,style.css}`).
- `ThousandArmsEditor.bat` — One-click launcher for **Thousand Arms Studio**.
- `translations/` & `exported_text/` — Full 11-language localization tables and 16,745-line dialogue dumps.
- `assets/` — Localized `.TEX` sprites (`ui_tex_ru/`, `ui_tex_uk/`), 11-language Title Screen packs, HD PlayStation trophy icons (`trophies/`), and app icon.
- `shaders/` — 7 post-processing shader presets (`.pfx`).
- `game.toml` — Default PGXP, widescreen, video, localization, and disc verification settings.

---

## Credits

- **Port, Localization Integration, Trophy System, Free Camera & Thousand Arms Studio:** **Santolege**
- **Original Game:** *Thousand Arms* © Atlus / Red Entertainment (1998)
- **Trophy List Reference:** [RetroAchievements — Thousand Arms (#11372)](https://retroachievements.org/game/11372)
- **Static Recompilation Runtime & Launcher UI:** `psxrecomp` / `recomp-ui`

---

*For Russian documentation, see [`README_RU.md`](README_RU.md).*  
*For Ukrainian documentation, see [`README_UK.md`](README_UK.md).*
