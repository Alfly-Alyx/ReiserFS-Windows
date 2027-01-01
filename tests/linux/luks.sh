#!/bin/bash
# Volumes LUKS faits puis relus par Linux, pour comparer avec le driver Windows. Lance par GitHub, dans une machine jetable.
#   luks.sh avant DOSSIER : fait disque.vhd et la liste de ce qu'il contient
#   luks.sh apres DOSSIER : ouvre ce que Windows a ecrit et compare
# Les mots de passe sont ceux de cet essai : ils ne servent nulle part ailleurs.
set -euo pipefail
etape=$1; d=$2; mkdir -p "$d"; cd "$d"
sudo apt-get install -y -q reiserfsprogs cryptsetup-bin lvm2 gdisk attr "linux-modules-extra-$(uname -r)" >/dev/null 2>&1 || sudo apt-get install -y -q reiserfsprogs cryptsetup-bin lvm2 gdisk attr >/dev/null
uname -r; cryptsetup --version
noyau=non; sudo modprobe reiserfs 2>/dev/null && noyau=oui; echo "reiserfs dans le noyau : $noyau"

# numero nom taille(Mio) mot-de-passe attendu(code de LuksOpen) droits options de luksFormat
cas() { cat <<'FIN'
1 luks1-xts 72 motdepasse 0 lecture --type luks1 -c aes-xts-plain64 -s 512 -h sha256 --pbkdf-force-iterations 2000
2 luks2-argon2id 88 motdepasse 0 lecture --type luks2
3 luks2-4096-argon2i 88 motdepasse 0 lecture --type luks2 --sector-size 4096 --pbkdf argon2i --pbkdf-memory 65536 --pbkdf-parallel 2 --label essai
4 luks1-cbc-essiv 72 motdepasse 0 lecture --type luks1 -c aes-cbc-essiv:sha256 -s 256 -h sha1 --pbkdf-force-iterations 2000
5 luks2-pbkdf2-accents 88 été_à_Noël_€ 0 lecture --type luks2 -s 256 --pbkdf pbkdf2 -h sha512 --pbkdf-force-iterations 2000
6 luks2-ext4 40 motdepasse 100 ext4 --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
7 luks2-lvm 40 motdepasse 100 lvm --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
8 luks2-serpent 24 motdepasse 4 vide --type luks2 -c serpent-xts-plain64 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
9 luks2-abime 24 motdepasse 3 abime --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
10 luks2-seconde-copie 88 motdepasse 0 copie --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
11 luks2-rechiffrement 88 motdepasse 6 rechiffre --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
12 luks1-ripemd160 24 motdepasse 5 vide --type luks1 -c aes-xts-plain64 -h ripemd160 --pbkdf-force-iterations 2000
13 ecrit-luks2 160 motdepasse 0 ecriture --type luks2 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
14 ecrit-luks1-cbc 150 motdepasse 0 ecriture --type luks1 -c aes-cbc-essiv:sha256 -s 256 --pbkdf-force-iterations 2000
15 ecrit-luks2-4096 160 motdepasse 0 ecriture --type luks2 --sector-size 4096 --pbkdf pbkdf2 --pbkdf-force-iterations 2000
FIN
}

