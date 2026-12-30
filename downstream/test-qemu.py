#!/usr/bin/env python3
"""Boot a disposable copy with a virt kernel. Never print a guest password."""
import os, re, secrets, select, subprocess as sp, sys, tempfile, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from boot.image import split_image
kernel = os.environ['QEMU_KERNEL']
boot, root = (Path(s).resolve() for s in sys.argv[1:])
os.umask(0o077)
with tempfile.TemporaryDirectory() as w:
    os.chdir(w)
    Path('ram.gz').write_bytes(split_image(boot.read_bytes())[1])
    sp.run(['qemu-img','create','-q','-f','qcow2','-F','raw','-b',root,'test.qcow2'],check=True)
    Path('ask').write_text('#!/bin/sh\ncat "$PWD/pw"\n')
    Path('ask').chmod(0o700)
    env = dict(os.environ,SSH_ASKPASS=w+'/ask',SSH_ASKPASS_REQUIRE='force',DISPLAY=':0')
    def ssh(cmd, data=None):
        return sp.run(['ssh','-F','/dev/null','-p','32444','-o','ConnectTimeout=25',
                       '-o','UserKnownHostsFile='+w+'/hosts','-o','StrictHostKeyChecking=accept-new',
                       '-o','PubkeyAuthentication=no','-o','NumberOfPasswordPrompts=1',
                       '-o','PreferredAuthentications=password','root@127.0.0.1',cmd],
                      input=data or '',text=True,capture_output=True,env=env,timeout=480)
    for iteration in range(2):
        vm = sp.Popen(['qemu-system-aarch64','-machine','virt','-cpu','cortex-a53','-m','448','-smp','2',
            '-nographic','-no-reboot','-monitor','none','-netdev',
            'user,id=n,restrict=on,net=172.16.42.0/24,host=172.16.42.254,dhcpstart=172.16.42.10,hostfwd=tcp:127.0.0.1:32444-172.16.42.1:22',
            '-device','virtio-net-device,netdev=n','-device','virtio-rng-device',
            '-drive','file=test.qcow2,format=qcow2,if=none,id=r','-device','virtio-blk-device,drive=r',
            '-kernel',kernel,'-initrd','ram.gz','-append','console=ttyAMA0 rdinit=/init ct07.test=virt loglevel=4'],
            stdin=sp.DEVNULL,stdout=sp.PIPE,stderr=sp.STDOUT)
        try:
            log=b''
            deadline=time.monotonic()+200
            while time.monotonic()<deadline and vm.poll() is None:
                if select.select([vm.stdout],[],[],1)[0]:
                    log+=os.read(vm.stdout.fileno(),8192)
                    if b'OpenRC finished' in log: break
            match=re.search(rb'Password: ([a-f0-9]{16})',log)
            print(re.sub(rb'Password: [^\n]*', b'Password: [hidden]',log)[-950:].decode(errors='replace'))
            assert b'OpenRC finished' in log and b'switching to /dev/vda' in log
            if iteration==0:
                assert match
                Path('pw').write_bytes(match.group(1)+b'\n')
            else:
                assert not match
            res=ssh('id; df -h /; cat /run/usb.log | tail -4')
            print(res.stdout,res.stderr)
            assert res.returncode==0 and 'uid=0' in res.stdout
            res=ssh("""for n in $(seq 1 240); do
                grep -q 'XFCE ready' /run/ct07-autostart.log && break
                sleep 1
              done
              tail -15 /run/ct07-autostart.log
              tail -10 /run/ct07-xorg.log
              tail -10 /run/ct07-desktop.log
              set -e
              for p in xfdesktop xfwm4 xfce4-panel; do pidof "$p"; done
              chroot /run/ct07-x /bin/busybox su -s /bin/sh ct07 -c '
                 set -e
                 export DISPLAY=:0 XAUTHORITY=/home/ct07/.Xauthority LD_PRELOAD=/legacy-access.so
                 export XDG_RUNTIME_DIR=/run/user/10000 DBUS_SESSION_BUS_ADDRESS=$(cat /home/ct07/.ct07-bus)
                 test -s /etc/machine-id
                 id
                 xdotool getdisplaygeometry
                 /ct07-xkeys --test
                 fastfetch --version
                 thunar --version | head -1
                 thunar /home/ct07 </dev/null >/tmp/thunar-test.log 2>&1 &
                 for n in $(seq 1 120); do
                     xdotool search --onlyvisible --class Thunar >/dev/null && break
                     sleep 1
                 done
                 xdotool search --onlyvisible --class Thunar || { tail /tmp/thunar-test.log; exit 1; }
                 echo "Thunar window OK"
                 firefox --version
                 apk --print-arch
              '
              grep -q 'XFCE ready' /run/ct07-autostart.log""")
            print(res.stdout,res.stderr)
            assert res.returncode==0 and '240 320' in res.stdout and 'aarch64' in res.stdout
            if iteration==0:
                pw=secrets.token_hex(14)
                res=ssh('passwd root && sync', (pw+'\n')*2)
                assert res.returncode==0
                Path('pw').write_text(pw+'\n')
                assert ssh('id').returncode==0
                ssh('sync; (sleep 1; reboot -f) </dev/null >/dev/null 2>&1 &')
                vm.wait(80)
            print('PASS',iteration+1,flush=True)
        finally:
            if vm.poll() is None:
                vm.terminate()
                vm.wait(15)
