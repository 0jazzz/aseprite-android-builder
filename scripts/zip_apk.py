#!/usr/bin/env python3
"""Appends files to an APK (zip) created by aapt2.

Usage:
  python zip_apk.py <base.apk> <out.apk> <dex-file> <libaseprite.so> <libc++_shared.so>

Native libraries are stored uncompressed (ZIP_STORED) so the Android
loader can mmap them directly from the APK when
android:extractNativeLibs="false". zipalign (run afterwards) aligns
them to page boundaries.
"""
import sys
import zipfile


def main():
    if len(sys.argv) != 6:
        print(__doc__)
        return 1
    base_apk, out_apk, dex_file, lib_aseprite, lib_stdcplusplus = sys.argv[1:6]

    additions = [
        ("classes.dex", dex_file, zipfile.ZIP_DEFLATED),
        ("lib/arm64-v8a/libaseprite.so", lib_aseprite, zipfile.ZIP_STORED),
        ("lib/arm64-v8a/libc++_shared.so", lib_stdcplusplus, zipfile.ZIP_STORED),
    ]

    with zipfile.ZipFile(base_apk, "r") as zin, \
            zipfile.ZipFile(out_apk, "w") as zout:
        # aapt2 does not emit explicit directory entries, but the NDK
        # AAssetManager_openDir() needs them to treat asset paths such
        # as "data/skins" as directories. Add them explicitly.
        dirs = set()
        for item in zin.infolist():
            parts = item.filename.split("/")[:-1]
            for i in range(len(parts)):
                dirs.add("/".join(parts[: i + 1]) + "/")
        for dir_name in sorted(dirs):
            info = zipfile.ZipInfo(dir_name)
            info.compress_type = zipfile.ZIP_STORED
            info.external_attr = (0o40755 << 16) | 0x10
            zout.writestr(info, b"")
        for item in zin.infolist():
            zout.writestr(item, zin.read(item.filename))
        for arcname, path, compression in additions:
            info = zipfile.ZipInfo(arcname)
            info.compress_type = compression
            info.external_attr = 0o644 << 16
            with open(path, "rb") as f:
                zout.writestr(info, f.read(), compress_type=compression)
    return 0


if __name__ == "__main__":
    sys.exit(main())
