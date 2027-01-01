#!/bin/bash
# Machine Linux jetable, en root : Windows Server 2022 d'evaluation dans QEMU, le driver dedans, puis hote.py.
# Usage : prepare.sh RFSD.SYS
set -e; ici=$(cd "$(dirname "$0")" && pwd); pilote=$(realpath "$1"); w=/mnt/echange; mkdir -p $w; chmod a+rw /dev/kvm
export DEBIAN_FRONTEND=noninteractive; apt-get update > /dev/null; apt-get install -y qemu-system-x86 qemu-utils ntfs-3g ovmf reiserfsprogs > /dev/null
curl -sfL --retry 3 -o $w/win.vhd 'https://go.microsoft.com/fwlink/p/?linkid=2195166&clcid=0x409&culture=en-us&country=us'
genre=$(qemu-img info $w/win.vhd | sed -n 's/^file format: //p'); [ "$genre" != raw ] || genre=vpc
qemu-img convert -f $genre -O raw $w/win.vhd $w/win.raw; rm $w/win.vhd
boucle=$(losetup -fP --show $w/win.raw); udevadm settle; sleep 2
partition=/dev/$(lsblk -bnro NAME,SIZE ${boucle}p* | sort -k2 -n | tail -1 | cut -d' ' -f1)
mkdir -p $w/m; ntfs-3g -o remove_hiberfile $partition $w/m
mkdir -p $w/m/echange $w/m/Windows/Panther; cp "$ici"/invite/* "$pilote" $w/m/echange/; cp "$ici/invite/reponses.xml" $w/m/Windows/Panther/unattend.xml
[ ! -d $w/m/Windows/System32/Sysprep ] || cp "$ici/invite/reponses.xml" $w/m/Windows/System32/Sysprep/unattend.xml
umount $w/m; fdisk -l $w/win.raw | grep -q 'type: gpt' && cp /usr/share/OVMF/OVMF_VARS_4M.fd $w/vars.fd; losetup -d $boucle; sync
code=0; timeout -k 30 70m python3 -u "$ici/hote.py" $w || code=$?
if [ -e $w/image ]; then
    sync; sleep 5; boucle=$(losetup -rfP --show $w/win.raw); udevadm settle; sleep 2
    partition=/dev/$(lsblk -bnro NAME,SIZE ${boucle}p* | sort -k2 -n | tail -1 | cut -d' ' -f1)
    ntfs-3g -o ro,norecover $partition $w/m; mkdir -p image; cp $w/m/Windows/MEMORY.DMP image/noyau.dmp; umount $w/m; chmod -R a+rX image; ls -l image
fi
exit $code
