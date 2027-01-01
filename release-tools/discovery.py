"""Bounded discovery of installed PC copies; never scans the whole disk."""
import os
from pathlib import Path
import re
import sys
from setup_game import all_cards, cards


def game_folder(path):
    path=Path(path).expanduser()
    for candidate in (path,path/'data'):
        if candidate.is_dir():
            names={p.name.lower() for p in candidate.iterdir() if p.is_file()}
            if {'data.pak','data2.pak','sfx.pak'} <= names and any(n.startswith('loc') and n.endswith('.pak') for n in names) and any(n.startswith('speech') and n.endswith('.pak') for n in names):
                return candidate.resolve()
    return None


def find_games(extra=()):
    home=Path.home()
    steam=[home/'Library/Application Support/Steam',home/'.local/share/Steam',home/'.steam/steam']
    roots=[home/'Games',home/'GOG Games',Path('/Applications'),Path('/Applications/GOG Games')]
    if sys.platform=='win32':
        for key in ('PROGRAMFILES(X86)','PROGRAMFILES','PROGRAMW6432'):
            if os.environ.get(key):
                steam.append(Path(os.environ[key])/'Steam')
                roots.extend((Path(os.environ[key])/'GOG Galaxy/Games',Path(os.environ[key])/'GOG.com'))
        for drive in ('C:/','D:/','E:/'):
            roots.extend((Path(drive)/'GOG Games',Path(drive)/'Games'))
        try:
            import winreg
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,r'Software\Valve\Steam') as key:
                steam.append(Path(winreg.QueryValueEx(key,'SteamPath')[0]))
        except (ImportError,OSError):pass
    for library in list(steam):
        try:
            vdf=(library/'steamapps/libraryfolders.vdf').read_text(encoding='utf-8',errors='replace')
            for value in re.findall(r'"path"\s*"([^"]+)"',vdf):
                steam.append(Path(value.replace('\\\\','\\')))
        except OSError:pass
    roots.extend(p/'steamapps/common' for p in steam)
    candidates=list(map(Path,extra))
    for root in roots:
        for name in ('Arx Fatalis','ArxFatalis','arx-fatalis','arx fatalis','Arx Fatalis.app/Contents/Resources/drive_c/GOG Games/Arx Fatalis'):
            candidates.append(root/name)
    # Allow a portable copy placed beside the app, without depending on the process working directory.
    app=Path(sys.executable).resolve().parent if getattr(sys,'frozen',False) else Path(__file__).resolve().parent
    if getattr(sys,'frozen',False) and sys.platform=='darwin':
        for parent in Path(sys.executable).resolve().parents:
            if parent.suffix=='.app':
                app=parent.parent
                break
    candidates.extend((app/'Arx Fatalis',app.parent/'Arx Fatalis'))
    found=[]
    for candidate in candidates:
        try:
            valid=game_folder(candidate)
            if valid and valid not in found:found.append(valid)
        except OSError:continue
    return found


def find_cards():
    try:return cards()
    except OSError:return []


def find_all_cards():
    """Records of every card used with a 3DS, including those without custom firmware."""
    try:
        return all_cards()
    except OSError:
        return []
