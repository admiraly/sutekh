# SPDX-FileCopyrightText: 2026 admiraly
# SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
"""Tests for tools/android_package.py (stdlib unittest). The checks of the config, the manifest and the libraries need
nothing else. Whole packages are made only when these environment variables are set:

    SUTEKH_ANDROID_TOOLS   the --tools file
    SUTEKH_ANDROID_LIBS    ABI=libmain.so, several separated by the system's path separator
"""
from __future__ import annotations

import argparse
import json
import os
import struct
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import android_package as ap  # noqa: E402

DEMO = ROOT / "examples" / "mobile"
GOOD = {"package": "com.example.game", "name": "A game", "version_code": 7, "version_name": "1.0"}
ANDROID = "{http://schemas.android.com/apk/res/android}"


def elf(machine=183, align=16384, symbol=b"SDL_main", magic=b"\x7fELF\x02\x01\x01"):
    head = magic.ljust(16, b"\0") + struct.pack("<HHIQQQIHHHHHH", 3, machine, 1, 0, 64, 0, 0, 64, 56, 2, 0, 0, 0)
    note = struct.pack("<IIQQQQQQ", 4, 4, 0, 0, 0, 0, 0, 4)  # only loaded segments matter
    load = struct.pack("<IIQQQQQQ", 1, 5, 0, 0, 0, 0, 0, align)
    return head + note + load + b"\0" + symbol + b"\0"


