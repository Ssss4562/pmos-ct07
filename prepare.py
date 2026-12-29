#!/usr/bin/env python3
"""Generate a local SSH identity and personalized CT07 images. Does not flash."""
from pathlib import Path
import argparse
import os
import subprocess as sp
from boot.image import repack

os.chdir(Path(__file__).resolve().parent)
os.umask(0o077)
p = argparse.ArgumentParser()
p.add_argument('--root', action='store_true', help='also prepare boot and ext4 userdata')
args = p.parse_args()
Path('private').mkdir(mode=0o700, exist_ok=True)
Path('out').mkdir(mode=0o700, exist_ok=True)
key = Path('private/ct07')
if not key.exists():
    sp.run(['ssh-keygen','-q','-t','ed25519','-N','','-C','ct07-usb','-f',key],check=True)
pub = sp.check_output(['ssh-keygen','-y','-f',key])
if not pub.startswith(b'ssh-ed25519 ') or pub.count(b'\n') != 1:
    raise ValueError('Expected one Ed25519 public key')
Path('private/ct07.pub').write_bytes(pub)
for kind in (['live','boot'] if args.root else ['live']):
    name = f'ct07-{kind}64-v3.img'
    out = Path('out') / name
    out.write_bytes(repack((Path('images') / name).read_bytes(), pub))
    print(out)
if args.root:
    fs = Path('out/ct07-rootfs-v3.ext4')
    if fs.exists():
        raise SystemExit(f'{fs} already exists. Move it aside before preparing another filesystem.')
    temp = fs.with_suffix('.partial')
    with temp.open('xb') as f:
        sp.run(['zstd','-dc','images/ct07-rootfs-v3.ext4.zst'],stdout=f,check=True)
    dest = '/root/.ssh/authorized_keys'
    sp.run(['debugfs','-w','-f','-',temp],check=True,text=True,
           input=f'write private/ct07.pub {dest}\nset_inode_field {dest} mode 0100600\n')
    if sp.check_output(['debugfs','-R',f'cat {dest}',temp]) != pub:
        raise ValueError('Failed to install public key')
    sp.run(['e2fsck','-fn',temp],check=True)
    temp.rename(fs)
    print(fs)
