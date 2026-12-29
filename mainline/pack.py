#!/usr/bin/env python3
from pathlib import Path
import gzip,sys,struct,os,subprocess,hashlib
here=Path(__file__).resolve().parent
os.chdir(here)
sys.path.insert(0,str(here.parent))
from boot.image import replace_files,digest,split_image,align

def make_initrd():
    pub=b""
    source=Path("../images/ct07-live64-v3.img").read_bytes()
    if hashlib.sha256(source).hexdigest() != "1fa54c8da5ac7cd722dd04c18de141911105e7bfe7b8b7c24e8e17b32a2d3327":
        raise ValueError("Check the v3 Live template")
    _,base=split_image(source)
    server=Path('out/dropbear64').read_bytes()
    assert server[:5]==b'\x7fELF\x02' and struct.unpack_from('<H',server,18)[0]==183
    ram=replace_files(base,{'init':Path('init').read_bytes(),'etc/ct07-setup':Path('setup').read_bytes(),
                            'usr/bin/dropbear':server,'root/.ssh/authorized_keys':pub})
    data=gzip.decompress(ram)
    assert b'PRIVATE KEY-----' not in data and b"ssh-ed25519 " not in data and b'/dev/mmcblk' not in data
    Path('out/ml.cpio.gz').write_bytes(ram)
    return ram

ARGS = ('console=tty0 consoleblank=0 loglevel=7 clk_ignore_unused pd_ignore_unused '
        'regulator_ignore_unused maxcpus=1 panic=10 printk.time=1 earlycon=ctram keep_bootcon')

def prefix():
    embedded='out/embedded.dtb'
    Path(embedded).write_bytes(Path('out/ct07.dtb').read_bytes())
    for name,val in [('linux,initrd-start',0x44000000), ('linux,initrd-end',0x44000000+Path('out/ml.cpio.gz').stat().st_size)]:
        subprocess.run(['fdtput','-t','x',embedded,'/chosen',name,'0',hex(val)],check=True)
    subprocess.run(['fdtput','-t','s',embedded,'/chosen','bootargs',ARGS],check=True)

    subprocess.run(['aarch64-linux-gnu-as','-o','out/entry.o','entry.S'],check=True)
    subprocess.run(['aarch64-linux-gnu-ld','-Ttext=0x40080000','-o','out/entry.elf','out/entry.o'],check=True)
    subprocess.run(['aarch64-linux-gnu-objcopy','-O','binary','-j','.text','out/entry.elf','out/entry.bin'],check=True)
    entry=Path('out/entry.bin').read_bytes()
    assert len(entry)<0x80000 and Path(embedded).stat().st_size<0x100000
    return (entry.ljust(0x80000,b'\0')+Path(embedded).read_bytes()).ljust(0x180000,b'\0')

def pack(raw,dt,ram,variant):
    assert raw[56:60]==b'ARM\x64' and len(raw)<=0x1c00000
    offset,size=struct.unpack_from('<QQ',raw,8)
    addr=0x40200000+offset
    assert addr+size<=0x41e00000 and not addr%0x80000
    assert offset==0 and len(dt)%4==0
    addr=0x40080000
    raw=prefix()+raw
    assert len(raw) <= 0x1c00000
    assert struct.unpack_from('>2I',dt)==(0xd00dfeed,len(dt))
    # LK scans backwards for the FDT magic, then rounds the DTB length up.
    k=gzip.compress(raw,compresslevel=7,mtime=0)+dt
    assert k.rfind(b'\xd0\x0d\xfe\xed')==len(k)-len(dt)
    cmd=b'bootopt=64S3,32N2,64N2 androidboot.hardware=mt6735 '+ARGS.encode()
    hdr=struct.pack('<8s10I16s512s32s',b'ANDROID!',len(k),addr,len(ram),0x44000000,
                    0,0x40f00000,0x4e000000,2048,0,0,b'6121SO_P3',cmd,digest(k,ram))
    img=b''.join(b.ljust(align(len(b)),b'\0') for b in (hdr,k,ram))
    assert split_image(img)==(k,ram) and len(img)<16*1024**2
    print('load',hex(addr),'end',hex(0x40200000+size),'length',len(img))
    target=Path(f'dist/ct07-{variant}.img')
    target.parent.mkdir(exist_ok=True)
    target.write_bytes(img)
    print(hashlib.sha256(img).hexdigest(),target)
if __name__=='__main__':
    ram=make_initrd()
    if '--ram' not in sys.argv:
        pack(Path('out/arch/arm64/boot/Image').read_bytes(),Path('out/ct07.dtb').read_bytes(),ram,'mainline-live')
