# Mobile: building and shipping a game for Android

One program runs on Windows, Linux and Android. `examples/mobile` is a complete small one: a third-person arena with
animated figures, a thumb stick, skill buttons, saved progress and an optional HTTPS request, in one C file and without Java of its
own. This page says how to build and package it, and what a game has to do differently on a phone.

iOS is not supported yet.

| Needed for | Header | Library |
| --- | --- | --- |
| Entry point, private storage, packaged files, log, device facts, frame pacing | `sutekh/app.h` | `Sutekh::app` |
| Sign-in, purchases checked by your server, downloads | `sutekh/http.h` | `Sutekh::app` |
| Window, life cycle, vibration, on-screen keyboard | `sutekh/window.h` | `Sutekh::window` |
| Thumb sticks, skill buttons, camera area, gestures | `sutekh/touch.h` | `Sutekh::input` |
| Drawing | `sutekh/render.h` | `Sutekh::render` |
| Models, textures, skeletons, clips | `sutekh/asset.h` | `Sutekh::asset` |
| Character animation | `sutekh/anim.h` | `Sutekh::anim` |

## 1. What a device needs

Android 10 (API level 29) or later, a 64-bit processor (`arm64-v8a`; `x86_64` for emulators and Chromebooks) and
Vulkan 1.1. Libraries are aligned for devices with 16 KiB memory pages, which Google Play demands of new apps.

## 2. Building

You need CMake, Ninja and the Android NDK (r28 or later; built here with r30). The rest of the Android SDK is only needed for
packaging. Fetch the pinned headers as for a desktop build with window and renderer
([BUILD_AND_VALIDATION.md](BUILD_AND_VALIDATION.md)), then, once per processor type:

```sh
cmake -S . -B build/android-arm64-v8a -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
      -DSUTEKH_NATIVE=OFF -DSUTEKH_RENDER=ON -DSUTEKH_WINDOW=ON -DSUTEKH_ASSET_IMPORT=ON
cmake --build build/android-arm64-v8a
```

`SUTEKH_NATIVE=OFF` leaves out compiling gameplay to machine code at run time, which needs a compiler on the device.

In your own project:

```cmake
add_subdirectory(extern/sutekh)
sutekh_add_app(game src/main.c)
target_link_libraries(game PRIVATE Sutekh::window Sutekh::input Sutekh::render Sutekh::anim)
```

`sutekh_add_app` makes an ordinary program on a desktop and `<build>/game/libmain.so` on Android. The entry point is
`SU_APP_MAIN(argc, argv) { ... }` in both cases.

## 3. Packaging

