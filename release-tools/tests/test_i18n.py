import ast
import json
import os
from pathlib import Path
import string
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_source
import game_check
import i18n
import synthetic
from test_check import SyntheticCase

# Calls whose first argument is a translatable template.
TEMPLATE_CALLS = ('tr', 'Message', 'LocalizedError', 'EditionError', 'SpaceError',
                  'DamagedRuntimeError', 'LocalizedBuildError')
TRANSLATED = [code for code in i18n.CODES if code != 'en']


def scan_sources():
    """The literal templates of all modules, and the places that pass something else."""
    templates, computed = set(), []
    for path in sorted(HERE.glob('*.py')):
        for node in ast.walk(ast.parse(path.read_text(encoding='utf-8'))):
            if not isinstance(node, ast.Call):
                continue
            function = node.func
            name = getattr(function, 'id', getattr(function, 'attr', None))
            if name not in TEMPLATE_CALLS or not node.args:
                continue
            first = node.args[0]
            if isinstance(first, ast.Constant) and isinstance(first.value, str):
                templates.add(first.value)
            else:
                computed.append((path.name, node.lineno))
    return templates, computed


def placeholders(text):
    return sorted((field, spec, conversion or '')
                  for _text, field, spec, conversion in string.Formatter().parse(text)
                  if field is not None)


class CatalogTests(unittest.TestCase):
    def setUp(self):
        self.templates, self.computed = scan_sources()

    def test_every_template_is_a_literal(self):
        # A computed first argument would be invisible to the completeness check.
        self.assertEqual(self.computed, [])

    def test_every_localized_class_is_scanned(self):
        def subclasses(cls):
            for child in cls.__subclasses__():
                yield child
                yield from subclasses(child)

        self.assertIn(build_source.LocalizedBuildError, list(subclasses(i18n.Localized)))
        for cls in subclasses(i18n.Localized):
            self.assertIn(cls.__name__, TEMPLATE_CALLS)

    def test_catalogs_match_the_sources_exactly(self):
        self.assertGreater(len(self.templates), 100)
        self.assertEqual(sorted(path.stem for path in i18n.LOCALES.glob('*.json')),
                         sorted(TRANSLATED))
        for code in TRANSLATED:
            with self.subTest(language=code):
                catalog = i18n.load_catalog(code)
                self.assertEqual(sorted(self.templates - set(catalog)), [], 'untranslated')
                self.assertEqual(sorted(set(catalog) - self.templates), [], 'unused')
                for template, translated in catalog.items():
                    self.assertTrue(translated.strip(), template)

    def test_placeholders_are_preserved(self):
        for code in TRANSLATED:
            for template, translated in i18n.load_catalog(code).items():
                with self.subTest(language=code, template=template):
                    self.assertEqual(placeholders(translated), placeholders(template))


class LanguageCase(unittest.TestCase):
    def setUp(self):
        self.addCleanup(i18n.set_language, i18n.language())
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        environment = patch.dict(os.environ, {i18n.CONFIG_OVERRIDE: str(self.root / 'config')})
        environment.start()
        self.addCleanup(environment.stop)


class TranslatorTests(LanguageCase):
    def test_translation_and_fallbacks(self):
        catalog = {'Hello {name}': 'Привет, {name}', 'Broken {name}': 'Сломано {nmae}',
                   'Braces {name}': 'Скобка { {name}'}
        with patch.dict(i18n._catalogs, {'ru': catalog}):
            i18n.set_language('ru')
            self.assertEqual(i18n.tr('Hello {name}', name='Arx'), 'Привет, Arx')
            self.assertEqual(i18n.tr('Unknown {name}', name='Arx'), 'Unknown Arx')
            self.assertEqual(i18n.tr('Broken {name}', name='Arx'), 'Broken Arx')
            self.assertEqual(i18n.tr('Braces {name}', name='Arx'), 'Braces Arx')
            self.assertEqual(i18n.tr('No value {name}'), 'No value {name}')

    def test_damaged_catalog_leaves_english(self):
        (self.root / 'ru.json').write_text('{broken', encoding='utf-8')
        with patch.object(i18n, 'LOCALES', self.root), patch.dict(i18n._catalogs, clear=True):
            i18n.set_language('ru')
            self.assertEqual(i18n.tr('Close'), 'Close')

    def test_unknown_language_is_english(self):
        i18n.set_language('xx')
        self.assertEqual(i18n.language(), 'en')

    def test_messages_and_errors_stay_english_until_rendered(self):
        error = i18n.LocalizedError('Missing {role}.pak in {folder}', role='sfx',
                                    folder=Path('game'))
        self.assertIsInstance(error, ValueError)
        self.assertEqual(str(error), 'Missing sfx.pak in game')
        i18n.set_language('ru')
        self.assertEqual(str(error), 'Missing sfx.pak in game')
        self.assertIn('sfx.pak', i18n.render(error, i18n.tr))
        self.assertNotEqual(i18n.render(error, i18n.tr), str(error))
        self.assertEqual(i18n.render(OSError('plain'), i18n.tr), 'plain')
        build = build_source.LocalizedBuildError('Cannot run {command}: {error}',
                                                 command='git', error='no')
        self.assertIsInstance(build, build_source.BuildError)
        self.assertEqual(str(build), 'Cannot run git: no')


