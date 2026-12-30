import os
from pathlib import Path
import sys
import unittest
import urllib.parse
from unittest.mock import patch

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import build_source
import engine_build
import installers

KEYS = ('devkitpro', 'cmake', 'ninja', 'git', 'bash', 'make', 'cc', 'c++')


def kinds(key, **options):
    return [action.kind for action in installers.actions_for(key, **options)]


class ChoiceTests(unittest.TestCase):
    def test_every_requirement_has_a_key(self):
        with patch.object(engine_build, 'build_supported', return_value=True), \
                patch.object(engine_build, '_bundled_or_repository', return_value=HERE):
            items = engine_build.prerequisites().items
        self.assertEqual(tuple(item.key for item in items), KEYS)

    def test_macos_with_homebrew(self):
        options = dict(platform='darwin', brew='/opt/homebrew/bin/brew', pacman=None)
        self.assertEqual({key: kinds(key, **options) for key in KEYS}, {
            'devkitpro': ['page'], 'cmake': ['brew'], 'ninja': ['brew'],
            'bash': ['brew'], 'git': ['clt'], 'make': ['clt'], 'cc': ['clt'], 'c++': ['clt']})
        self.assertEqual(kinds('devkitpro', platform='darwin', pacman=installers.PACMAN),
                         ['pacman'])

    def test_macos_without_homebrew_opens_download_pages(self):
        options = dict(platform='darwin', brew=None, pacman=None)
        for key in ('cmake', 'ninja', 'bash'):
            action, = installers.actions_for(key, **options)
            self.assertEqual((action.kind, action.url), ('page', installers.DOWNLOAD_PAGES[key]))
        self.assertEqual(kinds('git', **options), ['clt'])

    def test_devkitpro_installer_is_left_to_the_user(self):
        action, = installers.actions_for('devkitpro', platform='darwin', pacman=None)
        self.assertEqual(action.url, installers.PACMAN_RELEASES)
        self.assertIn('Check again', installers.confirmation(action))
        parts = urllib.parse.urlsplit(action.url)
        self.assertEqual((parts.scheme, parts.netloc, parts.path),
                         ('https', 'github.com', '/devkitPro/pacman/releases/latest'))
        source = (HERE / 'installers.py').read_text(encoding='utf-8')
        for word in ('urlopen', 'urllib', 'urlretrieve', '/usr/bin/open', '.pkg'):
            self.assertNotIn(word, source)

    def test_linux_copies_commands_or_opens_the_guide(self):
        for key in KEYS[1:]:
            self.assertEqual(kinds(key, platform='linux', pacman=None), ['copy'])
        guide, = installers.actions_for('devkitpro', platform='linux', pacman=None)
        self.assertEqual((guide.kind, guide.url), ('page', engine_build.DEVKITPRO_GUIDE))
        self.assertEqual(kinds('devkitpro', platform='linux', pacman=installers.PACMAN),
                         ['copy'])

    def test_windows_offers_nothing(self):
        for key in KEYS:
            self.assertEqual(kinds(key, platform='win32', brew='brew', pacman=None), [])
        self.assertEqual(installers.plan(KEYS, platform='win32'), [])

    def test_plan_is_ordered_and_without_repetitions(self):
        steps = installers.plan(KEYS, platform='darwin', brew='brew', pacman=None)
        self.assertEqual([step.kind for step in steps], ['clt', 'brew', 'page'])
        self.assertEqual(steps[1].packages, ('cmake', 'ninja', 'bash'))


class SafetyTests(unittest.TestCase):
    def setUp(self):
        self.commands, self.pages, self.log = [], [], []
        self.failure = None

    def installer(self, cancel=None):
        case = self

        class FakeRunner:
            def __init__(self, env, log, cancel):
                self.log = log

            def run(self, command):
                case.commands.append([str(part) for part in command])
                if case.failure:
                    self.log(case.failure)
                    raise build_source.LocalizedBuildError(
                        'Command failed with exit code {code}: {command}', code=1, command='x')

        return installers.Installer(self.log.append, cancel, FakeRunner, self.pages.append)

    def approved(self, kind):
        action = next(step for step in installers.plan(KEYS, 'darwin', 'brew', installers.PACMAN)
                      if step.kind == kind)
        return installers.approve(action, lambda _question: True)

    def test_nothing_happens_without_consent(self):
        for action in installers.plan(KEYS, 'darwin', 'brew', None):
            asked = []
            for answer in (False, None):
                self.assertIsNone(installers.approve(
                    action, lambda question, value=answer: asked.append(question) or value))
            self.assertEqual(len(asked), 2)
            with self.assertRaises(TypeError):
                self.installer().perform(action)
        self.assertEqual((self.commands, self.pages), ([], []))

    def test_questions_name_the_source_and_the_password(self):
        steps = {step.kind: str(installers.confirmation(step))
                 for step in installers.plan(KEYS, 'darwin', 'brew', installers.PACMAN)}
        for kind in ('clt', 'pacman'):
            self.assertIn('administrator password', steps[kind])
        self.assertIn('No administrator password', steps['brew'])
        self.assertIn('cmake, ninja, bash', steps['brew'])

    def test_commands(self):
        installer = self.installer()
        self.assertEqual(installer.perform(self.approved('clt')), 'waiting')
        with patch.object(installers, 'find_brew', return_value='/opt/homebrew/bin/brew'):
            self.assertEqual(installer.perform(self.approved('brew')), 'done')
        self.assertEqual(installer.perform(self.approved('pacman')), 'done')
        self.assertEqual(self.commands, [
            ['/usr/bin/xcode-select', '--install'],
            ['/opt/homebrew/bin/brew', 'install', 'cmake', 'ninja', 'bash'],
            ['/usr/bin/osascript', '-e', installers.PACMAN_SCRIPT]])

    def test_the_password_is_only_the_business_of_the_system(self):
        self.assertIn('with administrator privileges', installers.PACMAN_SCRIPT)
        for word in ('password', 'sudo', 'user name'):
            self.assertNotIn(word, installers.PACMAN_SCRIPT)
        source = (HERE / 'installers.py').read_text(encoding='utf-8')
        for word in ('getpass', 'askstring', "show='*'", 'shell=True', 'xattr', 'spctl'):
            self.assertNotIn(word, source)

    def test_cancel_stops_before_a_step(self):
        cancel = installers.threading.Event()
        cancel.set()
        with self.assertRaises(build_source.BuildCancelled):
            self.installer(cancel).perform(self.approved('clt'))
        self.assertEqual(self.commands, [])

    def test_closed_password_dialog_is_a_cancellation(self):
        self.failure = 'execution error: User canceled. (-128)'
        with self.assertRaises(build_source.BuildCancelled):
            self.installer().perform(self.approved('pacman'))
        self.failure = 'error: failed to synchronize'
        with self.assertRaisesRegex(build_source.BuildError, 'exit code 1'):
            self.installer().perform(self.approved('pacman'))


if __name__ == '__main__':
    unittest.main()
