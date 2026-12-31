# Resistance: Fall of Man — static recompilation for PC (macOS)

🌐 **English** · [Português (BR)](README.pt-BR.md)

<a href="https://recomplauncher.com/game/resistance-recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A native port of **Resistance: Fall of Man** (PS3, disc `BCUS98107`) to
**macOS/arm64**, built with static recompilation: the game's PowerPC and SPU
code is translated to C/C++ and compiled into native executables, with
graphics on Metal. It is not an emulator.

**It is playable.** The campaign has been played with a controller from York
through Grimsby, Manchester, Nottingham and Cheshire into Somerset
("A Disturbing Discovery"), at about 30 fps at first and 43–57 fps since
the draw-engine speed-ups, and every one of its 30 levels loads to gameplay.
Get the app from the
[releases page](https://github.com/erikomis/resistance-recomp/releases): you
pick your disc image and it builds the game from it ([how](#download-and-play)).

| | |
| --- | --- |
| [<img src="docs/screenshots/01-title-screen.jpg" width="420" alt="Title screen, Press the START button">](docs/screenshots/01-title-screen.jpg)<br>Title screen | [<img src="docs/screenshots/02-main-menu.jpg" width="420" alt="Main menu: Campaign, Cooperative, Multiplayer, Options">](docs/screenshots/02-main-menu.jpg)<br>Main menu |
| [<img src="docs/screenshots/03-york-river.jpg" width="420" alt="York, the river level, first person with the HUD">](docs/screenshots/03-york-river.jpg)<br>York: "A Lone Survivor" | [<img src="docs/screenshots/04-manchester-cathedral.jpg" width="420" alt="Inside Manchester cathedral, soldiers ahead">](docs/screenshots/04-manchester-cathedral.jpg)<br>Manchester: "The Cathedral" |
| [<img src="docs/screenshots/05-cathedral-leapers.jpg" width="420" alt="Leapers swarming a downed soldier on the cathedral floor">](docs/screenshots/05-cathedral-leapers.jpg)<br>Leapers in the cathedral | |

<sub>Frames from the port itself running on an Apple-silicon Mac, built from
the player's own disc, at the game's 1280×720. Resistance: Fall of Man ©
Sony Interactive Entertainment, developed by Insomniac Games; shown only to
document the port.</sub>

Built on [ps3recomp](https://github.com/sp00nznet/ps3recomp), following the
author's [inFAMOUS 2 port](https://github.com/erikomis/infamous2-recomp). See
[CREDITS.md](CREDITS.md).

> [!WARNING]
> **Alpha, not played to the end yet.** The campaign has been played into
> Somerset ("A Disturbing Discovery"); past that (Bristol onwards), the
> levels load but nobody has played them by hand.
> Apple-silicon macOS only. A controller is the tested way to play. What is
> missing is in [ROADMAP.md](ROADMAP.md).

> **This repository contains no game data, no firmware, no Sony keys and
> nothing translated from them.** Everyone generates all of that locally from
> their own legitimate copy. The decryption keys are downloaded at build time
> from RPCS3's public source code, only to decrypt your own disc. A fan
> project, not affiliated with Sony Interactive Entertainment or Insomniac
> Games.

## Project metadata

Project metadata for directories and tools lives in [`.recomp.json`](.recomp.json),
following the [recomp.board specification](https://recomp.fyi/spec). Keep it
updated when the project status, supported game version or target platforms change.

## Status

| | |
| --- | --- |
| Boot, legal screens, first-run install, title screen, menus | ✅ |
| Campaign: York, Grimsby, Manchester, Nottingham, Cheshire and Somerset, played with a DualSense | ✅ first person, HUD, enemies, dying and respawning, Save & Quit and Continue (into "A Disturbing Discovery", 2026-12-05) |
| The rest of the campaign (Bristol to the Chimeran Tower) | 🧪 every level loads to gameplay with no errors; not played by hand yet |
| Performance | ✅ about 30 fps in play, the game's target; ✅ the heavy fight in "Outgunned" went from 23–29 to about 40 fps headless (2026-11-11, the Resistance 2 port's draw-engine work), to confirm in play; 🧪 an optional 60 fps patch (~88 fps in York; the three heaviest levels now run at 44–56 fps uncapped, 2026-11-11) |
| Movies, music and sound (AC3 5.1, mixed to your output) | ✅ |
| Graphics | ✅ the world's colours, shadows, fog, water and the grass layer; ⚠️ dark speckles in some trees still to re-check |
| One window from the menus through the campaign | ✅ closing it ends the game at once |
| Controller (DualSense, DualShock 4; Xbox One/Series through SDL), rumble, DualSense adaptive triggers, fire with R2 | ✅ DualSense and rumble; 🧪 adaptive triggers and Xbox not yet tried with a physical pad |
| Keyboard and mouse (remappable) | 🧪 mapped, not play-tested |
| In-game menu (F1 / Cmd+, / L3+R3): image, audio, controls, performance HUD, Quit game | 🧪 new in v0.3.0, checked headless through the menus and into gameplay; waiting for a windowed session |
| Offline split-screen (co-op and versus) | ✅ the co-op campaign starts and plays in two viewports (its opening movie stalled before v0.4.7) |
| Saves, Continue from a checkpoint | ✅ |
| Game update v1.7 for the campaign | ✅ when you have the update's files; the menus stay 01.00 |
| The app: one-click install from your disc, rebuild, play, settings, saves | ✅ |
| Online multiplayer | 🚧 through [PS Rewired](https://psrewired.com), a community server that lists the game ([plan](ROADMAP.md#online-multiplayer-through-ps-rewired-future)): Online Game reaches PS Rewired's lobby with the v1.7 menus (2026-11-11): the game list, creating a game; a full match and a "Play online" button in the app are next |
| Android (arm64, Vulkan) | 🧪 **experimental, just started** (2026-12-12): menus, movies and campaign gameplay with a DualSense on one tablet (Adreno 825); about 29–30 fps in campaign levels at 720p (2026-12-31: level 52 29.8 mean, min 24; level 41 29.4) with short dips in heavy camera turns; a rare physics hang still under watch; no APK, build it yourself ([below](#android-experimental)) |
| Linux and Windows | ⏳ not supported (a Windows launcher preview exists; the game itself builds only on macOS) |

The full table, with what each fix was, is in
[docs/TECHNICAL.md](docs/TECHNICAL.md#status). Next steps in
[ROADMAP.md](ROADMAP.md).

## Download and play

You need an Apple-silicon Mac, your own **Resistance: Fall of Man** disc
(`BCUS98107`, US) dumped to an `.iso` image, an internet connection the first
time and about 4 GB free.

1. Download the `.dmg` from the
   [releases page](https://github.com/erikomis/resistance-recomp/releases)
   and drag the app to Applications. It is not notarized: open it once, then
   System Settings > Privacy & Security > **Open Anyway** (on macOS 15 and
   later, right-click > Open no longer does it). Launchers before 0.4.8 were
   signed in a way macOS 27 calls "damaged": use 0.4.8 or later.
2. Open it and press **Install the game**, then choose your `.iso`. If your
   Mac does not have Apple's Command Line Tools yet, macOS asks to install
   them (one click); the app waits and goes on by itself.
3. The app does the rest on its own, with one progress bar: it downloads the
   port's sources, the build tools (no Homebrew) and the decryption keys,
   decrypts your disc's two executables and builds the game. About 7 minutes
   on a recent Mac, up to 30 on a slower one. If something fails it says why
   in plain words, and pressing the button again continues where it stopped.
4. Press **Play**. On the very first boot press START twice: the legal
   screen, then the game's one-time "initial setup" install.

The release ships no game files: the app builds the game on your Mac from
your disc. The campaign runs the disc's 01.00 unless you also have the game's
v1.7 update files ([how](docs/TECHNICAL.md#the-v17-campaign)).

## The app

[`launcher/`](launcher/README.md) is a desktop app (Tauri) that does all of
this without a terminal: Home (your disc's art, PLAY, quick settings, last
save, status), Graphics, Performance, Game, Controls and Advanced.

- **Install the game** with one button, and **rebuild** after an update.
- **Updates itself** (from v0.3.0): the Updates card on Home offers
  **Download and install**, then **Restart to finish** (signed and checked),
  and afterwards **Rebuild the game**. The same card says when the port has
  new sources: **Get the new sources**, then **Rebuild the game**, is how a
  fix reaches a game you already installed (saves and settings stay).
  v0.2.2 and older have no updater: install v0.3.0 by hand once.
- **Graphics:** window, fullscreen or borderless, vsync, filters (FXAA,
  SMAA, sharpening), MetalFX, texture packs, the 60 fps and field-of-view
  options.
- **Controls:** remap keyboard, mouse and controller, rumble; **audio**
  volume, mute and output device.
- **Saves:** list, back up, restore, import/export, `.zip`.
- **Debug mode:** play normally while the game logs what goes wrong;
  **Capture this frame**, then **Analyse** and **Create .zip** for a report.
  Plus a game log viewer.
- **Play shortcut** on the Desktop and **Add to Steam** (Big Picture with
  the controller).
- **Play online** (from v0.4.0): online multiplayer on the community's
  [PS Rewired](https://psrewired.com) servers with the online ID you type on
  Home, in a folder of its own (your saves are not touched), never at 60 fps
  (their rules), reaching only their servers. The first time the game
  downloads its v1.7 update and Home offers **Prepare the online menus**
  (details in [launcher/README.md](launcher/README.md#play-online-ps-rewired)).
  In [RecompLauncher](https://recomplauncher.com) online play is its own
  tile, **Resistance: Fall of Man — Online (PS Rewired)**: type your online
  ID once in the Resistance Launcher window (the tile opens it when there is
  none), then press Play on the tile. The first time, choose Multiplayer >
  Online Game so the game downloads its update; the next start builds the
  online menus by itself (a few minutes) and goes online
  ([details](launcher/README.md#recomplauncher)).

**In the game,** F1 (fn+F1), Insert, Cmd+, or L3+R3 opens the **in-game
menu** (from the inFAMOUS 2 port): image (gamma, sharpening, FXAA/SMAA,
vibrance, contrast, vignette, film grain, MetalFX, vsync, display mode,
internal resolution), audio volume, controls (live remapping of keyboard,
mouse and controller, vibration, mouse), a performance HUD (fps, frame time,
CPU and GPU) and **Quit game**, which never ends the game in the middle of a
save. What you change is kept for the next start. Details in
[docs/TECHNICAL.md](docs/TECHNICAL.md#in-game-menu).

| | |
| --- | --- |
| [<img src="launcher/docs/screenshots/home.en.png" width="420" alt="Launcher Home">](launcher/docs/screenshots/home.en.png) | [<img src="launcher/docs/screenshots/graphics.png" width="420" alt="Launcher Graphics page">](launcher/docs/screenshots/graphics.png) |

## Playing with a PS5 controller (DualSense)

The DualSense is the controller the campaign has been played with. Plug it in
with a USB-C cable, or pair it over Bluetooth (System Settings > Bluetooth;
hold PS and Create until the light bar blinks). The game picks it up at any
time, even in the middle of a level, and when a Bluetooth controller drops
off and comes back it takes the same player slot again.

> [!WARNING]
> **Quit Steam while you play.** With Steam Input on, Steam takes over the
> DualSense and rewrites what the game sends it: the adaptive triggers and the
> light bar do nothing (vibration still works). Quit Steam, or turn off
> PlayStation controller support in Steam > Settings > Controller. The game's
> log says so when Steam is running.

**The buttons** are the PS3 pad's, in the same places: Create is SELECT (the
journal), Options is START (pause). The **modern layout** (Controls, beside
"Fire with R2") moves firing to R2 and zoom to L2, like recent shooters, and
Restore defaults brings the original back. Every button can be remapped on the
Controls page.

What the DualSense adds (Controls > Vibration, unless said otherwise):

| | |
| --- | --- |
| **Adaptive triggers** | R2 has a gun's trigger click: it fires at the click, about half way (`PS3_PAD_FIRE_AT` moves it), and buzzes while you shoot; L2 has a light resistance. |
| **Vibration** | Strength from 0 to 200% (above 100% strengthens the weak rumbles). |
| **Light bar** | The series' orange by default, or red, blue, white, purple, off; it glows red when you take hits and with explosions (can be switched off). |
| **Player lights** | Show which player the controller is. |
| **Gyro aim** | Off, Low, Medium or High. Turn and tilt the controller to fine-tune your aim while zoomed in (R3, or L2 in the modern layout); "Always on" uses it all the time. The right stick keeps working. |
| **Mute button** | Turns the game's sound off and on; the button's own light shows it is muted, and a notice says so on screen (`PS3_PAD_MUTE_BUTTON=0` turns this off). |
| **Touchpad click** | Opens and closes the in-game menu, like L3+R3 (`PS3_PAD_TOUCHPAD_MENU=0` turns this off). |
| **Battery** | When the battery gets low, and again when it is almost empty, a notice says so on screen (`PS3_PAD_BATTERY=0` turns this off). |
| **Sound through the controller** | With the USB cable the DualSense is a sound output: pick "DualSense Wireless Controller" under Game > Audio output to hear the game on its speaker or the headphones plugged into it. |

The mute button and the touchpad do the above only while you have not given
them another job on the Controls page. A DualShock 4 gets the vibration, the
light bar and gyro aim; an Xbox controller gets the vibration.

## Known problems

- **Frame drops in "Outgunned"** (Manchester): the big outdoor fight (about
  2,500 draws a frame) ran at 13–15 fps in play. Fixed in code on 2026-11-11
  with the Resistance 2 port's draw-engine work: measured headless at the
  same spot, 23–29 fps before, about 40 after. The RSX thread had spent 39%
  of its time waiting for the GPU (the shadow maps were read back to the CPU
  every frame). Still to confirm in play. Already installed? Home > Updates >
  **Get the new sources**, then **Rebuild the game**.
- **Grass disappearing or flickering** in some places: the draw engine's
  render-target table filled up in heavy scenes and evicted targets that were
  still in use, which loses what the GPU drew in them. It now has 512 slots
  (it had 64, then 128; `PS3RECOMP_ENG_SURFACE_SLOTS` changes it). Still to
  confirm in play that the grass stays.
- **Tall grass drawn as solid cards** in Somerset (2026-12-05): seen from a
  distance, some clumps of the tall grass show as opaque rectangles (the
  texture's background colour around the blades); up close they look right.
  Being looked into: it is not alpha-to-coverage (the game never turns it on)
  and not the alpha-test comparison; the next step is a capture of the frame.
- **Heavy levels:** "The Cathedral", "No Way Out" and "Ice and Iron" are the
  slowest. With the Resistance 2 draw-engine work they went from about 25 fps
  uncapped to 47, 44 and 56 (headless, 2026-11-11): 30 fps with room to
  spare, but not a steady 60 with the 60 fps option.
- **Dark speckles** in some trees: the grass layer was fixed on 2026-11-06;
  the trees are still to re-check.
- **The menus are 01.00 offline:** the v1.7 menus now build too
  (`tools/v17/regen_eboot_v17.sh`, from the update the game downloads online)
  and are what online play runs; the app does not start them yet.
- **Rare hangs:** about 1 test run in 10 froze (3 in about 25, 2026-11-11).
  The SPU job manager stops taking jobs and the game says so in the log
  ("Physics SPU Collision Timed Out!", "WwsJobDelay timed out"); two
  10-minute runs of "No Way Out" right after were clean, so the cause is not
  found yet. The game now writes a **hang report** into its log after 30 s
  without a frame (every thread and SPU, and where each one waits). If it
  happens to you, send the log (Debug mode > Create .zip, or `last.log`).
- **Keyboard and mouse, an Xbox pad, the DualSense's adaptive triggers:**
  implemented, not play-tested (rumble on a DualSense is).
- **Online multiplayer** on the community server
  [PS Rewired](https://psrewired.com) (the app's Play online, or RecompLauncher's Online tile): login, the
  lobby, the game list and creating a game work; a full match with other
  players and voice chat are not tested yet. Offline split-screen works.

## Work in progress

What is being worked on now (details in [ROADMAP.md](ROADMAP.md)):

- **Playing the whole campaign:** played into Somerset ("A Disturbing
  Discovery"); next is Bristol.
- **Speed in the heavy scenes:** the Resistance 2 port's draw-engine work is
  in (about +40% in "Outgunned"); what limits now is the CPU decoding the
  command stream and preparing draws on the RSX thread.
- **The grass** that disappears or flickers: to confirm with the larger
  render-target table.
- **The rare hang** where the SPU job manager stops: the hang report is in
  the game to catch it.
- **The snow lighting** in "Ice and Iron".
- **Android (experimental):** fixing the Vulkan rendering glitches and the
  frame rate, and verifying the physics-hang fix ([details](#android-experimental)).
- **Pull requests to [ps3recomp](https://github.com/sp00nznet/ps3recomp)**
  for the toolkit fixes made here.

## Building from source

The app does all of this for you. To do it by hand you need the Xcode
Command Line Tools (`xcode-select --install`) and your disc mounted:

```sh
git clone https://github.com/erikomis/resistance-recomp.git
cd resistance-recomp
PS3_VFS_ROOT=/Volumes/<your disc> tools/install.sh
tools/play.sh
```

`tools/install.sh` puts the build tools in `~/Library/Application
Support/resistance-recomp/deps` (no Homebrew), sets up the toolkit, decrypts,
lifts and builds; run it again and it continues where it stopped. Every step,
the v1.7 campaign and the environment variables are in
[docs/TECHNICAL.md](docs/TECHNICAL.md#building-from-source).

## Android (experimental)

> [!WARNING]
> **Experimental and just starting, with bugs.** It runs on one tablet so
> far (Snapdragon 8s Gen 4 / Adreno 825, Android 16): title screen, menus,
> movies, the campaign with a DualSense paired to the tablet, saves. Open:
> rendering glitches on Vulkan (white silhouettes and a rock mosaic now have
> Adreno workarounds, not yet checked on every level), under 30 fps in heavy
> gameplay, a physics hang whose fix is being verified, touch controls new and
> barely tested. No APK is published: the APK is the game's own code, so it
> is made on your Mac from your disc.

The same code the Mac build lifts from your disc, compiled for arm64 Android
with the toolkit's Vulkan backend (from the author's
[PES 2013 port](https://github.com/erikomis/pes2013-recomp)).

**With the launcher (launcher 0.5.0 or newer):** install the game on the Mac
first (Home > Install the game), then Advanced > Install / rebuild >
**Android**: accept the Android SDK License Agreement, **Build the APK** (the
first time it downloads the Android toolchain, about 2 GB, every file checked
against its SHA-256, and compiles for a long while), connect the device with
USB debugging on, **Install on the device**, then **Copy the game to the
device** (your decrypted executables and the disc, about 18 GB) and, if you
want your Mac progress there, **Copy the saves from the Mac**.

**From a terminal**, the same steps:

```sh
tools/install.sh                                     # the Mac install, if not done
RES_ANDROID_SDK_LICENSE=accept tools/android_apk.sh build   # -> build/android/resistance.apk
tools/android_apk.sh install                         # adb install
tools/android_apk.sh push-game                       # executables and disc, over adb
tools/android_apk.sh push-saves                      # optional: replaces the device's saves
```

With your own Android SDK, NDK, SDL2/glslang sources and FFmpeg for Android,
the lower-level scripts it calls also work on their own:

```sh
export ANDROID_HOME=<Android SDK> ANDROID_NDK=<NDK r30>
export RES_ANDROID_SRC=<SDL2 and glslang sources> RES_FFMPEG=<FFmpeg for Android>
android/build.sh eboot && android/build.sh game
android/package_apk.sh --install
android/push_data.sh      # your decrypted executables, saves and disc, over adb
```

Everything done for Android, file by file, is in
[docs/TECHNICAL.md](docs/TECHNICAL.md#android-experimental); status and next
steps in [ROADMAP.md](ROADMAP.md#android-experimental).

## Fixes made here

The toolkit changes are in
[`patches/ps3recomp-a6d76c8-resistance.patch`](patches/ps3recomp-a6d76c8-resistance.patch),
applied by `tools/setup_toolkit.sh`. The ones that got the game going:

- **Gameplay at all:** the WWS job manager's policy module and SPURS
  scheduling, raw SPUs, per-thread callback stacks (the post-intro hang).
- **The blue world:** the RSX's 28-bit vertex-offset wrap.
- **Respawning in the sky:** a raw-SPU stop the runtime dropped.
- **Continue froze:** a raw-SPU parameter area that changes per checkpoint.
- **Grimsby froze, Location Select quit the game:** the system cache path,
  and Lua's `setjmp`/`longjmp` (a new lifter option).
- **Silent movies:** AC3 5.1 through FFmpeg.
- **Speed:** a vertex cache (5.9 to 14 fps in York), depth resolved on the
  GPU, and the Resistance 2 port's draw-engine work: depth and blits copied
  on the GPU instead of read back, plus a fix of our own for the small
  render targets the game makes every frame ("Outgunned" 23–29 to about
  40 fps).
- **Memory:** small render passes get depth targets of their own size
  instead of the canvas's: about 2 GB less GPU memory.
- **Co-op stopped after the opening movie:** the video decoder held
  pictures back after a pause (v0.4.7).
- **Installing on a new Mac:** the app signed as a whole bundle for
  macOS 27, disc images found when the volume mounts late, the build on
  Python 3.10 or newer (launcher 0.4.8–0.4.10).
- **Closing the window ends the game, Xbox pads:** a clean quit that waits
  for a save in progress; Xbox One/Series pads read as HID pads, not through
  MFi.
- **Fog, water, shadows, split-screen, the grass layer:** the window origin,
  depth compares, surface eviction, scissored clears, the alpha test.
- **From other ports:** fixes from the
  [inFAMOUS 2 port](https://github.com/erikomis/infamous2-recomp), the
  Resistance 2 port and Psyykosis's
  [Windows port of this game](https://github.com/Psyykosis/Resistance-Fall-of-Man-Recomp)
  (credits in [CREDITS.md](CREDITS.md)).
- **Given back upstream:** pull requests to ps3recomp (scissored clears, the
  polygon offset, invariant positions, `cellSysconf`, the pad sensor mode and
  more; see [ROADMAP.md](ROADMAP.md#giving-back)).

## Layout

| Path | What it is |
| --- | --- |
| [`port/`](port/) | The game-specific code: boot, exitspawn, the optional game patches, SPU registration |
| [`patches/`](patches/) | The toolkit patch |
| [`android/`](android/) | The experimental Android build and app (scripts, manifest, activities, on-screen pad) |
| [`tools/`](tools/) | Install, rebuild, decrypt, play and capture scripts |
| [`launcher/`](launcher/) | The app |
| [`docs/`](docs/) | Technical notes and screenshots |

## License

The port's own code is MIT ([LICENSE](LICENSE)); ps3recomp keeps its own
licence. Resistance: Fall of Man belongs to Sony Interactive Entertainment;
no part of the game is included.
