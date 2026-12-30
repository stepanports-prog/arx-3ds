"""Interface translations.

The English source string is the key. Texts that end up in BUILD-INFO.txt, on the command
line and in logs stay English: a `Message` *is* its English text and is only translated
when the window asks for it with `render(message, tr)`.
"""
import ctypes
import json
import locale
import os
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
LOCALES = HERE / 'locales'
# Codes and the names the languages use for themselves, in menu order.
LANGUAGES = (('en', 'English'), ('ru', 'Русский'), ('de', 'Deutsch'), ('fr', 'Français'),
             ('es', 'Español'), ('it', 'Italiano'))
CODES = tuple(code for code, _name in LANGUAGES)
APP_NAME = 'Arx 3DS Builder'
CONFIG_OVERRIDE = 'ARX_BUILDER_CONFIG_DIR'

_language = 'en'
_catalogs = {}


def load_catalog(code):
    """The translations of one language. Raises if the file is missing or not a catalog."""
    catalog = json.loads((LOCALES / (code + '.json')).read_text(encoding='utf-8'))
    if not isinstance(catalog, dict) or not all(
            isinstance(value, str) and value for value in catalog.values()):
        raise ValueError('Not a translation catalog: ' + code)
    return catalog


def _catalog(code):
    if code not in _catalogs:
        try:
            _catalogs[code] = {} if code == 'en' else load_catalog(code)
        except (OSError, ValueError):
            _catalogs[code] = {}  # a damaged catalog leaves the interface in English
    return _catalogs[code]


def language():
    return _language


def set_language(code):
    global _language
    _language = code if code in CODES else 'en'


def tr(template, /, **params):
    """The template in the current language, filled in; the English one if that fails."""
    for text in (_catalog(_language).get(template), template):
        if text is None:
            continue
        try:
            return text.format(**params)
        except Exception:  # a broken translation must never break the window
            pass
    return template


def render(value, translator=None):
    """The text of a message or localized error; other values are shown as they are."""
    method = getattr(value, 'render', None) if translator else None
    return method(translator) if method else str(value)


def _rendered(params, translator):
    return {key: render(value, translator) if hasattr(value, 'render') else value
            for key, value in params.items()}


class Message(str):
    """An English text that remembers its template, so that it can be translated."""

    def __new__(cls, template, /, **params):
        message = super().__new__(cls, template.format(**params))
        message.template = template
        message.params = params
        return message

    def render(self, translator):
        return translator(self.template, **_rendered(self.params, translator))


class Joined(str):
    """Several texts, each translated on its own, behind one separator."""

    def __new__(cls, parts, separator):
        parts = tuple(parts)
        joined = super().__new__(cls, separator.join(map(str, parts)))
        joined.parts = parts
        joined.separator = separator
        return joined

    def render(self, translator):
        return self.separator.join(render(part, translator) for part in self.parts)


class Localized:
    """Mixin for exceptions: str() is the English text, render() the translated one."""

    def __init__(self, template, /, **params):
        super().__init__(template.format(**params))
        self.template = template
        self.params = params

    @classmethod
    def of(cls, message):
        """The exception for a message that was declared elsewhere."""
        return cls(message.template, **message.params)

    def render(self, translator):
        return translator(self.template, **_rendered(self.params, translator))


class LocalizedError(Localized, ValueError):
    """An error the user sees."""


class EditionError(LocalizedError):
    """The game files are not the supported edition."""


class SpaceError(LocalizedError):
    """A disk or card is full."""


class DamagedRuntimeError(LocalizedError):
    """The engine shipped with the app is missing or damaged."""


def normalize(value):
    """'ru_RU.UTF-8', 'ru-RU' and 'ru' are all 'ru'; unsupported languages are English."""
    code = re.split(r'[-_.@]', str(value or '').strip())[0].lower()
    return code if code in CODES else 'en'


def _environment_language():
    for name in ('LANGUAGE', 'LC_ALL', 'LC_MESSAGES', 'LANG'):
        value = os.environ.get(name, '').split(':')[0]
        if value:
            return value
    return 'en'


def _macos_language():
    # A graphical app usually has no LANG; the system keeps the preference list.
    try:
        output = subprocess.run(['/usr/bin/defaults', 'read', '-g', 'AppleLanguages'],
                                capture_output=True, text=True, timeout=5, check=True).stdout
        first = re.search(r'[A-Za-z]{2,3}(?:[-_][A-Za-z0-9]+)*', output)
        if first:
            return first.group()
    except (OSError, subprocess.SubprocessError, UnicodeError):
        pass
    return _environment_language()


def detect_system_language():
    try:
        if sys.platform == 'darwin':
            value = _macos_language()
        elif sys.platform == 'win32':
            value = locale.windows_locale[ctypes.windll.kernel32.GetUserDefaultUILanguage()]
        else:
            value = _environment_language()
        return normalize(value)
    except Exception:  # an unknown system setting must not stop the app
        return 'en'


def config_dir():
    override = os.environ.get(CONFIG_OVERRIDE)
    if override:
        return Path(override)
    if sys.platform == 'win32':
        return Path(os.environ.get('APPDATA') or Path.home() / 'AppData/Roaming') / APP_NAME
    if sys.platform == 'darwin':
        return Path.home() / 'Library/Application Support' / APP_NAME
    return Path(os.environ.get('XDG_CONFIG_HOME') or Path.home() / '.config') / 'arx-3ds-builder'


def load_settings():
    try:
        settings = json.loads((config_dir() / 'settings.json').read_text(encoding='utf-8'))
    except (OSError, ValueError, RuntimeError, RecursionError):
        return {}
    return settings if isinstance(settings, dict) else {}


def save_settings(**changes):
    """Remember settings. A folder that cannot be written only loses the preference."""
    settings = {**load_settings(), **changes}
    try:
        folder = config_dir()
        folder.mkdir(parents=True, exist_ok=True)
        temporary = folder / 'settings.json.tmp'
        temporary.write_text(json.dumps(settings, indent=2) + '\n', encoding='utf-8')
        temporary.replace(folder / 'settings.json')
    except (OSError, RuntimeError):
        pass


def init_language():
    """The language chosen earlier, or else the one of the system."""
    chosen = load_settings().get('language')
    set_language(chosen if chosen in CODES else detect_system_language())
    return _language
