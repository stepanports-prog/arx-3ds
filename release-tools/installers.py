"""Install what building the engine needs, using only official sources and system dialogs.

The app never asks for, receives or stores a password: administrator rights are requested
by macOS itself, in its Installer or in the dialog of `osascript`.
"""
import os
import shutil
import sys
import threading
import webbrowser
from typing import NamedTuple

import build_source
from build_source import BuildCancelled, LocalizedBuildError, Runner
import engine_build
from i18n import Message

# Where the user gets the devkitPro pacman installer; the app downloads nothing itself.
PACMAN_RELEASES = 'https://github.com/devkitPro/pacman/releases/latest'
# Installed by that package and writable by the administrator only.
PACMAN_DIR = '/opt/devkitpro/pacman/bin'
PACMAN = PACMAN_DIR + '/pacman'
PACMAN_ARGUMENTS = '-Sy --noconfirm 3ds-dev'
# Runs as root: built from constants only.
PACMAN_SCRIPT = ('do shell script "PATH=%s:/usr/bin:/bin:/usr/sbin:/sbin %s %s 2>&1" '
                 'with administrator privileges' % (PACMAN_DIR, PACMAN, PACMAN_ARGUMENTS))
DOWNLOAD_PAGES = {'cmake': 'https://cmake.org/download/',
                  'ninja': 'https://github.com/ninja-build/ninja/releases',
                  'bash': 'https://www.gnu.org/software/bash/'}
BREW_PACKAGES = ('cmake', 'ninja', 'bash')
CLT_KEYS = ('git', 'make', 'cc', 'c++')
APT_PACKAGES = {'cmake': 'cmake', 'ninja': 'ninja-build', 'git': 'git', 'bash': 'bash',
                'make': 'build-essential', 'cc': 'build-essential', 'c++': 'build-essential'}
# The kinds that change this computer and therefore need the user's consent.
INSTALLS = ('clt', 'brew', 'pacman')


class Action(NamedTuple):
    kind: str  # one of INSTALLS, 'page' (open a web page) or 'copy' (copy a command)
    keys: tuple  # the requirements it is for
    packages: tuple = ()
    url: str = ''
    command: str = ''


class Approval(NamedTuple):
    action: Action


def find_brew():
    env = build_source.tool_environment(engine_build.DEVKITPRO_DEFAULT)
    return build_source.find_tool('brew', env)


def find_pacman():
    return PACMAN if os.path.isfile(PACMAN) else None


def actions_for(key, platform=None, brew=None, pacman=None):
    """The steps that provide one requirement, in order. Empty where nothing is offered."""
    platform = platform or sys.platform
    if platform == 'darwin':
        if key == 'devkitpro':
            if not pacman:
                return [Action('page', (key,), url=PACMAN_RELEASES)]
            return [Action('pacman', (key,), command='sudo dkp-pacman ' + PACMAN_ARGUMENTS)]
        if key in CLT_KEYS:
            return [Action('clt', CLT_KEYS, command='xcode-select --install')]
        if key in BREW_PACKAGES:
            if brew:
                return [Action('brew', (key,), packages=(key,), command='brew install ' + key)]
            return [Action('page', (key,), url=DOWNLOAD_PAGES[key])]
    elif platform.startswith('linux'):
        if key == 'devkitpro':
            if pacman:
                return [Action('copy', (key,), command='sudo dkp-pacman -Sy 3ds-dev')]
            return [Action('page', (key,), url=engine_build.DEVKITPRO_GUIDE)]
        if key in APT_PACKAGES:
            return [Action('copy', (key,), command='sudo apt install ' + APT_PACKAGES[key])]
    return []


