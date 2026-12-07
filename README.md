# GD Skin Studio

**Skin Studio** is a Geode mod for Geometry Dash, for Android (bundled in a
launcher forked from the open-source Geode launcher) and for PC (Steam).

- **Every icon unlocked**: all cubes, ships, balls, UFOs, waves, robots,
  spiders, swings, jetpacks, trails, death effects, ship fires and colours can
  be picked in the icon kit. Nothing is written to your save; turn the
  "Unlock every icon and colour" setting off and you're back to your real unlocks.
- **Photo icons**: in the icon kit, tap **Photos**, pick a gamemode tab, then
  **Import Photo**. Zoom, move, rotate, flip, pick a shape and an outline,
  name it and save. Your photo replaces that gamemode's icon in levels, the
  editor and the icon kit preview, for every gamemode (cube, ship, ball, UFO,
  wave, robot, spider, swing, jetpack). Robots and spiders are hidden and the
  photo stands in for them, animated: a Gamemode or Base icon photo is cut
  into one piece per body part, each outlined, and every piece moves with
  GD's own running and jumping animation; a photo of any other shape bobs and
  tilts with the head.
- **Shapes**: the default, **Gamemode**, cuts the photo to the exact outline,
  pixel for pixel, of the icon you have equipped for the gamemode it's showing
  as (traced off screen from the game's own sprites, holes included), so one
  photo on several gamemodes still tells you which one you're in. If an icon
  can't be traced it falls back to a plain shape for that gamemode. **Base
  icon** does the same with each gamemode's first (default) icon instead of the
  one you have equipped. **Any icon** lets you pick any icon in the game (a
  tab per gamemode, every icon on pages) and cuts the photo to its exact
  outline. **Drawn** is a shape you paint yourself over the photo (draw,
  erase, brush size, undo, clear, fill, invert); the last shape you drew is
  kept for next time. Or pick a fixed shape: rounded, square, circle, arrow,
  ship, UFO, diamond, capsule, robot, spider, hexagon, star or heart.
  Photo icons only show on your screen; other players see your normal icon.

It uses your own Geometry Dash install: on Android the Play Store game
(version 2.2081, Geode v5), on PC the Steam game (version 2.2091, Geode v6).
The game itself is not included or modified.

## PC (Steam)
1. Install Geode for your Steam Geometry Dash (https://geode-sdk.org).
2. Download `william.gd-skin-studio.geode` from the newest release:
   `https://github.com/<owner>/<repo>/releases/latest/download/william.gd-skin-studio.geode`
3. Put it in `Geometry Dash\geode\mods` (in Steam: right-click Geometry Dash >
   Manage > Browse local files), then start the game.

The PC build is the same source compiled against Geode v6.1.0 for GD 2.2091
(`pc` job in the workflow; `src/compat.hpp` covers the v5/v6 differences).

## Get the APK
Every push to `main` builds the APK and the PC mod on GitHub Actions (~10 min)
and publishes both as a release named `build-<number>`. Newest APK:
`https://github.com/<owner>/<repo>/releases/latest/download/gd-skin-studio.apk`

## Install on BlueStacks
Drag `gd-skin-studio.apk` onto the BlueStacks window (or use "Install APK"
in the side bar). Open **GD Skin Studio**; the first launch downloads the Geode
loader, then press Play. Use a 64-bit BlueStacks instance (Pie64 / Android 11).

To use photos from your PC, first copy them into BlueStacks with the Media
Manager (or drag them onto the window), then pick them with **Import Photo**.

It installs next to normal Geode and GD AI Learner, with its own separate mods
folder and settings.

## Layout
- `mod/`: the Skin Studio mod (C++; Geode SDK 5.11.2 for Android, 6.1.0 for PC).
  - `src/unlock.cpp`: unlock-all hooks.
  - `src/image.cpp`: photo decoding, crop/zoom/rotate, shape mask and outline (stb_image).
  - `src/photos.cpp`: saved photo icons (PNGs in the mod's save folder) and gamemode assignments.
  - `src/silhouette.cpp`: traces the exact outline of an icon (drawn into a render texture and read back),
    and of each robot and spider part on its own, with the pose it was traced in.
  - `src/apply.cpp`: draws photos on your player and the icon kit preview.
  - `src/ui.cpp`: the Photos button, photo manager and editor.
- `app/`: the Android launcher. Changes from upstream: app name, package id
  `com.william.gdskinstudio`, colours, the bundled mod is installed on every
  launch (`installBundledMods` in `GeometryDashActivity.kt`), and launcher
  self-updates are disabled so it never gets replaced by stock Geode.

Licensed under the upstream launcher's license (LICENSE.txt). stb is public domain.
