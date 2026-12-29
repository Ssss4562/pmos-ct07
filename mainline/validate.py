#!/usr/bin/env python3
from pathlib import Path
import struct,subprocess,re,gzip,sys
from pack import split_image,prefix
D=Path('out/ct07.dtb')
def prop(n,p):
    return [int(x,16) for x in subprocess.check_output(['fdtget','-t','x',D,n,p],text=True).split()]
def vendor(n,p):
    b=Path('private/tree',n,p).read_bytes()
    return list(struct.unpack('>'+str(len(b)//4)+'I',b))
if Path('private/tree').is_dir():
    for path,old in [('soc/usb@11200000','soc/usb20@11200000'),('soc/spi@1100a000','soc/spi@1100a000'),('soc/serial@11002000','soc/apuart0@11002000'),('soc/keypad@10003000','soc/keypad@10003000'),('soc/reset-controller@10212000','soc/toprgu@10212000')]:
        reg=prop('/'+path,'reg')[1]
        assert reg==vendor(old,'reg')[0], path
        if 'reset-controller' in path:
            assert vendor(old,'interrupts')[:2]==[0,128]
        elif 'keypad' not in path:
            a,b=prop('/'+path,'interrupts'),vendor(old,'interrupts')
            print(path,hex(reg),'IRQ',a,b[:3])
            assert a==b[:3],path
    assert prop('/memory@40000000','reg')==vendor('memory@40000000','reg')
    assert prop('/soc/interrupt-controller@10220000','reg')[:6]==vendor('interrupt-controller@10220000','reg')[:6]
    for attr in ('cpu_on','cpu_off','cpu_suspend'):
        assert prop('/psci',attr)==vendor('psci',attr)
    idx=vendor('soc/keypad@10003000','mediatek,kpd-hw-init-map')
    keys={k:int(v) for k,v in re.findall(r'#define\s+(KEY_\w+)\s+(0x[0-9a-fA-F]+|\d+)\b',Path('staging/include/uapi/linux/input-event-codes.h').read_text()) if v.isdigit()}
    keys.update({k:int(v,16) for k,v in re.findall(r'#define\s+(KEY_\w+)\s+(0x[0-9a-fA-F]+)\b',Path('staging/include/uapi/linux/input-event-codes.h').read_text())})
    matrix=[0]*72
    for bit,symbol in re.findall(r'\[(\d+)\] = (KEY_\w+)',Path('ct07-kpd.c').read_text()):
        matrix[int(bit)] = keys[symbol]
    assert idx==matrix
    print('RAM, GIC, PSCI, 72 keypad positions match')
conn = '/soc/consys@18070000'
assert prop(conn,'reg') == [0,0x18070000,0,0x200,0,0x180f0000,0,0x5c,0,0x1100c000,0,0x1000]
assert prop(conn,'interrupts') == [0,227,8,0,225,8,0,226,8]
assert prop(conn,'resets')[-1] == 12
assert prop('/haptics','min-microvolt') == prop('/haptics','max-microvolt') == [2800000]
assert prop('/soc/camera@15008200','reg') == [0,0x15008200,0,4]
for node in ('11230000','11240000','11250000'):
    assert subprocess.check_output(['fdtget',D,'/soc/mmc@'+node,'status'],text=True).strip()=='disabled'
ranges=[]
for node in subprocess.check_output(['fdtget','-l',D,'/reserved-memory'],text=True).splitlines():
    _,a,_,s=prop('/reserved-memory/'+node,'reg')
    assert a>=0x40000000 and a+s<=0x5fea0000
    assert all(a+s<=lo or a>=hi for lo,hi in ranges)
    ranges.append((a,a+s))
print('reserved memory',[(hex(l),hex(h)) for l,h in ranges])
if '--image' in sys.argv:
    img=Path('dist/ct07-mainline-live.img').read_bytes()
    k,ram=split_image(img)
    assert k.endswith(D.read_bytes())
    raw=gzip.decompress(k[:-D.stat().st_size])
    assert raw==prefix()+Path('out/arch/arm64/boot/Image').read_bytes()
    magic,dtlen=struct.unpack_from('>2I',raw,0x80000)
    assert magic==0xd00dfeed and 40<=dtlen<=0x100000
    assert raw[0x80000:0x80000+dtlen]==Path('out/embedded.dtb').read_bytes()
    for name,address in [('linux,initrd-start',0x44000000), ('linux,initrd-end',0x44000000+len(ram))]:
        assert subprocess.check_output(['fdtget','-tx','out/embedded.dtb','/chosen',name],text=True).split()==['0',format(address,'x')]
    assert subprocess.check_output(['fdtget','out/embedded.dtb','/','model'],text=True).strip()=='Ctyon CT07'
    assert ram==Path('out/ml.cpio.gz').read_bytes()
    assert b'/dev/mmcblk' not in gzip.decompress(ram)
    ka=struct.unpack_from('<I',img,12)[0]
    assert ka == 0x40080000
    assert struct.unpack_from('<I',img,20)[0]==0x44000000
    assert struct.unpack_from('<I',img,32)[0]==0x4e000000
    assert img[64:86]==b'bootopt=64S3,32N2,64N2'
    # LK entry runs before Linux and is disposable. Keep its page reserved afterwards.
    assert (0x40000000,0x40100000) in ranges
    assert ka+0x80000==0x40100000 and ka+0x180000==0x40200000
    image_size=struct.unpack_from('<Q',raw,0x180000+16)[0]
    assert image_size>=len(raw)-0x180000
    assert all(all(a+s<=lo or a>=hi for lo,hi in ranges) for a,s in ((0x40100000,dtlen),(0x40200000,image_size),(0x44000000,len(ram)),(0x4e000000,0x200000)))
    print('Image, Android v0 header, initrd, DTB, LK layout OK')