# LVM : les partitions 16 (LVM dans LUKS), 17 et 18 (LUKS dans LVM, sur deux disques)
MDP=motdepasse
lvm_mio() { echo "16 270 lvm-dedans
17 275 lvm-dehors
18 90 lvm-dehors2"; }
# Un ReiserFS avec des fichiers, et leur liste
remplit() {
    sudo mkreiserfs -q -f -f "$1" >/dev/null 2>&1; [ $noyau = oui ] || return 0
    mkdir -p mnt; sudo mount -t reiserfs "$1" mnt; sudo mkdir -p mnt/dossier; sudo dd if=/dev/urandom of=mnt/gros bs=1M count=20 status=none
    for i in $(seq 1 60); do head -c $((i * 311)) /dev/urandom | sudo tee "mnt/dossier/f$i" >/dev/null; done
    sudo sync; sudo bash -c "$(declare -f somme); somme mnt" > "sommes-$2.txt"; sudo umount mnt
}
chiffre() { printf %s $MDP | sudo cryptsetup luksFormat -q --force-password --type "$2" --pbkdf-force-iterations 2000 $3 "$1" --key-file=-; }
ouvre() { printf %s $MDP | sudo cryptsetup open "$1" "$2" --key-file=-; }
numero() { sudo lvs --noheadings -o lv_uuid "$1" | tr -d ' '; }
# Un volume logique en plusieurs morceaux, pas dans l'ordre du disque
morceaux() {    # groupe nom debut suite disque
    sudo lvcreate -q -y -Wn -L 40M -n trou "$1" "$5"; sudo lvcreate -q -y -Wn -L "$3" -n "$2" "$1" "$5"; sudo lvcreate -q -y -Wn -L 4M -n "bouchon$2" "$1" "$5"
    sudo lvremove -q -y "$1/trou"; sudo lvextend -q -L "+$4" "$1/$2" "$5"
}
lvm_avant() {
    local p=${1}p
    echo '== LVM dans LUKS'; chiffre "${p}16" luks2 '--pbkdf pbkdf2'; ouvre "${p}16" essai
    sudo pvcreate -q -y /dev/mapper/essai; sudo vgcreate -q dedans /dev/mapper/essai
    morceaux dedans coupe 32M 100M /dev/mapper/essai; remplit /dev/dedans/coupe coupe
    sudo lvcreate -q -y -Wn -L 64M -n fige dedans; remplit /dev/dedans/fige fige; sudo lvcreate -q -y -s -L 8M -n photo dedans/fige
    sudo lvcreate -q -y -Wn -L 20M -n autre dedans; sudo mkfs.ext4 -q /dev/dedans/autre
    echo '== LUKS dans LVM'; sudo pvcreate -q -y "${p}17" "${p}18"; sudo vgcreate -q dehors "${p}17" "${p}18"
    morceaux dehors coffre 32M 104M "${p}17"; chiffre /dev/dehors/coffre luks2 '--pbkdf pbkdf2'; ouvre /dev/dehors/coffre coffre; remplit /dev/mapper/coffre coffre
    sudo lvcreate -q -y -Wn -L 110M -n deux dehors "${p}17"; chiffre /dev/dehors/deux luks1 ''; ouvre /dev/dehors/deux deux; remplit /dev/mapper/deux deux
    sudo lvcreate -q -y -Wn -l 100%FREE -n cheval dehors; chiffre /dev/dehors/cheval luks1 ''
    sudo lvs --segments -o vg_name,lv_name,segtype,seg_size,seg_pe_ranges,lv_attr dedans dehors
    echo "16 dedans - coupe fige autre photo
17 coffre $(numero dehors/coffre)
17 deux $(numero dehors/deux)
17 cheval $(numero dehors/cheval)" > lvm.txt
    sudo cryptsetup close coffre; sudo cryptsetup close deux; sudo vgchange -q -an dedans dehors; sudo cryptsetup close essai
}
# Compare avec ce que Windows a ecrit : un volume, son nom
relit() {
    if sudo reiserfsck --check --yes --quiet "$1"; then echo "  ok     $2 : reiserfsck de Linux"; else faux "$2 : reiserfsck de Linux"; fi
    if [ $noyau = oui ] && [ -f "windows-$2.txt" ]; then
        sudo mount -t reiserfs -o ro "$1" mnt; sudo bash -c "$(declare -f somme); somme mnt" | LC_ALL=C sort > "linux-$2.txt"; sudo umount mnt
        tr -d '\r' < "windows-$2.txt" | LC_ALL=C sort > attendu.txt
        if cmp -s attendu.txt "linux-$2.txt" && [ -s attendu.txt ]; then echo "  ok     $2 : $(wc -l < attendu.txt) fichiers relus par Linux, identiques"; else faux "$2 : contenu"; diff attendu.txt "linux-$2.txt" | head -20; fi
    else faux "$2 : pas compare (noyau $noyau, liste $(ls "windows-$2.txt" 2>&1))"; fi
}
lvm_apres() {
    echo '== LVM'; ouvre "${1}p16" essai; sudo udevadm settle; sudo vgchange -q -ay dedans dehors; sudo udevadm settle
    if sudo vgck dedans && sudo vgck dehors; then echo '  ok     vgck'; else faux vgck; fi
    relit /dev/dedans/coupe coupe; relit /dev/dedans/fige fige
    if sudo e2fsck -fn /dev/dedans/autre; then echo '  ok     le volume ext4 voisin est intact'; else faux 'volume ext4 voisin'; fi
    for v in coffre deux; do ouvre /dev/dehors/$v $v; relit /dev/mapper/$v $v; sudo cryptsetup close $v; done
    sudo vgchange -q -an dedans dehors; sudo cryptsetup close essai
}

somme() { (cd "$1"; find . -type f -printf '%P\0' | LC_ALL=C sort -z | xargs -0 -r sha256sum); }

if [ "$etape" = avant ]; then
    total=2; while read -r n nom mio reste; do total=$((total + mio)); done < <(cas); while read -r n mio nom; do total=$((total + mio)); done < <(lvm_mio)
    rm -f disque.vhd; truncate -s ${total}M disque.vhd; sgdisk -o disque.vhd >/dev/null
    while read -r n nom mio reste; do sgdisk -n "$n:0:+${mio}M" -t "$n:8300" -c "$n:$nom" disque.vhd >/dev/null; done < <(cas)
    while read -r n mio nom; do sgdisk -n "$n:0:+${mio}M" -t "$n:8E00" -c "$n:$nom" disque.vhd >/dev/null; done < <(lvm_mio)
    boucle=$(sudo losetup -Pf --show disque.vhd); sudo udevadm settle; : > cas.txt
    while read -r n nom mio mdp code droits options; do
        p=${boucle}p$n; echo "== $nom"
        # shellcheck disable=SC2086
        if ! printf %s "$mdp" | sudo cryptsetup luksFormat -q --force-password $options "$p" --key-file=-; then echo "   non cree par ce cryptsetup"; continue; fi
        case $droits in
        lecture | copie | ecriture | ext4 | rechiffre)
            printf %s "$mdp" | sudo cryptsetup open "$p" essai --key-file=-
            if [ "$droits" = ext4 ]; then sudo mkfs.ext4 -q /dev/mapper/essai
            else
                sudo mkreiserfs -q -f -f /dev/mapper/essai >/dev/null 2>&1
                if [ $noyau = oui ]; then
                    mkdir -p mnt; sudo mount -t reiserfs -o user_xattr /dev/mapper/essai mnt; sudo mkdir -p mnt/dossier/sous
                    if [ "$droits" = ecriture ]; then      # Windows ne doit pas toucher a ces attributs
                        sudo mkdir mnt/attributs
                        for f in ecrit renomme remplace supprime; do echo "$f" | sudo tee "mnt/attributs/$f" >/dev/null; for a in un deux trois; do sudo setfattr -n "user.$a" -v "$f-$a" "mnt/attributs/$f"; done; done
                    fi
                    sudo dd if=/dev/urandom of=mnt/gros bs=1M count=20 status=none
                    for i in $(seq 1 60); do head -c $((i * 311)) /dev/urandom | sudo tee "mnt/dossier/f$i" >/dev/null; done
                    echo bonjour | sudo tee mnt/dossier/sous/été >/dev/null
                    sudo sync; sudo bash -c "$(declare -f somme); somme mnt" > "sommes-$n.txt"; sudo umount mnt
                fi
            fi
            sudo cryptsetup close essai
            [ "$droits" != rechiffre ] || printf %s "$mdp" | sudo cryptsetup reencrypt -q --init-only --pbkdf pbkdf2 --pbkdf-force-iterations 2000 "$p" --key-file=- ;;
        lvm) printf %s "$mdp" | sudo cryptsetup open "$p" essai --key-file=-; sudo pvcreate -q /dev/mapper/essai; sudo cryptsetup close essai ;;
        esac
        # Un caractere change dans le texte de l'en-tete : la somme de controle ne va plus
        [ "$droits" != copie ] || printf X | sudo dd of="$p" bs=1 seek=4100 conv=notrunc status=none
        if [ "$droits" = abime ]; then for a in 4100 20484; do printf X | sudo dd of="$p" bs=1 seek=$a conv=notrunc status=none; done; fi
        echo "$n $nom $(printf %s "$mdp" | xxd -p) $code $droits" >> cas.txt
    done < <(cas)
    lvm_avant "$boucle"
    sync; sudo losetup -d "$boucle"
    # Windows veut 512 octets a la fin pour y voir un disque virtuel
    python3 - disque.vhd <<'FIN'
