# Local validation

## 0.3.74 — 1 January 2027

0.3.74 changes only the builder: on Windows it refused every game with "Menu checksum
mismatch … manifest.json", because one generated text file was written with Windows line
ends. The game code is that of 0.3.73; the engine was rebuilt only for the version number.

Executed, all on one macOS arm64 computer:

- **Unit tests:** 96 tests in `release-tools/tests` pass in the working tree, two of them
  new (the bytes of the menu manifest, a Steam library folder with a non-ASCII name).
- **The error, reproduced:** the 0.3.73 installer was run on macOS with Python's text
  files made to behave as on Windows (CRLF when writing, cp1252 when no encoding is
  given). It stops with exactly that error. 0.3.74 under the same conditions finishes, and
  the files it prepares for the SD card equal those of an ordinary macOS run byte for
  byte, except `BUILD-INFO.txt` (line ends and time).
- **Builder, full run:** `setup_game.py` with the included engine on the same game copy
  as for 0.3.73; `BUILD-INFO.txt` records 0.3.74.
- **Engine:** rebuilt with `build_source.py` in the existing build folder.
- **Export and standalone macOS app:** `export_project.py` and `build_app.py` finished
  with their own checks.
- **Code review for Windows:** the data check, data preparation, packaging and SD card
  code was read for other places that depend on line ends, the default encoding, path
  separators, letter case or directory order; no other place that changes a checksum was
  found.

Not executed:

- **Windows itself.** Neither the fix nor the app has been run on a real Windows; the
  Windows app is built and start-checked on a GitHub-hosted runner as before.
- **The 0.3.74 engine** has not been started in the emulator or on a console.
- Possible on Windows and not tested: a read-only file on the card when updating, a card
  reader that reports a fixed disk, output folders with very long paths.

## 0.3.73 — 25 December 2026

Everything below was run on one macOS arm64 computer. Sections are split into what
was executed for 0.3.73, what was checked only for 0.3.72, and what was not executed.
Nothing of 0.3.73 has been run on a console.

## Executed

- **Unit tests:** 93 tests in `release-tools/tests` pass in the working tree. From the
  unpacked source archive the same 93 run and pass with one skipped (it needs the port
  files, which are not published).
- **Engine test runners:** all 38 `tools/3ds/tests/run-*.py` runners pass. They run parts
  of the engine code on the computer with stand-ins for the rest of the game.
- **Giving a coin** (hold the purse on the touch screen): the runner `run-purse-coin.py`
  covers a short tap, the hold, the finger leaving the purse, no gold, the rune mode, a
  selected item and the `gold_coin` event. In a temporary Mac build with simulated touch and
  A input (the hooks are not in the sources), holding the purse took a coin, the coin showed
  in the crosshair and A on a goblin sent it `SM_COMBINE` `gold_coin`. The new line of the
  controls help was viewed in Russian in such a build; it fits its page.
- **Final build:** after the coin was added the public engine was rebuilt with
  `build_source.py` in the existing build folder with the dependencies already built, and
  the private packages were made again. The Mac build loads level 1 in both modes without
  error lines.
- **Engine, public build** (before the coin was added): `build_source.py` was run from a copy of the publishable
  sources into an empty build folder: zlib, FreeType, the OpenAL backend, the engine and
  both packages, about 2 min. The dependency sources had been downloaded earlier and were
  checked against the pinned revisions and checksum; the already built makerom, ctrtool
  and bannertool were used. `-mno-unaligned-access` is set for the engine, zlib, FreeType
  and OpenAL. The package has the Homebrew boot logo. `ctrtool` reports good hashes for
  the CIA. The binaries contain no user folder paths.
- **Private-package build of the engine:** the working 3DS build of the same version was
  packaged with `make-3ds-packages.sh` without errors.
- **Mac reference build, both modes** (the mode layer): `--dual-screen --loadlevel 1`, with the port
  additions and with `--original-gameplay`, loads the level; neither log has an error
  line. With the additions the `port/` layer is added.
- **Mode choice screen:** screenshots of the Mac build in English and Russian.
- **Emulator** (on the build made before the coin was added): Azahar 2126.2 with the public
  0.3.73 engine. The main menu appears; the
  mode choice page on the lower screen shows its text without clipping; a new game in each
  of the two modes reaches the first level, the mode in the game log matches the choice and
  the `port/` layer is added only with the port additions. In the emulator, loading the
  first level runs out of memory for the level map texture; 0.3.72 does the same, and it
  has not been seen on a console since 0.3.71.
