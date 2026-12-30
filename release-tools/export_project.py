#!/usr/bin/env python3
"""Create a clean GitHub tree and public source/installer ZIPs from this workspace.

Only listed folders and file types are copied, and the results are read back by
release_scan.py before they reach the release folder.
"""
import argparse
import fnmatch
import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import stat
import tempfile
import zipfile

from release_scan import PRIVATE_NAMES, ReleaseError, Scanner, authored_assets

ROOT=Path(__file__).resolve().parents[1]
HERE=ROOT/'release-tools'
OUT=ROOT/'publish/arx-3ds'
RELEASE=ROOT/'publish/releases'
STAGING=ROOT/'publish/installer-staging'

SOURCES='c cpp h in'
# Folder of the workspace -> suffixes published from it, at any depth ('.' = no suffix).
TREES={
    'ArxLibertatis/cmake':'cmake cpp h in',
    'ArxLibertatis/src':SOURCES+' mm pica',
    'ArxLibertatis/tests':'cpp h txt',
    'ArxLibertatis/tools':SOURCES+' png txt ui',
    'ArxLibertatis/plugins':'py',
    'ArxLibertatis/scripts':'py .',
    'ArxLibertatis/thirdparty':SOURCES+' md py sh txt .',
    'ArxLibertatis/data/core':'ini ttf license',
    'ArxLibertatis/data/icons':'svg desktop',
    'ArxLibertatis/data/man':'1 6',
    'tools/3ds/openal-soft-ctr/Alc':SOURCES+' inc',
    'tools/3ds/openal-soft-ctr/OpenAL32':SOURCES,
    'tools/3ds/openal-soft-ctr/include':SOURCES,
    'tools/3ds/openal-soft-ctr/cmake':'cmake',
    'tools/3ds/patches':'patch',
    'release-tools/core':'ini ttf license',
    'release-tools/docs':'md txt yml jpg png',
    'release-tools/licenses':'txt',
    'release-tools/locales':'json',
    'release-tools/menu-scene':'py',
    'release-tools/pak':'py',
    'release-tools/tests':'py',
}
# Single files, as patterns relative to the folder (no subfolders).
FILES={
    'ArxLibertatis':('.editorconfig','AUTHORS','CHANGELOG','CHANGELOG-3DS.md','CMakeLists.txt',
                     'CONTRIBUTING.md','COPYING','LICENSE','LICENSE.*','OPTIONS.md','README.md',
                     'VERSION','VERSION-3DS'),
    'ArxLibertatis/data':('CMakeLists.txt',),
    'ArxLibertatis/scripts':('Doxyfile',),
    'tools/3ds':('arx.rsf','banner.png','banner.wav','build-host-tools.sh',
                 'gen-placeholder-art.py','icon.png','logo.bin','make-3ds-packages.sh'),
    'tools/3ds/openal-soft-ctr':('CMakeLists.txt','COPYING','README','XCompile.txt',
                                 'alsoftrc.sample','config.h.in','env-vars.txt','hrtf.txt',
                                 'openal.pc.in'),
    'release-tools':('*.py','*.pyw','recipes.json','requirements.txt','allowed_emails.txt'),
}
INSTALLER_FILES=('setup_game.py','game_data.py','apparatus_icon.py','app.py','discovery.py',
                 'Launch.pyw','requirements.txt','game_check.py','build_info.py','build_source.py',
                 'engine_build.py','installers.py','i18n.py')
DATA_FOLDERS=('pak','menu-scene','assets','core','locales')
ENGINE_FILES=('arx.3dsx','arx.cia','VERSION.txt','SHA256.json')
RELEASE_NAMES=('arx-3ds-source.zip','arx-3ds-installer.zip','arx-3ds-app-*.zip','SHA256SUMS.txt')
ARX_NOTICES=('AUTHORS','COPYING','LICENSE','LICENSE.DejaVu','LICENSE.fast_float','LICENSE.stb')

