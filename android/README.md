# Loons Recomp for Android

An arm64 build of the same port, for Android 11 and later (Vulkan). The
game's code is not in this repository: it is generated from your own disc
on the desktop (`BUILDING.md`), and this project compiles that `gen/`
folder into the app.

## Building

1. On the desktop checkout, run `tools/recomp.py` on your `default.xbe`
   (`BUILDING.md`), so that `gen/` exists.
2. Copy `local.properties.example` to `local.properties` here and set
   `sdk.dir` (Android Studio writes it when it opens the project) and
   `loons.desktopDir`, the desktop checkout. Both stay uncommitted.
3. Install, from the SDK manager: Android SDK Platform 35, Build-Tools 35,
   NDK 28.2.13676358 and CMake 3.31.6.
4. `./gradlew assembleRelease` (or Build > Generate APKs in Android
   Studio). The APK is in `app/build/outputs/apk/release/`. Without
   `keystore.properties` (see `keystore.properties.example`) it is
   unsigned: sign it with your own key, or build `debug` to try it, though
   unoptimised recompiled code is far too slow to play.

Release builds use the `release` type even from Android Studio: build that
one.

## Playing

On first start the launcher asks for the game: choose your disc image
(`.iso`) or the extracted folder (`default.xbe` with `StartUp`). Nothing
from the game is in the app.

- Touch controls appear when no controller is connected; they are labelled
  as the Xbox pad (A, B, X, Y, L, R, Black, Start). MENU opens the
  options.
- A controller works as on the PC; local multiplayer takes up to four.
- Advanced > GPU driver takes a custom Vulkan driver, such as a Turnip
  release zip as it comes or a `.so` (Adreno, through libadrenotools). A
  start that crashes with it falls back to the phone's driver.
- Lossless Scaling's frame generation (Advanced > Frame gen, LS 2x-4x)
  with your own `Lossless.dll` (Advanced > Lossless.dll, copied into the
  app). Heavy on phone GPUs: Orta measured 40-68 ms a frame at 1080p on
  an Adreno 740 with the stock driver; try Turnip and Performance mode.
- The log, for reports: long-press the app's icon, Share log.
