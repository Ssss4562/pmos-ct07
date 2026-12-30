#!/usr/bin/env python3
"""Pair the tested downstream kernel with the XFCE userdata UUID."""
import gzip, hashlib, struct, sys
from pathlib import Path
src = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(src))
from boot.image import align, digest, replace_files, split_image
uuid = '9b586fcb-a3ae-4829-989c-5462d2d381de'
if __name__ == '__main__':
    old = Path(sys.argv[1]).read_bytes()
    if hashlib.sha256(old).hexdigest() != '3addf626b05983642c54bbfbd62f7ee18745e0662854fa02621b176c39bbb6f3':
        raise ValueError('Expected public PCM template from v4.0.0-ml.3')
    kernel, ram = split_image(old)
    init = (src / 'boot/init').read_text().replace('3a149f12-3945-4ebd-81f4-d54355dd90ec', uuid)
    assert uuid in init
    ram = replace_files(ram, {'init': init.encode(), 'root/.ssh/authorized_keys': b''})
    data = gzip.decompress(ram)
    assert b'use-root\0' in data and b'PRIVATE KEY-----' not in data and b'ssh-ed25519 ' not in data
    hdr = bytearray(old[:2048])
    struct.pack_into('<I', hdr, 16, len(ram))
    hdr[576:596] = digest(kernel, ram)
    img = bytes(hdr) + kernel.ljust(align(len(kernel)), b'\0') + ram.ljust(align(len(ram)), b'\0')
    assert len(img) <= 16 << 20 and split_image(img) == (kernel, ram)
    Path(sys.argv[2]).write_bytes(img)
