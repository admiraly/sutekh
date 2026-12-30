#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 admiraly
# SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
"""Packs a Sutekh app for Android: an APK to install on a device, an AAB to upload to Google Play, or both.

    python tools/android_package.py --config examples/mobile/android.json --tools TOOLS.json \\
        --lib arm64-v8a=build/android-arm64-v8a/mobile_demo/libmain.so --apk demo.apk

No Gradle and no Java code of your own: SDL's activity from its Android archive (SDL3-*.aar) starts libmain.so, which
sutekh_add_app builds. Only the Android command line tools, a JDK and Python's standard library are used.

--config describes the app (JSON; paths are relative to the file):
    package            "com.example.game"; can never change once the app is on Google Play
    name               the name under the icon
    version_code       a whole number, higher with every upload
    version_name       what people see: "1.0.3"
    orientation        "landscape", "portrait" or "any" (default; also say it in SuWindowDesc.flags)
    permissions        list, for example ["INTERNET", "ACCESS_NETWORK_STATE", "VIBRATE"] (default: none)
    icon               PNG, at least 192 x 192, drawn by old launchers and, in the middle two thirds, by new ones
    icon_background    "#RRGGBB" behind a transparent icon (default "#000000")
    assets             directory; everything in it is packaged and opened with su_app_asset_open (--assets DIR overrides it)
    uncompressed       file name endings stored as they are, so that they are used in place (default [".supak"])
    backup             false: progress is not part of the device's backup (default true)
    min_sdk            default 29, the least Sutekh supports
    target_sdk         default 36

--tools says where the tools are (JSON; or the environment variables in brackets):
    build_tools  Android SDK build-tools directory with aapt2, d8, zipalign, apksigner [ANDROID_BUILD_TOOLS]
    platform     android.jar of the target API level [ANDROID_JAR]
    java_home    JDK 17 or later [JAVA_HOME]
    sdl_aar      SDL3-3.x.y.aar, 3.2.0 or later, from SDL's releases [SDL3_AAR]
    bundletool   bundletool-all-*.jar, for --aab [BUNDLETOOL]
    strip        llvm-strip of the NDK; optional, makes libraries smaller [LLVM_STRIP]

Signing: Android installs only signed packages, and accepts an update only with the same key. --keystore names a PKCS#12
or JKS file, --key-alias the key in it, and SUTEKH_KEYSTORE_PASSWORD (environment) its password. Keep the file and
password safe, and never in the repository. Without --keystore a throwaway key for testing is made next to the output;
Google Play refuses packages signed with that.
"""
import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from xml.sax.saxutils import quoteattr

ABIS = ("arm64-v8a", "x86_64")  # Sutekh is 64-bit only
MACHINES = {"arm64-v8a": 183, "x86_64": 62}
PAGE = 16384  # Google Play requires libraries that run on devices with 16 KiB memory pages
TOOL_KEYS = {
    "build_tools": "ANDROID_BUILD_TOOLS", "platform": "ANDROID_JAR", "java_home": "JAVA_HOME", "sdl_aar": "SDL3_AAR",
    "bundletool": "BUNDLETOOL", "strip": "LLVM_STRIP",
}
DEFAULTS = {
    "orientation": "any", "permissions": [], "icon": None, "icon_background": "#000000", "assets": None,
    "uncompressed": [".supak"], "backup": True, "min_sdk": 29, "target_sdk": 36,
}
REQUIRED = ("package", "name", "version_code", "version_name")
TEST_PASSWORD = "sutekh-test-key"  # of the throwaway key; it protects nothing


class PackageError(Exception):
    pass


def run(command, env=None):
    result = subprocess.run([str(c) for c in command], capture_output=True, text=True, errors="replace", env=env)
    if result.returncode != 0:
        raise PackageError("%s failed (%d):\n%s%s" % (os.path.basename(str(command[0])), result.returncode, result.stdout,
                                                      result.stderr))
    return result.stdout


# ---------- the description ----------

