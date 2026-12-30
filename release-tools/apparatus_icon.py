#!/usr/bin/env python3
"""Render the original game's apparatus mesh/textures as a 32px item icon.
Usage: portable-apparatus-icon.py EXTRACTED_DATA OUTPUT.bmp
Requires Pillow/numpy; original data.pak must be extracted with arxunpak first.
"""
import math
from pathlib import Path
import struct
import sys
import numpy as np
from PIL import Image
sys.path.insert(0, str(Path(__file__).resolve().parent / 'pak'))
from blast import blast

def render(data_dir, output):
    data_dir = Path(data_dir)
    raw = (data_dir / 'game/graph/obj3d/interactive/fix_inter/apparatus/apparatus.ftl').read_bytes()
    if raw[:3] != b'FTL': raw = blast(raw)
    off, = struct.unpack_from('<i', raw, 520)
    nv, nf, nm, _, _, _, origin = struct.unpack_from('<7i', raw, off)
    vo = off + 284
    vertices = np.array([struct.unpack_from('<3f', raw, vo + i * 56 + 32) for i in range(nv)])
    fo = vo + nv * 56
    mo = fo + nf * 116
    textures = []
    for i in range(nm):
        name = raw[mo + i*256:mo + (i+1)*256].split(b'\0')[0].decode('latin1').replace('\\', '/').lower()
        path = data_dir / name
        if not path.exists():
            path = next(p for p in path.parent.iterdir() if p.stem == path.stem)
        textures.append(np.asarray(Image.open(path).convert('RGB')))
    # Three-quarter view, keeping the original vertical axis and original UVs.
    yaw, pitch = math.radians(-25), math.radians(12)
    rot = np.array([[math.cos(yaw),0,math.sin(yaw)],[0,1,0],[-math.sin(yaw),0,math.cos(yaw)]])
    tilt = np.array([[1,0,0],[0,math.cos(pitch),-math.sin(pitch)],[0,math.sin(pitch),math.cos(pitch)]])
    points = vertices @ rot.T @ tilt.T
    size = 256
    scale = (size-24) / max(np.ptp(points[:,0]), np.ptp(points[:,1]))
    points[:,:2] = (points[:,:2] - (points[:,:2].min(0)+points[:,:2].max(0))/2) * scale + size/2
    pixels = np.zeros((size,size,4), dtype=np.uint8)
    depth = np.full((size,size), -np.inf)
    for i in range(nf):
        off = fo + i*116
        ids = struct.unpack_from('<3H',raw,off+16)
        texid, = struct.unpack_from('<h',raw,off+22)
        if texid < 0: continue
        uv = np.array([struct.unpack_from('<3f',raw,off+24),struct.unpack_from('<3f',raw,off+36)]).T
        tri = points[list(ids)]
        lo = np.maximum(np.floor(tri[:,:2].min(0)).astype(int),0)
        hi = np.minimum(np.ceil(tri[:,:2].max(0)).astype(int),size-1)
        if np.any(lo>hi): continue
        xx,yy = np.meshgrid(np.arange(lo[0],hi[0]+1)+0.5,np.arange(lo[1],hi[1]+1)+0.5)
        a,b,c=tri
        den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
        if abs(den)<1e-6: continue
        w0=((b[1]-c[1])*(xx-c[0])+(c[0]-b[0])*(yy-c[1]))/den
        w1=((c[1]-a[1])*(xx-c[0])+(a[0]-c[0])*(yy-c[1]))/den
        w2=1-w0-w1
        z=w0*a[2]+w1*b[2]+w2*c[2]
        region=np.s_[lo[1]:hi[1]+1,lo[0]:hi[0]+1]
        mask=(w0>=0)&(w1>=0)&(w2>=0)&(z>depth[region])
        texture=textures[texid];h,w=texture.shape[:2]
        u=(w0*uv[0,0]+w1*uv[1,0]+w2*uv[2,0])%1
        v=(w0*uv[0,1]+w1*uv[1,1]+w2*uv[2,1])%1
        color=texture[np.minimum((v*h).astype(int),h-1),np.minimum((u*w).astype(int),w-1)]
        # Gentle directional light to keep the original texture readable at one cell.
        n=np.cross(b-a,c-a);n/=max(np.linalg.norm(n),1e-8)
        light=0.75+0.4*abs(np.dot(n,np.array([-.3,-.5,.8])))
        dest=pixels[region];dest[mask,:3]=np.clip(color[mask]*light,0,255).astype(np.uint8);dest[mask,3]=255
        depth[region][mask]=z[mask]
    icon=Image.fromarray(pixels).resize((32,32),Image.Resampling.LANCZOS)
    # Engine inventory BMPs use black as the transparent color key.
    bg=Image.new('RGB',(32,32));bg.paste(icon,mask=icon.getchannel('A'))
    bg.save(output)

if __name__ == '__main__': render(*sys.argv[1:])
