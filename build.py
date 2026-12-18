#!/usr/bin/env python3
"""
Cross-platform single-command builder for Aseprite Android Builder.
Works natively on Windows, Linux, and macOS from any shell (PowerShell, CMD,
Bash, Zsh, Fish) using only the Python 3 standard library.

Usage:
    python3 build.py --aseprite /path/to/aseprite
    python3 build.py --aseprite /path/to/aseprite --install
    python3 build.py --aseprite /path/to/aseprite --skip-skia --install
"""
from __future__ import annotations

import argparse
import datetime
import os
import platform
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

IS_WINDOWS = sys.platform == "win32"
IS_MACOS = sys.platform == "darwin"
IS_LINUX = sys.platform.startswith("linux")


def run_checked(cmd: list[str], step: str, cwd: Path | None = None, env: dict[str, str] | None = None) -> None:
    print(f"==> {step}: {' '.join(cmd)}", flush=True)
    res = subprocess.run(cmd, cwd=str(cwd) if cwd else None, env=env)
    if res.returncode != 0:
        raise SystemExit(f"Step failed ({step}) with exit code {res.returncode}")


def run_capture(cmd: list[str], cwd: Path | None = None) -> tuple[int, str]:
    res = subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors="replace",
    )
    return res.returncode, res.stdout


def exe_name(base: str) -> str:
    return f"{base}.exe" if IS_WINDOWS else base


def bat_name(base: str) -> str:
    return f"{base}.bat" if IS_WINDOWS else base


def resolve_sdk_dir(preferred: str | None) -> Path:
    candidates = []
    if preferred:
        candidates.append(Path(preferred))
    for env_var in ("ANDROID_SDK_ROOT", "ANDROID_HOME"):
        if os.environ.get(env_var):
            candidates.append(Path(os.environ[env_var]))
    if IS_WINDOWS and os.environ.get("LOCALAPPDATA"):
        candidates.append(Path(os.environ["LOCALAPPDATA"]) / "Android" / "Sdk")
    elif IS_MACOS:
        candidates.append(Path.home() / "Library" / "Android" / "sdk")
    else:
        candidates.append(Path.home() / "Android" / "Sdk")
        candidates.append(Path("/usr/lib/android-sdk"))

    for c in candidates:
        if c.is_dir():
            return c.resolve()
    raise SystemExit(
        "Android SDK not found. Set ANDROID_SDK_ROOT (or pass --sdk) to your Android SDK directory."
    )


def resolve_ndk_dir(preferred: str | None, sdk_dir: Path) -> Path:
    if preferred:
        p = Path(preferred).resolve()
        if (p / "build" / "cmake" / "android.toolchain.cmake").is_file():
            return p
        raise SystemExit(f"Invalid NDK directory (missing android.toolchain.cmake): {p}")

    ndk_root = sdk_dir / "ndk"
    exact = ndk_root / "27.0.12077973"
    if (exact / "build" / "cmake" / "android.toolchain.cmake").is_file():
        return exact

    if ndk_root.is_dir():
        dirs = sorted(
            [d for d in ndk_root.iterdir() if d.is_dir() and (d / "build" / "cmake" / "android.toolchain.cmake").is_file()],
            key=lambda d: d.name,
            reverse=True,
        )
        if dirs:
            return dirs[0]

    raise SystemExit(
        f"Android NDK not found under {ndk_root}. Install via sdkmanager \"ndk;27.0.12077973\" or pass --ndk."
    )


def resolve_ndk_prebuilt_dir(ndk_dir: Path) -> Path:
    prebuilt_root = ndk_dir / "toolchains" / "llvm" / "prebuilt"
    if IS_WINDOWS:
        preferred = ["windows-x86_64", "windows"]
    elif IS_MACOS:
        preferred = ["darwin-x86_64", "darwin-arm64"]
    else:
        preferred = ["linux-x86_64", "linux-aarch64"]

    for tag in preferred:
        p = prebuilt_root / tag
        if p.is_dir():
            return p
    if prebuilt_root.is_dir():
        for child in prebuilt_root.iterdir():
            if child.is_dir():
                return child
    raise SystemExit(f"NDK LLVM prebuilt toolchain not found under {prebuilt_root}")


