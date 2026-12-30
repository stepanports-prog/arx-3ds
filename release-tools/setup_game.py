#!/usr/bin/env python3
"""Build private Homebrew/FBI SD packages from an owned PC copy of Arx Fatalis."""
import argparse
import ctypes
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
from typing import NamedTuple
import zipfile

from build_source import BuildError
from i18n import DamagedRuntimeError, Joined, LocalizedError, Message, SpaceError

HERE = Path(__file__).resolve().parent


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def card_roots():
    """Places where a removable card may be mounted."""
    if sys.platform == 'win32':
        kernel = ctypes.windll.kernel32
        # SEM_FAILCRITICALERRORS: an empty card reader must not open a system dialog.
        kernel.SetErrorMode(0x0001)
        mask = kernel.GetLogicalDrives()
        return [Path(chr(65+i)+':/') for i in range(26) if mask & (1 << i)
                and kernel.GetDriveTypeW(chr(65+i)+':\\') == 2]
    roots = []
    for base in (Path('/Volumes'), Path('/media'), Path('/run/media'), Path('/mnt')):
        try:
            children = list(base.iterdir()) if base.is_dir() else []
        except OSError:
            continue
        for child in children:
            roots.append(child)
            if base.name == 'media':
                try:
                    if child.is_dir():
                        roots.extend(p for p in child.iterdir() if p.is_dir())
                except OSError:
                    continue
    return roots


# Files and folders left by custom firmware and the homebrew loader.
CFW_TRACES = (('boot.firm', False), ('luma', True), ('boot.3dsx', False))


class CardInfo(NamedTuple):
    path: Path
    console: bool  # has the folder a console creates
    cfw: bool  # has traces of custom firmware
    traces: list  # everything recognised, folders with a trailing slash
    arx: bool  # the game has been installed before
    free: int | None

    @property
    def cfw_traces(self):
        names = {name + ('/' if folder else '') for name, folder in CFW_TRACES}
        return [trace for trace in self.traces if trace in names]


def inspect_card(root):
    """What a volume or folder shows about the console it was used in."""
    if isinstance(root, str):
        root = Path(root)

    def present(name, folder):
        try:
            path = root / name
            return path.is_dir() if folder else path.is_file()
        except OSError:
            return False  # an empty reader or a disconnected volume

    checks = (('Nintendo 3DS', True), *CFW_TRACES, ('3ds/arx', True))
    traces = [name + ('/' if folder else '') for name, folder in checks if present(name, folder)]
    try:
        free = shutil.disk_usage(root).free
    except (OSError, TypeError):
        free = None
    cfw = any(name + ('/' if folder else '') in traces for name, folder in CFW_TRACES)
    return CardInfo(root, 'Nintendo 3DS/' in traces, cfw, traces, '3ds/arx/' in traces, free)


def all_cards():
    """Every candidate volume that was evidently used with a 3DS, with or without CFW."""
    found = {}
    for root in card_roots():
        try:
            card = inspect_card(root)
            if card.console or card.cfw or card.arx:
                resolved = root.resolve()
                found.setdefault(resolved, card._replace(path=resolved))
        except OSError:
            continue
    return [found[path] for path in sorted(found)]


def cards():
    """Cards the game is installed to without asking: only those with custom firmware."""
    return [card.path for card in all_cards() if card.cfw]


def card_skip_reason(found):
    """Why nothing was installed, given the cards present."""
    if any(card.cfw for card in found):
        return 'copying to the card is turned off'
    if found:
        return 'card at %s shows no custom firmware' % found[0].path
    return 'no card with custom firmware found'


def no_cfw_message(path):
    return Message('An SD card from a Nintendo 3DS was found ({path}), but it shows no custom '
                   'firmware (no boot.firm, luma folder or boot.3dsx). Packages will only be '
                   'saved to your computer.', path=path)


def remove_appledouble(path):
    """Delete the macOS "._name" sidecar of a file or folder, but only a real AppleDouble."""
    sidecar = path.with_name('._' + path.name)
    try:
        if sidecar.is_symlink() or not sidecar.is_file():
            return
        with sidecar.open('rb') as stream:
            if stream.read(4) != b'\x00\x05\x16\x07':
                return
        sidecar.unlink()
    except OSError:
        pass