def plan(keys, platform=None, brew=None, pacman=None):
    """The steps for several requirements: developer tools first, devkitPro after them."""
    steps = [action for key in keys for action in actions_for(key, platform, brew, pacman)]
    result = []
    packages = tuple(package for action in steps if action.kind == 'brew'
                     for package in action.packages)
    for kind in ('clt', 'brew', 'page', 'pacman', 'copy'):
        for action in steps:
            if action.kind != kind:
                continue
            if kind == 'brew':
                action = Action('brew', packages, packages=packages,
                                command='brew install ' + ' '.join(packages))
            if action not in result:
                result.append(action)
    return result


def confirmation(action):
    """What the user is asked before the step is taken."""
    if action.kind == 'clt':
        return Message('Apple\'s Xcode Command Line Tools will be installed ({command}). '
                       'macOS shows its own dialog and may ask for an administrator '
                       'password there.', command=action.command)
    if action.kind == 'brew':
        return Message('Homebrew will download and install: {packages}. Command: {command}. '
                       'No administrator password is needed.',
                       packages=', '.join(action.packages), command=action.command)
    if action.kind == 'pacman':
        return Message('The 3ds-dev packages will be downloaded from the devkitPro servers '
                       'and installed: {command}. macOS will ask for an administrator '
                       'password in its own dialog; this app never sees it. Once the '
                       'installation has started, it cannot be stopped from here.',
                       command=action.command)
    if action.url == PACMAN_RELEASES:
        return Message('The official devkitPro pacman releases page will open: {url}. Download '
                       'the installer for macOS and install it, then come back, click '
                       '"Check again" and press the button once more to install the 3ds-dev '
                       'packages.', url=action.url)
    if action.kind == 'page' and action.keys == ('ninja',):
        return Message('Homebrew (https://brew.sh) was not found. This page will open: {url}. '
                       'Download Ninja, put the ninja program into /usr/local/bin and click '
                       '"Check again".', url=action.url)
    if action.kind == 'page' and action.keys != ('devkitpro',):
        return Message('Homebrew (https://brew.sh) was not found. This page will open: {url}. '
                       'Install the program from there and click "Check again".',
                       url=action.url)
    return Message('The official installation guide will open: {url}', url=action.url)


def approve(action, ask):
    """Permission for one step, or None. `ask` gets the question and answers yes or no."""
    return Approval(action) if ask(confirmation(action)) is True else None


def satisfied(action):
    """Whether a step that continues outside the app has finished."""
    missing = {item.key for item in engine_build.prerequisites().missing}
    return not missing.intersection(action.keys)


class Installer:
    """Takes approved steps. The commands and the browser can be replaced in tests."""

    def __init__(self, log, cancel=None, runner=None, browse=webbrowser.open):
        self.log = log
        self.cancel = cancel or threading.Event()
        self.runner = runner
        self.browse = browse

    def perform(self, approval):
        """'done', or 'waiting' when the installation goes on in a system window."""
        if not isinstance(approval, Approval):
            raise TypeError('An installation needs the approval of the user')
        action = approval.action
        if self.cancel.is_set():
            raise BuildCancelled
        if action.kind == 'page':
            self.browse(action.url)
            return 'done'
        if action.kind == 'clt':
            self._run(['/usr/bin/xcode-select', '--install'])
            return 'waiting'
        if action.kind == 'brew':
            brew = find_brew()
            if not brew or not set(action.packages) <= set(BREW_PACKAGES):
                raise LocalizedBuildError('Homebrew was not found.')
            self._run([brew, 'install', *action.packages])
            return 'done'
        if action.kind == 'pacman':
            self._run(['/usr/bin/osascript', '-e', PACMAN_SCRIPT])
            return 'done'
        raise ValueError('Not an installation: ' + action.kind)

    def _run(self, command):
        refused = []

        def log(line):
            if '(-128)' in line:  # the user closed the password dialog
                refused.append(line)
            self.log(line)

        env = build_source.tool_environment(engine_build.DEVKITPRO_DEFAULT)
        runner = (self.runner or Runner)(env, log, self.cancel)
        try:
            runner.run(command)
        except LocalizedBuildError:
            if refused:
                raise BuildCancelled from None
            raise
