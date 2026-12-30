"""Restore only engine runtime files from the corresponding public installer ZIP."""
import hashlib
import json
from pathlib import Path
import sys
import zipfile

root=Path(__file__).resolve().parent/'runtime';root.mkdir(exist_ok=True)
with zipfile.ZipFile(sys.argv[1]) as archive:
    manifest=json.loads(archive.read('runtime/SHA256.json'))
    # VERSION.txt is absent from releases made before the app showed the port version.
    optional = ['VERSION.txt'] if 'VERSION.txt' in manifest else []
    for name in ['arx.3dsx', 'arx.cia'] + optional:
        data=archive.read('runtime/'+name)
        if hashlib.sha256(data).hexdigest()!=manifest[name]:raise SystemExit('Runtime checksum mismatch: '+name)
        (root/name).write_bytes(data)
    # The record of how the engine was built travels with it; the manifest does not list it.
    if 'runtime/BUILDINFO.txt' in archive.namelist():
        (root/'BUILDINFO.txt').write_bytes(archive.read('runtime/BUILDINFO.txt'))
    # Byte for byte: the export compares the manifest inside an app with its own, and a
    # text-mode write on Windows would change the line ends.
    (root/'SHA256.json').write_bytes(archive.read('runtime/SHA256.json'))
