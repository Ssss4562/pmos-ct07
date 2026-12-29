#!/usr/bin/env python3
"""Repack CT07 v3 Android v0 images with a per-installation SSH public key."""
import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import zlib

HERE = Path(__file__).resolve().parent

def align(n, step=2048):
    return (n + step - 1) // step * step

def split_image(img):
    if img[:8] != b'ANDROID!' or struct.unpack_from('<I', img, 36)[0] != 2048:
        raise ValueError('Expected CT07 Android boot image v0')
    ks, _, rs, _, second = struct.unpack_from('<5I', img, 8)
    pos = 2048 + align(ks)
    if second or pos + align(rs) != len(img):
        raise ValueError('Unexpected image layout')
    kernel, ram = img[2048:2048+ks], img[pos:pos+rs]
    if digest(kernel, ram) != img[576:596]:
        raise ValueError('Invalid Android image ID')
    return kernel, ram

def digest(kernel, ram):
    h = hashlib.sha1()
    for part in (kernel, ram, b''):
        h.update(part)
        h.update(struct.pack('<I', len(part)))
    return h.digest()

def replace_files(ram, files):
    data = gzip.decompress(ram)
    pending = dict(files)
    parts = bytearray()
    off = 0
    while True:
        hdr = bytearray(data[off:off+110])
        if hdr[:6] != b'070701':
            raise ValueError('Expected newc initramfs')
        size, namesize = int(hdr[54:62], 16), int(hdr[94:102], 16)
        name = data[off+110:off+109+namesize].decode()
        start = align(off + 110 + namesize, 4)
        blob = pending.pop(name, data[start:start+size])
        hdr[54:62] = f'{len(blob):08x}'.encode()
        parts.extend(hdr + data[off+110:start] + blob)
        parts.extend(bytes(-len(blob) % 4))
        off = align(start + size, 4)
        if name == 'TRAILER!!!':
            break
    if pending:
        raise ValueError(f'Missing entries: {list(pending)}')
    return gzip.compress(parts, 9, mtime=0)

def repack(img, key, raw_kernel=None, keypad=None):
    kernel, ram = split_image(img)
    if raw_kernel is not None:
        gz = zlib.decompressobj(31)
        gz.decompress(kernel)
        if raw_kernel[56:60] != b'ARM\x64' or gz.unused_data[:4] != b'\xd0\x0d\xfe\xed':
            raise ValueError('Expected ARM64 Image and appended DTB')
        kernel = gzip.compress(raw_kernel, 9, mtime=0) + gz.unused_data
    changes = {'root/.ssh/authorized_keys': key, 'init': (HERE/'init').read_bytes(),
               'etc/ct07-setup': (HERE/'setup').read_bytes()}
    if keypad is not None:
        changes['usr/bin/ct07-keypad'] = keypad
    ram = replace_files(ram, changes)
    header = bytearray(img[:2048])
    struct.pack_into('<I', header, 8, len(kernel))
    struct.pack_into('<I', header, 16, len(ram))
    header[576:596] = digest(kernel, ram)
    packed = bytes(header) + kernel.ljust(align(len(kernel)), b'\0') + ram.ljust(align(len(ram)), b'\0')
    if len(packed) > 16 * 1024**2:
        raise ValueError('Exceeds 16 MiB boot partition')
    split_image(packed)
    return packed

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('source', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--kernel', type=Path, help='raw arm64 Image, reuse appended DTB')
    p.add_argument('--keypad', type=Path, help='static armv7 keypad executable')
    args = p.parse_args()
    image = repack(args.source.read_bytes(), b'',
                   args.kernel.read_bytes() if args.kernel else None,
                   args.keypad.read_bytes() if args.keypad else None)
    with args.output.open('xb') as f:
        f.write(image)
