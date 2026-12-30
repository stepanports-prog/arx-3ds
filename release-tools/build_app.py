#!/usr/bin/env python3
"""Bundle the graphical installer on its target OS; Python is included in the app."""
import argparse
import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import sys
import zipfile

from export_project import (copy_files, public_files, stage_data, stage_licenses, write_sums)
from release_scan import ReleaseError, Scanner

HERE=Path(__file__).resolve().parent
SOURCE_NAME='arx-3ds-source.zip'
# Game data and built packages never belong in the source archive.
FORBIDDEN_SOURCES=('.pak','.sav','.cia','.3dsx','.dlf','.llf','.fts','.ftl')


def check_source_zip(path,version):
    """Refuse a source archive of another version, or one holding game data or binaries."""
    with zipfile.ZipFile(path) as archive:
        names=archive.namelist()
        forbidden=[name for name in names if name.lower().endswith(FORBIDDEN_SOURCES)]
        if forbidden:
            raise ValueError('The source archive contains files that must not be shipped: '
                             +', '.join(forbidden[:5]))
        if 'ArxLibertatis/VERSION-3DS' not in names:
            raise ValueError('The source archive has no ArxLibertatis/VERSION-3DS: '+str(path))
        found=archive.read('ArxLibertatis/VERSION-3DS').decode('utf-8').strip()
    if found!=version:
        raise ValueError('The source archive is version %s but the runtime is %s. Rebuild the '
                         'runtime or run export_project.py again.'%(found,version))