def check_config(config, folder):
    """Fills in the defaults and refuses what Android or Google Play would refuse later and less clearly."""
    unknown = set(config) - set(DEFAULTS) - set(REQUIRED)
    if unknown:
        raise PackageError("unknown fields in the config: %s" % ", ".join(sorted(unknown)))
    for key in REQUIRED:
        if key not in config:
            raise PackageError("the config needs \"%s\"" % key)
    c = dict(DEFAULTS, **config)
    if not isinstance(c["package"], str) or not re.fullmatch(r"[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*)+", c["package"]):
        raise PackageError("package must be like com.example.game: lower-case words of letters, digits and _, with dots")
    if not isinstance(c["version_code"], int) or isinstance(c["version_code"], bool) or not 1 <= c["version_code"] <= 2100000000:
        raise PackageError("version_code must be a whole number from 1 to 2100000000")
    for key in ("name", "version_name"):
        if not isinstance(c[key], str) or not c[key].strip() or any(ord(ch) < 32 for ch in c[key]):
            raise PackageError("%s must be a line of text" % key)
    if c["orientation"] not in ("landscape", "portrait", "any"):
        raise PackageError("orientation must be landscape, portrait or any")
    if not re.fullmatch(r"#[0-9a-fA-F]{6}", c["icon_background"]):
        raise PackageError("icon_background must be like #1a2b3c")
    for p in c["permissions"]:
        if not isinstance(p, str) or not re.fullmatch(r"[A-Za-z][A-Za-z0-9_.]*", p):
            raise PackageError("not a permission: %r" % (p,))
    if not isinstance(c["min_sdk"], int) or not isinstance(c["target_sdk"], int) or not 29 <= c["min_sdk"] <= c["target_sdk"]:
        raise PackageError("min_sdk must be 29 or more and at most target_sdk")
    if any(not isinstance(e, str) or not re.fullmatch(r"\.[A-Za-z0-9.]+", e) for e in c["uncompressed"]):
        raise PackageError("uncompressed must be a list of file name endings like \".supak\"")
    for key in ("icon", "assets"):
        if c[key] is not None:
            c[key] = os.path.normpath(os.path.join(folder, c[key]))
            if not os.path.exists(c[key]):
                raise PackageError("%s does not exist: %s" % (key, c[key]))
    if c["icon"] is not None:
        with open(c["icon"], "rb") as f:
            head = f.read(24)
        if head[:8] != b"\x89PNG\r\n\x1a\n":
            raise PackageError("the icon must be a PNG file")
        width, height = struct.unpack(">II", head[16:24])
        if width != height or width < 192:
            raise PackageError("the icon must be square and at least 192 x 192 (it is %d x %d)" % (width, height))
    return c