`tools/android_package.py` makes the APK to install on a device and the AAB to upload to Google Play. It needs Python, a JDK
(17 or later), the SDK's build tools and `android.jar`, SDL's Android archive (`SDL3-*.aar`, from SDL's releases), and
bundletool for the AAB. There is no Gradle. `--help` lists every field of the two JSON files:

```sh
python tools/android_package.py --config examples/mobile/android.json --tools tools.json \
    --assets build/win/mobile_demo_assets \
    --lib arm64-v8a=build/android-arm64-v8a/mobile_demo/libmain.so \
    --lib x86_64=build/android-x86_64/mobile_demo/libmain.so \
    --apk demo.apk --aab demo.aab
adb install -r demo.apk
adb logcat -s <the name in SuAppDesc>
```

Assets are cooked on the build machine by a desktop build, and are the same files for every processor.

**Signing.** Without `--keystore` the package gets a throwaway test key, which is enough for your own devices; Google Play
refuses it. For a release make a key once, keep it and its password safe and out of the repository, and pass
`--keystore`, `--key-alias` and `SUTEKH_KEYSTORE_PASSWORD`. The package name and, outside Google Play's own signing, the key can
never change once people have the app.

## 4. The main loop

```c
SuWindowEvents ev = {0};
ev.struct_size = sizeof ev;
su_window_poll(window, &ev);
if (ev.suspended) save(game);                 /* the system may end the app from here on without another word */
su_window_follow(window, &ev, renderer);      /* size changes, and a surface that went away or came back */
su_window_sample_input(window, &input);
su_touch_update(&touch, &screen, ui, ui_count, &input, 0);
```

- **Full screen.** Open the window with `SU_WINDOW_FULLSCREEN`, or Android's status and navigation bars lie over the game.
- **Background.** `suspended` is reported once; the next `su_window_poll` sleeps until the app is back. Save then, not at the
  end of the program: most of the time there is none. After the return, do not simulate the time that passed as one step.
- **The surface** disappears in the background. `su_window_follow` releases it and attaches the new one; textures and meshes
  stay.
- **Back** arrives as `ev.back`. Close the open menu, or ask whether to leave.
- **Safe area.** `safe_*` in the window information is the part without camera holes and system bars. Draw the world everywhere,
  controls and text only there.

## 5. Touch

Controls are data (`SuTouchControl`): a floating stick, buttons that can be dragged to aim a skill, a camera area. They write a
gamepad and a pointer into the same input sample, so the input map, replays and the network do not know about fingers, and a real
controller works as well. Give `su_touch_update` the rectangles of open menus, so that touches there do not reach the
controls below. Sizes are in units of 1/160 inch; 48 is a finger tip.

## 6. Speed, heat and battery

A phone that is asked for too much gets hot and then slow, minutes later. In this order:

1. `SU_RENDER_FLAG_TILE_PASS`: the scene stays in the tile memory of a phone GPU. Distortion effects are not drawn with it.
2. `su_app_pace(&pacer, 30)` or 60: an even frame rate that the device can hold, not the highest one.
3. `su_render_set_scale(renderer, 0.75f)`: the scene in fewer pixels; the HUD stays sharp.
4. ASTC textures (next section).

To decide between them at run time, look for frames that come late, not at `SuRenderStats.gpu_ms` alone: a phone lowers the
clock of its GPU until a frame just fits, so an easy scene can report nearly the whole frame time.

`su_app_device` reports the memory, the temperature state and the kind of network, to choose defaults and to react.

## 7. Assets

Cook for phones with ASTC, which nearly all of them sample directly:

```sh
asset_cook cook hero.glb hero.supak --astc
```

`--astc` takes 6x6 blocks (3.56 bits per texel) and 4x4 with two channels for normal maps; `--astc-4x4` takes 4x4 for everything. A
device without ASTC shows the same picture, unpacked in memory. See
[RENDERING_AND_ASSETS.md](RENDERING_AND_ASSETS.md#compressed-textures-for-phones) for this, skeletons and clips.

`su_app_asset_open(app, "hero.supak", &file)` gives the bytes of a packaged file without copying them, and
`su_asset_pak_open` reads them in place. Files ending in `.supak` are packaged uncompressed for that reason.

Large content can be loaded after installation with `su_http_start` (`file` and `sha256` set): an interrupted download
goes on where it stopped, and the file appears only when its content is right.

## 8. Server and accounts

Matches use `sutekh/net.h` (UDP). Everything else uses `sutekh/http.h`, which goes through the system's own HTTPS and
certificate checks. Only `https://` is accepted. The manifest needs `INTERNET`, and `ACCESS_NETWORK_STATE` for the kind of network.
Never put a key or a password into the app: everybody can unpack it. Decide purchases and rewards on the server.

## 9. Not included

- Google Play Billing, push messages, ads and Google sign-in. They are Java libraries of Google; an app that needs them
  has to add them and a small Java class of its own to the package, and `android_package.py` has no option for that yet.
- iOS.
- HTTPS on Linux (`su_http_create` reports `SU_E_UNSUPPORTED_METHOD`); a Linux game server does not need it.

## 10. What was checked

`tests/tools/test_android_package.py` packages an app from start to end when `SUTEKH_ANDROID_TOOLS` (the tools JSON) and
`SUTEKH_ANDROID_LIBS` (`arm64-v8a=FILE;x86_64=FILE`) are set, and only checks the configuration rules otherwise. The desktop build of
the demo runs offscreen in the test suite (`demo_mobile`). What has and has not been run on Android is recorded in
[IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md).
