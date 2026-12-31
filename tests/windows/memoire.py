# Abime une image ReiserFS de blocs de 4096 octets. Usage : memoire.py IMAGE superbloc|journal|racine
import struct, sys
with open(sys.argv[1], 'r+b') as f:
    f.seek(65536)
    s = f.read(204)
    blocs, libres, racine, journal, _, taille = struct.unpack_from('<6I', s)
    unite, = struct.unpack_from('<H', s, 44)
    assert s[52:59] in (b'ReIsEr2', b'ReIsErF', b'ReIsEr3') and unite == 4096
    if sys.argv[2] == 'superbloc':      # un arbre hors du disque
        f.seek(65536 + 8)
        f.write(struct.pack('<I', blocs + 5))
    elif sys.argv[2] == 'journal':      # plus long que le disque
        f.seek(65536 + 20)
        f.write(struct.pack('<I', blocs * 2))
    else:
        f.seek(racine * unite)
        f.write(bytes([0xA5]) * unite)
