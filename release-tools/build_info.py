"""BUILD-INFO.txt: a record of what the packages were built from."""
from datetime import datetime
import json
from pathlib import Path
import platform

from game_check import detail_lines, summary_line

PORT_AUTHOR = 'Stepan Orlov'
SUPPORT_URL = 'https://boosty.to/stepan_ports'


def port_version(runtime):
    try:
        return (runtime / 'VERSION.txt').read_text(encoding='utf-8').strip() or 'unknown'
    except (OSError, UnicodeDecodeError):
        return 'unknown'


def short_path(path):
    """Hide the account name: show the home folder as ~."""
    path = Path(path)
    home = Path.home().resolve()
    if path.is_relative_to(home):
        return '~/' + path.relative_to(home).as_posix()
    return str(path)


def engine_origin(runtime, built):
    """Where the engine came from, as lines of the Engine section."""
    if not built:
        return ['  Origin: included with the app (prebuilt)']
    lines = ['  Origin: built from source on this computer']
    try:
        record = json.loads((runtime / 'TOOLCHAIN.json').read_text(encoding='utf-8'))
        lines += ['  devkitARM: ' + record['compiler'],
                  '  devkitPro: ' + short_path(record['devkitpro'])]
    except (OSError, ValueError, KeyError):
        pass  # a runtime built by build_source.py alone has no toolchain record
    return lines


def build_info(report, runtime, engine_hashes, overrides, built=False, additions=0):
    import numpy
    import PIL
    lines = [
        'Arx 3DS Builder - build information',
        '',
        'Created: ' + datetime.now().astimezone().strftime('%Y-%m-%d %H:%M:%S %z'),
        'Port version: ' + port_version(runtime),
        'System: %s %s (%s)' % (platform.system(), platform.release(), platform.machine()),
        'Python %s, Pillow %s, numpy %s' % (platform.python_version(), PIL.__version__,
                                            numpy.__version__),
        '',
        'Engine:',
        *engine_origin(runtime, built),
    ]
    for name in ('arx.3dsx', 'arx.cia'):
        lines.append('  %s  %d bytes' % (name, (runtime / name).stat().st_size))
        lines.append('    SHA-256 ' + engine_hashes[name])
    lines += [
        '',
        'Game data:',
        'Source folder: ' + short_path(report.folder),
        summary_line(report),
        *detail_lines(report),
        'Warnings:' + ('' if report.warnings else ' none'),
        *('  - ' + warning for warning in report.warnings),
        '',
        'Port overrides generated: %d (all verified by SHA-256)' % overrides,
        'Of them in 3ds/arx/port/, used only when playing with the additions of the port: %d'
        % additions,
        '',
        'PRIVATE: this package contains data from your copy of the game. '
        'Do not upload or share it.',
    ]
    return '\n'.join(lines) + '\n'


def sd_section(card=None, updated=0, backup=None, error=None, traces=None, reason=None,
               removed=0):
    """The SD card section. `traces` lists the custom firmware files seen on the card."""
    lines = ['', 'SD card:']
    if card is None:
        lines.append('  not installed (%s)' % (reason or 'no card selected'))
        return '\n'.join(lines) + '\n'
    seen = [] if traces is None else [
        '  Custom firmware traces: ' + (', '.join(traces) or 'none')]
    if error is not None:
        lines.append('  %s: installation failed: %s' % (short_path(card), error))
        lines += seen
    else:
        lines.append('  Card: ' + short_path(card))
        lines.append('  Files updated: %d' % updated)
        if removed:
            lines.append('  Old port files removed: %d' % removed)
        lines.append('  Backup of replaced files: '
                     + (short_path(backup) if backup.exists() else 'none (nothing was replaced)'))
        lines += seen
    return '\n'.join(lines) + '\n'
