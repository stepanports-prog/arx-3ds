# Development and release preparation

### Building standalone apps

Build each app on its target OS: Windows on Windows, macOS on macOS and Linux on Linux.
`.github/workflows/desktop-apps.yml` configures all three builds in GitHub Actions; its
`platforms` input narrows a run to some of them, for example `["windows-latest"]`.

After publishing the matching `arx-3ds-installer.zip`, run the **Desktop apps** workflow
from the Actions tab. It takes only the runtime from that release, builds the apps,
checks the bundled modules and uploads three archives to Artifacts. The corresponding
engine source code must remain available in the same release.

For a local developer build, after preparing `release-tools/runtime`:

```sh
python -m pip install -r release-tools/requirements.txt pyinstaller==6.22.0
python release-tools/export_project.py   # workspace owner: writes the source ZIP
python release-tools/build_app.py
```

The app carries the engine sources as `source/arx-3ds-source.zip` for its "build from
source" mode. `build_app.py` takes the ZIP given with `--source-zip`, else
`publish/releases/arx-3ds-source.zip`, else — only in a clean checkout without
`ArxLibertatis/data/3ds`, as in CI — packs the current tree. It stops if the version in the
ZIP differs from `runtime/VERSION.txt` or the ZIP holds game data or binaries. In the
workspace, run `export_project.py` again after changing sources, then `build_app.py`.
`--work` and `--output` change the working and release folders.

Both tools read everything back with the rules of `release_scan.py` and refuse
to release game files, local paths, secrets or unknown e-mail addresses
(`allowed_emails.txt` lists the upstream authors).

Python with Tkinter is required. Finished archives are written to `publish/releases`;
working files are stored in `build-desktop`. The macOS app uses the build machine's
architecture; it is not universal. The macOS app has been checked locally; Windows
and Linux builds receive their own checks when the workflow runs on those systems.

The `arx-3ds-installer.zip` archive containing Python sources is retained for developers
and runtime retrieval in CI. Its `Launch.pyw` opens the same interface when Python,
Tkinter, Pillow and NumPy are installed. Players should use the standalone app for their OS.

## Developers: building from source

Build the engine on Linux or macOS, or with **WSL2** on Windows. Game package preparation
runs natively on all three systems. No Nintendo SDK compiler is used.
Only the macOS engine build has been run; Linux and WSL2 have not been tested.

Install [devkitPro](https://devkitpro.org/wiki/Getting_Started), the `3ds-dev` package set,
Git, a host C/C++ compiler, CMake, Ninja, Make, Python 3.12 and venv. Python is needed
only to run these scripts from the repository: the engine build itself does not use it, so
users of the packaged app do not need it. The install buttons of the app live in
`installers.py`; the app downloads no installers itself.
`DEVKITPRO` points to your devkitPro installation, normally `/opt/devkitpro`.

From the project root:

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r release-tools/requirements.txt
.venv/bin/python release-tools/build_source.py
```

The script downloads verified versions of zlib, FreeType, GLM and Boost, then builds
the 3DS dependencies, our OpenAL NDSP backend, the engine and packaging tools.
Dependency commits and the Boost SHA256 are pinned in `build_source.py`;
makerom/ctrtool/bannertool versions are pinned in `tools/3ds/build-host-tools.sh`.
Sources and intermediate files remain in `build-public/`.
The build needs internet access; the command does not require administrator privileges.

Outputs: `release-tools/runtime/arx.3dsx`, `arx.cia`, `VERSION.txt`, `SHA256.json` and `BUILDINFO.txt`.
Then open the graphical interface:

```sh
.venv/bin/python release-tools/app.py
```

Use `--deps-prefix` and `--glm-include` for an existing installation of the 3DS
dependencies; `--skip-host-tools` uses packaging tools that are already installed;
`--runtime-out` writes the result somewhere else than `release-tools/runtime`.
See `python release-tools/build_source.py --help`.

`python release-tools/setup_game.py --build-engine --game YOUR_GAME_DIRECTORY` builds the
engine and then creates the packages with it, without touching `release-tools/runtime`
(`--engine-work` chooses the build folder).

To check a packaged app without the GUI, run its executable with `--verify-bundle`.
`ARX_APP_VERIFY_RESULT` names the JSON result, `ARX_APP_VERIFY_BUILD_ENGINE` is a folder in
which to build the engine from the bundled sources (log: `verify-build.log`), and
`ARX_APP_VERIFY_GAME` with `ARX_APP_VERIFY_OUTPUT` also creates packages.

The public build uses the port's package artwork, `tools/3ds/icon.png`, `banner.png` and
`banner.wav`, made from the game's title picture and sound effects (see `THIRD_PARTY.md`),
and the Homebrew splash. If one of the three files is absent, generated placeholders are
used instead. The game menu and game modifications are reconstructed from your own copy.
The packager also accepts `ART_DIR` containing those three files. Modified Nintendo boot
artwork and console keys are excluded from the public project.

## Port files and recipes

`ArxLibertatis/data/3ds` holds the port files in the layout of the card. What the console
needs in both gameplay modes keeps its path (menu scene, `localisation/*_900_*`, interface
pictures). What changes the game lies under `port/`, which the engine reads last and only
when the game is played with the additions of the port; texts about the additions are in
`port/localisation/xtext_*_901_3ds.ini`. The Russian file must hold every key of the
default one, or English text stays on top of the game's Russian one.

After changing these files, regenerate the recipes with your own game copy:

```sh
python release-tools/make_recipes.py YOUR_GAME_DIRECTORY ArxLibertatis/data/3ds
```

`recipes.json` also records `min_engine` (the builder refuses an older engine) and
`retired`, the paths outside `port/` that older versions wrote and that installing removes
from the card (`RETIRED` in `make_recipes.py`).

## Validation and release preparation

```sh
python3 -m unittest discover -s release-tools/tests -v
```

GitHub Actions is configured to test the installer on Windows, macOS and Linux.
Full resource generation is checked locally using a privately owned copy of the game;
commercial data is not uploaded to CI.

`release-tools/export_project.py` is a tool for the owner of this workspace. It creates
a clean `publish/arx-3ds` directory for GitHub and separate source and installer archives
in `publish/releases`. It does not commit, push or create a public repository.
It refuses to run when `ArxLibertatis/VERSION-3DS` differs from `runtime/VERSION.txt`, or
when the release folder holds anything besides the release files. Only listed folders and
file types are copied (`TREES` and `FILES` in the script): extend them for new kinds of
sources. `--out`, `--release` and `--staging` redirect the output; a trial outside the
workspace may add `--allow-version-mismatch`.
Rebuild the runtime and repeat the export before a new release. Keep the source ZIP
and installer ZIP for the same version together in one release so that binary
recipients can also obtain the corresponding sources.

Do not commit `arx-3ds-private-*`, game archives, saves, dumps, SD contents or keys.
Exclusions are already included. Publish only the clean `publish/arx-3ds` export,
not the whole workspace containing your PC game and test builds.

