import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
from game_data import safe_path, GameData
from pak.pakfat import parse
from setup_game import install, make_zip, cards, main


class InstallerTests(unittest.TestCase):
    def test_path_traversal_and_symlink_escape_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)/'root';root.mkdir()
            for value in ('../save', '/save', 'a/../../save', 'C:/save', 'a\\..\\save'):
                with self.assertRaises(ValueError):safe_path(root,value)
            if sys.platform != 'win32':
                (root/'link').symlink_to(Path(d),target_is_directory=True)
                with self.assertRaises(ValueError):safe_path(root,'link/save')

    def test_install_backup_save_preservation_and_noop(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);tree=root/'tree';sd=root/'sd';backup=root/'backup'
            (tree/'3ds/arx').mkdir(parents=True);(sd/'3ds/arx').mkdir(parents=True)
            (tree/'3ds/arx/arx.3dsx').write_bytes(b'new')
            (sd/'3ds/arx/arx.3dsx').write_bytes(b'old')
            (sd/'save.sav').write_bytes(b'unmodified save')
            self.assertEqual(install(tree,sd,backup),1)
            self.assertEqual((backup/'3ds/arx/arx.3dsx').read_bytes(),b'old')
            self.assertEqual((sd/'3ds/arx/arx.3dsx').read_bytes(),b'new')
            self.assertEqual((sd/'save.sav').read_bytes(),b'unmodified save')
            self.assertEqual(install(tree,sd,backup),0)

    def test_failed_copy_does_not_replace_existing_binary(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);tree=root/'tree';sd=root/'sd';tree.mkdir();sd.mkdir()
            (tree/'file').write_bytes(b'new');(sd/'file').write_bytes(b'old')
            import shutil
            usage=shutil.disk_usage(sd)
            with patch('setup_game.shutil.disk_usage',return_value=usage),patch('setup_game.shutil.copyfileobj',side_effect=OSError('removed card')):
                with self.assertRaises(OSError):install(tree,sd,root/'backup')
            self.assertEqual((sd/'file').read_bytes(),b'old')
            self.assertFalse((sd/'file.arx-installing').exists())

    def test_distinct_package_contents(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);tree=root/'tree'
            for name in ('3ds/arx/data.pak','3ds/arx/arx.3dsx','cias/arx.cia'):
                p=tree/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b'test')
            for mode in ('homebrew','fbi'):
                out=root/(mode+'.zip');make_zip(tree,out,mode)
                with zipfile.ZipFile(out) as z:
                    self.assertIsNone(z.testzip());names=z.namelist()
                    self.assertIn('3ds/arx/data.pak',names)
                    self.assertEqual('cias/arx.cia' in names,mode=='fbi')
                    self.assertEqual('3ds/arx/arx.3dsx' in names,mode=='homebrew')
                    self.assertIn(b'PRIVATE',z.read('INSTALL.txt'))

    def test_uncompressed_pak_uses_stored_size(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            payload=b'test';fat=b'test/\0'+struct.pack('<I',1)+b'empty.asl\0'+struct.pack('<4I',4,0,0,4)
            for name in ('data','data2','loc','sfx','speech'):
                (root/(name+'.pak')).write_bytes(struct.pack('<I',8)+payload+struct.pack('<I',len(fat))+fat)
            game=GameData(root)
            self.assertEqual(game.read('test/empty.asl'),payload)

    def test_missing_game_does_not_create_output(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);out=root/'out'
            with patch.object(sys,'argv',['setup_game.py','--game',d,'--output',str(out),'--no-sd']):
                self.assertEqual(main(),1)
            self.assertFalse(out.exists())


if __name__=='__main__':unittest.main()