- **Export and standalone app:** `export_project.py` and `build_app.py` (PyInstaller
  6.22.0) finished with their own checks of the source tree, both source archives and the
  application, without override switches. `--verify-bundle` passes and reports 0.3.73 and
  six interface languages; `Info.plist` has the same version; the ad-hoc signature
  verifies.
- **Builder, full run:** `setup_game.py` with the included engine on an original English
  1.21 copy combined with the Russian 1C localisation. The copy is reported as suitable;
  64 port files are generated, all equal byte for byte to the project's data, 53 of them
  in `3ds/arx/port/`; 127 files are in the package and none of the 50 former paths is
  among them. `BUILD-INFO.txt` records 0.3.73.
- **Update of an older installation** (before the coin was added), on a FAT32 disk image with `boot.firm` and `luma/`,
  holding the files of a 0.3.72 installation (without the game archives) and a dummy save
  file: all 50 former port files were removed and copies kept in the backup folder, all
  127 files of the new layout match the package manifest, the save file is unchanged, and
  no `._*` files remain next to installed files and folders.

## Checked for 0.3.72, not repeated for 0.3.73

- **Console and physical SD card:** the built macOS app installed 0.3.72 on a real SD card
  and the game started and ran on a New 3DS XL. No frame-time trace was taken.
- **Emulator:** the 0.3.72 `arx.3dsx` started in Azahar 2126.2 and reached the main menu.
- **Engine build without system Python:** done with no `python` on `PATH` and other
  interpreters blocked by a sandbox profile. The first-time dependency and host-tool
  build was not repeated under that restriction.
- **Dependencies and packaging tools from nothing:** downloaded at the pinned revisions
  and built, including makerom, ctrtool and bannertool.
- **Engine build from the frozen app** with `PATH` reduced to `/usr/bin:/bin`, from its
  bundled source archive.
- **Application window:** layout and clipping in all six languages, keeping the entered
  values when the language changes, and installation by clicking **Create both
  packages**.
- **Card without custom firmware:** a card with only a `Nintendo 3DS` folder was not
  offered and nothing was written to it.

## Not executed

- **Console for 0.3.73.**
- **Giving a coin on a console and in the emulator**, and the purse with a real finger;
  the trades and bribes that take a coin were not played through.
- **Live gameplay in either mode:** combat, magic, the book and the map are covered only
  by tests with stand-ins.
- **Changing the mode by loading a save** of the other mode, in a running game.
- **D-pad and touch on the mode choice page.**
- **ZR button.**
- **Windows.** The app archive is produced by the *Desktop apps* workflow on a
  GitHub-hosted Windows runner. An archive exists only if that run passed the installer
  unit tests and the app's own `--verify-bundle` start check there. The app window has
  not been operated by hand on Windows, and no package has been built or installed to an
  SD card from it. Building the engine from source is disabled on Windows.
- **Linux.** Neither the app, the unit tests nor the workflows have been run there.
- **Prerequisite installers.** The Install buttons were exercised only with substituted
  command runners. No real `xcode-select --install`, `brew install`, devkitPro pacman
  installation or administrator dialog was run. The devkitPro wiki could not be read
  (HTTP 403), so the pacman command (`pacman -Sy --noconfirm 3ds-dev`) is not confirmed
  against it.
- **Resource precedence between `name.pak` and `name_default.pak`** in the data check
  differs from the engine. It has no effect today, because no port recipe reads from
  `loc` or `speech` archives; a mismatch would show up as a refused game, not as a
  wrong package.
- **A real game executable.** The executable version hint was checked on synthetic files.
- **Translations** into German, French, Spanish and Italian have not been proofread by
  native speakers.

## Contents of the public downloads

The source archive, the installer archive and the application were scanned for game
archives, levels, models, saved games, dumps, console keys, local paths and private
files; none were found. The only game scripts in them are those the recipes mark as
written for the port. The only compiled Python files are the standard library and modules
that PyInstaller puts into the application. The package icon, banner and banner sound are
the exception described in `THIRD_PARTY.md`.
