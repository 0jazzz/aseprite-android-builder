# Aseprite Android Builder

![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)
![Target: Android arm64-v8a](https://img.shields.io/badge/Target-Android%20arm64--v8a-3DDC84.svg)
![Host: Windows | Linux | macOS](https://img.shields.io/badge/Host-Windows%20%7C%20Linux%20%7C%20macOS-lightgrey.svg)
![Aseprite: v1.3.x](https://img.shields.io/badge/Upstream-Aseprite%20v1.3.x-7D929E.svg)

> **Unofficial Community Build Tool** — This project is not affiliated with, endorsed by, or sponsored by Igara Studio S.A.  
> Please support Aseprite's developers by purchasing an official copy at **[aseprite.org](https://www.aseprite.org/)**.

A standalone, cross-platform, EULA-compliant **"Bring-Your-Own-Aseprite"** builder that cross-compiles *your own local checkout* of [aseprite/aseprite](https://github.com/aseprite/aseprite) into a native **Android `arm64-v8a` APK** for personal use on Android tablets and phones. **This repository does not contain any `aseprite/aseprite` source code, assets, or compiled binaries at all.**

No emulation, no Wine/Winlator, no X11 container — it compiles the real C++ Aseprite codebase against a custom MIT-licensed `laf-os` Android backend (`ANativeActivity` + Skia `aseprite-m124` CPU raster).

---

## Key Features

- **Native Performance:** ~94–111 ms cold start, ~30 ms hot resume, ~70 MB RAM (measured on OnePlus Pad 3 / Snapdragon 8 Elite, Android 16 — your mileage may vary depending on your device).
- **Tablet Mode & PC Mode (Aseprite-Native Pixel-Art Left Rail):**
  - Sleek `46dp` **Left-Edge Pixel-Art Icon Rail** with hand-crafted 11×11 pixel-art icons (`Undo`, `Redo`, `Shift`, `Eyedropper/Alt`, `Hand/Space`, `Pen-Only`, `Timeline`, `Keyboard`, `...`) plus a compact expandable `...` drawer (`CTRL Hold`, `Flip H/V`, `Deselect`, `Grid`, `Preview`, `Save`, `PC Mode`).
  - **Zero bottom bar** (no palm interference, no Android navigation-pill clash) — Aseprite's native viewport cleanly reserves the left rail width so nothing overlaps the color picker or canvas.
  - **Auto-Synced Light & Dark Themes:** Reads Aseprite's active theme from `aseprite.ini` and matches Aseprite's exact Light (`#7D929E` / `#D3CBBE`) and Dark (`#1D1E22` / `#2C2C30` / `#E1B85F`) pixel-art palettes automatically.
  - **Instant PC Mode Switch:** Tap `... → PC MODE` to reclaim 100% full-screen desktop Aseprite with a tiny bottom-left `[RAIL]` icon chip to return anytime.
- **Pro Stylus Engine & Touch Gestures:**
  - **Stylus-Only Drawing (`PEN ONLY`):** When active, fingers tap UI buttons and drag/pinch to pan & zoom without ever making stray strokes — only the stylus paints.
  - **Hardware Palm Rejection & 240 Hz History:** Native `TOOL_TYPE_STYLUS` / `TOOL_TYPE_ERASER` priority ignores simultaneous palm touches and replays batched `AMotionEvent` historical samples for smooth fast curves.
  - **Accurate Color Picking:** Fixes stylus hover-exit clearing of Aseprite's `mouse_widget` and tightens double-click thresholds so tapping/dragging on the Color Selector always picks the exact color.
  - **Multi-Finger Gestures:** 2-finger pan & pinch-to-zoom, 2-finger quick tap = **Undo** (`Ctrl+Z`), 3-finger quick tap = **Redo** (`Ctrl+Y`).
- **Working On-Screen & Hardware Keyboards:** Custom `ImeInputView` + `BaseInputConnection` bridge (`IME_FLAG_NO_EXTRACT_UI`) so Gboard stays docked/floating without covering Aseprite dialogs — full UTF-8 typing, Backspace, Done, and hardware keyboard shortcuts work in file names, `#HEX` color fields, and the Text tool.
- **Built-In In-App File Management:** Uses Aseprite's own file dialog directly over Android storage (no external SAF picker). Grants opt-in **All files access** once so you can save/open/export `.aseprite`, `.gif`, `.png`, and sprite sheets (`.png` + `.json`) in any shared folder (e.g. `/sdcard/Aseprite/`) for easy USB/ADB sync with your PC.
- **Full Lua 5.4 Scripting (API v42):** Run desktop Aseprite Lua scripts directly on Android.
- **100% EULA-Clean Repository:** Contains **zero** Aseprite EULA source code, **zero** `data/` assets, and **zero** compiled binaries or APKs.

---

## Expected Build Time & Disk Space

> **Why does the first build take a while?**  
> The `build.py` script itself takes less than a second — virtually 100% of the build time is **Clang/NDK compiling Skia + 1,300+ C++ files of Aseprite** from scratch. Rebuilds after the first run are fast.

| Build Stage | Expected Time (Windows) | Expected Time (Linux / macOS) | Frequency |
| :--- | :---: | :---: | :--- |
| **1. Skia (`aseprite-m124` arm64)** | ~15–25 min | ~10–18 min | **One-time** (cached under `deps/`) |
| **2. First Cold Aseprite Build** | ~25–35 min | ~10–18 min | **One-time** (cached under `build/`) |
| **3. Incremental Rebuild (`--skip-skia`)** | **~1.5 min** | **~1 min** | Every code/update rebuild |
| **4. Java / Manifest Repackage Only** | **~10 sec** | **~8 sec** | UI wrapper tweaks |

- **Disk Space:** **~8.5 GB** measured (`deps/` 6.74 GB, `build/` 1.48 GB, `out/` 0.22 GB). Plan for **~12–15 GB free** during the build.
- **Output APK Size:** **~27 MB** (`out/aseprite-android-debug.apk`).
- **Tested Baseline:** Verified on **Aseprite `v1.3.18.6` (`a6667e23b`)** with Skia `aseprite-m124`, Android NDK `27.0.12077973`, and Android 16 (`arm64-v8a`).

---

## Recommended Folder Layout (Where to Place Aseprite)

Do **not** copy or paste Aseprite files inside `aseprite-android-builder/`. Keep both repositories **side-by-side** in the same parent folder:

```text
your-projects-folder/
├── aseprite/                        # 1. Clone official aseprite/aseprite here
│   ├── CMakeLists.txt
│   ├── EULA.txt
│   ├── data/
│   ├── laf/
│   └── src/
│
└── aseprite-android-builder/        # 2. Clone THIS repository right next to it
    ├── build.py                     # 3. Run `python3 build.py` from here
    ├── android-app/                 # Thin NativeActivity Java wrapper & manifest
    ├── laf-android/                 # MIT-licensed Android backend for laf-os
    ├── patches/                     # Minimal patches for MIT-licensed laf & clip
    └── scripts/                     # Build helpers + automated ADB test suite
```

`build.py` automatically detects `../aseprite` (or pass `--aseprite /any/path/to/aseprite`). Your original `aseprite/` checkout is **never modified** — the builder stages a temporary `git worktree` inside `build/staging/aseprite/`.

---

## Prerequisites

- **OS:** Windows 10/11, Linux, or macOS (x64 or Apple Silicon)
- **Tools on `PATH`:** `python3` (3.10+), `git`, `cmake`, `ninja`, JDK (`javac`, `keytool`), plus a host C++ compiler (Visual Studio 2022 / MinGW on Windows, `clang`/`g++` on Linux, Xcode Command Line Tools on macOS)
- **Android SDK** (`ANDROID_SDK_ROOT` or standard OS default path) with:
  ```bash
  sdkmanager "platforms;android-35" "build-tools;36.0.0" "platform-tools" "ndk;27.0.12077973"
  ```
  *(NDK `27.0.12077973` is preferred; NDK `26.3.x` is also auto-detected.)*

---

## Quick Start

### 1. Clone both repositories side-by-side
```bash
git clone --recursive https://github.com/aseprite/aseprite.git
git clone https://github.com/0jazzz/aseprite-android-builder.git
```

### 2. Build the APK (one command, any shell)
```bash
cd aseprite-android-builder
python3 build.py
```

Or specify a custom path and install straight onto a USB-connected Android tablet:
```bash
python3 build.py --aseprite /path/to/aseprite --install
```

### 3. Sideload manually (if you didn't pass `--install`)
```bash
adb install -r out/aseprite-android-debug.apk
adb shell am start -n org.aseprite.android/org.aseprite.android.AsepriteActivity
```

### `build.py` Options

| Flag | Description |
| :--- | :--- |
| `--aseprite <path>` / `-a` | Path to your local `aseprite` clone (defaults to `../aseprite`) |
| `--install` / `-i` | After building, run `adb install -r` and launch on connected device |
| `--skip-skia` | Reuse already-built Android Skia libraries under `deps/` (fast rebuilds) |
| `--clean` | Wipe staging worktree and build directories before compiling |
| `--sdk <path>` | Override Android SDK directory |
| `--ndk <path>` | Override Android NDK directory |
| `--api <n>` | Android NDK API level (default: `28`) |

*(Windows PowerShell scripts are also available under `scripts/build_all.ps1`.)*

---

## Tablet Setup & File Management Tips

- **All Files Access (Recommended):** On first launch, Aseprite offers a one-time Android Settings prompt for **All files access** (`MANAGE_EXTERNAL_STORAGE`). Granting it lets Aseprite's built-in file dialog browse, create folders, save, and export anywhere on `/storage/emulated/0` (e.g., `/sdcard/Aseprite/`). If denied, the app still works inside `/sdcard/Android/data/org.aseprite.android/files/`.
- **Recommended Tablet UI Scaling & Theme:** Open `Edit → Preferences → General` and try **Screen Scaling: 200%** and **UI Element Scaling: 300%** on high-DPI tablets (adjust to fit your screen resolution; you can also toggle **Dark Mode** there if you prefer it over Aseprite's default Light Mode).
- **Crash Recovery Autosave (Recommended on Android):** Open `Edit → Preferences → Files` and lower **Automatically save recovery data every:** from `2 minutes` to **`30 seconds`** (or **`10 seconds`**) — Android kills backgrounded apps more aggressively than desktop OSes, so shorter intervals protect unsaved sketches.
- **Floating Keyboard Tip:** Switching Gboard to **Floating** mode keeps the `File name:` bar at the bottom of `Save As` visible while typing.
- **Lua Scripts Folder:** Tap `File → Scripts → Open Scripts Folder` once so Aseprite creates `.config/aseprite/scripts/` with group-writable permissions, then push `.lua` scripts via `adb push`.

---

## Updating Aseprite or This Builder

`build.py` does not auto-update git repositories on its own. Whenever a new Aseprite version or a new builder update comes out, pull both repos and run a fast incremental rebuild (`--skip-skia`):

```bash
# 1. Update your local Aseprite checkout
cd ../aseprite
git pull && git submodule update --init --recursive

# 2. Update aseprite-android-builder and rebuild (~1–1.5 min)
cd ../aseprite-android-builder
git pull
python3 build.py --skip-skia --install
```

Because upstream Aseprite integration uses a zero-context transform ([scripts/patch_aseprite_android.py](scripts/patch_aseprite_android.py)) rather than fragile line-number diffs, most upstream updates rebuild cleanly out of the box.

> **In-Place Upgrades & Keeping Your Recent Files:**  
> Rebuilding and sideloading a newer APK (via `adb install -r` or tapping the APK on your tablet) triggers Android's **Update** flow in place — **preserving your Recent Files, Recent Folders, Preferences, Light/Dark theme, Tablet Mod Menu settings, and saved artwork** — as long as you keep the same signing key at `build/debug.keystore` (preserved automatically even across `--clean` rebuilds). Extracted Aseprite `data/` assets automatically refresh on first launch after an update.

---

## Automated On-Device Regression Testing

After updating Aseprite or editing the Android backend, run the included zero-dependency ADB test suite against a connected tablet or emulator:

```bash
python3 scripts/test_android_apk.py
```

It automatically tests startup timing, JNI IME registration, Gboard `ImeInputView` focus, all 12 toolbar tools (with canvas pixel-diff verification), Text Tool & `#HEX` IME triggers, all 8 top menus, Preferences & About dialogs, timeline playback, layer toggles, `Save As` (validating the `.aseprite` `0xA5E0` binary header), memory PSS, and crash logs — outputting a PASS/FAIL summary and `build/test-report.json`.

---

## How It Works

```text
../aseprite (untouched) ──► build/staging/aseprite (temporary git worktree)
                                │  + laf-android/ overlay (MIT)
                                │  + patches/*.patch (MIT laf & clip only)
                                │  + scripts/patch_aseprite_android.py
                                ▼
                           NDK Clang + Ninja ──► out/libaseprite.so
                                │
deps/skia-src (aseprite-m124, Android arm64 CPU raster)
                                ▼
                     javac + d8 + aapt2 + zipalign + apksigner
                                ▼
                     out/aseprite-android-debug.apk (~27 MB)
```

---

## Known Limitations

- **CPU raster rendering only:** Skia is built without Ganesh/GL/Vulkan for maximum stability across Android GPUs (zero EGL context-loss crashes).
- **Single fullscreen window:** Android has one OS window; all Aseprite dialogs and the Preview window float inside it.
- **Text clipboard bridged, image clipboard in-app:** Text (such as `#HEX` colors, filenames, and Lua snippets) copies/pastes directly with Android's system clipboard via `clip_android`; image copy/paste works inside Aseprite.
- **External links & desktop services disabled:** `Help → Documentation` / `Release Notes` (no `xdg-open` on Android), auto-updater, news feed, and WebSocket are disabled.

---

## License & EULA Compliance

- **This repository (`laf-android/`, `android-app/`, `scripts/`, `patches/`, `build.py`):** Released under the **[MIT License](LICENSE)** — covers *only* this builder's original files.
- **Aseprite (`aseprite/aseprite`):** Governed by Igara Studio's **[EULA.txt](https://github.com/aseprite/aseprite/blob/main/EULA.txt)**. You may compile Aseprite from source for your own personal use (`§2(g)`), but you **must not redistribute** compiled APKs, `.so` libraries, or Aseprite's EULA-covered source/assets (`§2(b)`).
- **LAF (`aseprite/laf`):** Released under the MIT License.
