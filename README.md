# TTYDRecomp

[![release](https://img.shields.io/github/v/release/gminustwo/ttydrecomp?filter=v%2A&sort=semver&display_name=tag&label=release&color=orange)](https://github.com/gminustwo/ttydrecomp/releases/latest)
[![downloads](https://img.shields.io/github/downloads/gminustwo/ttydrecomp/total?label=downloads&color=brightgreen)](https://github.com/gminustwo/ttydrecomp/releases)
[![Discord](https://img.shields.io/discord/1578498908102066188?label=Discord&logo=discord&logoColor=white&color=5865F2)](https://discord.gg/RKHtppyDE9)
[![Buy Me a Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-support-FFDD00?logo=buymeacoffee&logoColor=black)](https://buymeacoffee.com/rengar)

**TTYDRecomp** runs *Paper Mario: The Thousand-Year Door* (Nintendo Switch, 2024) natively on Windows, Linux
(including the Steam Deck) and macOS on Apple Silicon. The game's code is statically recompiled; its graphics run on
Vulkan.

Chat and news: the project's Discord server, https://discord.gg/RKHtppyDE9 (also **DISCORD** on the start
screen; bug reports go on [Issues](https://github.com/gminustwo/ttydrecomp/issues), below, and feature requests on
[Discussions](https://github.com/gminustwo/ttydrecomp/discussions/categories/feature-requests)).
To support the project: [Buy Me a Coffee](https://buymeacoffee.com/rengar) (also **BUY ME A COFFEE** on the start
screen).

> [!NOTE]
> **No game files are included.** You need your own copy of Paper Mario: The Thousand-Year Door for Nintendo Switch,
> version **1.0.1** (the game with its update), dumped from your own console. Nothing from the game is in this
> repository or in the release downloads; the game is recompiled on your PC from your files the first time you set
> it up.

> [!IMPORTANT]
> **Bug reports:**
>
> Use the **Bug report** form on [Issues](https://github.com/gminustwo/ttydrecomp/issues/new/choose) and attach the
> log of the play session where the problem happened. Each start of TTYDRecomp writes a new log in `user/logs/`,
> named by the date and time it started. [Reporting a problem](#reporting-a-problem) says where it is.

TTYDRecomp is in its early days, and the work goes on. Download it from
[Releases](https://github.com/gminustwo/ttydrecomp/releases/latest): `TTYDRecomp-<version>-windows.zip`,
`TTYDRecomp-<version>-linux-x86_64.AppImage` or `TTYDRecomp-<version>-macOS.dmg`.

## Features

- 30 fps (the game's own), 60 fps (Fl4sh's 60 FPS mod, built in: the game itself runs at 60 frames a second at its
  normal speed), or 90, 120 and 144 fps for fast displays (F1 menu, Video tab: Frame rate)
- The game's own resolution raised (Fl4sh's resolution mods, built in: 720p, 1080p, 1440p, 3440x1440 or 4K), plus an
  internal resolution that scales the whole picture, its 3D drawn at full size instead of the Switch's stretched
  1600x900, with finer lighting (an option), scaling filters, anti-aliasing (on Windows also AMD FSR 3 / 4, which scales
  the 3D alone: menus and text stay sharp), V-Sync choices and a Gamma setting
- HDR, on a display with HDR turned on: lamps, stage lights and sparkles go past white, up to the display's peak, with
  settings for peak brightness, paper white, HUD brightness and wider colors (F1 menu, Video tab)
- Any aspect ratio: on a screen wider than 16:9 (21:9, 32:9) the world fills it at the sides, and on a taller one
  (the Steam Deck's 16:10) above and below, instead of black bars. The HUD keeps its proportions with its corner
  pieces out at the screen's edges, or is stretched with the picture if you prefer; the pause screen can stretch or
  stay in the middle. Original 16:9 is an option
- Fl4sh's other mods as switches, no files to install: Level of Detail (no pop-in), the game's color filter and
  sharpening filter off, Faster Text, Easy Superguard, and 999 of everything (Cheats tab)
- Hold Y to run faster, 1.5 or 2 times Mario's speed (Gameplay tab, off by default)
- Every story scene skippable (F1 menu, Gameplay tab: Skip cutscenes, on by default): the game skips some scenes
  itself with +; in the rest, its own Skip prompt now comes up a moment in, and + runs the scene to its end out of
  sight - the screen covered and the sound off for the few seconds it takes - so the story carries on where the scene
  leaves it. The whole opening, from the storybook to Rogueport's harbor, goes in one skip; + again stops a skip
- The game's button prompts drawn for your controller - Xbox, PlayStation or keyboard - in the game's own style
- Shaders built on the start screen before the game starts, so nothing hitches the first time it's drawn
- Emulator mods (F1 menu, Mods tab): game file (RomFS) mods made for Ryujinx / yuzu or a modded Switch
- Save import: the start screen lists the saves of this game that Switch emulators keep on this computer
- Achievements (F1 menu, Achievements tab; off until you turn them on), 102 so far: the story's milestones - each
  chapter's boss and Crystal Star, Doopliss the first time, the partners joining and reaching Super and Ultra Rank, the
  boots, hammers and curses, levels 10, 20 and 30, all 100 Star Pieces, 50 nights at inns, 15 Power Bounce jumps in a
  row - side quests (the Trouble Center, the Pit of 100 Trials, shop points, Jabble, 8-bit Mario, Grifty's and Wonky's
  tales, the Super Luigi books, the L and W Emblems), the Journal's logs (badges, Tattles, recipes) and battles (bosses
  beaten a certain way, Gus, the Glitz Pit's champion and surprise guest, the Atomic Boo, an Amazy Dayzee) - earned as
  they happen in play, with a popup, and kept in `achievements.txt` next to the `save` folder. They follow
  RetroAchievements' set for the GameCube game (by LogicalFallacy and Pie345), in our own words; what a file already
  holds when it's loaded doesn't count, cheats don't stop them. Popups can be turned off on their own (still earned). More of the set to come
- RetroAchievements (Achievements tab): log in with your retroachievements.org account (or from your phone, with a QR
  code) and the achievements you earn go to it, to that GameCube set, in Casual mode (RetroAchievements lets ports use
  their sets that way). Ones earned before logging in, or offline, go when the server can be reached. While you're
  logged in, the tab and the popups show the set's own names and descriptions. Only a login token is kept, in
  `retroachievements.txt` next to the `save` folder, not your password
- Discord status: your Discord profile shows where Mario is, the story's chapter and how long you've played, while the
  Discord app is running on the same computer (F1 menu, Gameplay tab: Discord status; on by default)
- A start screen that sets the game up from your own files and checks for updates, installing them in place
- Report a bug from inside TTYDRecomp (F1 menu: Report a bug): your answers and the log go to
  [Issues](https://github.com/gminustwo/ttydrecomp/issues) under your own GitHub account
- Portable: the game files, saves, settings and logs stay in TTYDRecomp's own folder

## Requirements

- **Windows:** Windows 10 or 11, 64-bit
- **Linux:** a 64-bit x86 distribution with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36, Arch, SteamOS on
  the Steam Deck, ...)
- **macOS:** a Mac with Apple Silicon (M1 or newer) and macOS 15 or newer (the graphics run on MoltenVK, bundled)
- A graphics card with a Vulkan driver (any current NVIDIA, AMD or Intel driver; on Linux, Mesa's RADV / ANV or
  NVIDIA's). A 64-bit x86 CPU with SSE4.2; AVX2 (2013 or newer) runs the game code faster
- 8 GB of RAM (16 GB recommended), and about 6 GB of disk once set up (the game files and the recompiled game)
- Your own Paper Mario: The Thousand-Year Door game files, version 1.0.1, **extracted**: a folder holding `exefs` and
  `romfs`, with the update applied (extract both from your own dump with your usual Switch tools), or a `.nup` package
  of your dump. TTYDRecomp never asks for keys.

## Getting started

### Windows

1. Download `TTYDRecomp-<version>-windows.zip` from [Releases](https://github.com/gminustwo/ttydrecomp/releases) and
   extract it somewhere you can write to (Documents or a games folder - not Program Files).
2. Run `ttydrecomp.exe`. The start screen asks for your game files: choose the folder that holds `exefs` and `romfs`,
   then **Set up**. It copies what it needs and recompiles the game on your PC. This happens once and takes a few
   minutes. **Use all processor cores**, above **Set up** (on by default), recompiles on every core of your CPU. If
   setup fails, or your PC freezes or restarts during it, turn it off: setup then uses half of the cores, which takes
   longer but is easier on the processor. It's also in Settings > Prelaunch.
3. Press **Play**.

Everything TTYDRecomp writes stays in its own folder: the game files in `extracted/`, and in `user/` your saves,
settings (`user/ttydrecomp.ini`) and logs (`user/logs/`).

### Linux and Steam Deck

1. Download `TTYDRecomp-<version>-linux-x86_64.AppImage` from
   [Releases](https://github.com/gminustwo/ttydrecomp/releases), put it in a folder of its own and make it executable
   (`chmod +x`, or in your file manager: Properties -> Permissions -> executable).
2. Run it. The start screen works as on Windows: choose the folder that holds `exefs` and `romfs`, **Set up**, then
   **Play**. On a Steam Deck, do this in Desktop Mode (the folder picker is a desktop file dialog).
3. To play from Steam (and the Deck's Game Mode): Games -> Add a Non-Steam Game to My Library -> Browse (set the file
   type to "All Files") -> the AppImage.
4. On a Steam Deck, the Video tab's "Steam Deck" section has two presets: **Performance** (60 fps at the screen's
   resolution; the one a first start picks) and **Quality** (60 fps, rendered at 900p for a sharper picture, SMAA).

Everything it writes stays in the AppImage's folder, as on Windows (`extracted/` and `user/`); if that folder can't be
written, `~/.local/share/ttydrecomp` instead. If the AppImage won't start with a FUSE error, install your
distribution's `fuse3` package. More in [docs/linux.md](docs/linux.md).

### macOS

1. Download `TTYDRecomp-<version>-macOS.dmg` from [Releases](https://github.com/gminustwo/ttydrecomp/releases), open
   it and drag `TTYDRecomp.app` onto Applications.
2. The app is not notarized, so macOS marks the download and won't let it run its setup tools. Clear the mark once in
   Terminal (again after each update):

       xattr -dr com.apple.quarantine /Applications/TTYDRecomp.app

3. Open it. The start screen works as on Windows: choose the folder that holds `exefs` and `romfs`, **Set up**, then
   **Play**.

The Mac keeps everything in `~/Library/Application Support/io.github.ttydrecomp` (game files, and saves, settings and
logs in its `user/` folder). The macOS build is new for this game: more in [docs/macos.md](docs/macos.md).

### Updating

The start screen checks for a new version and offers it. **Update now** downloads and installs it in place, and
TTYDRecomp restarts by itself; your game files, saves, settings and shortcuts (Steam, Playnite) stay. If the new
version needs the game code built again, the start screen does that from the game files already there. The check
only asks GitHub for the newest release, and can be turned off on the start screen (Settings: Check for updates when
TTYDRecomp starts).

### Starting from a launcher (Playnite, Steam, ...)

`--play` skips the start screen: it builds the shaders and goes straight into the game (until the game files are set
up, it opens the start screen as usual). Add it to a launcher's shortcut (Steam: Properties -> Launch Options).

**TTYDRecomp's own menu** (graphics, controls, audio, mods, cheats, quitting): **F1**, or on a controller Back + Start
or both sticks pressed in. Fullscreen: F11 or Alt+Enter.

## Building from source

- Windows: [docs/BUILD-windows.md](docs/BUILD-windows.md)
- Linux and the AppImage: [docs/linux.md](docs/linux.md)

The build never includes the game: `make gen` (or the start screen's setup) recompiles it from your own extracted game
files into `generated/`, which stays out of the repository.

## Reporting a problem

The quickest way is from TTYDRecomp itself: **Report a bug** in the F1 menu asks the form's questions, fills in your
setup, and sends the report to [Issues](https://github.com/gminustwo/ttydrecomp/issues) with the log you pick. You
sign in with your GitHub account (a code to enter at github.com/login/device), so the report is yours: GitHub tells
you of replies, and you can add screenshots there. In the log it sends, your home folder is written as `~`
(`%USERPROFILE%` on Windows).

Or open an issue on the [Issues](https://github.com/gminustwo/ttydrecomp/issues/new/choose) page and pick **Bug
report**: the form asks for what helps. Please check the open issues first, and report one problem per issue. What to
have at hand:

- **The version**: in the lower right corner of the start screen, e.g. "Version 0.0.1", and on the log's first line.
  A newer version may already fix it: the start screen offers it.
- **What happened and where**: the chapter and place (or the battle, menu, cutscene or start screen), the moment,
  whether it happens every time, and how to get there.
- **The log (required)**: a bug report needs the log of the play session where the problem happened. Each start of
  TTYDRecomp writes a new log, named by the date and time it started (`ttydrecomp_2026-12-04_18-36-22.log`), and keeps
  the newest 10. If you started TTYDRecomp again after the problem, the newest log is from that later start: pick the
  one from the session where it happened, by its date and time, and copy it somewhere before you start it ten more
  times. Drag it into the issue. The logs are in:
  - **Windows**: `user\logs` next to `ttydrecomp.exe`
  - **Linux and Steam Deck**: `user/logs` next to the AppImage (or `~/.local/share/ttydrecomp/user/logs` when the
    AppImage's folder can't be written)
  - **macOS**: `~/Library/Application Support/io.github.ttydrecomp/user/logs`
  - **Built from source**: `user/logs` next to the program (`build/user/logs`)

  It notes your build, your PC and graphics card, your settings and what you change, where you are in the game, the
  frame rate, and how the session ended. Nothing leaves your PC unless you attach it; your home folder is written as
  `~` (`%USERPROFILE%` on Windows).
- **Your setup**: the controller (and whether you start TTYDRecomp through Steam or another launcher), your display,
  aspect ratio and frame rate, mods, your CPU and graphics card.
- **A screenshot or a short video** for anything you can see. For a graphics problem, press **F9** at the spot: it
  saves a capture of that frame in `build/f9_<frame>/` in TTYDRecomp's folder (zip it up).
- **Your save** can help too: zip up the `user/save` folder in TTYDRecomp's folder.

Ideas and feature requests go on
[Discussions > Feature Requests](https://github.com/gminustwo/ttydrecomp/discussions/categories/feature-requests)
instead, where others can upvote them; if someone asked already, upvote theirs.

## Credits

- TTYDRecomp is built on [PrimeRecomp](https://github.com/gminustwo/primerecomp) (MIT), itself a fork of
  [LAS Recomp](https://github.com/peiikai/LASRecomp) (MIT).
- The 60 fps mode, the game resolutions, Level of Detail, the color and sharpening filter switches, Faster Text, Easy
  Superguard and 999 of everything are Fl4sh's mods for this game
  ([GameBanana](https://gamebanana.com/mods/515215)), built in as options with their patches.
- The scaling filters follow the [Eden](https://git.eden-emu.dev/eden-emu/eden) emulator's.

## Legal

TTYDRecomp is a fan project. It is not affiliated with, endorsed by or sponsored by Nintendo or Intelligent Systems.
*Paper Mario* and *Mario* are trademarks of Nintendo. No game files, game code, assets or fonts are included - not in
this repository and not in release builds. You must provide your own legally obtained copy of the game.

## License

TTYDRecomp's code - LAS Recomp's, PrimeRecomp's and the changes made for Paper Mario: The Thousand-Year Door - is open
source under the [MIT License](LICENSE) (copyright Peiikai, the PrimeRecomp contributors and the TTYDRecomp
contributors). The license covers TTYDRecomp's code only - it grants nothing for Nintendo's game, which you must
supply yourself. Fl4sh's patches keep their author's terms.

Third-party components keep their own licenses: Dear ImGui (MIT), Vulkan Memory Allocator (MIT), SMAA (MIT), AMD FSR 1
(MIT), AMD's FSR API headers (MIT), AMD's FSR 3 / 4 runtime in the Windows release (AMD's license, binary form only:
`AMD-FSR-LICENSE.md` next to the executable), SPIRV-Cross (Apache 2.0; the Windows build's OpenGL renderer), bcdec (MIT), miniz
(MIT), zstd's decompressor (BSD), code ported from Ryujinx (MIT), the Baloo 2 font (SIL OFL 1.1), SDL 3 (zlib), FFmpeg
(LGPL 2.1+, linked dynamically), shaderc (Apache 2.0), the Zig compiler (MIT; its LLVM / Clang / LLD: Apache 2.0 with
LLVM exceptions; its C library headers keep their own licenses) and the game code generator helper's bundled libraries
listed below (Unicorn is under the GPL: the helper is a separate program the setup runs, and its sources are this
repository plus Unicorn's published sources).

### Source code of bundled third-party components

The release downloads include these components; their source code is available here:

| Component | Version | License | Source |
|---|---|---|---|
| FFmpeg (LGPL configuration: only the codecs the game's movies use) | 9.0.2 | LGPL 2.1+ | https://ffmpeg.org/releases/ |
| SDL 3 | Windows: MSYS2's package; Linux: 3.4.16 | zlib | https://github.com/libsdl-org/SDL/releases |
| shaderc (GLSL to SPIR-V) | Windows: MSYS2's package; Linux: 2026.3 | Apache 2.0 | https://github.com/google/shaderc |
| SPIRV-Cross (SPIR-V to GLSL for the OpenGL renderer, Windows) | MSYS2's package | Apache 2.0 | https://github.com/KhronosGroup/SPIRV-Cross |
| libiconv (used by SDL 3, Windows) | MSYS2's package | LGPL 2.1+ | https://ftp.gnu.org/pub/gnu/libiconv/ |
| GCC runtime: libgcc, libstdc++ (Windows) | MSYS2's package | GPL 3.0 with the GCC Runtime Library Exception | https://gcc.gnu.org/ |
| winpthreads (mingw-w64, Windows) | MSYS2's package | MIT / BSD | https://www.mingw-w64.org/ |
| Zig (builds the game code during setup; includes LLVM, Clang, LLD) | `tools/fetch_zig.sh` | MIT; LLVM: Apache 2.0 with LLVM exceptions | https://ziglang.org/download/ |
| PyInstaller (packs the game code generator) | 6.22.3 | GPL 2.0+ with bootloader exception | https://github.com/pyinstaller/pyinstaller/releases/tag/v6.22.3 |
| CPython (game code generator) | 3.12 | PSF | https://github.com/python/cpython |
| Capstone (game code generator) | 5.0.9 | BSD 3-clause | https://pypi.org/project/capstone/5.0.9/ |
| Unicorn (game code generator) | 2.1.4 | GPL 2.0 (Python bindings: BSD) | https://pypi.org/project/unicorn/2.1.4/, https://github.com/unicorn-engine/unicorn |
| python-lz4 (game code generator; includes LZ4) | 4.4.5 | BSD 3-clause; LZ4: BSD 2-clause | https://pypi.org/project/lz4/4.4.5/ |
| Baloo 2 font (SemiBold) | 1.640 | SIL OFL 1.1 | https://github.com/EkType/Baloo2 |
| SMAA (shader and lookup textures, built in) | 2013 (repository master) | MIT | https://github.com/iryoku/smaa |
| miniz (its inflater, built in) | 3.1.2 | MIT | https://github.com/richgel999/miniz |
| zstd (its decompressor, built in: `.nup` packages) | 1.5.7 | BSD 3-clause | https://github.com/facebook/zstd/releases/tag/v1.5.7 |
| rcheevos (its server API, built in: RetroAchievements) | 12.5.0 (commit 5a109c7) | MIT | https://github.com/RetroAchievements/rcheevos |
| QR Code generator, C version (built in: logging in from a phone) | commit 9a217d4 | MIT | https://github.com/nayuki/QR-Code-generator |
| AMD FSR SDK runtime, Windows: `amd_fidelityfx_loader_vk.dll`, `amd_fidelityfx_upscaler_vk.dll` (AMD's signed binaries; FSR 3 / 4) | 2.4.0 | AMD's license (binary redistribution; `AMD-FSR-LICENSE.md`) | https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases/tag/v2.4.0 (`tools/fetch_ffx.sh`) |

The build scripts that fetch and build these (with checksums) are in this repository: `tools/build_deps_windows.sh`,
`tools/fetch_zig.sh`, `tools/ttydgen.spec`, and for the AppImage `tools/linux/build_deps.sh` and
`tools/linux/gen_helper.sh`. The Windows build takes SDL 3, shaderc, SPIRV-Cross, libiconv and the compiler runtime
from MSYS2's UCRT64 packages (https://packages.msys2.org, which links each package's source); each release's notes
name the versions it shipped. The Linux AppImage's C / C++ runtime (glibc, libstdc++), the Vulkan loader and the GPU
drivers are the system's and are not bundled.