GITIGNORE='''# Private game data, results and development output
*.pak
*.sav
*.dmp
*.dlf
*.llf
*.fts
*.ftl
*.teo
*.tea
*.cia
*.3dsx
*.elf
*.cxi
*.smdh
*.icn
*.bnr
*.log
*.pyc
__pycache__/
.venv/
.DS_Store
._*
.env
*.key
*hmackey*
boot9.bin
boot11.bin
dspfirm.cdc
/build*/
/publish/
/scratchpad/
/arx-3ds-private*/
/release-tools/runtime/
/sdcard/
Nintendo 3DS/
'''
# Recipes compare SHA256 of the files in release-tools/assets, so a checkout must keep their
# bytes. Some are LF and some CRLF: no conversion at all, instead of one forced line ending.
GITATTRIBUTES='''# Keep every file byte for byte: the builder checks SHA256 of the port files.
* -text
'''
TEST_WORKFLOW='''name: Installer tests
on: [push, pull_request, workflow_dispatch]
permissions:
  contents: read
jobs:
  installer:
    strategy:
      matrix:
        os: [ubuntu-latest, macos-latest, windows-latest]
    runs-on: ${{ matrix.os }}
    steps:
      - uses: actions/checkout@v4
      - uses: actions/setup-python@v5
        with:
          python-version: '3.12'
      - run: python -m pip install -r release-tools/requirements.txt
      - run: python -m unittest discover -s release-tools/tests -v
'''


# Written by export() into the tree; a clean checkout of that tree already has them, and
# the source archive packed from it has to be the same as the exported one.
CHECKOUT_FILES=('LICENSE','COPYING','README.md','THIRD_PARTY.md','VALIDATION.md','.gitignore',
                '.gitattributes','.github/workflows/installer-tests.yml',
                '.github/workflows/desktop-apps.yml','ArxLibertatis/README-3DS.md')


def public_files(root):
    """The files of the workspace that may be published, as (path, relative name)."""
    root=Path(root);found={}
    def add(path):
        name=path.relative_to(root).as_posix()
        if PRIVATE_NAMES.search(name):return
        if path.is_symlink():raise ValueError('Unexpected source symlink: '+str(path))
        if path.is_file():found[name]=path
    for folder,suffixes in TREES.items():
        wanted={'' if x=='.' else '.'+x for x in suffixes.split()}
        for path in (root/folder).rglob('*'):
            inside=path.relative_to(root/folder).parts
            # Hidden folders and files are CI settings and local clutter.
            if path.suffix.lower() in wanted and not any(x.startswith('.') for x in inside):add(path)
    for folder,patterns in FILES.items():
        for path in (root/folder).glob('*'):
            if any(fnmatch.fnmatchcase(path.name,x) for x in patterns):add(path)
    # Assets are exactly the files the recipes mark as written for the port.
    recipes=root/'release-tools/recipes.json'
    if recipes.is_file():
        for target in authored_assets(recipes):
            add(root/'release-tools/assets'/target)
    for name in CHECKOUT_FILES:
        if (root/name).is_file():add(root/name)  # present in a clean checkout
    return [(found[name],name) for name in sorted(found)]


def copy_files(files,dest):
    for path,name in files:
        target=dest/name;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(path,target)