def remove_retired(data, keep, names, backup):
    """Delete port files that older versions left outside port/ on the card.

    `data` is the 3ds/arx folder of the card and `names` are paths relative to it. A path
    for which the folder `keep` (the files of the player's own game) has a file is left
    alone: it gets the player's file. Everything removed is saved in `backup` first.
    """
    from game_data import safe_path
    removed = 0
    for name in names:
        if safe_path(keep, name).is_file():
            continue
        target = safe_path(data, name)
        if not target.is_file():
            continue
        saved = safe_path(backup, name)
        saved.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(target, saved)
        if sha(target) != sha(saved):
            raise LocalizedError('Copy verification failed: {name}', name=name)
        target.unlink()
        if sys.platform == 'darwin':
            remove_appledouble(target)
        removed += 1
    return removed


def install(tree, destination, backup):
    from game_data import safe_path
    changes = []
    for source in sorted(tree.rglob('*')):
        if not source.is_file():
            continue
        rel = source.relative_to(tree).as_posix()
        target = safe_path(destination, rel)
        if target.exists() and sha(source) == sha(target):
            continue
        changes.append((source, target, rel))
    needed = sum(src.stat().st_size for src, _, _ in changes)
    if shutil.disk_usage(destination).free < needed + 16*1024*1024:
        raise SpaceError('Not enough free space on SD card.')
    # Backups stay on the computer; saves and unrelated SD files are never touched.
    for source, target, rel in changes:
        if target.exists():
            saved = safe_path(backup, rel)
            saved.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(target, saved)
        target.parent.mkdir(parents=True, exist_ok=True)
        temporary = target.with_name(target.name + '.arx-installing')
        if temporary.is_symlink():
            raise LocalizedError('Refusing temporary-file symlink: {path}', path=temporary)
        try:
            with source.open('rb') as src, temporary.open('wb') as dst:
                shutil.copyfileobj(src, dst, 1024*1024)
                dst.flush()
                os.fsync(dst.fileno())
            if sha(source) != sha(temporary):
                raise LocalizedError('Copy verification failed: {name}', name=rel)
            temporary.replace(target)
        finally:
            temporary.unlink(missing_ok=True)
        if sys.platform == 'darwin':
            # AppleDouble files show up as junk entries in Homebrew Launcher.
            for written in (target, temporary):
                remove_appledouble(written)
    if sys.platform == 'darwin':
        # macOS also leaves them next to the folders it created on the card, and earlier
        # installations may have left some: clear them for everything this package owns.
        for item in tree.rglob('*'):
            remove_appledouble(safe_path(destination, item.relative_to(tree).as_posix()))
    if hasattr(os, 'sync'):
        os.sync()
    return len(changes)


def make_zip(tree, path, mode, retired=()):
    with zipfile.ZipFile(path, 'w', compression=zipfile.ZIP_STORED, allowZip64=True) as archive:
        for item in sorted(tree.rglob('*')):
            if not item.is_file():
                continue
            name = item.relative_to(tree).as_posix()
            if mode == 'homebrew' and name.startswith('cias/'):
                continue
            if mode == 'fbi' and name.endswith('.3dsx'):
                continue
            archive.write(item, name)
        archive.writestr('INSTALL.txt',
            'PRIVATE PACKAGE: contains your game data; do not upload or redistribute.\n'
            + ('Copy contents to SD root; launch Arx from Homebrew Launcher.\n' if mode == 'homebrew' else
               'Copy contents to SD root; in FBI install cias/arx.cia, then launch the HOME icon.\n')
            + 'New 3DS / New 3DS XL / New 2DS XL only. Keep your existing saves.\n'
            + manual_update(tree, retired))


def manual_update(tree, retired):
    """What to delete by hand when an older version was installed by copying."""
    stale = [name for name in retired if not (tree/'3ds/arx'/name).is_file()]
    if not stale:
        return ''
    return ('\nUpdating a version older than the one in this package by copying by hand:\n'
            'first delete these files from the card (skip the absent ones), or the old port\n'
            'files stay in effect even when you play the original game:\n'
            + ''.join('  3ds/arx/%s\n' % name for name in stale))


def number(version):
    try:
        return tuple(int(part) for part in version.split('.'))
    except ValueError:
        return ()


def check_engine_version(recipe, runtime):
    """Refuse an engine that would not read the additions of the port."""
    from build_info import port_version
    needed = recipe.get('min_engine')
    if needed and number(port_version(runtime)) < number(needed):
        raise LocalizedError('The engine is version {found}, but these port files need {needed} or '
                             'newer. Use a newer app or build the engine from current sources.',
                             found=port_version(runtime), needed=needed)


