from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from discovery import find_games, game_folder


def make_game(root):
    root.mkdir(parents=True)
    for name in ('data.pak','data2.pak','sfx.pak','loc.pak','speech.pak'):
        (root/name).write_bytes(b'fixture')


class DiscoveryTests(unittest.TestCase):
    def test_game_root_and_data_folder_and_incomplete_copy(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);make_game(root/'Arx Fatalis/data')
            self.assertEqual(game_folder(root/'Arx Fatalis'),(root/'Arx Fatalis/data').resolve())
            self.assertEqual(game_folder(root/'Arx Fatalis/data'),(root/'Arx Fatalis/data').resolve())
            (root/'Arx Fatalis/data/speech.pak').unlink()
            self.assertIsNone(game_folder(root/'Arx Fatalis'))

    def test_steam_custom_library(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);home=root/'home';steam=home/'.local/share/Steam/steamapps'
            steam.mkdir(parents=True)
            custom=root/'Second library'
            make_game(custom/'steamapps/common/Arx Fatalis/data')
            (steam/'libraryfolders.vdf').write_text('"libraryfolders" { "1" { "path" "'+str(custom).replace('\\','\\\\')+'" } }')
            with patch('discovery.Path.home',return_value=home):found=find_games()
            self.assertIn((custom/'steamapps/common/Arx Fatalis/data').resolve(),found)

    def test_steam_library_with_a_non_ascii_name(self):
        # Steam writes the file in UTF-8 whatever the system code page is.
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);home=root/'home';steam=home/'.local/share/Steam/steamapps'
            steam.mkdir(parents=True)
            custom=root/'Игры Jeux'
            make_game(custom/'steamapps/common/Arx Fatalis/data')
            (steam/'libraryfolders.vdf').write_text('"libraryfolders" { "1" { "path" "'+str(custom).replace('\\','\\\\')+'" } }',encoding='utf-8')
            with patch('discovery.Path.home',return_value=home):found=find_games()
            self.assertIn((custom/'steamapps/common/Arx Fatalis/data').resolve(),found)

    def test_explicit_portable_copy(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);make_game(root/'portable/data')
            found=find_games([root/'portable',root/'portable/data'])
            self.assertEqual(found.count((root/'portable/data').resolve()),1)


if __name__=='__main__':unittest.main()
