#!/bin/bash
# Le vrai code du driver, compile sous Linux et lance avec Wine, sans charger de driver.
# Il faut : clang gcc-mingw-w64-x86-64 wine64 reiserfsprogs. Usage : simulation.sh [DOSSIER] [OPERATIONS]
set -e
root=$(cd "$(dirname "$0")/../.." && pwd); out=${1:-/tmp/rfsd-simulation}; n=${2:-400}
mkdir -p "$out/obj"; cd "$out"
# Les en-tetes de mingw d'abord : ils ne supportent pas _MSC_VER, que le driver demande
cat > pre.h <<'H'
#include <ntifs.h>
#include <ntdddisk.h>
#include <ntstrsafe.h>
#define ReadNoFence(p) (*(volatile LONG *)(p))
#define ReadULongNoFence(p) (*(volatile ULONG *)(p))
#define _MSC_VER 1930
H
common="--target=x86_64-w64-mingw32 -fms-extensions -Wno-everything -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error=incompatible-function-pointer-types -O1 -g -ffunction-sections"
kernel="-fms-compatibility-version=19.30 -DRFSD_JOURNAL_WRITE=1 -DRFSD_FEW_BLOCKS=FewBlocks -D_AMD64_ -DAMD64 -D_NTSYSTEM_ -Ddllimport= -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A000000"
for f in tests/kstubs sys/src/{rfsd,rfsdblock,read,create,memory,misc,journal,transact,tree,object,link,optimize,resize}; do
    clang $common $kernel "-I$root/sys/inc" -I/usr/share/mingw-w64/include/ddk -include pre.h -include "$root/tests/seuil.h" "-I$root/tests" -c "$root/$f.c" -o "obj/$(basename $f).o"
done
mkdir -p essais; for e in raccourcir plein remplace manque promesse; do clang $common -D_CRT_SECURE_NO_WARNINGS "-I$root/tests" -c "$root/tests/$e.c" -o essais/$e.o; done; rm -f obj/essai.o
# Les services du noyau que l'essai n'appelle pas : s'ils le sont quand meme, l'essai s'arrete
printf '#include <stdio.h>\n#include <stdlib.h>\nstatic void absent(const char *n) { printf("  ECHEC  service absent %%s\\n", n); fflush(stdout); exit(9); }\n' > absents.c
for turn in 1 2 3 4 5 6 7 8; do
    x86_64-w64-mingw32-gcc -w -fno-builtin -c absents.c -o obj/absents.o
    x86_64-w64-mingw32-gcc -static -o raccourcir.exe essais/raccourcir.o obj/*.o -Wl,--gc-sections,--allow-multiple-definition -lntdll 2> lien.txt && break
    names=$(grep -oE "undefined reference to \`[^']*" lien.txt | sed 's/.*`//' | sort -u) || { cat lien.txt; exit 1; }
    # Aucune demande ne vient ici d'un programme de Windows
    for s in $names; do [ $s = RfsdIsSizeTool ] && echo "int $s(void *p) { return 0; }" || echo "void $s(void) { absent(\"$s\"); }"; done >> absents.c
done
for e in plein remplace manque; do x86_64-w64-mingw32-gcc -static -o $e.exe essais/$e.o obj/*.o -Wl,--gc-sections,--allow-multiple-definition -lntdll 2> lien.txt || { cat lien.txt; exit 1; }; done
# promesse.exe a aussi change.c et flush.c, donc d'autres services du noyau
mkdir -p noyau
clang $common $kernel "-I$root/sys/inc" -I/usr/share/mingw-w64/include/ddk -include pre.h -include "$root/tests/seuil.h" "-I$root/tests" -c "$root/tests/promesse-noyau.c" -o noyau/promesse.o
clang $common $kernel "-I$root/sys/inc" -I/usr/share/mingw-w64/include/ddk -include pre.h -include "$root/tests/seuil.h" "-I$root/tests" -c "$root/sys/src/flush.c" -o noyau/flush.o
head -3 absents.c > absents2.c
for turn in 1 2 3 4 5 6 7 8; do
    x86_64-w64-mingw32-gcc -w -fno-builtin -c absents2.c -o noyau/absents.o
    x86_64-w64-mingw32-gcc -static -o promesse.exe obj/kstubs.o essais/promesse.o noyau/promesse.o noyau/flush.o $(ls obj/*.o | grep -v 'kstubs\|absents') noyau/absents.o -Wl,--gc-sections,--allow-multiple-definition -lntdll 2> lien.txt && break
    names=$(grep -oE "undefined reference to \`[^']*" lien.txt | sed 's/.*`//' | sort -u) || { cat lien.txt; exit 1; }
    for s in $names; do echo "void $s(void) { absent(\"$s\"); }"; done >> absents2.c
done
bad=0
for size in ${TAILLES:-1024 2048 4096 8192}; do
    rm -f v.img; truncate -s 128M v.img; mkreiserfs -f -f -q -b $size v.img > /dev/null 2>&1
    for test in ${ESSAIS:-raccourcir plein remplace manque promesse}; do for group in $([ $test = promesse ] && echo 1 || echo 0 1 2); do for draw in 1 2 $([ $test = manque ] && echo ${TIRAGES:-3 4}); do
        env -i HOME="$HOME" PATH="$PATH" WINEDEBUG=-all RFSD_GROUPE=$group /usr/lib/wine/wine64 ./$test.exe v.img $draw $(case $test in promesse) echo 3;; remplace) echo 25;; manque) echo 1;; *) echo $n;; esac) image || bad=1
        for i in image.*; do [ ! -f $i ] || reiserfsck --check --yes $i < /dev/null > fsck.txt 2>&1 || { echo "  ECHEC  reiserfsck, blocs de $size"; bad=1; }; done; rm -f image.*
    done; done; done
done
[ $bad = 0 ] && echo 'Tout est correct.'; exit $bad