class DetectionTests(LanguageCase):
    def environment(self, **values):
        clean = {name: '' for name in ('LANGUAGE', 'LC_ALL', 'LC_MESSAGES', 'LANG')}
        return patch.dict(os.environ, {**clean, **values})

    def test_normalize(self):
        for value in ('ru', 'ru_RU', 'ru-RU', 'ru_RU.UTF-8', 'RU'):
            self.assertEqual(i18n.normalize(value), 'ru')
        for value in ('pt_BR', 'C', 'POSIX', '', None):
            self.assertEqual(i18n.normalize(value), 'en')

    def test_macos_uses_the_first_system_language(self):
        def answer(text):
            return patch.object(i18n.subprocess, 'run', return_value=subprocess.CompletedProcess(
                [], 0, stdout=text))

        with patch.object(i18n.sys, 'platform', 'darwin'), self.environment(LANG='it_IT'):
            with answer('(\n    "de-DE",\n    "en-US"\n)\n'):
                self.assertEqual(i18n.detect_system_language(), 'de')
            with answer('(\n    "pt-BR",\n    "ru-RU"\n)\n'):
                self.assertEqual(i18n.detect_system_language(), 'en')
            with patch.object(i18n.subprocess, 'run', side_effect=OSError('no defaults')):
                self.assertEqual(i18n.detect_system_language(), 'it')

    def test_windows_uses_the_interface_language(self):
        with patch.object(i18n.sys, 'platform', 'win32'), \
                patch.object(i18n.ctypes, 'windll', create=True) as windll:
            windll.kernel32.GetUserDefaultUILanguage.return_value = 0x0419
            self.assertEqual(i18n.detect_system_language(), 'ru')
            windll.kernel32.GetUserDefaultUILanguage.return_value = 0x040c
            self.assertEqual(i18n.detect_system_language(), 'fr')
            windll.kernel32.GetUserDefaultUILanguage.side_effect = OSError('no')
            self.assertEqual(i18n.detect_system_language(), 'en')

    def test_linux_reads_the_environment_in_order(self):
        with patch.object(i18n.sys, 'platform', 'linux'):
            for values, expected in (
                    ({'LANGUAGE': 'es:en', 'LANG': 'de_DE.UTF-8'}, 'es'),
                    ({'LC_ALL': 'fr_FR.UTF-8', 'LANG': 'de_DE'}, 'fr'),
                    ({'LC_MESSAGES': 'it_IT'}, 'it'),
                    ({'LANG': 'ru_RU.UTF-8'}, 'ru'),
                    ({}, 'en')):
                with self.subTest(values=values), self.environment(**values):
                    self.assertEqual(i18n.detect_system_language(), expected)


class SettingsTests(LanguageCase):
    def test_written_and_read_back(self):
        self.assertEqual(i18n.load_settings(), {})
        i18n.save_settings(language='de')
        self.assertEqual(i18n.load_settings(), {'language': 'de'})
        self.assertEqual(i18n.init_language(), 'de')

    def test_damaged_file_means_defaults(self):
        path = self.root / 'config/settings.json'
        path.parent.mkdir()
        for content in (b'{broken', b'[1]', b'\xff\xfe', b'{"language": 5}'):
            with self.subTest(content=content):
                path.write_bytes(content)
                with patch.object(i18n, 'detect_system_language', return_value='fr'):
                    self.assertEqual(i18n.init_language(), 'fr')
        i18n.save_settings(language='it')
        self.assertEqual(i18n.init_language(), 'it')

    def test_unwritable_folder_is_ignored(self):
        (self.root / 'config').write_bytes(b'a file, not a folder')
        i18n.save_settings(language='de')
        self.assertEqual(i18n.load_settings(), {})

    def test_folder_per_system(self):
        home = self.root / 'home'
        with patch.dict(os.environ, {i18n.CONFIG_OVERRIDE: '', 'APPDATA': '',
                                     'XDG_CONFIG_HOME': ''}), \
                patch.object(i18n.Path, 'home', return_value=home):
            for system, expected in (
                    ('darwin', 'Library/Application Support/Arx 3DS Builder'),
                    ('win32', 'AppData/Roaming/Arx 3DS Builder'),
                    ('linux', '.config/arx-3ds-builder')):
                with self.subTest(system=system), patch.object(i18n.sys, 'platform', system):
                    self.assertEqual(i18n.config_dir(), home / expected)


class ReportTests(SyntheticCase):
    def setUp(self):
        super().setUp()
        self.addCleanup(i18n.set_language, i18n.language())

    def test_report_is_english_without_a_translator(self):
        synthetic.make_game(self.game)
        report = game_check.inspect_game(self.game)
        english = game_check.format_report(report)
        summary = game_check.summary_line(report)
        i18n.set_language('ru')
        self.assertEqual(game_check.format_report(report), english)
        self.assertEqual(summary, 'Suitable: Arx Fatalis (resources match 1.21) · '
                                  'unknown language · unrecognised data.pak')
        self.assertEqual(game_check.summary_line(report), summary)
        self.assertIn('\nLanguage: not recognised\n', english)
        self.assertIn('  data.pak  %d bytes  (unknown archive)\n'
                      % (self.game / 'data.pak').stat().st_size, english)
        self.assertIn('Unpacked files: 0 (0.0 MB)', english)
        russian = game_check.format_report(report, i18n.tr)
        self.assertTrue(game_check.summary_line(report, i18n.tr).startswith('Подходит: '))
        self.assertIn('неизвестный архив', russian)
        self.assertIn('Предупреждения:', russian)
        self.assertNotIn('Warnings:', russian)
        self.assertNotIn('unknown', russian)

    def test_problems_are_translated_with_their_parts(self):
        synthetic.make_game(self.game, patch_source=b'changed')
        report = game_check.inspect_game(self.game)
        i18n.set_language('ru')
        self.assertTrue(game_check.summary_line(report).startswith(
            'Not suitable: An unmodified full copy'))
        line = game_check.summary_line(report, i18n.tr)
        self.assertTrue(line.startswith('Не подходит: '))
        self.assertNotIn('unmodified', line)
        self.assertIn(synthetic.PATCH_SOURCE, line)


if __name__ == '__main__':
    unittest.main()
