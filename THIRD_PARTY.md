# Third-party source and assets

License texts are in `licenses/` next to this file in the installer and inside the app
(`Contents/Resources/licenses` on macOS), and in `release-tools/licenses/` and
`ArxLibertatis/` in the source tree.

- Arx Libertatis / Arx Fatalis released engine source: GPL-3.0-or-later; see
  `ArxLibertatis/COPYING`, `ArxLibertatis/AUTHORS`, per-file notices and licenses.
- OpenAL Soft with the port's CTR NDSP backend: LGPL, see
  `tools/3ds/openal-soft-ctr/COPYING` and source notices. Its complete modified source is included.
- zlib v1.3.1, FreeType 2.14.1, GLM 1.0.3, Boost 1.92.0 are obtained from their original
  projects by the build script, with pinned revisions / checksums.
- makerom 0.19.0 / ctrtool 1.3.0: https://github.com/3DSGuy/Project_CTR at
  `e8f5f529c54ff9b22a2491a480ffa69206bf7b19`.
- bannertool 1.2.3: https://github.com/carstene1ns/3ds-bannertool at
  `da573b13418acd0ac1803b43b30e8a155e5f83e2`; the build script applies the included compiler patch.
- `tools/3ds/logo.bin` is makerom's original Homebrew logo, SHA256
  `62a5a1f9091aefb46b52e31fbeca2fdba9a99fe2473237e21e35b8d2e5659dff`.
  It is unchanged. No console keys or custom signed logos are included.
- The package icon and banner (`tools/3ds/icon.png`, `banner.png`) are cropped from the
  game's title picture (`graph/interface/misc/presentation.jpg`), and the 3-second banner
  sound (`banner.wav`) is assembled from the game's sound effects. They are included by
  decision of the port owner and remain material of the original game; no other game data
  is part of the release. `gen-placeholder-art.py` can generate replacement art from code
  when these files are absent.
- PAK and DCL reader code is based on the open-source engine's PAK/Blast implementations;
  the original engine copyright/license notices apply. See `ArxLibertatis/src/io/Blast.cpp`.
- `release-tools/core/misc/arx_3ds.ttf` retains its accompanying license. Upstream core
  fonts and translations retain the engine's licensing and attribution files.

## Inside the engine (`arx.3dsx`, `arx.cia`)

| Component | License text |
| --- | --- |
| Arx Libertatis (GPL-3.0-or-later) | `COPYING`, `LICENSE`, `AUTHORS` |
| fast_float | `LICENSE.fast_float` |
| stb | `LICENSE.stb` |
| OpenAL Soft with the CTR backend (LGPL) | `OpenAL-COPYING` |
| zlib 1.3.1 | `zlib-LICENSE.txt` |
| FreeType 2.14.1 | `FreeType-LICENSE.txt`, `FreeType-FTL.txt` |
| Boost 1.92.0 headers | `Boost-LICENSE_1_0.txt` |
| GLM 1.0.3 | `GLM-copying.txt` |
| libgcc and libstdc++ of devkitARM, GCC 16.1.0 (GPL-3.0 with the runtime exception) | `COPYING`, `GCC-COPYING.RUNTIME.txt` |
| libctru 2.7.0 (devkitPro) | not bundled, see https://github.com/devkitPro/libctru |
| citro3d 1.7.1 (devkitPro) | not bundled, see https://github.com/devkitPro/citro3d |
| newlib 4.6.0 (the C library of devkitARM; BSD-style and other permissive notices) | `newlib-COPYING.NEWLIB.txt`, `newlib-COPYING.LIBGLOSS.txt` (from newlib 4.4.0, see below) |

The two newlib files are the unchanged `COPYING.NEWLIB` and `COPYING.LIBGLOSS` of newlib
4.4.0, as distributed with an Arm GNU toolchain. The devkitARM package of newlib 4.6.0 ships
no license file, so the notices of 4.6.0 may differ; its sources are at
https://sourceware.org/newlib/.

**License texts are not attached for:** libctru and citro3d (zlib license), and makerom,
whose Homebrew logo is in the packages (`tools/3ds/logo.bin`, MIT license,
https://github.com/3DSGuy/Project_CTR).

FreeType is used under the FreeType License (`FreeType-FTL.txt`):
Portions of this software are copyright © 2025 The FreeType Project (https://freetype.org).
All rights reserved.

Fonts shipped with the game files: DejaVu (`LICENSE.DejaVu`) and the port's
`arx_3ds.ttf` (`release-tools/core/misc/arx_3ds.ttf.LICENSE`, `core/misc/` in the installer).

## Inside the desktop app

| Component | License text |
| --- | --- |
| Python 3.13 and the libraries built into it (expat, libffi, libmpdec, zlib and others) | `Python-LICENSE.txt`, `Python-incorporated-software.rst.txt` |
| Tcl/Tk 8.6 | `Tcl-license.terms.txt`, `Tk-license.terms.txt` |
| PyInstaller 6.22.0 bootloader | `PyInstaller-COPYING.txt` |
| setuptools 84.2.1 | `setuptools-LICENSE.txt` |
| Pillow 12.2.0 with libjpeg, libtiff, libpng, FreeType, HarfBuzz, Little CMS, OpenJPEG, libwebp, libavif (AOM, dav1d, libyuv), Brotli, zlib-ng, liblzma, libXau, libxcb | `Pillow-LICENSE.txt` |
| NumPy 2.4.6 and its bundled code | `numpy-LICENSES.txt` |
| OpenSSL 3 | `OpenSSL-LICENSE.txt` |
| ncurses | `ncurses-NOTICE.txt` |
| XZ Utils (liblzma) | `xz-COPYING.0BSD.txt` |

makerom, ctrtool and bannertool themselves are not part of the downloads.

## Game content

Apart from the three package artwork files named above and the localisation strings
described below, no game archives, extracted original levels, models, icons, recordings,
saved games, DSP dumps, Nintendo SDK files, console encryption keys or private signing keys
belong in the public release. Menu geometry, copied item models/icons and modified scripts
are generated locally from the user's game.

- **Scripts and patches** hold only text written for the port: a changed or derived file is
  stored as checksums, positions to copy from the user's files and the bytes written for
  the port.
- **Localisation strings of the port** (`release-tools/assets/localisation/xtext_*_900_3ds.ini`,
  `release-tools/assets/port/localisation/xtext_*_901_3ds.ini`) are either written for the
  port or are strings of the game reworked for the 3DS controls. The reworked hints keep
  much of the original wording. Rights to the original texts remain with their owner.

Private installation ZIPs must not be redistributed.