import os, struct, sys, uuid
n = os.path.getsize(sys.argv[1]); f = bytearray(512)
struct.pack_into(">8sIIQI4sI4sQQHBBI", f, 0, b"conectix", 2, 0x10000, 0xFFFFFFFFFFFFFFFF, 0, b"rfsd", 0x10000, b"Wi2k", n, n, min(n // 512 // 68, 65535), 4, 17, 2)
f[68:84] = uuid.uuid4().bytes; struct.pack_into(">I", f, 64, ~sum(f) & 0xFFFFFFFF)
open(sys.argv[1], "ab").write(f)
FIN
    cat cas.txt lvm.txt; ls -ls
else
    echecs=0; faux() { echo "  ECHEC  $*"; echecs=$((echecs + 1)); }
    boucle=$(sudo losetup -Pf --show disque.vhd); sudo udevadm settle; mkdir -p mnt
    while read -r n nom mdp code droits; do
        [ "$droits" = ecriture ] || continue
        echo "== $nom"; p=${boucle}p$n
        if ! echo "$mdp" | xxd -r -p | sudo cryptsetup open "$p" essai --key-file=-; then faux "$nom : cryptsetup ne l'ouvre plus"; continue; fi
        if sudo reiserfsck --check --yes --quiet /dev/mapper/essai; then echo "  ok     $nom : reiserfsck de Linux"; else faux "$nom : reiserfsck de Linux"; fi
        if [ $noyau = oui ] && [ -f "windows-$n.txt" ]; then
            sudo mount -t reiserfs -o ro,user_xattr /dev/mapper/essai mnt
            sudo bash -c "$(declare -f somme); somme mnt" | LC_ALL=C sort > "linux-$n.txt"; tr -d '\r' < "windows-$n.txt" | LC_ALL=C sort > attendu.txt
            if cmp -s attendu.txt "linux-$n.txt" && [ -s attendu.txt ]; then echo "  ok     $nom : $(wc -l < attendu.txt) fichiers relus par Linux, identiques"; else faux "$nom : contenu"; diff attendu.txt "linux-$n.txt" | head -20; fi
            sudo find mnt/longs -type l -printf '%f %l\n' | LC_ALL=C sort > liens-linux.txt; LC_ALL=C sort liens.txt > attendu.txt
            if cmp -s attendu.txt liens-linux.txt && [ -s attendu.txt ]; then echo "  ok     $nom : $(wc -l < attendu.txt) liens lus par Linux, identiques"; else faux "$nom : liens"; diff attendu.txt liens-linux.txt | cut -c1-150 | head -20; fi
            attributs() { sudo getfattr -d -m user "mnt/attributs/$1" 2>&1 | { grep '^user' || true; } | LC_ALL=C sort | tr '\n' ' '; }
            for f in ecrit:ecrit renomme2:renomme remplace: nouveau1: nouveau2: nouveau3:; do
                q=${f#*:}; f=${f%%:*}; voulu=; [ -z "$q" ] || voulu="user.deux=\"$q-deux\" user.trois=\"$q-trois\" user.un=\"$q-un\" "
                a=$(attributs "$f"); if [ -f "mnt/attributs/$f" ] && [ "$a" = "$voulu" ]; then echo "  ok     $nom : attributs de $f : ${a:-aucun}"; else faux "$nom : attributs de $f : '$a' au lieu de '$voulu'"; fi
            done
            sudo umount mnt
        else faux "$nom : pas compare (noyau $noyau, liste $(ls windows-$n.txt 2>&1))"; fi
        sudo cryptsetup close essai
    done < cas.txt
    lvm_apres "$boucle"
    echo "FIN LINUX : $echecs en echec"; [ $echecs = 0 ]
fi