def manifest(c):
    orientation = {"landscape": "sensorLandscape", "portrait": "sensorPortrait", "any": "fullUser"}[c["orientation"]]
    permissions = "".join('    <uses-permission android:name=%s />\n' % quoteattr(p if "." in p else "android.permission." + p)
                          for p in c["permissions"])
    icon = ' android:icon="@mipmap/icon"' if c["icon"] else ""
    # Back: SDL still listens to the key, which Android 16 replaces with a callback unless the last attribute is false.
    # sutekh/window.h reports it. The activity must survive every configuration change: SDL cannot start twice.
    return """<?xml version="1.0" encoding="utf-8"?>
<manifest xmlns:android="http://schemas.android.com/apk/res/android"
    package=%(package)s android:versionCode="%(code)d" android:versionName=%(version)s android:installLocation="auto">
    <uses-sdk android:minSdkVersion="%(min)d" android:targetSdkVersion="%(target)d" />
    <uses-feature android:name="android.hardware.vulkan.version" android:version="0x00401000" android:required="true" />
    <uses-feature android:name="android.hardware.touchscreen" android:required="false" />
    <uses-feature android:name="android.hardware.gamepad" android:required="false" />
    <uses-feature android:name="android.hardware.bluetooth" android:required="false" />
    <uses-feature android:name="android.hardware.usb.host" android:required="false" />
%(permissions)s    <application android:label=%(name)s%(icon)s android:theme="@style/App" android:appCategory="game" android:isGame="true"
        android:allowBackup="%(backup)s" android:extractNativeLibs="false"
        android:enableOnBackInvokedCallback="false"%(debuggable)s>
        <activity android:name="org.libsdl.app.SDLActivity" android:exported="true" android:launchMode="singleInstance"
            android:alwaysRetainTaskState="true" android:screenOrientation="%(orientation)s" android:resizeableActivity="true"
            android:preferMinimalPostProcessing="true"
            android:configChanges="layoutDirection|locale|grammaticalGender|fontScale|fontWeightAdjustment|orientation|uiMode|screenLayout|screenSize|smallestScreenSize|keyboard|keyboardHidden|navigation|density|colorMode">
            <intent-filter>
                <action android:name="android.intent.action.MAIN" />
                <category android:name="android.intent.category.LAUNCHER" />
            </intent-filter>
        </activity>
    </application>
</manifest>
""" % {
        "package": quoteattr(c["package"]), "code": c["version_code"], "version": quoteattr(c["version_name"]),
        "min": c["min_sdk"], "target": c["target_sdk"], "permissions": permissions, "name": quoteattr(c["name"]), "icon": icon,
        "backup": "true" if c["backup"] else "false", "orientation": orientation,
        "debuggable": ' android:debuggable="true"' if c.get("debuggable") else "",
    }


def write_resources(c, folder):
    os.makedirs(os.path.join(folder, "values"))
    with open(os.path.join(folder, "values", "app.xml"), "w", encoding="utf-8") as f:
        f.write('<?xml version="1.0" encoding="utf-8"?>\n<resources>\n'
                '    <style name="App" parent="@android:style/Theme.DeviceDefault.NoActionBar.Fullscreen">\n'
                '        <item name="android:windowBackground">@android:color/black</item>\n'
                '        <item name="android:windowLayoutInDisplayCutoutMode">shortEdges</item>\n'
                '    </style>\n    <color name="icon_background">%s</color>\n</resources>\n' % c["icon_background"])
    if c["icon"]:
        os.makedirs(os.path.join(folder, "mipmap-xxxhdpi"))
        os.makedirs(os.path.join(folder, "mipmap-anydpi-v26"))
        shutil.copyfile(c["icon"], os.path.join(folder, "mipmap-xxxhdpi", "icon_picture.png"))
        with open(os.path.join(folder, "mipmap-anydpi-v26", "icon.xml"), "w", encoding="utf-8") as f:
            f.write('<?xml version="1.0" encoding="utf-8"?>\n'
                    '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
                    '    <background android:drawable="@color/icon_background" />\n'
                    '    <foreground android:drawable="@mipmap/icon_picture" />\n</adaptive-icon>\n')


# ---------- native libraries ----------