def resolve_build_tools(sdk_dir: Path) -> Path:
    bt_root = sdk_dir / "build-tools"
    if not bt_root.is_dir():
        raise SystemExit(f"No Android build-tools found under {bt_root}")
    bt36 = bt_root / "36.0.0"
    if (bt36 / exe_name("aapt2")).is_file():
        return bt36
    dirs = sorted([d for d in bt_root.iterdir() if d.is_dir()], key=lambda d: d.name, reverse=True)
    for d in dirs:
        if (d / exe_name("aapt2")).is_file():
            return d
    raise SystemExit(f"No usable build-tools (with aapt2) found under {bt_root}")


def resolve_android_jar(sdk_dir: Path) -> Path:
    plat_root = sdk_dir / "platforms"
    if not plat_root.is_dir():
        raise SystemExit(f"No Android platforms found under {plat_root}")
    dirs = sorted([d for d in plat_root.iterdir() if d.is_dir()], key=lambda d: d.name, reverse=True)
    for d in dirs:
        jar = d / "android.jar"
        if jar.is_file():
            return jar
    raise SystemExit(f"android.jar not found under {plat_root}")


def resolve_aseprite_dir(arg_dir: str | None, repo_root: Path) -> Path:
    if arg_dir:
        path = Path(arg_dir).expanduser().resolve()
    else:
        sibling = (repo_root.parent / "aseprite").resolve()
        if (sibling / "laf" / "CMakeLists.txt").is_file():
            path = sibling
        else:
            print("Path to your local aseprite/aseprite clone:")
            entered = input("> ").strip().strip('"').strip("'")
            if not entered:
                raise SystemExit("Aborted: no Aseprite directory provided.")
            path = Path(entered).expanduser().resolve()

    if not (path / "laf" / "CMakeLists.txt").is_file():
        raise SystemExit(
            f"Error: '{path}' does not look like an Aseprite checkout (missing laf/CMakeLists.txt).\n"
            "Clone it first with:\n"
            "  git clone --recursive https://github.com/aseprite/aseprite.git"
        )
    if not (path / "EULA.txt").is_file():
        raise SystemExit(f"Error: EULA.txt not found under {path}. Pass --aseprite <your official aseprite clone>.")
    return path


def find_keytool() -> str | None:
    if os.environ.get("JAVA_HOME"):
        cand = Path(os.environ["JAVA_HOME"]) / "bin" / exe_name("keytool")
        if cand.is_file():
            return str(cand)
    found = shutil.which("keytool")
    if found:
        return found
    search_roots = []
    if IS_WINDOWS:
        search_roots = [Path(r"C:\Program Files\Java"), Path(r"C:\Program Files\Eclipse Adoptium"), Path(r"C:\Program Files\Microsoft")]
    elif IS_MACOS:
        search_roots = [Path("/Library/Java/JavaVirtualMachines")]
    else:
        search_roots = [Path("/usr/lib/jvm")]
    for root in search_roots:
        if root.is_dir():
            for match in root.rglob(exe_name("keytool")):
                if match.is_file():
                    return str(match)
    return None


def check_prereqs() -> None:
    missing = [t for t in ("git", "cmake", "ninja", "javac") if not shutil.which(t)]
    if missing:
        raise SystemExit(
            "Missing required tools on PATH: " + ", ".join(missing) +
            "\nInstall them (git, cmake, ninja, JDK) and retry."
        )


def apply_patch_idempotent(repo_dir: Path, patch_file: Path, label: str) -> None:
    rc_rev, _ = run_capture(["git", "-C", str(repo_dir), "apply", "--reverse", "--check", str(patch_file)])
    if rc_rev == 0:
        print(f"==> Patch already applied in {repo_dir} ({label})")
        return
    run_checked(["git", "-C", str(repo_dir), "apply", "--whitespace=nowarn", str(patch_file)], f"Applying {label}")