class Config(unittest.TestCase):
    def test_demo(self):
        c = ap.check_config(json.loads((DEMO / "android.json").read_text(encoding="utf-8")), str(DEMO))
        self.assertTrue(os.path.isfile(c["icon"]))
        self.assertEqual((c["min_sdk"], c["target_sdk"], c["uncompressed"]), (29, 36, [".supak"]))

    def test_refusals(self):
        bad = [("package", v) for v in ("game", "Com.example.game", "com.example.1game", "com.example.game ", "com..game", 5)]
        bad += [("version_code", v) for v in (0, -1, 2100000001, "7", True, 1.5)]
        bad += [("name", v) for v in ("", "  ", "a\nb", None)] + [("version_name", ""), ("orientation", "sideways")]
        bad += [("icon_background", v) for v in ("black", "#fff", "#12345g")]
        bad += [("permissions", ["INTERNET\" />"]), ("permissions", [3]), ("uncompressed", ["supak"]), ("uncompressed", [".a/b"])]
        bad += [("min_sdk", 28), ("min_sdk", 37), ("target_sdk", "36"), ("icon", "missing.png"), ("assets", "missing"), ("colour", "red")]
        for key, value in bad:
            with self.subTest(key=key, value=value), self.assertRaises(ap.PackageError):
                ap.check_config(dict(GOOD, **{key: value}), str(DEMO))
        for key in GOOD:
            with self.subTest(missing=key), self.assertRaises(ap.PackageError):
                ap.check_config({k: v for k, v in GOOD.items() if k != key}, str(DEMO))

    def test_icon(self):
        with tempfile.TemporaryDirectory() as folder:
            for name, data in (("text.png", b"no picture at all, whatever it is called"),
                               ("small.png", b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" + struct.pack(">II", 96, 96)),
                               ("wide.png", b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" + struct.pack(">II", 512, 256))):
                Path(folder, name).write_bytes(data)
                with self.subTest(name), self.assertRaises(ap.PackageError):
                    ap.check_config(dict(GOOD, icon=name), folder)


class Manifest(unittest.TestCase):
    def manifest(self, **more):
        return ET.fromstring(ap.manifest(ap.check_config(dict(GOOD, **more), str(DEMO))))

    def test_values(self):
        m = self.manifest(name="Fire & \"Ice\" <3", permissions=["INTERNET", "com.example.OWN"], orientation="landscape", backup=False)
        app = m.find("application")
        self.assertEqual((m.get("package"), m.get(ANDROID + "versionCode")), ("com.example.game", "7"))
        self.assertEqual(app.get(ANDROID + "label"), "Fire & \"Ice\" <3")
        self.assertEqual(app.get(ANDROID + "allowBackup"), "false")
        self.assertIsNone(app.get(ANDROID + "debuggable"))
        self.assertEqual([p.get(ANDROID + "name") for p in m.findall("uses-permission")], ["android.permission.INTERNET", "com.example.OWN"])
        self.assertEqual(app.find("activity").get(ANDROID + "screenOrientation"), "sensorLandscape")
        self.assertEqual(self.manifest().findall("uses-permission"), [])


class Libraries(unittest.TestCase):
    def check(self, data, abi="arm64-v8a", symbol="SDL_main"):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "libmain.so")
            path.write_bytes(data)
            ap.check_library(str(path), abi, symbol)

    def test_library(self):
        self.check(elf())
        self.check(elf(machine=62, align=65536), "x86_64")
        for name, data in (("another ABI", elf(machine=62)), ("4 KiB pages", elf(align=4096)), ("no entry point", elf(symbol=b"main")),
                           ("32 bits", elf(magic=b"\x7fELF\x01")), ("not a library", b"MZ" + bytes(200))):
            with self.subTest(name), self.assertRaises(ap.PackageError):
                self.check(data)


class Assets(unittest.TestCase):
    def test_order_and_names(self):
        with tempfile.TemporaryDirectory() as folder:
            for name in ("b.supak", "a/z.ogg", "a/b/c.txt"):
                Path(folder, name).parent.mkdir(parents=True, exist_ok=True)
                Path(folder, name).write_bytes(b"x")
            self.assertEqual([n for n, _ in ap.collect_assets(folder)], ["assets/b.supak", "assets/a/z.ogg", "assets/a/b/c.txt"])
        c = ap.check_config(GOOD, str(DEMO))
        self.assertTrue(ap.is_stored(c, "assets/World.SUPAK") and ap.is_stored(c, "lib/arm64-v8a/libmain.so"))
        self.assertFalse(ap.is_stored(c, "assets/a/z.ogg"))


TOOLS, LIBS = os.environ.get("SUTEKH_ANDROID_TOOLS"), os.environ.get("SUTEKH_ANDROID_LIBS")


@unittest.skipUnless(TOOLS and LIBS, "SUTEKH_ANDROID_TOOLS and SUTEKH_ANDROID_LIBS are not set")
class WholePackage(unittest.TestCase):
    def test_apk_and_bundle(self):
        libs = LIBS.split(os.pathsep)
        with tempfile.TemporaryDirectory() as folder:
            assets = Path(folder, "assets")
            (assets / "level").mkdir(parents=True)
            pack = bytes(range(256)) * 300 + b"odd length"
            (assets / "level" / "one.supak").write_bytes(pack)
            (assets / "two.supak").write_bytes(pack[:-3])
            (assets / "words.txt").write_bytes(b"compress me " * 500)
            apk, aab = Path(folder, "out", "a.apk"), Path(folder, "out", "a.aab")
            args = argparse.Namespace(config=str(DEMO / "android.json"), tools=TOOLS, lib=libs, assets=str(assets), apk=str(apk),
                                      aab=str(aab) if any(x.startswith("arm64-v8a=") for x in libs) else None, keystore=None,
                                      key_alias=None, debuggable=False)
            ap.package(args)  # reads the finished APK back: stored and aligned after signing
            with zipfile.ZipFile(apk) as z:
                names = set(z.namelist())
                self.assertEqual(z.read("assets/level/one.supak"), pack)
                self.assertEqual(z.getinfo("assets/words.txt").compress_type, zipfile.ZIP_DEFLATED)
                for lib in libs:
                    self.assertLessEqual({"lib/%s/libmain.so" % lib.split("=")[0], "lib/%s/libSDL3.so" % lib.split("=")[0]}, names)
            if args.aab:
                with zipfile.ZipFile(aab) as z:
                    self.assertEqual(z.read("base/assets/level/one.supak"), pack)
                args.debuggable = True
                with self.assertRaises(ap.PackageError):
                    ap.package(args)
            args.aab, args.debuggable, args.assets = None, False, str(assets / "nowhere")
            with self.assertRaises(ap.PackageError):
                ap.package(args)


if __name__ == "__main__":
    unittest.main()