def unsuitable(report):
    return LocalizedError('The game data is not suitable:\n{problems}',
                          problems=Joined(report.problems, '\n'))


def check_runtime(runtime):
    """The checksums of an engine folder, after comparing them with its files."""
    name = 'SHA256.json'
    try:
        expected = json.loads((runtime/name).read_text())
        if not {'arx.3dsx', 'arx.cia'} <= set(expected):
            raise DamagedRuntimeError('Damaged release runtime: incomplete SHA256.json')
        for name, value in expected.items():
            if sha(runtime/name) != value:
                raise DamagedRuntimeError('Damaged release runtime: {name}', name=name)
    except DamagedRuntimeError:
        raise
    except (OSError, ValueError, TypeError) as error:
        raise DamagedRuntimeError('Damaged release runtime: {name}', name=name) from error
    return expected


def create_packages(game_path, output_path, sd=None, progress=print, report=None,
                    runtime=None, skip_reason=None):
    """Create both packages and, with `sd`, install them.

    `runtime` is the folder of an engine built from source; without it the engine
    included with the app is used. `skip_reason` explains a missing `sd` in BUILD-INFO.txt.
    """
    from build_info import build_info, sd_section
    from game_check import inspect_game
    from game_data import GameData, load_recipe, locate_folder, loose_files, materialize
    output = output_path.expanduser().resolve()
    if output.exists() and any(output.iterdir()):
        raise LocalizedError('Output folder is not empty. Choose a new --output directory.')
    if sd and not sd.is_dir():
        raise LocalizedError('SD folder does not exist: {path}', path=sd)
    if sd and (output.is_relative_to(sd) or sd.is_relative_to(output)):
        raise LocalizedError('Keep the output folder on your computer, outside the SD card.')
    if report is None or report.folder != locate_folder(game_path):
        progress('Checking game data...')
        report = inspect_game(game_path, progress)
    if not report.suitable:
        raise unsuitable(report)
    built = runtime is not None
    runtime = Path(runtime) if built else HERE / 'runtime'
    expected = check_runtime(runtime)
    recipe = load_recipe()
    check_engine_version(recipe, runtime)
    retired = recipe.get('retired', [])
    game = GameData(game_path)
    output.mkdir(parents=True, exist_ok=True)
    # Three copies of the original archives: staging and two private installation ZIPs.
    loose = loose_files(game.folder)
    needed = (sum(p.stat().st_size for p in game.archives)
              + sum(p.stat().st_size for p in loose)) * 3 + 128*1024*1024
    if shutil.disk_usage(output).free < needed:
        raise SpaceError('Not enough disk space to generate two private packages '
                         '(about 3 GB needed).')
    tree = output/'sdcard'
    data = tree/'3ds/arx';data.mkdir(parents=True)
    from game_data import safe_path
    for source in loose:
        target = safe_path(data, source.relative_to(game.folder).as_posix().lower())
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    progress('Generating port data from your PC copy...')
    with tempfile.TemporaryDirectory(prefix='arx-3ds-', dir=output) as work:
        overrides = materialize(game, data, Path(work))
    shutil.copytree(HERE/'core', data, dirs_exist_ok=True)
    for source in game.archives:
        progress('Copying ' + source.name)
        shutil.copyfile(source, data/source.name.lower())
    shutil.copyfile(runtime/'arx.3dsx', data/'arx.3dsx')
    (tree/'cias').mkdir()
    shutil.copyfile(runtime/'arx.cia', tree/'cias/arx.cia')
    additions = sum(1 for p in (data/'port').rglob('*') if p.is_file())
    info = build_info(report, runtime, expected, overrides, built, additions)
    # Looked at before installing, which may itself add files to the card.
    traces = inspect_card(sd).cfw_traces if sd else None
    for path in (data/'BUILD-INFO.txt', output/'BUILD-INFO.txt'):
        path.write_text(info, encoding='utf-8')
    progress('Writing Homebrew and FBI packages...')
    for mode in ('homebrew', 'fbi'):
        make_zip(tree, output/('arx-3ds-'+mode+'-PRIVATE.zip'), mode, retired)
    manifest = {p.relative_to(tree).as_posix():sha(p) for p in sorted(tree.rglob('*')) if p.is_file()}
    (output/'SHA256.json').write_text(json.dumps(manifest, indent=2)+'\n')
    def record(section):
        (output/'BUILD-INFO.txt').write_text(info + section, encoding='utf-8')

    if sd:
        progress('Installing to SD: '+str(sd))
        backup = output/'sd-backup'/datetime.now().strftime('%Y%m%d-%H%M%S')
        try:
            removed = remove_retired(sd/'3ds/arx', data, retired, backup/'3ds/arx')
            if removed:
                progress('Removed %d old port files from the card; copies are in %s'
                         % (removed, backup))
            count = install(tree, sd, backup)
        except (ValueError, OSError) as error:
            record(sd_section(sd, error=error, traces=traces))
            raise
        record(sd_section(sd, count, backup, traces=traces, removed=removed))
        progress('SD updated and verified ('+str(count)+' files). Eject it safely before removal.')
    else:
        record(sd_section(reason=skip_reason))
        progress('Not installed to an SD card. Packages are ready for copying later.')
    progress('Done: '+str(output))
    progress('For the HOME icon, install cias/arx.cia with FBI. Copying alone does not update the installed title.')
    return output


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game', type=Path, help='PC game folder or its data subfolder')
    p.add_argument('--output', type=Path, default=Path.cwd()/('arx-3ds-private-'+datetime.now().strftime('%Y%m%d-%H%M%S')))
    p.add_argument('--sd', type=Path, help='Explicit SD root; otherwise detect a console SD')
    p.add_argument('--no-sd', action='store_true', help='Only generate packages')
    p.add_argument('--build-engine', action='store_true',
                   help='Build the engine from source first (macOS/Linux, needs devkitPro)')
    p.add_argument('--engine-work', type=Path,
                   help='Folder for the engine build (default: the user cache folder)')
    p.add_argument('--check-only', action='store_true',
                   help='Only check the game data: exit code 0 if suitable, 2 if not')
    args = p.parse_args()
    if args.sd and args.no_sd:
        p.error('--sd and --no-sd cannot be combined')
    if args.game is None:
        try:
            import tkinter as tk
            from tkinter import filedialog
            app = tk.Tk();app.withdraw()
            selected = filedialog.askdirectory(title='Select your Arx Fatalis folder')
            app.destroy()
            if not selected:
                return 1
            args.game = Path(selected)
        except ImportError:
            p.error('Use --game PATH (or install Python tkinter for the folder picker).')
    try:
        from game_check import format_report, inspect_game, summary_line
        if args.check_only:
            report = inspect_game(args.game)
            print(format_report(report), end='')
            return 0 if report.suitable else 2
        found = [] if args.no_sd or args.sd else all_cards()
        ready = [card.path for card in found if card.cfw]
        if len(ready) > 1:
            raise ValueError('Multiple console cards found; use --sd PATH: '
                             + ', '.join(map(str, ready)))
        skip_reason = None
        if args.sd:
            sd = args.sd.expanduser().resolve()
            if sd.is_dir() and not inspect_card(sd).cfw:
                print('WARNING: %s shows no custom firmware (no boot.firm, luma folder or '
                      'boot.3dsx). Copying there anyway, as requested.' % sd, file=sys.stderr)
        else:
            sd = ready[0] if ready else None
            if sd is None and not args.no_sd:
                skip_reason = card_skip_reason(found)
                if found:
                    print(no_cfw_message(found[0].path))
        report = inspect_game(args.game)
        print(summary_line(report))
        runtime = None
        if args.build_engine:
            # Do not spend a long build on a game that would be refused afterwards.
            if not report.suitable:
                raise unsuitable(report)
            if args.output.exists() and any(args.output.iterdir()):
                raise ValueError('Output folder is not empty. Choose a new --output directory.')
            from engine_build import build_engine
            runtime = build_engine(lambda line: print(line, flush=True), work=args.engine_work)
        create_packages(args.game, args.output, sd, report=report, runtime=runtime,
                        skip_reason=skip_reason)
        return 0
    except KeyboardInterrupt:
        print('Cancelled.', file=sys.stderr)
        return 1
    except (ValueError, OSError, ImportError, KeyError, EOFError, BuildError) as error:
        print('ERROR: '+str(error), file=sys.stderr)
        if isinstance(error, ImportError):
            print('Install the Python modules: python -m pip install -r requirements.txt',
                  file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
