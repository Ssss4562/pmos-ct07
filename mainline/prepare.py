#!/usr/bin/env python3
"""Personalize the ML1 Live template locally. No device access."""
from pathlib import Path
import gzip
import os
import struct
import subprocess as sp
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from boot.image import align, digest, replace_files, split_image

NAME = "ct07-mainline-live.img"
BASE = 0x44000000
DT = 0x80000
IMAGE = 0x180000


def personalize(template, public_key):
    if not public_key.startswith(b"ssh-ed25519 ") or public_key.splitlines() != [public_key.rstrip(b"\n")]:
        raise ValueError("Expected one Ed25519 public key")
    kernel, ram = split_image(template)
    gz = zlib.decompressobj(31)
    raw = gz.decompress(kernel)
    outer = gz.unused_data
    if (not gz.eof or not outer.startswith(b"\xd0\x0d\xfe\xed") or
            raw[IMAGE+56:IMAGE+60] != b"ARM\x64" or
            struct.unpack_from("<I", template, 20)[0] != BASE):
        raise ValueError("Expected CT07 ML1 Live template")
    magic, size = struct.unpack_from(">II", raw, DT)
    if magic != 0xd00dfeed or not 40 <= size <= IMAGE - DT:
        raise ValueError("Invalid embedded DTB")
    newram = replace_files(ram, {"root/.ssh/authorized_keys": public_key})
    # The bootloader updates the outer tree only. Linux uses the embedded one.
    with tempfile.TemporaryDirectory() as temp:
        dtb = Path(temp) / "embedded.dtb"
        dtb.write_bytes(raw[DT:DT+size])
        def check_end(length):
            value = sp.check_output(["fdtget", "-tx", dtb, "/chosen", "linux,initrd-end"], text=True)
            if value.split() != ["0", format(BASE + length, "x")]:
                raise ValueError("Wrong linux,initrd-end")
        check_end(len(ram))
        sp.run(["fdtput", "-tx", dtb, "/chosen", "linux,initrd-end",
                "0", hex(BASE + len(newram))], check=True)
        check_end(len(newram))
        newdt = dtb.read_bytes()
    if len(newdt) > IMAGE - DT:
        raise ValueError("DTB overlaps Image")
    raw = raw[:DT] + newdt.ljust(IMAGE-DT, b"\0") + raw[IMAGE:]
    k = gzip.compress(raw, compresslevel=7, mtime=0) + outer
    header = bytearray(template[:2048])
    struct.pack_into("<I", header, 8, len(k))
    struct.pack_into("<I", header, 16, len(newram))
    header[576:596] = digest(k, newram)
    result = bytes(header) + k.ljust(align(len(k)), b"\0") + newram.ljust(align(len(newram)), b"\0")
    if len(result) >= 16 << 20 or split_image(result) != (k, newram):
        raise ValueError("Invalid image layout")
    return result, newram, raw[IMAGE:]


if __name__ == "__main__":
    os.chdir(HERE)
    os.umask(0o077)
    template = (Path("dist") / NAME).read_bytes()
    Path("private").mkdir(mode=0o700, exist_ok=True)
    Path("out").mkdir(mode=0o700, exist_ok=True)
    key = Path("private/ct07")
    if not key.exists():
        sp.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "ct07-ml1", "-f", key], check=True)
    public = sp.check_output(["ssh-keygen", "-y", "-f", key])
    image, ram, kernel = personalize(template, public)
    Path("out/owner.cpio.gz").write_bytes(ram)
    Path("out/owner.Image").write_bytes(kernel)
    (Path("out") / NAME).write_bytes(image)
    print("Local image:", HERE / "out" / NAME)