def build_skia_android(repo_root: Path, ndk_dir: Path, prebuilt_dir: Path, api: int, clean: bool) -> Path:
    skia_src = repo_root / "deps" / "skia-src"
    out_rel = Path("out") / "Release-arm64"
    out_dir = skia_src / out_rel
    publish_dir = repo_root / "deps" / "skia-android-arm64" / "out" / "Release-arm64"

    if not (skia_src / ".git").exists():
        (repo_root / "deps").mkdir(parents=True, exist_ok=True)
        run_checked(
            [
                "git", "clone", "--single-branch", "--branch", "aseprite-m124", "--depth", "1",
                "https://github.com/aseprite/skia.git", str(skia_src),
            ],
            "Cloning aseprite/skia (aseprite-m124)",
        )

    critical = ["freetype", "harfbuzz", "icu", "libpng", "libwebp", "zlib", "libjpeg-turbo", "expat"]
    ext_root = skia_src / "third_party" / "externals"
    missing = [c for c in critical if not (ext_root / c).is_dir() or not any((ext_root / c).iterdir())]
    if missing:
        print(f"==> Syncing Skia deps (missing: {', '.join(missing)})...", flush=True)
        subprocess.run([sys.executable, str(skia_src / "tools" / "git-sync-deps")], cwd=str(skia_src))
        still_missing = [c for c in critical if not (ext_root / c).is_dir() or not any((ext_root / c).iterdir())]
        if still_missing:
            raise SystemExit(f"Skia externals still missing after git-sync-deps: {', '.join(still_missing)}")

    gn_exe = skia_src / "bin" / exe_name("gn")
    if not gn_exe.is_file():
        run_checked([sys.executable, str(skia_src / "bin" / "fetch-gn")], "Fetching gn", cwd=skia_src)

    if clean and out_dir.exists():
        shutil.rmtree(out_dir)

    if not (out_dir / "build.ninja").is_file():
        ndk_gn = str(ndk_dir).replace("\\", "/")
        gn_args = " ".join([
            'target_os="android"',
            'target_cpu="arm64"',
            f'ndk="{ndk_gn}"',
            f"ndk_api={api}",
            "is_debug=false",
            "is_official_build=true",
            "skia_use_system_expat=false",
            "skia_use_system_icu=false",
            "skia_use_system_libjpeg_turbo=false",
            "skia_use_system_libpng=false",
            "skia_use_system_libwebp=false",
            "skia_use_system_zlib=false",
            "skia_use_freetype=true",
            "skia_use_harfbuzz=true",
            "skia_pdf_subset_harfbuzz=true",
            "skia_use_system_freetype2=false",
            "skia_use_system_harfbuzz=false",
            "skia_use_gl=false",
            "skia_enable_ganesh=false",
            "skia_use_vulkan=false",
        ])
        run_checked([str(gn_exe), "gen", str(out_rel), f"--args={gn_args}"], "Generating Android arm64 Skia GN build", cwd=skia_src)

    run_checked(["ninja", "-C", str(out_dir), "skia", "skshaper", "skunicode"], "Building Skia static libraries")

    expected = {
        "skia": ["libskia.a"],
        "skunicode": ["libskunicode.a"],
        "skshaper": ["libskshaper.a"],
        "png": ["libpng.a"],
        "freetype2": ["libfreetype2.a", "libfreetype.a"],
        "harfbuzz": ["libharfbuzz.a"],
        "webp": ["libwebp.a", "liblibwebp.a"],
    }
    for lib, candidates in expected.items():
        target = out_dir / f"lib{lib}.a"
        if target.is_file():
            continue
        for cand in candidates:
            src = out_dir / cand
            if src.is_file():
                shutil.copy2(src, target)
                print(f"Normalised {cand} -> lib{lib}.a")
                break
        else:
            raise SystemExit(f"Expected Skia library lib{lib}.a not found in {out_dir}")

    publish_dir.mkdir(parents=True, exist_ok=True)
    for a_file in out_dir.glob("*.a"):
        shutil.copy2(a_file, publish_dir / a_file.name)
    if (out_dir / "args.gn").is_file():
        shutil.copy2(out_dir / "args.gn", publish_dir / "args.gn")

    readelf = prebuilt_dir / "bin" / exe_name("llvm-readelf")
    if readelf.is_file():
        _, hdr = run_capture([str(readelf), "--file-headers", str(publish_dir / "libskia.a")])
        if "AArch64" not in hdr:
            raise SystemExit(f"libskia.a does not look like an AArch64 archive:\n{hdr}")
        print("Verified libskia.a is AArch64.")

    return publish_dir