def zip_tree(root,output):
    with zipfile.ZipFile(output,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
        for path in sorted(root.rglob('*')):
            if path.is_file():z.write(path,path.relative_to(root).as_posix())


def clean_build_info(text,root=ROOT):
    """Keep what was built with which tools, drop where they were on this computer."""
    text=text.replace(str(root),'').replace(str(Path.home()),'')
    return re.sub(r'(?<![\w.~:])(?:/[^/\n():,]+)*/(?=[^/\n():,]+)','',text)


def check_versions(root):
    """Published sources have to be the ones the binaries were built from (GPL)."""
    source=(root/'ArxLibertatis/VERSION-3DS').read_text(encoding='utf-8').strip()
    runtime=(root/'release-tools/runtime/VERSION.txt').read_text(encoding='utf-8').strip()
    if source!=runtime:
        raise ReleaseError('The sources are version %s (ArxLibertatis/VERSION-3DS) but the '
                           'included engine is %s (release-tools/runtime/VERSION.txt). Rebuild '
                           'the engine before publishing.'%(source,runtime))
    return source


def check_engine(root):
    """The engine to be published is complete and has the public boot logo."""
    runtime=root/'release-tools/runtime'
    manifest=json.loads((runtime/'SHA256.json').read_text(encoding='utf-8'))
    for name,expected in manifest.items():
        if hashlib.sha256((runtime/name).read_bytes()).hexdigest()!=expected:
            raise ReleaseError('Engine checksum mismatch: '+name)
    info=runtime/'BUILDINFO.txt'
    if info.is_file():
        used=re.search(r'^logo_sha256: (\w+)',info.read_text(encoding='utf-8'),re.M)
        public=hashlib.sha256((root/'tools/3ds/logo.bin').read_bytes()).hexdigest()
        if used and used[1]!=public:
            raise ReleaseError('The included engine was packaged with a private boot logo. '
                               'Build it with build_source.py.')


def stage_data(dest,root=ROOT):
    """The data that goes into the installer and into the app, without caches and paths."""
    here=root/'release-tools'
    copy_files([(path,name[len('release-tools/'):]) for path,name in public_files(root)
                if name.startswith('release-tools/') and name.split('/')[1] in DATA_FOLDERS],dest)
    (dest/'runtime').mkdir(parents=True,exist_ok=True)
    for name in ENGINE_FILES:
        if (here/'runtime'/name).is_file():shutil.copy2(here/'runtime'/name,dest/'runtime'/name)
    info=here/'runtime/BUILDINFO.txt'
    if info.is_file():
        (dest/'runtime/BUILDINFO.txt').write_text(
            clean_build_info(info.read_text(encoding='utf-8'),root),encoding='utf-8',newline='\n')
    shutil.copyfile(here/'recipes.json',dest/'recipes.json')


def stage_licenses(dest,root=ROOT):
    """Notices and license texts of everything inside the binaries and the app."""
    dest.mkdir(parents=True,exist_ok=True)
    for name in ARX_NOTICES:
        source=root/'ArxLibertatis'/name
        if source.is_file():shutil.copyfile(source,dest/name)
    openal=root/'tools/3ds/openal-soft-ctr/COPYING'
    if openal.is_file():shutil.copyfile(openal,dest/'OpenAL-COPYING')
    for path in sorted((root/'release-tools/licenses').glob('*.txt')):
        shutil.copyfile(path,dest/path.name)


def unexpected_release_files(release):
    return sorted(path.name+('/' if path.is_dir() else '') for path in release.glob('*')
                  if path.is_dir() or not any(fnmatch.fnmatchcase(path.name,x) for x in RELEASE_NAMES))


def zip_contents(source):
    with zipfile.ZipFile(source) as archive:
        return {name:archive.read(name) for name in archive.namelist() if not name.endswith('/')}


def app_is_current(app,source_zip,manifest):
    """Whether a built app carries these sources and this engine. Times are not compared:
    build_app.py runs between two exports, and the second one writes the same files anew."""
    try:
        with zipfile.ZipFile(app) as archive:
            def bundled(end):
                # ditto stores the links of a macOS bundle as entries of their own.
                return [archive.read(x) for x in archive.infolist()
                        if x.filename.endswith(end) and not stat.S_ISLNK(x.external_attr>>16)]
            sources=bundled('/source/arx-3ds-source.zip')
            engines=bundled('/runtime/SHA256.json')
        return (bool(sources) and bool(engines)
                and all(zip_contents(io.BytesIO(x))==zip_contents(source_zip) for x in sources)
                and all(x==manifest.read_bytes() for x in engines))
    except (OSError,zipfile.BadZipFile):
        return False


def write_sums(release):
    sums={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(release.glob('*.zip'))}
    (release/'SHA256SUMS.txt').write_text(''.join(v+'  '+k+'\n' for k,v in sums.items()))


def replace_folder(path,marker):
    """Remove an earlier result of this tool, never anything else."""
    if (path/'.git').exists():raise ReleaseError('Refusing to replace a Git repository: '+str(path))
    if path.exists():
        if any(path.iterdir()) and not (path/marker).is_file():
            raise ReleaseError('Not an earlier export, not replacing it: '+str(path))
        shutil.rmtree(path)
    path.mkdir(parents=True)


def export(root,out,release,staging,allow_version_mismatch=False):
    here=root/'release-tools'
    out,release,staging=(Path(x).resolve() for x in (out,release,staging))
    if allow_version_mismatch:
        if any(x.is_relative_to(root.resolve()) for x in (out,release,staging)):
            raise ReleaseError('--allow-version-mismatch is only for trial exports outside the '
                               'workspace.')
    else:
        check_versions(root)
    check_engine(root)
    extra=unexpected_release_files(release) if release.is_dir() else []
    if extra:
        raise ReleaseError('The release folder %s holds files that are not part of a release; '
                           'move them away first: %s'%(release,', '.join(extra)))

    replace_folder(out,'VALIDATION.md')
    copy_files([(p,n) for p,n in public_files(root)],out)
    for name in ('README.md','THIRD_PARTY.md','VALIDATION.md'):
        shutil.copyfile(here/'docs'/name,out/name)
    shutil.copyfile(root/'ArxLibertatis/LICENSE',out/'LICENSE')
    shutil.copyfile(root/'ArxLibertatis/COPYING',out/'COPYING')
    (out/'.gitignore').write_text(GITIGNORE)
    (out/'.gitattributes').write_bytes(GITATTRIBUTES.encode())
    workflows=out/'.github/workflows';workflows.mkdir(parents=True)
    (workflows/'installer-tests.yml').write_text(TEST_WORKFLOW)
    shutil.copyfile(here/'docs/app-builds.yml',workflows/'desktop-apps.yml')
    # Source build versions are tracked; commercial overrides are deliberately absent.
    (out/'ArxLibertatis/README-3DS.md').write_text('# New Nintendo 3DS port\n\nSee [the port README](../README.md) for installation, building and licensing.\n')

    replace_folder(staging,'recipes.json')
    for name in INSTALLER_FILES:shutil.copy2(here/name,staging/name)
    stage_data(staging,root)
    shutil.copyfile(here/'docs/installer-README.txt',staging/'README.txt')
    for name in ('LICENSE','THIRD_PARTY.md'):
        shutil.copyfile(out/name,staging/name)
    stage_licenses(staging/'licenses',root)

    release.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=release.parent) as temporary:
        ready=[]
        for name,tree in (('arx-3ds-source.zip',out),('arx-3ds-installer.zip',staging)):
            archive=Path(temporary)/name;zip_tree(tree,archive);ready.append(archive)
        scanner=Scanner(assets=authored_assets(here/'recipes.json'))
        scanner.tree(out)
        for archive in ready:scanner.archive(archive)
        scanner.check('The export')
        # Nothing reaches the release folder before everything has been read back.
        for archive in ready:archive.replace(release/archive.name)
    for path in sorted(release.glob('arx-3ds-app-*.zip')):
        if not app_is_current(path,release/'arx-3ds-source.zip',staging/'runtime/SHA256.json'):
            print('WARNING: %s does not hold the sources and engine of this export; rebuild it '
                  'with build_app.py before publishing.'%path.name)
    write_sums(release)
    print('GitHub source tree:',out)
    print('Public downloads:',release)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out',type=Path,default=OUT,help='Source tree for GitHub')
    p.add_argument('--release',type=Path,default=RELEASE,help='Folder of the downloads')
    p.add_argument('--staging',type=Path,default=STAGING,help='Contents of the installer ZIP')
    p.add_argument('--allow-version-mismatch',action='store_true',
                   help='Trial export only (outputs outside the workspace): sources and engine '
                        'may differ')
    a=p.parse_args()
    try:
        export(ROOT,a.out,a.release,a.staging,a.allow_version_mismatch)
    except ReleaseError as error:
        raise SystemExit(str(error))


if __name__=='__main__':main()
