# Issue 191 scalable HUD fonts

Implemented on base `a7628f273d91ce95adb2a073966dfcc44777f94d`. The cooker produces validated SUF1 R8 HUD assets in
`.supak`. Runtime layout and emission borrow the metrics and write into caller-owned HUD storage. The existing
texture path consumes the expanded atlas.

## Validation

```sh
python3 tools/bootstrap_vulkan_headers.py
python3 tools/bootstrap_asset_deps.py
cmake -S . -B build-hud-font -DSUTEKH_WERROR=ON
cmake --build build-hud-font -j 2
cmake --build build-hud-font -j 2 --target test_render_hud
ctest --test-dir build-hud-font -j 2 -R '^(hud_font|render_.*|asset_.*|haze_math|point_lights_math|particles)$' --output-on-failure
cmake -S . -B build-hud-font-sanitize -DCMAKE_C_COMPILER=clang -DSUTEKH_SANITIZE=address,undefined -DSUTEKH_WERROR=ON
cmake --build build-hud-font-sanitize -j 2 --target test_hud_font test_render_hud
ctest --test-dir build-hud-font-sanitize -R '^(hud_font|render_hud)$' --output-on-failure
python3 tools/cook_hud_font.py /usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf build-hud-font/test-dejavu.supak --name test/dejavu --size 32
build-hud-font/test_render_hud --font-pack build-hud-font/test-dejavu.supak test/dejavu
python3 tools/cook_hud_font.py /usr/share/fonts/nerd-fonts/Hermit/HurmitNerdFontPropo-LightItalic.otf build-hud-font/test-hermit.supak --name test/hermit --size 32
build-hud-font/test_render_hud --font-pack build-hud-font/test-hermit.supak test/hermit
python3 tools/validate_pack.py
python3 tools/check_repository_license.py
PYTHONDONTWRITEBYTECODE=1 python3 -X cpu_count=2 tests/consumer/check_consumer.py --build /home/levy/optane-tmp/sutekh-consumer-940a3mug
git diff --check
```

- GCC 16.2.1 C17 strict build and 24/24 renderer and asset tests passed. Broker job 2 repeated the same 24 tests
  successfully with explicit PATH. The font unit test made 46 checks, including zero intercepted allocation calls.
  The default HUD offscreen test made 250 checks.
- Clang 22.1.8 ASan/UBSan passed 2/2 targeted tests. New public font structs passed a C17 `-Wpadded -Werror`
  syntax and size check with pre-existing renderer-header padding diagnostics scoped away.
- Both local fonts cooked with Pillow 12.3.0, fontTools 4.62.1, FreeType 2.14.3 and RAQM 0.10.1. The Intel Arc A770
  offscreen smoke tests each passed 356 checks, including per-glyph descender and German character checks at
  density 1 and 2.
- Spec pack and license checks passed. Consumer integration passed all checks including 2/2 runtime tests. The
  initial overlapping consumer run observed a Python cache write from CTest. The consumer rerun passed.
- Unrun locally are Windows/MSVC, validation-layer diagnostics (layer unavailable), and SDL window tests (headers
  absent). The unrelated full test sweep was stopped when the first broker job lacked PATH for Python tests.
  Shader source was untouched and shader freshness passed in the renderer suite.

## Evidence and next work

The Linux implementation has no outstanding blocker. GitHub CI will check the pushed stack. Local input fonts and
cooked packs are excluded from the patch.

| Local artifact | SHA-256 |
| --- | --- |
| DejaVu Sans TTF input | `f0d9a390aa7cf43999a2fd1502a47c381bc7809ab5fac6937f0f6dd6524096cd` |
| Hurmit Light Italic OTF input | `ac6eb4dfdee11e49c2c6c807afd3693f3e8ef4c9c5553c4d610c7eb3e2b36e9d` |
| build-hud-font/test-dejavu.supak | `ce76f8891ff6a513fa0c471fc50dc377b1314d99304580f76e736b8e76c2252e` |
| build-hud-font/test-hermit.supak | `795e1bcb143442bf3f5273eb9851b1eef305a842c271d35db65c2c44b6e293b2` |
| build-hud-font/test_hud_font | `fe35a03728b007abab24289f9a143d79f5ca902b0d510d0cfeb369c95a72bcbd` |
| build-hud-font/test_render_hud | `3e2fefb77611f6f0af3a5657434be62e80e7cb7f0c53bdf4c348a5311a26ae28` |
| build-hud-font/broker/logs/job-2.log | `d51981656211acb3b4fc8c3b9664df910e655f57f3604f61968cae544c7c0157` |

Modified source SHA-256 values are listed in path order.

```text
e141eb4ca1ab24bdcfe841341a252a838733f2be7346f39ae143833eacdb94e4  cmake/SutekhPresentation.cmake
89d0ed4200a21f1bc1188580d436c588ac4a8cbb499600b8800987d7ce23d1e5  docs/BACKENDS_AND_DEPENDENCIES.md
40ea1d521faf15cd8881819ca715a9931771a4eaadf5610b888d3ad49b1ce28f  docs/HUD_FONTS.md
7753570491c1e8b605e72924dca5221a5bd21a4f553ee52ceecbbedfb3ec6235  examples/asset/asset_cook.c
4483374e8390ffdf397091457bf6cd2c5d4c02c35094f57129b6ae54aea45137  include/sutekh/asset.h
970b2538fa7c699fbd1f8de91fee9abb69c0d5f39e20fa828e37a36d41c09d4b  include/sutekh/hud_font.h
aca109c8aad2be39a7fb50f4aaa1816635fc0e94afc9f6ebdb9f6a07b9a85262  src/asset/su_asset_pak.c
9b5df6d35528e88ea33d1b9dc1a6d000516688deb8457dc0aa8835019a542950  src/render/su_hud_font.c
0b7336a088109eca99cf321d48dad9af2ae8e10a3113113b7782a8fc832e7f60  tests/render/hud_font_fixture.h
93f669c64424df233afc075d55a76c0eb81732b17336e2dcba27a37be55d785e  tests/render/test_hud_font.c
2ba0672e78c46f5191822158461f0d774c8fde8be25931dd61537b7e12430011  tests/render/test_render_hud.c
d08e351668073186cadec4e7f85e6c129bd6255e3ad6a91f5531fb5de1db82f2  tools/cook_hud_font.py
```