def build_aseprite_android(
    repo_root: Path,
    aseprite_dir: Path,
    ndk_dir: Path,
    prebuilt_dir: Path,
    skia_lib_dir: Path,
    api: int,
    clean: bool,
) -> Path:
    skia_src = repo_root / "deps" / "skia-src"
    staging_root = repo_root / "build" / "staging"
    staging = staging_root / "aseprite"
    staging_root.mkdir(parents=True, exist_ok=True)

    if clean and staging.exists():
        subprocess.run(["git", "-C", str(aseprite_dir), "worktree", "remove", "--force", str(staging)], stderr=subprocess.DEVNULL)
        if staging.exists():
            shutil.rmtree(staging)
        subprocess.run(["git", "-C", str(aseprite_dir), "worktree", "prune"], stderr=subprocess.DEVNULL)

    is_worktree = False
    if (staging / ".git").exists():
        rc, gd = run_capture(["git", "-C", str(staging), "rev-parse", "--git-dir"])
        is_worktree = (rc == 0) and ("worktrees" in gd)
    if not is_worktree:
        if staging.exists():
            subprocess.run(["git", "-C", str(aseprite_dir), "worktree", "remove", "--force", str(staging)], stderr=subprocess.DEVNULL)
            if staging.exists():
                shutil.rmtree(staging)
            subprocess.run(["git", "-C", str(aseprite_dir), "worktree", "prune"], stderr=subprocess.DEVNULL)
        run_checked(["git", "-c", "core.longpaths=true", "-C", str(aseprite_dir), "worktree", "add", "--force", str(staging), "HEAD"], "Creating staging worktree")

    run_checked(["git", "-c", "core.longpaths=true", "-C", str(staging), "submodule", "update", "--init", "--recursive"], "Initialising staging submodules")

    print("==> Resetting staging copy")
    subprocess.run(["git", "-C", str(staging), "checkout", "--", "."], check=True)
    subprocess.run(["git", "-C", str(staging / "laf"), "checkout", "--", "."], check=True)
    subprocess.run(["git", "-C", str(staging / "laf" / "clip"), "checkout", "--", "."], check=True)

    laf_staging = staging / "laf"
    for leftover in [
        laf_staging / "os" / "android",
        laf_staging / "os" / "skia" / "skia_window_android.h",
        laf_staging / "os" / "skia" / "skia_window_android.cpp",
        laf_staging / "dlgs" / "file_dialog_android.cpp",
    ]:
        if leftover.is_dir():
            shutil.rmtree(leftover)
        elif leftover.exists():
            leftover.unlink()

    print("==> Copying laf-android overlay into staging copy")
    shutil.copytree(repo_root / "laf-android" / "os" / "android", laf_staging / "os" / "android", dirs_exist_ok=True)
    for f in (repo_root / "laf-android" / "os" / "skia").iterdir():
        shutil.copy2(f, laf_staging / "os" / "skia" / f.name)
    shutil.copy2(repo_root / "laf-android" / "dlgs" / "file_dialog_android.cpp", laf_staging / "dlgs" / "file_dialog_android.cpp")
    shutil.copy2(repo_root / "laf-android" / "clip" / "clip_android.cpp", laf_staging / "clip" / "clip_android.cpp")

    patches_dir = repo_root / "patches"
    apply_patch_idempotent(laf_staging / "clip", patches_dir / "0001b-clip-android-none.patch", "clip -> clip_android on Android")
    apply_patch_idempotent(laf_staging, patches_dir / "0001-laf-android-backend.patch", "laf Android backend integration")
    run_checked(
        [sys.executable, str(repo_root / "scripts" / "patch_aseprite_android.py"), str(staging)],
        "Adapting staged Aseprite for Android shared library",
    )

    # Build host `gen` code-generator tool
    gen_build_dir = repo_root / "build" / "gen-host"
    gen_generator = os.environ.get("ASEPRITE_ANDROID_GEN_GENERATOR", "")
    if not gen_generator:
        if IS_WINDOWS:
            _, cmake_help = run_capture(["cmake", "--help"])
            gen_generator = "Visual Studio 17 2022" if "Visual Studio 17 2022" in cmake_help else "Ninja"
        else:
            gen_generator = "Ninja"

    gen_cfg = [
        "cmake", "-S", str(staging), "-B", str(gen_build_dir), "-G", gen_generator,
        "-DLAF_BACKEND=none", "-DENABLE_TESTS=OFF", "-DLAF_WITH_EXAMPLES=OFF",
        "-DLAF_WITH_TESTS=OFF", "-DENABLE_ASEPRITE_EXE=OFF", "-DENABLE_SCRIPTING=OFF",
        "-DENABLE_WEBSOCKET=OFF", "-DENABLE_NEWS=OFF", "-DENABLE_UPDATER=OFF",
        "-DENABLE_CCACHE=OFF", "-DCMAKE_BUILD_TYPE=Release",
    ]
    if gen_generator.startswith("Visual Studio"):
        gen_cfg += ["-A", "x64"]
    run_checked(gen_cfg, f"Configuring host gen tool ({gen_generator})")
    run_checked(["cmake", "--build", str(gen_build_dir), "--target", "gen", "--config", "Release"], "Building host gen tool")

    gen_name = exe_name("gen")
    gen_candidates = [p for p in gen_build_dir.rglob(gen_name) if "CMakeFiles" not in p.parts and p.is_file()]
    if not gen_candidates:
        raise SystemExit(f"Host {gen_name} not found under {gen_build_dir}")
    gen_exe = gen_candidates[0]
    print(f"Host gen tool: {gen_exe}")

    # Cross-compile libaseprite.so
    android_build_dir = repo_root / "build" / "aseprite-android"
    if clean and android_build_dir.exists():
        shutil.rmtree(android_build_dir)

    toolchain = ndk_dir / "build" / "cmake" / "android.toolchain.cmake"
    env = os.environ.copy()
    env.pop("CC", None)
    env.pop("CXX", None)
    if IS_WINDOWS:
        env["PATH"] = os.pathsep.join(p for p in env.get("PATH", "").split(os.pathsep) if "mingw" not in p.lower())

    skia_src_cm = str(skia_src).replace("\\", "/")
    skia_lib_cm = str(skia_lib_dir).replace("\\", "/")
    gen_exe_cm = str(gen_exe).replace("\\", "/")

    android_cfg = [
        "cmake", "-S", str(staging), "-B", str(android_build_dir), "-G", "Ninja",
        f"-DCMAKE_TOOLCHAIN_FILE={toolchain}",
        "-DANDROID_ABI=arm64-v8a",
        f"-DANDROID_PLATFORM=android-{api}",
        "-DANDROID_STL=c++_shared",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DLAF_BACKEND=skia",
        f"-DSKIA_DIR={skia_src_cm}",
        f"-DSKIA_LIBRARY_DIR={skia_lib_cm}",
        f"-DSKIA_LIBRARY={skia_lib_cm}/libskia.a",
        f"-DSKUNICODE_LIBRARY={skia_lib_cm}/libskunicode.a",
        f"-DSKSHAPER_LIBRARY={skia_lib_cm}/libskshaper.a",
        f"-DFREETYPE_LIBRARY={skia_lib_cm}/libfreetype2.a",
        f"-DHARFBUZZ_LIBRARY={skia_lib_cm}/libharfbuzz.a",
        f"-DLIBJPEG_TURBO_LIBRARY={skia_lib_cm}/libjpeg.a",
        f"-DWEBP_LIBRARIES={skia_lib_cm}/libwebp.a",
        f"-DGEN_EXE={gen_exe_cm}",
        "-DENABLE_UPDATER=OFF",
        "-DENABLE_NEWS=OFF",
        "-DENABLE_TESTS=OFF",
        "-DLAF_WITH_EXAMPLES=OFF",
        "-DLAF_WITH_TESTS=OFF",
        "-DENABLE_SCRIPTING=ON",
        "-DENABLE_WEBSOCKET=OFF",
        "-DENABLE_CCACHE=OFF",
        "-DUSE_SHARED_LIBPNG=OFF",
        "-DUSE_SHARED_ZLIB=OFF",
        "-DUSE_SHARED_CURL=OFF",
        "-DCLIP_ENABLE_IMAGE=ON",
        "-DENABLE_ZLIB=OFF",
        "-DENABLE_LZ4=OFF",
        "-DENABLE_LZMA=OFF",
        "-DENABLE_ZSTD=OFF",
        "-DENABLE_OPENSSL=OFF",
        "-DENABLE_LIBXML2=OFF",
    ]
    run_checked(android_cfg, "Configuring Aseprite for Android arm64-v8a", env=env)
    run_checked(["cmake", "--build", str(android_build_dir), "--target", "aseprite"], "Building libaseprite.so", env=env)

    lib_path = android_build_dir / "lib" / "libaseprite.so"
    if not lib_path.is_file():
        matches = list(android_build_dir.rglob("libaseprite.so"))
        if not matches:
            raise SystemExit(f"libaseprite.so not found under {android_build_dir}")
        lib_path = matches[0]

    out_lib = repo_root / "out" / "libaseprite.so"
    out_lib.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(lib_path, out_lib)
    print(f"libaseprite.so: {out_lib} ({out_lib.stat().st_size / 1048576:.2f} MB)")

    readelf = prebuilt_dir / "bin" / exe_name("llvm-readelf")
    if readelf.is_file():
        _, dyn = run_capture([str(readelf), "-d", str(out_lib)])
        if re.search(r"libX11|libxcb|libfontconfig|libGL\.|libEGL|libGLES|libpthread|libstdc\+\+", dyn):
            raise SystemExit(f"libaseprite.so has unexpected desktop dependencies:\n{dyn}")
        _, syms = run_capture([str(readelf), "--dyn-syms", str(out_lib)])
        if "ANativeActivity_onCreate" not in syms:
            raise SystemExit("libaseprite.so does not export ANativeActivity_onCreate")
        print("Verified: no desktop dependencies, ANativeActivity_onCreate exported.")

    return out_lib


