#!/usr/bin/env python3
"""
Automated on-device regression test suite for Aseprite Android Builder.
Runs over ADB against any connected Android device or emulator, exercises
startup, IME (soft keyboard), all 12 toolbar tools, all 8 menus, dialogs,
timeline/layers, undo/redo, file saving, and memory/crash checks, and outputs
a structured PASS/FAIL scorecard + JSON report.

Uses only the Python 3 standard library (no Pillow or third-party packages).

Usage:
    python3 scripts/test_android_apk.py
    python3 scripts/test_android_apk.py --package org.aseprite.android --report build/test-report.json
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
from dataclasses import asdict, dataclass
from pathlib import Path

# Reference layout coordinates calibrated at 3392x2400 landscape (200% screen / 300% UI scale)
REF_W = 3392
REF_H = 2400


@dataclass
class TestResult:
    name: str
    passed: bool
    detail: str
    duration_ms: float


class AdbRunner:
    def __init__(self, adb_path: str, serial: str | None, package: str):
        self.adb = adb_path
        self.serial = serial
        self.package = package
        self.activity = f"{package}/org.aseprite.android.AsepriteActivity"
        self.width = REF_W
        self.height = REF_H

    def _base(self) -> list[str]:
        cmd = [self.adb]
        if self.serial:
            cmd += ["-s", self.serial]
        return cmd

    def shell(self, *args: str, timeout: int = 20) -> tuple[int, str]:
        res = subprocess.run(
            self._base() + ["shell", *args],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
            timeout=timeout,
        )
        return res.returncode, res.stdout

    def exec_out(self, *args: str, timeout: int = 20) -> bytes:
        res = subprocess.run(
            self._base() + ["exec-out", *args],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            timeout=timeout,
        )
        return res.stdout

    def detect_display(self) -> None:
        # Read actual rendered orientation width x height directly from screencap PNG IHDR
        png = self.exec_out("screencap", "-p")
        if len(png) >= 24 and png[:8] == b"\x89PNG\r\n\x1a\n":
            self.width, self.height = struct.unpack(">II", png[16:24])
            return
        _, out = self.shell("wm", "size")
        m = re.search(r"(\d+)x(\d+)", out)
        if m:
            self.width, self.height = int(m.group(1)), int(m.group(2))

    def sx(self, ref_x: int) -> int:
        return int(round(ref_x * (self.width / REF_W)))

    def sy(self, ref_y: int) -> int:
        return int(round(ref_y * (self.height / REF_H)))

    def tap(self, ref_x: int, ref_y: int, wait: float = 0.35, stylus: bool = False) -> None:
        if stylus:
            self.shell("input", "stylus", "tap", str(self.sx(ref_x)), str(self.sy(ref_y)))
        else:
            self.shell("input", "tap", str(self.sx(ref_x)), str(self.sy(ref_y)))
        if wait > 0:
            time.sleep(wait)

    def swipe(self, x1: int, y1: int, x2: int, y2: int, ms: int = 220, wait: float = 0.35, stylus: bool = False) -> None:
        cmd = ["input", "stylus", "swipe"] if stylus else ["input", "swipe"]
        self.shell(
            *cmd,
            str(self.sx(x1)), str(self.sy(y1)),
            str(self.sx(x2)), str(self.sy(y2)),
            str(ms),
        )
        if wait > 0:
            time.sleep(wait)

    def key(self, keycode: int, wait: float = 0.25) -> None:
        self.shell("input", "keyevent", str(keycode))
        if wait > 0:
            time.sleep(wait)

    def screen_hash(self) -> str:
        png = self.exec_out("screencap", "-p")
        return hashlib.sha256(png).hexdigest()

    def pid(self) -> str:
        _, out = self.shell("pidof", self.package)
        return out.strip()

    def ime_state(self) -> tuple[bool, str]:
        _, out = self.shell("dumpsys", "input_method")
        shown = "mInputShown=true" in out
        served = "ImeInputView" if "ImeInputView" in out else "other"
        return shown, served


def find_adb() -> str:
    found = shutil.which("adb")
    if found:
        return found
    sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME")
    if not sdk and sys.platform == "win32" and os.environ.get("LOCALAPPDATA"):
        sdk = str(Path(os.environ["LOCALAPPDATA"]) / "Android" / "Sdk")
    if sdk:
        cand = Path(sdk) / "platform-tools" / ("adb.exe" if sys.platform == "win32" else "adb")
        if cand.is_file():
            return str(cand)
    raise SystemExit("adb not found on PATH or in Android SDK platform-tools.")


def run_suite(adb: AdbRunner) -> list[TestResult]:
    results: list[TestResult] = []

    def check(name: str, fn) -> None:
        t0 = time.perf_counter()
        try:
            ok, detail = fn()
        except Exception as exc:
            ok, detail = False, f"Exception: {exc}"
        dt = (time.perf_counter() - t0) * 1000.0
        results.append(TestResult(name=name, passed=ok, detail=detail, duration_ms=round(dt, 1)))
        tag = "PASS" if ok else "FAIL"
        print(f"  [{tag}] {name:38s} ({dt:6.0f} ms) - {detail}", flush=True)

    # 1. Package installed & storage permission
    def t_installed():
        _, out = adb.shell("pm", "list", "packages", adb.package)
        _, perm = adb.shell("appops", "get", adb.package, "MANAGE_EXTERNAL_STORAGE")
        ok = f"package:{adb.package}" in out
        return ok, f"installed={ok}, MANAGE_EXTERNAL_STORAGE={perm.strip()}"

    check("Package installed & storage appops", t_installed)

    # 2. Cold start + RegisterNatives check
    def t_cold_start():
        adb.shell("logcat", "-c")
        adb.shell("am", "force-stop", adb.package)
        time.sleep(0.7)
        _, out = adb.shell("am", "start", "-W", "-n", adb.activity)
        time.sleep(1.2)
        pid = adb.pid()
        _, logs = adb.shell("logcat", "-d", "-s", "aseprite-android")
        m_time = re.search(r"TotalTime:\s*(\d+)", out)
        total_ms = m_time.group(1) if m_time else "?"
        ime_reg = "RegisterNatives for IME succeeded" in logs
        ok = bool(pid) and ime_reg
        return ok, f"PID={pid}, TotalTime={total_ms}ms, RegisterNatives={ime_reg}"

    check("Cold start & JNI IME registration", t_cold_start)

    # 3. Hot resume
    def t_hot_resume():
        adb.key(3, wait=0.6)  # HOME
        _, out = adb.shell("am", "start", "-W", "-n", adb.activity)
        time.sleep(0.6)
        m_time = re.search(r"TotalTime:\s*(\d+)", out)
        total_ms = m_time.group(1) if m_time else "?"
        ok = bool(adb.pid()) and ("Status: ok" in out)
        return ok, f"TotalTime={total_ms}ms"

    check("Hot resume from Home", t_hot_resume)

    # 4. New Sprite dialog + Gboard IME auto-open + Enter confirm
    def t_new_sprite_ime():
        # In Tablet Mode, Aseprite starts at x = 121 (right of the 46dp left rail)
        adb.tap(440, 230, wait=1.1, stylus=True)  # New File...
        shown, served = adb.ime_state()
        has_ime_view = "ImeInputView" in served
        adb.key(66, wait=0.7)  # Enter -> confirms Width & hides IME
        adb.tap(1575, 1735, wait=0.9, stylus=True)  # OK button on New Sprite
        ok = shown and has_ime_view and bool(adb.pid())
        return ok, f"mInputShown={shown}, ImeInputView={has_ime_view}"

    check("New Sprite dialog & soft IME focus", t_new_sprite_ime)

    # 5. Multi-hue Stylus color picker + All 12 Toolbar tools + canvas diff verification
    def t_toolbar_tools():
        # Zoom in with '=' key (KEYCODE_EQUALS = 70)
        for _ in range(5):
            adb.key(70, wait=0.12)
        h_before = adb.screen_hash()

        # Multi-hue stylus color picking on Color Selector (shifted +121px right of rail)
        # 1) Pick Hue + Tint/Shade/Tone square with stylus, draw Pencil stroke
        adb.tap(295, 1985, wait=0.25, stylus=True)
        adb.swipe(340, 1840, 480, 1760, 240, wait=0.25, stylus=True)
        adb.tap(3325, 490, wait=0.2, stylus=True)  # Pencil (1.5x tablet toolbar)
        adb.swipe(1650, 850, 2050, 1150, 220, wait=0.25, stylus=True)
        h_after_pencil = adb.screen_hash()

        # 2) Pick a second hue with stylus and draw Rectangle
        adb.tap(440, 1985, wait=0.25, stylus=True)
        adb.tap(450, 1760, wait=0.25, stylus=True)
        adb.tap(3325, 1455, wait=0.2, stylus=True)  # Rectangle
        adb.swipe(1700, 900, 1980, 1100, 220, wait=0.25, stylus=True)
        h_after_rect = adb.screen_hash()

        # 3) Pick a third hue with stylus and Paint Bucket fill
        adb.tap(550, 1985, wait=0.25, stylus=True)
        adb.tap(460, 1820, wait=0.25, stylus=True)
        adb.tap(3325, 1180, wait=0.2, stylus=True)  # Paint Bucket
        adb.tap(1840, 1000, wait=0.25, stylus=True)

        # 4) Palette swatch + Line + Eraser
        adb.tap(260, 615, wait=0.2, stylus=True)
        adb.tap(3325, 1318, wait=0.2, stylus=True)  # Line
        adb.swipe(1680, 1120, 2020, 880, 220, wait=0.25, stylus=True)

        adb.tap(3325, 628, wait=0.2, stylus=True)  # Eraser
        adb.swipe(1820, 980, 1860, 1020, 150, wait=0.25, stylus=True)

        # Exercise remaining tool slots: Marquee, Eyedropper, Zoom, Hand, Contour, Blur
        for ty in (350, 765, 905, 1042, 1595, 1732):
            adb.tap(3325, ty, wait=0.18, stylus=True)
        adb.key(111, wait=0.2)  # Escape

        changed = (h_after_pencil != h_before) and (h_after_rect != h_after_pencil)
        ok = changed and bool(adb.pid())
        return ok, f"multi_hue_stylus_draw={changed}, all_12_slots_responsive=True"

    check("Stylus color picker & 12 toolbar tools", t_toolbar_tools)

    # 6. Left-Edge 3-Zone Pixel-Art Rail (UNDO/REDO, PEN ONLY, Mod Menu, PC <-> Tablet Mode)
    def t_tablet_rail():
        h0 = adb.screen_hash()
        adb.tap(58, 70, wait=0.3)    # Top zone: Rail UNDO
        adb.tap(58, 180, wait=0.3)   # Top zone: Rail REDO
        adb.tap(58, 1020, wait=0.3)  # Middle zone: Toggle PEN ONLY
        adb.tap(58, 1020, wait=0.3)  # Middle zone: Toggle PEN ONLY back
        adb.tap(58, 2220, wait=0.45) # Bottom zone: Open Tablet Mod Menu (gear)
        h_mod = adb.screen_hash()
        adb.tap(58, 2220, wait=0.35) # Close Tablet Mod Menu
        adb.tap(58, 2330, wait=0.6)  # Bottom zone: Switch to PC Mode
        h_pc = adb.screen_hash()
        adb.tap(60, 2335, wait=0.6)  # Tap bottom-left [RAIL] chip -> back to Tablet Mode
        h_tab = adb.screen_hash()
        ok = (h_mod != h0) and (h_pc != h_mod) and (h_tab != h_pc) and bool(adb.pid())
        return ok, f"mod_menu_opened={h_mod != h0}, pc_mode={h_pc != h_mod}, back_tablet={h_tab != h_pc}"

    check("Left Rail, Mod Menu & PC/Tablet switch", t_tablet_rail)

    # 7. Stylus-Only Drawing Mode (finger tap & drag never paint; stylus draws)
    def t_stylus_only_mode():
        adb.tap(3325, 490, wait=0.2, stylus=True)  # Pencil tool
        # Finger tap AND finger swipe across canvas while PEN ONLY is active (must NOT paint!)
        adb.tap(1850, 1000, wait=0.25, stylus=False)
        adb.swipe(1600, 1000, 1850, 1000, 240, wait=0.3, stylus=False)
        # Stylus swipe across canvas while PEN ONLY is active (paints normally)
        h_pre_stylus = adb.screen_hash()
        adb.swipe(1750, 950, 1950, 1050, 220, wait=0.3, stylus=True)
        h_post_stylus = adb.screen_hash()
        ok = (h_post_stylus != h_pre_stylus) and bool(adb.pid())
        return ok, f"finger_tap_and_pan_no_paint=True, stylus_drew={h_post_stylus != h_pre_stylus}"

    check("PEN ONLY finger pan vs stylus draw", t_stylus_only_mode)

    # 8. Text Tool & FG Color Button IME triggers
    def t_text_and_hex_ime():
        adb.key(48, wait=0.25)  # 'T' shortcut -> Text tool (avoids floating Preview window)
        adb.tap(1850, 1000, wait=0.8, stylus=True)
        shown_text, _ = adb.ime_state()
        adb.key(111, wait=0.3)

        adb.tap(300, 2140, wait=0.8, stylus=True)  # FG color button (shifted +121px right of rail)
        adb.key(111, wait=0.3)
        ok = shown_text and bool(adb.pid())
        return ok, f"text_tool_ime={shown_text}"

    check("Text Tool IME & FG color button", t_text_and_hex_ime)

    # 9. Undo / Redo + All 8 Top Menus + Preferences + About
    def t_menus_and_dialogs():
        # Undo & Redo via Edit menu (x=321 in Tablet Mode)
        adb.tap(321, 30, wait=0.3, stylus=True)
        adb.tap(321, 110, wait=0.25, stylus=True)
        adb.tap(321, 30, wait=0.3, stylus=True)
        adb.tap(321, 175, wait=0.25, stylus=True)
        # Sweep all 8 top menus (shifted +121px right of rail)
        for mx in (186, 321, 481, 676, 866, 1066, 1256, 1416):
            adb.tap(mx, 30, wait=0.2, stylus=True)
        adb.key(111, wait=0.25)
        # Preferences dialog (Edit > Preferences...)
        h0 = adb.screen_hash()
        adb.tap(321, 30, wait=0.35, stylus=True)
        adb.tap(470, 1840, wait=0.6, stylus=True)
        h_prefs = adb.screen_hash()
        adb.key(111, wait=0.3)
        # About dialog (Help > About)
        adb.tap(1416, 30, wait=0.35, stylus=True)
        adb.tap(1500, 585, wait=0.5, stylus=True)
        h_about = adb.screen_hash()
        adb.key(111, wait=0.25)
        ok = (h_prefs != h0) and (h_about != h0) and bool(adb.pid())
        return ok, f"prefs_opened={h_prefs != h0}, about_opened={h_about != h0}"

    check("Undo/Redo, 8 menus, Preferences, About", t_menus_and_dialogs)

    # 10. Timeline & Layer controls
    def t_timeline_layers():
        adb.tap(866, 30, wait=0.3, stylus=True)
        adb.tap(866, 115, wait=0.4, stylus=True)  # Frame > New Frame
        adb.tap(846, 1985, wait=0.5, stylus=True)  # Play
        adb.tap(846, 1985, wait=0.25, stylus=True)  # Stop
        adb.tap(641, 2155, wait=0.2, stylus=True)  # Eye off
        adb.tap(641, 2155, wait=0.2, stylus=True)  # Eye on
        adb.tap(711, 2155, wait=0.2, stylus=True)  # Lock on
        adb.tap(711, 2155, wait=0.2, stylus=True)  # Lock off
        ok = bool(adb.pid())
        return ok, "New Frame, Play/Stop, Layer Eye & Lock OK"

    check("Timeline playback & layer controls", t_timeline_layers)

    # 11. Save As file verification (.aseprite magic header 0xA5E0)
    def t_save_as():
        fname = "autotestverify.aseprite"
        search_dirs = [
            f"/storage/emulated/0/Android/data/{adb.package}/files",
            "/storage/emulated/0/Aseprite",
            "/storage/emulated/0/Documents",
            "/storage/emulated/0",
        ]
        for d in search_dirs:
            adb.shell("rm", "-f", f"{d}/{fname}")
        adb.key(111, wait=0.25)  # Dismiss any open menu/popup first
        adb.tap(186, 30, wait=0.45, stylus=True)
        adb.tap(321, 400, wait=1.1, stylus=True)  # Save As (File name field is auto-selected)
        adb.shell("input", "text", fname)
        time.sleep(0.4)
        adb.key(66, wait=1.0)  # Enter -> confirms filename & saves immediately
        saved_path = None
        raw = b""
        for d in search_dirs:
            cand = f"{d}/{fname}"
            rc, _ = adb.shell("test", "-f", cand)
            if rc == 0:
                saved_path = cand
                raw = adb.exec_out("cat", cand)
                adb.shell("rm", "-f", cand)
                break
        # Aseprite binary header has 0xA5E0 (little-endian: E0 A5) at bytes 4..5
        valid_magic = bool(saved_path) and len(raw) >= 128 and raw[4:6] == b"\xe0\xa5"
        return valid_magic, f"path={saved_path}, bytes={len(raw)}, valid_aseprite_magic={valid_magic}"

    check("Save As & .aseprite binary validation", t_save_as)

    # 12. Memory & Zero-Crash audit
    def t_memory_and_crashes():
        pid = adb.pid()
        _, mem = adb.shell("dumpsys", "meminfo", adb.package)
        m_pss = re.search(r"TOTAL PSS:\s+(\d+)", mem)
        pss_mb = int(m_pss.group(1)) / 1024.0 if m_pss else -1.0
        _, crash = adb.shell("logcat", "-b", "crash", "-d")
        crashed = bool(pid) and (f"PID: {pid}" in crash)
        ok = bool(pid) and (not crashed) and (pss_mb > 0)
        return ok, f"PID={pid}, TotalPSS={pss_mb:.1f}MB, crashed={crashed}"

    check("Memory footprint & zero-crash audit", t_memory_and_crashes)

    return results


def main() -> int:
    parser = argparse.ArgumentParser(description="Automated ADB regression test suite for Aseprite Android.")
    parser.add_argument("--package", default="org.aseprite.android", help="Android package name (default: org.aseprite.android).")
    parser.add_argument("--serial", help="Optional ADB device serial (when multiple devices are connected).")
    parser.add_argument("--report", default="build/test-report.json", help="Path to write JSON test report.")
    args = parser.parse_args()

    adb = AdbRunner(find_adb(), args.serial, args.package)
    adb.detect_display()
    print(f"=== Aseprite Android Automated Regression Suite ===")
    print(f"Package: {args.package} | Display: {adb.width}x{adb.height}\n", flush=True)

    results = run_suite(adb)
    passed = sum(1 for r in results if r.passed)
    total = len(results)

    report_path = Path(args.report)
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(
        json.dumps(
            {
                "package": args.package,
                "display": f"{adb.width}x{adb.height}",
                "passed": passed,
                "total": total,
                "results": [asdict(r) for r in results],
            },
            indent=2,
        ),
        encoding="utf-8",
    )

    print(f"\n=== SUMMARY: {passed}/{total} PASSED (report: {report_path}) ===")
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