def check_library(path, abi, symbol=None):
    """The library is for this ABI, its segments fit 16 KiB pages, and it exports symbol."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:5] != b"\x7fELF\x02" or struct.unpack_from("<H", data, 18)[0] != MACHINES[abi]:
        raise PackageError("%s is not a library for %s" % (path, abi))
    offset, = struct.unpack_from("<Q", data, 32)
    size, count = struct.unpack_from("<HH", data, 54)
    for i in range(count):
        kind, _, _, _, _, _, _, align = struct.unpack_from("<IIQQQQQQ", data, offset + i * size)
        if kind == 1 and align % PAGE != 0:
            raise PackageError("%s does not run on devices with 16 KiB pages (a segment is aligned to %d): link with "
                               "-Wl,-z,max-page-size=16384" % (path, align))
    if symbol is not None and b"\0" + symbol.encode() + b"\0" not in data:
        raise PackageError("%s has no %s: start the program with SU_APP_MAIN (sutekh/app.h)" % (path, symbol))


def collect_libraries(libs, tools, folder):
    """Returns [(path in the package, file)] for libmain.so and libSDL3.so of every ABI."""
    out = []
    with zipfile.ZipFile(tools["sdl_aar"]) as aar:
        for abi, path in libs:
            place = os.path.join(folder, abi)
            os.makedirs(place)
            main, sdl = os.path.join(place, "libmain.so"), os.path.join(place, "libSDL3.so")
            shutil.copyfile(path, main)
            try:
                blob = aar.read("prefab/modules/SDL3-shared/libs/android.%s/libSDL3.so" % abi)
            except KeyError:
                raise PackageError("%s has no SDL3 for %s" % (tools["sdl_aar"], abi)) from None
            with open(sdl, "wb") as f:
                f.write(blob)
            check_library(main, abi, "SDL_main")
            check_library(sdl, abi, "SDL_GetAndroidActivity")
            for lib in (main, sdl):
                if tools["strip"]:
                    run([tools["strip"], "--strip-unneeded", lib])
                out.append(("lib/%s/%s" % (abi, os.path.basename(lib)), lib))
    return out


def collect_assets(folder):
    out = []
    if folder is None:
        return out
    for base, dirs, files in os.walk(folder):
        dirs.sort()
        for name in sorted(files):
            path = os.path.join(base, name)
            out.append(("assets/" + os.path.relpath(path, folder).replace(os.sep, "/"), path))
    return out


# ---------- packing ----------

def add_file(archive, name, path, compress):
    """Same bytes in, same bytes out: no time stamps of this machine."""
    info = zipfile.ZipInfo(name, (1981, 1, 1, 1, 1, 2))
    info.compress_type = zipfile.ZIP_DEFLATED if compress else zipfile.ZIP_STORED
    info.external_attr = 0o644 << 16
    with open(path, "rb") as f:
        archive.writestr(info, f.read())


def tool(tools, name):
    base = os.path.join(tools["build_tools"], name)
    for ending in (".exe", ".bat", ""):
        if os.path.isfile(base + ending):
            return base + ending
    raise PackageError("%s is not in %s" % (name, tools["build_tools"]))


def java(tools, name):
    path = os.path.join(tools["java_home"], "bin", name)
    return path + ".exe" if os.path.isfile(path + ".exe") else path


def java_env(tools, **more):
    return dict(os.environ, JAVA_HOME=tools["java_home"], PATH=os.path.join(tools["java_home"], "bin") + os.pathsep +
                os.environ.get("PATH", ""), **more)


def make_dex(c, tools, folder):
    os.makedirs(folder)
    jar = os.path.join(folder, "classes.jar")
    with zipfile.ZipFile(tools["sdl_aar"]) as aar, open(jar, "wb") as f:
        f.write(aar.read("classes.jar"))
    run([tool(tools, "d8"), "--release", "--min-api", c["min_sdk"], "--lib", tools["platform"], "--output", folder, jar],
        java_env(tools))
    return os.path.join(folder, "classes.dex")


def link(c, tools, folder, proto):
    """The manifest and resources, compiled: in the binary form of an APK, or the protocol buffers of a bundle."""
    compiled, out = os.path.join(folder, "resources.zip"), os.path.join(folder, "linked-%s.zip" % ("proto" if proto else "binary"))
    if not os.path.exists(compiled):
        write_resources(c, os.path.join(folder, "res"))
        run([tool(tools, "aapt2"), "compile", "--dir", os.path.join(folder, "res"), "-o", compiled])
        with open(os.path.join(folder, "AndroidManifest.xml"), "w", encoding="utf-8") as f:
            f.write(manifest(c))
    run([tool(tools, "aapt2"), "link", "-o", out, "-I", tools["platform"], "--manifest", os.path.join(folder, "AndroidManifest.xml"),
         "--auto-add-overlay"] + (["--proto-format"] if proto else []) + [compiled])
    return out


def signing(args, tools, folder):
    """(keystore, alias, password, is it the throwaway key)"""
    if args.keystore:
        password = os.environ.get("SUTEKH_KEYSTORE_PASSWORD")
        if not password or not args.key_alias:
            raise PackageError("--keystore needs --key-alias and the environment variable SUTEKH_KEYSTORE_PASSWORD")
        return args.keystore, args.key_alias, password, False
    store = os.path.join(folder, "sutekh-test-key.p12")
    if not os.path.exists(store):
        run([java(tools, "keytool"), "-genkeypair", "-keystore", store, "-storetype", "PKCS12", "-storepass", TEST_PASSWORD,
             "-alias", "test", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname", "CN=Test key"])
    return store, "test", TEST_PASSWORD, True


def is_stored(c, name):
    return name.startswith("lib/") or name.lower().endswith(tuple(e.lower() for e in c["uncompressed"]))


def make_apk(c, tools, folder, files, dex, key, out):
    rough, aligned = os.path.join(folder, "rough.apk"), os.path.join(folder, "aligned.apk")
    with zipfile.ZipFile(link(c, tools, folder, False)) as linked, zipfile.ZipFile(rough, "w") as apk:
        for info in sorted(linked.infolist(), key=lambda i: i.filename):
            entry = zipfile.ZipInfo(info.filename, (1981, 1, 1, 1, 1, 2))
            entry.compress_type = info.compress_type  # resources.arsc must stay uncompressed
            entry.external_attr = 0o644 << 16
            apk.writestr(entry, linked.read(info))
        add_file(apk, "classes.dex", dex, True)
        for name, path in files:
            add_file(apk, name, path, not is_stored(c, name))
    # 16 bytes for the packs that are read in place, 16 KiB for the libraries
    run([tool(tools, "zipalign"), "-f", "-P", "16", "16", rough, aligned])
    run([tool(tools, "apksigner"), "sign", "--ks", key[0], "--ks-key-alias", key[1], "--ks-pass", "env:SUTEKH_SIGN_PASSWORD",
         "--min-sdk-version", c["min_sdk"], "--v4-signing-enabled", "false",
         "--alignment-preserved", "true", "--out", out, aligned],
        java_env(tools, SUTEKH_SIGN_PASSWORD=key[2]))
    run([tool(tools, "apksigner"), "verify", "--min-sdk-version", c["min_sdk"], out], java_env(tools))
    check_apk(c, out, files)


def check_apk(c, path, files):
    """Reads the finished package back: everything is there, and what is used in place is stored and aligned."""
    with zipfile.ZipFile(path) as apk, open(path, "rb") as raw:
        infos = {i.filename: i for i in apk.infolist()}
        for name, source in files:
            info = infos.get(name)
            if info is None or info.file_size != os.path.getsize(source):
                raise PackageError("%s is not in the package as it should be" % name)
            if is_stored(c, name):
                raw.seek(info.header_offset)
                head = raw.read(30)
                start = info.header_offset + 30 + sum(struct.unpack_from("<HH", head, 26))
                if info.compress_type != zipfile.ZIP_STORED or start % (PAGE if name.startswith("lib/") else 16) != 0:
                    raise PackageError("%s is compressed or not aligned" % name)


def make_aab(c, tools, folder, files, dex, key, out):
    base, config, rough = (os.path.join(folder, n) for n in ("base.zip", "bundle.json", "rough.aab"))
    with zipfile.ZipFile(link(c, tools, folder, True)) as linked, zipfile.ZipFile(base, "w") as module:
        for info in sorted(linked.infolist(), key=lambda i: i.filename):
            name = "manifest/AndroidManifest.xml" if info.filename == "AndroidManifest.xml" else info.filename
            entry = zipfile.ZipInfo(name, (1981, 1, 1, 1, 1, 2))
            entry.compress_type = zipfile.ZIP_DEFLATED
            module.writestr(entry, linked.read(info))
        add_file(module, "dex/classes.dex", dex, True)
        for name, path in files:
            add_file(module, name, path, True)
    with open(config, "w", encoding="utf-8") as f:
        json.dump({
            "compression": {"uncompressedGlob": ["assets/**%s" % e for e in c["uncompressed"]]},
            "optimizations": {"uncompressNativeLibraries": {"enabled": True, "alignment": "PAGE_ALIGNMENT_16K"},
                              "splitsConfig": {"splitDimension": [{"value": "ABI"}]}},
        }, f)
    if os.path.exists(rough):
        os.remove(rough)
    run([java(tools, "java"), "-jar", tools["bundletool"], "build-bundle", "--modules=" + base, "--output=" + rough,
         "--config=" + config])
    run([java(tools, "jarsigner"), "-keystore", key[0], "-storepass:env", "SUTEKH_SIGN_PASSWORD", "-sigalg", "SHA256withRSA",
         "-digestalg", "SHA-256", "-signedjar", out, rough, key[1]], java_env(tools, SUTEKH_SIGN_PASSWORD=key[2]))
    run([java(tools, "java"), "-jar", tools["bundletool"], "validate", "--bundle=" + out])


def read_tools(path, need_bundletool):
    given = {}
    if path:
        with open(path, encoding="utf-8") as f:
            given = json.load(f)
        given = {k: os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(path)), v)) for k, v in given.items()}
    tools = {k: given.get(k) or os.environ.get(env) for k, env in TOOL_KEYS.items()}
    for key, env in TOOL_KEYS.items():
        if tools[key] is None and (key == "strip" or (key == "bundletool" and not need_bundletool)):
            continue
        if tools[key] is None or not os.path.exists(tools[key]):
            raise PackageError("%s (or %s) must name an existing file or directory: %s" % (key, env, tools[key]))
    return tools


def package(args):
    if not args.apk and not args.aab:
        raise PackageError("nothing to do: give --apk, --aab or both")
    with open(args.config, encoding="utf-8") as f:
        c = check_config(json.load(f), os.path.dirname(os.path.abspath(args.config)))
    c["debuggable"] = args.debuggable
    if args.assets:
        if not os.path.isdir(args.assets):
            raise PackageError("--assets must name a directory: %s" % args.assets)
        c["assets"] = args.assets
    libs = []
    for item in args.lib:
        abi, _, path = item.partition("=")
        if abi not in ABIS or not os.path.isfile(path) or abi in dict(libs):
            raise PackageError("--lib needs %s=FILE, each once: %s" % ("|".join(ABIS), item))
        libs.append((abi, path))
    tools = read_tools(args.tools, bool(args.aab))
    if args.aab and "arm64-v8a" not in dict(libs):
        raise PackageError("a bundle for Google Play needs --lib arm64-v8a=...: phones are ARM")
    if args.aab and args.debuggable:
        raise PackageError("Google Play refuses debuggable bundles")
    target = os.path.dirname(os.path.abspath(args.apk or args.aab))
    os.makedirs(target, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sutekh-android-") as folder:
        files = collect_libraries(libs, tools, os.path.join(folder, "lib")) + collect_assets(c["assets"])
        dex = make_dex(c, tools, os.path.join(folder, "dex"))
        key = signing(args, tools, target)
        for out, make in ((args.apk, make_apk), (args.aab, make_aab)):
            if out:
                make(c, tools, folder, files, dex, key, os.path.abspath(out))
                print("%s: %.1f MiB, %s %s (%d), %s, signed with %s" % (
                    out, os.path.getsize(out) / 1048576, c["package"], c["version_name"], c["version_code"],
                    " + ".join(a for a, _ in libs), "a TEST key" if key[3] else "the given key"))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--config", required=True)
    p.add_argument("--tools")
    p.add_argument("--lib", action="append", required=True, metavar="ABI=FILE", help="libmain.so for arm64-v8a or x86_64")
    p.add_argument("--assets", metavar="DIR", help="directory to package, instead of the config's")
    p.add_argument("--apk")
    p.add_argument("--aab")
    p.add_argument("--keystore")
    p.add_argument("--key-alias")
    p.add_argument("--debuggable", action="store_true", help="lets a debugger and `adb shell run-as` in; never for release")
    try:
        package(p.parse_args())
    except (PackageError, OSError, ValueError, zipfile.BadZipFile) as e:
        print("android_package: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
