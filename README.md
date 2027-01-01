# Arx Fatalis — New Nintendo 3DS

An unofficial port of **Arx Libertatis**, the engine for Arx Fatalis.
**Ported and maintained by Stepan Orlov.** The port is under development.

This repository holds the source code of the port and of the **Arx 3DS Builder** app that
prepares the game for the console. Ready-made apps are in the releases of this repository and on Boosty (see [Download](#download)).
The project was written with an AI coding assistant (see [How AI was used](#how-ai-was-used)).
**Game files are not included.** You need your own installed full PC copy of Arx Fatalis 1.21.
The only exception is the artwork of the package itself: the icon, the banner and its
3-second sound are made from the game's title picture and sound effects.
The port's localisation files also contain game hints reworked for the 3DS controls
(see [THIRD_PARTY.md](THIRD_PARTY.md)).

<p>
  <img src="release-tools/docs/media/console-photo.jpg" alt="Arx Fatalis running on a New Nintendo 3DS XL" height="420">
  <img src="release-tools/docs/media/menu.png" alt="Main menu: the 3D view on the top screen, the menu on the touch screen" height="420">
</p>

**Video:** [gameplay recorded on a real console, 3:47](https://youtu.be/OPUK-lPFdWM): the
menu, the choice of the game mode, combat, drawing runes on the touch screen, the inventory
and the book.

[![Arx Fatalis on New Nintendo 3DS: gameplay video on YouTube](https://img.youtube.com/vi/OPUK-lPFdWM/hqdefault.jpg)](https://youtu.be/OPUK-lPFdWM)

**Downloads:** [releases of this repository](https://github.com/stepanports-prog/arx-3ds/releases)
· **news and support:** [Stepan Ports on Boosty](https://boosty.to/stepan_ports).

## Quick start

1. Download **Arx 3DS Builder** for your computer (see [Download](#download)), extract the
   archive and open the app.
2. Under **Game files**, select your installed PC copy of Arx Fatalis 1.21 and wait for the
   check to finish.
3. Insert the SD card of your console and click **Create both packages**. The app prepares
   the game from your copy and copies it to the card.
4. Put the card back into the console and start **Arx Libertatis** from Homebrew Launcher,
   or install `cias/arx.cia` with FBI and start it from the HOME Menu.

Each step is described in detail below.

## What you need

- **New Nintendo 3DS, New 3DS XL or New 2DS XL** with custom firmware.
  Old 3DS and Old 2DS are not supported.
- An SD card with approximately **3 GB of free space** for the prepared files.
- Your own full PC copy of **Arx Fatalis 1.21** and a computer (ready-made apps are for
  macOS on Apple silicon and 64-bit Windows).

## Download

Download the **Arx 3DS Builder** app for your computer from the
[releases of this repository](https://github.com/stepanports-prog/arx-3ds/releases) or from
the [Stepan Ports page on Boosty](https://boosty.to/stepan_ports). The files are the same
in both places; `SHA256SUMS.txt` of the release lists their checksums.

- `arx-3ds-app-macOS-arm64.zip`: macOS on Apple silicon (arm64). Extract the entire
  archive and open `Arx 3DS Builder.app`.
- `arx-3ds-app-Windows-AMD64.zip`: 64-bit Windows. Extract the entire archive and open
  `Arx 3DS Builder.exe`. **This app is built and start-checked on Windows automatically;
  its window has not been tried by hand yet.**

Use the app and downloads provided together for the same release. Each app carries the
matching engine and port source code inside it: `source/arx-3ds-source.zip` among the
app's resources.

There is no ready-made app for Linux. The builder can be run there from the Python sources
of this repository (see [DEVELOPMENT.md](release-tools/docs/DEVELOPMENT.md)).
**This has not been tested.**

With the included engine the macOS app has everything it needs. No terminal commands or Python
installation are required.

The interface is available in English, Русский, Deutsch, Français, Español and Italiano.
The app starts in the language of your system (English if it is not in this list); choose
another one in the list at the top right of the window, and it is remembered.
`BUILD-INFO.txt`, the build log and the command-line tools are always in English.

## First start on macOS

The app is not signed with an Apple developer certificate and is not notarized, so macOS
warns about it on the first start. This is expected.

- **macOS 15 and newer:** try to open the app, then go to **System Settings → Privacy &
  Security** and click **Open Anyway**.
- **Older macOS:** Control-click the app and choose **Open**.

You do not need to turn Gatekeeper off. To check a download, compare its checksum with
`SHA256SUMS.txt` of the same release:

```sh
shasum -a 256 arx-3ds-app-macOS-*.zip
```

## Engine: included or built from source

Under **Engine** choose one of two ways:

- **Use the included engine** (default). The ready-made engine shipped with the app is used.
  Nothing else has to be installed.
- **Build the engine from source on this computer** (tried on macOS only; the option also
  exists on Linux but has not been tested there). The app carries the
  engine source code and compiles it before creating the packages. Install first:
  [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the `3ds-dev` package group,
  CMake, Ninja, Git, Make, Bash and a C/C++ compiler (on macOS the Xcode Command Line Tools,
  `xcode-select --install`, and for example `brew install cmake ninja`).
  **Requirements…** lists what was found and what is missing. You do not need to install
  Python: the app has its own.

On macOS each missing item has an **Install…** button, and **Install all that is missing…**
takes them one after another. You confirm every step first. Apple's tools are installed by
the system dialog; CMake, Ninja and Bash by Homebrew, or, without Homebrew, the official
download page opens. For devkitPro the app opens the official
[devkitPro pacman releases page](https://github.com/devkitPro/pacman/releases/latest): download
and run the installer yourself, click **Check again**, then press the button once more to
install the `3ds-dev` packages. Administrator passwords are asked by macOS only, never by the
app. On Linux the window offers commands to copy or the official devkitPro guide.

The `3ds-dev` step with administrator rights has not been tried on a clean system yet.

The first build downloads zlib, FreeType, GLM and Boost, takes 10–20 minutes and about
1 GB of disk space; later builds reuse the results. **Show build log** follows the progress,
**Cancel** stops it. Sources, results and the full log (`build.log`) are kept in
`~/Library/Caches/Arx 3DS Builder` on macOS and `~/.cache/arx-3ds-builder` on Linux;
you can delete that folder at any time.

Building from source is **not available on Windows yet**; the included engine works there.
`BUILD-INFO.txt` records which of the two engines is in the packages.

## Prepare your SD card

1. Open **Arx 3DS Builder**.
2. Under **Game files**, select your installed Arx Fatalis or its `data` folder.
   The app also searches Steam and GOG installations automatically.
3. Wait for the game data check under that field (see below). **Details…** shows
   the full report.
4. Insert your SD card. A single card with custom firmware is selected automatically and
   copying to it is enabled, also when you insert it while the app is open. With several
   cards, choose one; use **Browse…** if yours is not detected.

   The app installs on its own only to a card that shows custom firmware: a `boot.firm`
   file, a `luma` folder or a `boot.3dsx` file in its root. A card from an unmodified console
   (only a `Nintendo 3DS` folder) is not selected; the packages are just saved to your
   computer. You can still choose any folder with **Browse…**; the app then asks for
   confirmation before copying there.
5. Under **Save packages to**, choose an output folder on your computer.
6. Untick **Copy to the selected SD card when ready** if you only want the packages.
7. Click **Create both packages** and wait until it finishes.
8. Safely eject the SD card using your operating system and insert it into your console.

Without an SD card connected, the app saves both packages on your computer.
You can extract either package to the root of the card later.
The PC game must already be installed; the app does not open Steam/GOG installers.
All detected language archives are preserved.

## Game data check

The app checks your copy as soon as you select it:

- all game archives (`data`, `data2`, `loc`, `sfx`, `speech`) are present and readable;
- the game resources the port is built from match the unmodified full version 1.21
  exactly. This comparison decides whether the copy is suitable;
- archive checksums identify the language, the `data.pak` edition and the 1.21 patch.
  An unknown checksum (for example a fan translation) is only a warning;
- if a Windows game executable is present, its version is shown as a hint.
  The executable is not required.

**Not suitable** means that packages cannot be created from this folder: an archive is
missing or damaged, it is the demo version, or required resources are missing or differ
(a modified, outdated or incomplete copy). Install the full game, patched to 1.21,
without modifications and select it again. **Details…** lists what was found.

## Launch the game

Choose either method:

- **Homebrew Launcher:** open Homebrew Launcher and select **Arx Libertatis**.
- **HOME Menu icon:** open FBI, install `cias/arx.cia` from the SD card,
  then launch **Arx Libertatis** from the HOME Menu.

When updating the HOME Menu version, install the new CIA with FBI again.
Existing saves in `.local/share/arx/save` are preserved.

The port files that change the game live in `3ds/arx/port/`, apart from your game files.
Versions before 0.3.73 put them beside the game files. When the app copies to the card it
removes those old files and saves them in `sd-backup/`. If you copy a ZIP by hand over such
a version, first delete the files listed in its `INSTALL.txt`.

## Sound

Starting with version **0.3.14**, the port automatically prepares sound on the console.
If `3ds/dspfirm.cdc` is missing, it attempts to extract it from the installed HOME Menu.
If the file already exists, it is left unchanged. No DSP firmware is included in the download.

If there is no sound after the first launch, open **Rosalina → Miscellaneous options →
Dump DSP firmware**, then restart the game. This is only needed if automatic setup
is unavailable on your console or with your launcher.

## Files created by the app

Results are stored in a separate `Arx-3DS-DATE-TIME` folder:

| File or folder | Purpose |
| --- | --- |
| `arx-3ds-homebrew-PRIVATE.zip` | Extract to the SD root for Homebrew Launcher |
| `arx-3ds-fbi-PRIVATE.zip` | Extract to the SD root, then install `cias/arx.cia` with FBI |
| `sdcard/` | Combined prepared SD contents for both launch methods |
| `sd-backup/` | Backup of replaced and removed SD files, when copying to the card |
| `BUILD-INFO.txt` | What the packages were built from: port version, engine and game data checksums, check result and SD card installation. A copy without the SD card section is in the packages, in `3ds/arx/` |
| `SHA256.json` | File checksums |

**PRIVATE packages contain data from your copy of the game. Do not upload or share them.**

## How AI was used

This project was made with an AI coding assistant, and that is stated here openly.

- **Code.** Almost all code of the 3DS port (the changes on top of Arx Libertatis), of the
  Arx 3DS Builder app and of its tests was written by Claude, the AI model by Anthropic,
  through Claude Code, on tasks set by Stepan Orlov.
- **Direction and testing.** Stepan Orlov decided what to build and how it should play, set
  the tasks, tried the builds on a real New Nintendo 3DS and accepted or rejected the results.
- **Texts.** This documentation, the builder's interface texts and the hints reworked for
  the 3DS controls were written and translated with the same assistant. The German, French,
  Spanish and Italian texts have not been checked by native speakers.
- **Not AI-made.** The Arx Libertatis engine and the third-party libraries are the work of
  their authors (see [THIRD_PARTY.md](THIRD_PARTY.md)). The package icon, banner and banner
  sound are made from the game's own picture and sound effects, not generated.

AI-written code can contain mistakes that testing did not catch. What was and was not
checked for each release is listed in [VALIDATION.md](VALIDATION.md).

## Support and credits

Port and maintenance: **Stepan Orlov**.
Portions of this software are copyright © 2025 The FreeType Project
(https://freetype.org). All rights reserved.
[News, suggestions and development support](https://boosty.to/stepan_ports).

Engine: [Arx Libertatis Team](https://arx-libertatis.org/).
Original game: Arkane Studios.
This is an unofficial project, unaffiliated with Arkane, Bethesda, Microsoft or Nintendo.

## License

The engine and port are licensed under **GPL-3.0-or-later**; third-party components
retain their own licenses. See [LICENSE](LICENSE). Each app carries the exact corresponding
source code inside it (`source/arx-3ds-source.zip`); this repository holds the current source.
Commercial Arx Fatalis data is not covered by the engine license and is not included.