def zip_current_tree(root,output):
    """Pack the sources of a clean checkout, which is what CI builds from."""
    with zipfile.ZipFile(output,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as archive:
        for path,name in public_files(root):
            archive.write(path,name)


def set_version(app,version):
    """PyInstaller's command line has no version option: write it and sign again."""
    plist=app/'Contents/Info.plist'
    with plist.open('rb') as stream:info=plistlib.load(stream)
    info['CFBundleShortVersionString']=info['CFBundleVersion']=version
    with plist.open('wb') as stream:plistlib.dump(info,stream)
    subprocess.run(['codesign','--force','--sign','-',str(app)],check=True)
    subprocess.run(['codesign','--verify','--deep',str(app)],check=True)


def source_archive(requested,work):
    """The source archive to put into the app."""
    if requested:return requested.resolve()
    root=HERE.parent
    exported=root/'publish/releases'/SOURCE_NAME
    if exported.is_file():return exported
    if (root/'ArxLibertatis/data/3ds').exists():
        raise ValueError('No source archive. This is a working copy with private data: run '
                         'release-tools/export_project.py first, or pass --source-zip.')
    output=work/SOURCE_NAME
    zip_current_tree(root,output)
    return output


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--work',type=Path,default=HERE.parent/'build-desktop')
    p.add_argument('--output',type=Path,default=HERE.parent/'publish/releases')
    p.add_argument('--source-zip',type=Path,
                   help='Engine source archive (default: publish/releases, or packed from a clean checkout)')
    a=p.parse_args();work=a.work.resolve();out=a.output.resolve()
    work.mkdir(parents=True,exist_ok=True);out.mkdir(parents=True,exist_ok=True)
    if not (HERE/'runtime/arx.cia').is_file():raise SystemExit('Build the engine runtime first, or restore it from the matching public installer ZIP.')
    try:
        chosen=source_archive(a.source_zip,work)
        version=(HERE/'runtime/VERSION.txt').read_text(encoding='utf-8').strip()
        check_source_zip(chosen,version)
    except (ValueError,OSError,zipfile.BadZipFile) as error:
        raise SystemExit(str(error))
    # The app looks the archive up by this name.
    bundled=work/'source'/SOURCE_NAME
    bundled.parent.mkdir(exist_ok=True);shutil.copyfile(chosen,bundled)
    # The same cleaned data as in the installer ZIP: no caches, no local paths.
    stage=work/'stage'
    shutil.rmtree(stage,ignore_errors=True)
    stage_data(stage,HERE.parent)
    stage_licenses(stage/'licenses',HERE.parent)
    try:
        import tkinter  # Fail before packaging if this Python cannot supply the GUI.
    except ImportError:
        raise SystemExit('This Python has no Tkinter; use a Python build with Tk')
    from PIL import Image,ImageDraw,ImageFont
    icon=Image.new('RGB',(512,512),'#142338');draw=ImageDraw.Draw(icon)
    draw.rounded_rectangle((22,22,490,490),radius=90,outline='#d9ae60',width=9)
    draw.text((256,185),'ARX',font=ImageFont.load_default(size=128),anchor='mm',fill='#f4e6c9')
    draw.text((256,330),'3DS',font=ImageFont.load_default(size=100),anchor='mm',fill='#d9ae60')
    suffix='.icns' if sys.platform=='darwin' else '.ico'
    iconfile=work/('icon'+suffix);icon.save(iconfile)
    command=[sys.executable,'-m','PyInstaller','--noconfirm','--clean','--windowed','--onedir',
             '--name','Arx 3DS Builder','--distpath',str(work/'dist'),'--workpath',str(work/'objects'),
             '--specpath',str(work),'--paths',str(HERE),'--paths',str(HERE/'pak'),
             '--hidden-import','pakfat','--hidden-import','blast','--hidden-import','apparatus_icon',
             '--hidden-import','engine_build','--hidden-import','build_source','--hidden-import','installers',
             '--hidden-import','game_check','--hidden-import','build_info',
             '--hidden-import','i18n',
             # Used by scripts that are run from the unpacked sources, unseen by the analysis.
             '--hidden-import','wave',
             '--collect-all','PIL','--collect-all','numpy']
    command.extend(('--add-data',str(bundled)+os.pathsep+'source'))
    for folder in ('runtime','core','assets','pak','menu-scene','locales','licenses'):
        command.extend(('--add-data',str(stage/folder)+os.pathsep+folder))
    command.extend(('--add-data',str(stage/'recipes.json')+os.pathsep+'.'))
    for name in ('LICENSE','COPYING','THIRD_PARTY.md'):
        path=HERE.parent/name
        if not path.is_file():path=HERE/'docs'/name
        if not path.is_file() and name in ('LICENSE','COPYING'):path=HERE.parent/'ArxLibertatis'/name
        if path.is_file():command.extend(('--add-data',str(path)+os.pathsep+'licenses'))
    if sys.platform in ('darwin','win32'):command.extend(('--icon',str(iconfile)))
    if sys.platform=='darwin':command.extend(('--osx-bundle-identifier','org.arx3ds.builder'))
    command.append(str(HERE/'app.py'))
    env=dict(os.environ,PYINSTALLER_CONFIG_DIR=str(work/'cache'))
    subprocess.run(command,check=True,env=env)
    app=work/'dist'/('Arx 3DS Builder.app' if sys.platform=='darwin' else 'Arx 3DS Builder')
    label={'darwin':'macOS','win32':'Windows'}.get(sys.platform,'Linux')
    archive=out/('arx-3ds-app-'+label+'-'+platform.machine()+'.zip')
    if sys.platform=='darwin':
        set_version(app,version)
    scanner=Scanner()
    scanner.app(app)
    try:
        scanner.check('The application')
    except ReleaseError as error:
        raise SystemExit(str(error))
    if sys.platform=='darwin':
        # Preserve the framework symlinks inside the app bundle, without extended attributes.
        subprocess.run(['ditto','-c','-k','--norsrc','--noextattr','--keepParent',str(app),str(archive)],check=True)
    else:
        with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
            for path in app.rglob('*'):
                if path.is_file():z.write(path,str(path.relative_to(app.parent)))
    write_sums(out)
    print('Desktop app:',app)
    print('Release archive:',archive)


if __name__=='__main__':main()