def package_apk(
    repo_root: Path,
    aseprite_dir: Path,
    sdk_dir: Path,
    ndk_dir: Path,
    prebuilt_dir: Path,
    lib_aseprite: Path,
    install: bool,
) -> Path:
    bt_dir = resolve_build_tools(sdk_dir)
    android_jar = resolve_android_jar(sdk_dir)
    aapt2 = bt_dir / exe_name("aapt2")
    zipalign = bt_dir / exe_name("zipalign")
    apksigner = bt_dir / bat_name("apksigner")
    d8 = bt_dir / bat_name("d8")

    apk_build = repo_root / "build" / "apk"
    if apk_build.exists():
        shutil.rmtree(apk_build)
    res_dir = apk_build / "res"
    assets_dir = apk_build / "assets"
    classes_dir = apk_build / "classes"
    res_dir.mkdir(parents=True)
    assets_dir.mkdir(parents=True)
    classes_dir.mkdir(parents=True)

    # Resources + icons
    shutil.copytree(repo_root / "android-app" / "res", res_dir, dirs_exist_ok=True)
    run_checked([sys.executable, str(repo_root / "scripts" / "make_icon.py"), str(res_dir)], "Generating launcher icons")

    # Assets (copied at build time from user's aseprite checkout; never committed)
    shutil.copytree(aseprite_dir / "data", assets_dir / "data")

    licenses_dir = assets_dir / "licenses"
    licenses_dir.mkdir(parents=True, exist_ok=True)
    for dest_name, src_path in [
        ("Android-Builder-MIT.txt", repo_root / "LICENSE"),
        ("Aseprite-EULA.txt", aseprite_dir / "EULA.txt"),
        ("laf-MIT.txt", aseprite_dir / "laf" / "LICENSE.txt"),
        ("clip-LICENSE.txt", aseprite_dir / "laf" / "clip" / "LICENSE.txt"),
        ("Skia-LICENSE.txt", repo_root / "deps" / "skia-src" / "LICENSE"),
    ]:
        if src_path.is_file():
            shutil.copy2(src_path, licenses_dir / dest_name)

    _, ase_commit = run_capture(["git", "-C", str(aseprite_dir), "rev-parse", "HEAD"])
    _, ase_dirty = run_capture(["git", "-C", str(aseprite_dir), "status", "--porcelain", "--untracked-files=no"])
    skia_commit = ""
    if (repo_root / "deps" / "skia-src" / ".git").exists():
        _, skia_commit = run_capture(["git", "-C", str(repo_root / "deps" / "skia-src"), "rev-parse", "HEAD"])
    ndk_rev = "unknown"
    ndk_props = ndk_dir / "source.properties"
    if ndk_props.is_file():
        m = re.search(r"^Pkg\.Revision\s*=\s*(.+)$", ndk_props.read_text(encoding="utf-8", errors="replace"), re.M)
        if m:
            ndk_rev = m.group(1).strip()

    (assets_dir / "android-build-info.txt").write_text(
        "\n".join([
            "Aseprite Android personal build - DO NOT REDISTRIBUTE THIS APK",
            f"built_utc={datetime.datetime.now(datetime.timezone.utc).isoformat()}",
            f"aseprite_commit={ase_commit.strip()}",
            f"aseprite_tracked_source_modified={bool(ase_dirty.strip())}",
            f"skia_commit={skia_commit.strip()}",
            f"ndk_revision={ndk_rev}",
            "android_min_api=28",
            "android_target_api=35",
            "abi=arm64-v8a",
            "license=Aseprite EULA applies to Aseprite code/assets; builder MIT license does not cover them",
        ]) + "\n",
        encoding="utf-8",
    )

    for icu in [
        repo_root / "deps" / "skia-src" / "third_party" / "externals" / "icu" / "flutter" / "icudtl.dat",
        repo_root / "out" / "icudtl.dat",
        repo_root / "build" / "aseprite-android" / "bin" / "icudtl.dat",
    ]:
        if icu.is_file():
            shutil.copy2(icu, assets_dir / "icudtl.dat")
            break

    # Java -> DEX (compile all Java sources under android-app/java)
    java_files = [str(p) for p in (repo_root / "android-app" / "java").rglob("*.java")]
    if not java_files:
        raise SystemExit("No .java files found under android-app/java")
    run_checked(
        ["javac", "--release", "8", "-Xlint:-options", "-cp", str(android_jar), "-d", str(classes_dir)] + java_files,
        "Compiling Java sources",
    )
    class_files = [str(p) for p in classes_dir.rglob("*.class")]
    if not class_files:
        raise SystemExit("No .class files produced by javac")
    run_checked([str(d8), "--lib", str(android_jar), "--output", str(apk_build)] + class_files, "Dexing classes with d8")
    dex_file = apk_build / "classes.dex"

    # aapt2 compile + link
    res_zip = apk_build / "res.zip"
    run_checked([str(aapt2), "compile", "--dir", str(res_dir), "-o", str(res_zip)], "Compiling resources with aapt2")
    base_apk = apk_build / "base.apk"
    run_checked(
        [
            str(aapt2), "link", "-o", str(base_apk), "-I", str(android_jar),
            "--manifest", str(repo_root / "android-app" / "AndroidManifest.xml"),
            "--min-sdk-version", "28", "--target-sdk-version", "35",
            "--version-code", "1", "--version-name", "1.0",
            "-A", str(assets_dir), str(res_zip),
        ],
        "Linking APK with aapt2",
    )

    # Strip packaged libaseprite.so + zip dex & libs
    lib_stdcpp = prebuilt_dir / "sysroot" / "usr" / "lib" / "aarch64-linux-android" / "libc++_shared.so"
    if not lib_stdcpp.is_file():
        raise SystemExit(f"libc++_shared.so not found at {lib_stdcpp}")
    lib_to_pkg = apk_build / "libaseprite.so"
    shutil.copy2(lib_aseprite, lib_to_pkg)
    llvm_strip = prebuilt_dir / "bin" / exe_name("llvm-strip")
    if llvm_strip.is_file():
        run_checked([str(llvm_strip), "--strip-unneeded", str(lib_to_pkg)], "Stripping packaged libaseprite.so")

    unsigned_apk = apk_build / "unsigned.apk"
    run_checked(
        [sys.executable, str(repo_root / "scripts" / "zip_apk.py"), str(base_apk), str(unsigned_apk), str(dex_file), str(lib_to_pkg), str(lib_stdcpp)],
        "Adding dex and native libraries to APK",
    )

    # zipalign + sign
    aligned_apk = apk_build / "aligned.apk"
    run_checked([str(zipalign), "-p", "-f", "4", str(unsigned_apk), str(aligned_apk)], "Aligning APK")

    keystore = repo_root / "build" / "debug.keystore"
    if not keystore.is_file():
        keytool = find_keytool()
        if not keytool:
            raise SystemExit("keytool not found (set JAVA_HOME to your JDK or add its bin directory to PATH).")
        run_checked(
            [
                keytool, "-genkeypair", "-v", "-keystore", str(keystore),
                "-storepass", "android", "-keypass", "android", "-alias", "androiddebugkey",
                "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000",
                "-dname", "CN=Android Debug,O=Android,C=US",
            ],
            "Generating debug keystore",
        )

    apk_out = repo_root / "out" / "aseprite-android-debug.apk"
    apk_out.parent.mkdir(parents=True, exist_ok=True)
    if apk_out.exists():
        apk_out.unlink()
    run_checked(
        [str(apksigner), "sign", "--ks", str(keystore), "--ks-pass", "pass:android", "--key-pass", "pass:android", "--out", str(apk_out), str(aligned_apk)],
        "Signing APK",
    )

    # Verify
    run_checked([str(apksigner), "verify", str(apk_out)], "Verifying signature (apksigner verify)")
    rc, badging = run_capture([str(aapt2), "dump", "badging", str(apk_out)])
    if rc != 0 or "package: name='org.aseprite.android'" not in badging or "AsepriteActivity" not in badging:
        raise SystemExit(f"aapt2 dump badging failed:\n{badging}")

    print(f"\nSigned APK ready: {apk_out} ({apk_out.stat().st_size / 1048576:.2f} MB)")

    if install:
        adb = sdk_dir / "platform-tools" / exe_name("adb")
        run_checked([str(adb), "install", "-r", str(apk_out)], "Installing APK with adb")
        run_checked([str(adb), "shell", "am", "start", "-W", "-n", "org.aseprite.android/org.aseprite.android.AsepriteActivity"], "Launching AsepriteActivity")
        time.sleep(3)
        _, pid = run_capture([str(adb), "shell", "pidof", "org.aseprite.android"])
        print(f"App process running, PID(s): {pid.strip()}" if pid.strip() else "Warning: app process not found after launch.")

    return apk_out


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Cross-platform builder (Windows, Linux, macOS): compiles your local Aseprite checkout into an Android arm64-v8a APK."
    )
    parser.add_argument("--aseprite", "-a", dest="aseprite_dir", help="Path to your local aseprite/aseprite checkout (defaults to ../aseprite if present).")
    parser.add_argument("--sdk", dest="sdk_dir", help="Path to Android SDK (auto-detected from ANDROID_SDK_ROOT / ANDROID_HOME / OS default).")
    parser.add_argument("--ndk", dest="ndk_dir", help="Path to Android NDK (auto-detected under <SDK>/ndk).")
    parser.add_argument("--api", type=int, default=28, help="Android API level for NDK compilation (default: 28).")
    parser.add_argument("--skip-skia", action="store_true", help="Reuse already-built Android Skia static libraries under deps/.")
    parser.add_argument("--clean", action="store_true", help="Wipe staging worktree and build directories before compiling.")
    parser.add_argument("--install", "-i", action="store_true", help="Install onto a connected ADB device and launch Aseprite after building.")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent
    check_prereqs()
    sdk_dir = resolve_sdk_dir(args.sdk_dir)
    ndk_dir = resolve_ndk_dir(args.ndk_dir, sdk_dir)
    prebuilt_dir = resolve_ndk_prebuilt_dir(ndk_dir)
    aseprite_dir = resolve_aseprite_dir(args.aseprite_dir, repo_root)

    print(f"Host OS:  {platform.system()} ({platform.machine()})")
    print(f"SDK:      {sdk_dir}")
    print(f"NDK:      {ndk_dir}")
    print(f"Aseprite: {aseprite_dir}")

    skia_lib_dir = repo_root / "deps" / "skia-android-arm64" / "out" / "Release-arm64"
    if not args.skip_skia or not (skia_lib_dir / "libskia.a").is_file():
        skia_lib_dir = build_skia_android(repo_root, ndk_dir, prebuilt_dir, args.api, args.clean)

    lib_aseprite = build_aseprite_android(repo_root, aseprite_dir, ndk_dir, prebuilt_dir, skia_lib_dir, args.api, args.clean)
    apk_out = package_apk(repo_root, aseprite_dir, sdk_dir, ndk_dir, prebuilt_dir, lib_aseprite, args.install)

    print("\n================================================================")
    print(f"Done. APK: {apk_out}")
    print(f'Install/run with:  adb install -r "{apk_out}"')
    print("================================================================")
    return 0


if __name__ == "__main__":
    sys.exit(main())
