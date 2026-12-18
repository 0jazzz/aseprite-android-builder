#!/usr/bin/env python3
"""
Applies minimal, version-resilient Android build adaptations to a temporary
staging checkout of Aseprite (never modifies the user's upstream clone).

This keeps the builder repository free of upstream Aseprite EULA source lines
while adapting three spots for Android NDK shared-library builds:
  1. src/CMakeLists.txt       - build `aseprite` as SHARED lib on ANDROID and
                                skip desktop `install()` rules.
  2. src/app/app.cpp          - guard X11 system header with !defined(__ANDROID__).
  3. src/app/file_selector.cpp - guard X11 header/display with !defined(__ANDROID__).
"""
import os
import re
import sys


def patch_file(path: str, transform, label: str) -> None:
    if not os.path.isfile(path):
        raise FileNotFoundError(f"Expected file not found in staging tree: {path}")
    with open(path, "r", encoding="utf-8", newline="") as f:
        original = f.read()
    updated = transform(original)
    if updated == original:
        raise RuntimeError(
            f"Android adaptation ({label}) did not match {path}. "
            "Upstream Aseprite may have changed this section; inspect the file and update scripts/patch_aseprite_android.py."
        )
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(updated)
    print(f"==> Adapted {label}: {path}")


def adapt_src_cmake(text: str) -> str:
    if "add_library(aseprite SHARED" in text:
        return text

    # 1. Replace add_executable(aseprite ...) with ANDROID SHARED library branch
    exe_pattern = re.compile(
        r"(^[ \t]*)(add_executable\(aseprite\b[^)]*\))",
        re.MULTILINE,
    )
    m = exe_pattern.search(text)
    if not m:
        return text
    indent, orig_block = m.group(1), m.group(2)
    indented_orig = "\n".join(
        (f"{indent}  {line}" if line.strip() else line)
        for line in orig_block.splitlines()
    )
    replacement = (
        f"{indent}if(ANDROID)\n"
        f"{indent}  add_library(aseprite SHARED main/main.cpp)\n"
        f"{indent}  set_target_properties(aseprite PROPERTIES OUTPUT_NAME aseprite)\n"
        f"{indent}else()\n"
        f"{indented_orig}\n"
        f"{indent}endif()"
    )
    text = text[: m.start()] + replacement + text[m.end() :]

    # 2. Guard install(TARGETS aseprite ...) and install(DIRECTORY ../data ...)
    inst_pattern = re.compile(
        r"(^[ \t]*)(install\(TARGETS aseprite\b[^)]*\)\s*install\(DIRECTORY \.\./data\b[^)]*\))",
        re.MULTILINE,
    )
    m2 = inst_pattern.search(text)
    if m2:
        ind2, orig_inst = m2.group(1), m2.group(2)
        indented_inst = "\n".join(
            (f"{ind2}  {line}" if line.strip() else line)
            for line in orig_inst.splitlines()
        )
        rep2 = f"{ind2}if(NOT ANDROID)\n{indented_inst}\n{ind2}endif()"
        text = text[: m2.start()] + rep2 + text[m2.end() :]

    return text


def adapt_x11_guards(text: str) -> str:
    # Guard any `#if LAF_LINUX` / `#elif LAF_LINUX` immediately preceding an X11 include or X11::instance()
    text = re.sub(
        r"(#(?:el)?if\s+LAF_LINUX)(?=[ \t]*\r?\n[^\n]*(?:os/x11/|X11::|x11display))",
        r"\1 && !defined(__ANDROID__)",
        text,
    )
    # Also handle multi-line comment between `#elif LAF_LINUX` and `x11display`
    text = re.sub(
        r"(#(?:el)?if\s+LAF_LINUX)(?=[ \t]*\r?\n(?:[ \t]*//[^\n]*\r?\n)+[ \t]*[^\n]*x11display)",
        r"\1 && !defined(__ANDROID__)",
        text,
    )
    return text


