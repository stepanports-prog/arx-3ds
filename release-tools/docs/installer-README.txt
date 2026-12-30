Arx 3DS Builder — graphical package generator

The ready-made apps of the release are arx-3ds-app-macOS-arm64.zip (macOS on Apple
silicon) and arx-3ds-app-Windows-AMD64.zip (64-bit Windows; built and start-checked on
Windows automatically, its window has not been tried by hand yet). Extract the entire
archive and open Arx 3DS Builder. The apps include Python and its dependencies; no console
is needed. On Linux this archive of Python sources can be run through Launch.pyw; that has
not been tested.

The macOS app is not signed or notarized, so macOS warns on the first start. On
macOS 15 and newer try to open it, then use System Settings > Privacy & Security >
Open Anyway. On older versions Control-click the app and choose Open. Do not turn
Gatekeeper off. Compare downloads with SHA256SUMS.txt: shasum -a 256 <file>.

The interface is available in English, Русский, Deutsch, Français, Español and
Italiano. It starts in the language of your system (English if that is not in the list);
switch with the list at the top right of the window, and the choice is remembered.
BUILD-INFO.txt, logs and the command-line tools are always in English.
The steps, with their English names:
1. Game files: automatically searches Steam/GOG, or use Browse to select your game.
   The data is checked at once; Details shows the full report.
2. Nintendo 3DS SD card: a single inserted card with custom firmware is selected
   automatically and the game is installed to it. With several cards choose one, or
   Browse to the card root.
3. Save packages to: choose where to save the two packages on your computer.
4. Untick Copy to the selected SD card when ready if you only want the packages.
5. Engine: keep the included one, or (with devkitPro and build tools installed)
   let the standalone app build it from the source code it carries. Tried on macOS
   only; not tested on Linux, not available on Windows.
6. Click Create both packages. Open output folder when finished.

The game is installed on its own only to a card with custom firmware traces (boot.firm,
a luma folder or boot.3dsx in its root). Otherwise the packages are only saved to your
computer. A folder you choose yourself is used after a confirmation.

The check requires all game archives and compares the game resources the port is built
from with the unmodified full version 1.21. Not suitable means an archive is missing or
damaged, it is the demo, or those resources are missing or different. An unknown archive
checksum or the version of a game executable only produces a warning or a hint.

BUILD-INFO.txt in the output folder (and in 3ds/arx on the card) records the port
version, the engine and game data checksums and the check result.

Port files that change the game are kept in 3ds/arx/port/. Versions before 0.3.73 put
them beside the game files: copying to the card removes those and keeps a backup on the
computer. When copying a ZIP by hand, delete the files listed in its INSTALL.txt first.

Use your own installed full PC copy of Arx Fatalis 1.21. Generated ZIPs contain your
game data and are PRIVATE: do not redistribute them. Existing saves stay untouched.
Safely eject the card after copying. To update the HOME icon install cias/arx.cia
with FBI; copying alone does not install a title. New 3DS family only.

The port automatically extracts a missing 3ds/dspfirm.cdc from the console's
installed HOME Menu on first launch. Existing dumps are preserved. No DSP firmware
is included. If sound is unavailable after automatic setup, use Rosalina >
Miscellaneous options > Dump DSP firmware and restart the game.

This particular archive contains the Python sources and engine runtime used for
building the desktop apps. It has no engine sources, so it only offers the included engine. Developers with Python/Tkinter and the dependencies in
requirements.txt can launch Launch.pyw. Source compilation instructions and licensing
are in the matching arx-3ds-source.zip. GPL-3.0-or-later engine and port tools;
third-party licenses remain in effect. See LICENSE and THIRD_PARTY.md.

Port and maintenance: Stepan Orlov.
Portions of this software are copyright (c) 2025 The FreeType Project
(https://freetype.org). All rights reserved.
Support the author and follow news about the ports: https://boosty.to/stepan_ports