def adapt_toolbar_tablet_size(text: str) -> str:
    if "#ifdef __ANDROID__" in text and "getToolIconSize" in text:
        return text
    pattern = re.compile(
        r"(if\s*\(icon\)\s*\r?\n[ \t]*return\s+Size\(icon->width\(\),\s*icon->height\(\)\);)",
        re.MULTILINE,
    )
    replacement = (
        "if (icon) {\n"
        "#ifdef __ANDROID__\n"
        "    return Size((icon->width() * 3) / 2, (icon->height() * 3) / 2);\n"
        "#else\n"
        "    return Size(icon->width(), icon->height());\n"
        "#endif\n"
        "  }"
    )
    return pattern.sub(replacement, text, count=1)


def adapt_standby_stylus_only(text: str) -> str:
    if "os::android_bridge::stylusOnlyDraw" in text:
        return text
    header_inc = '#ifdef __ANDROID__\n  #include "os/android/native_bridge.h"\n#endif\n'
    text = re.sub(
        r'(#include "app/ui/editor/standby_state\.h"\r?\n)',
        r"\1" + header_inc,
        text,
        count=1,
    )
    pattern = re.compile(
        r"(bool StandbyState::onMouseDown\(Editor\* editor, MouseMessage\* msg\)\r?\n\{)",
        re.MULTILINE,
    )
    guard = (
        r"\1"
        "\n#ifdef __ANDROID__\n"
        "  if (msg->pointerType() == ui::PointerType::Touch && os::android_bridge::stylusOnlyDraw())\n"
        "    return true;\n"
        "#endif"
    )
    return pattern.sub(guard, text, count=1)


def adapt_editor_hide_finger_preview(text: str) -> str:
    if "os::android_bridge::lastInputWasFinger" in text:
        return text
    header_inc = '#ifdef __ANDROID__\n  #include "os/android/native_bridge.h"\n#endif\n'
    text = re.sub(
        r'(#include "app/ui/editor/editor\.h"\r?\n)',
        r"\1" + header_inc,
        text,
        count=1,
    )
    pattern = re.compile(
        r"(void Editor::showBrushPreview\(const gfx::Point& screenPos\)\r?\n\{)",
        re.MULTILINE,
    )
    guard = (
        r"\1"
        "\n#ifdef __ANDROID__\n"
        "  if (os::android_bridge::lastInputWasFinger()) {\n"
        "    m_brushPreview.hide();\n"
        "    return;\n"
        "  }\n"
        "#endif"
    )
    return pattern.sub(guard, text, count=1)


def adapt_recent_files_auto_flush(text: str) -> str:
    if "flush_config_file();" in text:
        return text
    pattern = re.compile(r"([ \t]*Changed\(\);)")
    replacement = (
        "#ifdef __ANDROID__\n"
        "  save();\n"
        "  flush_config_file();\n"
        "#endif\n"
        r"\1"
    )
    return pattern.sub(replacement, text)


def main() -> int:
    if len(sys.argv) != 2:
        print("Usage: patch_aseprite_android.py <staging_aseprite_dir>", file=sys.stderr)
        return 2
    root = sys.argv[1]
    patch_file(os.path.join(root, "src", "CMakeLists.txt"), adapt_src_cmake, "src/CMakeLists.txt")
    patch_file(os.path.join(root, "src", "app", "app.cpp"), adapt_x11_guards, "src/app/app.cpp")
    patch_file(
        os.path.join(root, "src", "app", "file_selector.cpp"),
        adapt_x11_guards,
        "src/app/file_selector.cpp",
    )
    patch_file(
        os.path.join(root, "src", "app", "ui", "toolbar.cpp"),
        adapt_toolbar_tablet_size,
        "src/app/ui/toolbar.cpp",
    )
    patch_file(
        os.path.join(root, "src", "app", "ui", "editor", "standby_state.cpp"),
        adapt_standby_stylus_only,
        "src/app/ui/editor/standby_state.cpp",
    )
    patch_file(
        os.path.join(root, "src", "app", "ui", "editor", "editor.cpp"),
        adapt_editor_hide_finger_preview,
        "src/app/ui/editor/editor.cpp",
    )
    patch_file(
        os.path.join(root, "src", "app", "recent_files.cpp"),
        adapt_recent_files_auto_flush,
        "src/app/recent_files.cpp",
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
