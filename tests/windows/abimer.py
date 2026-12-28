"""Abime expres une image ReiserFS d'essai.  Usage : abimer.py IMAGE DEBUT feuille|contenu|etat|journal [POSITION]
POSITION : quelle feuille de l'arbre abimer, en pour cent (50 par defaut).
DEBUT : position du volume dans l'image, en octets."""
import struct, sys

f = open(sys.argv[1], 'r+b')
start, kind = int(sys.argv[2]), sys.argv[3]


def read(pos, n):
    f.seek(start + pos)
    return bytearray(f.read(n))


def write(pos, data):
    f.seek(start + pos)
    f.write(data)


SUPER = 65536
sb = read(SUPER, 204)
assert sb[52:58] == b'ReIsEr', 'pas du ReiserFS'
blocks, free, root = struct.unpack_from('<III', sb)
first, _, size = struct.unpack_from('<III', sb, 12)
BS, = struct.unpack_from('<H', sb, 44)

if kind == 'etat':              # la marque que reiserfsck laisse tant qu'il reste des erreurs
    write(SUPER + 62, struct.pack('<H', 1))
elif kind in ('feuille', 'contenu'):     # un element qui sort de son bloc, au milieu de l'arbre
    leaves = []

    def walk(block):
        b = read(block * BS, BS)
        level, count = struct.unpack_from('<HH', b)
        if level == 1:
            leaves.append(block)
            return
        for i in range(count + 1):
            walk(struct.unpack_from('<I', b, 24 + 16 * count + 8 * i)[0])

    walk(root)
    assert len(leaves) > 10, 'arbre trop petit'
    if kind == 'contenu':       # le premier bloc du dernier grand fichier est hors du volume : il s'ouvre, mais ne se lit pas
        for block in leaves[::-1]:
            b = read(block * BS, BS)
            for i in range(struct.unpack_from('<H', b, 2)[0])[::-1]:
                h = b[24 + 24 * i:48 + 24 * i]
                low, high = struct.unpack_from('<II', h, 8)
                if high == 0xfffffffe if h[22] == 0 else high >> 28 == 1:
                    write(block * BS + struct.unpack_from('<H', h, 20)[0], struct.pack('<I', blocks + 5))
                    print('fichier %d %d' % struct.unpack_from('<II', h))
                    sys.exit()
        sys.exit('aucun grand fichier')
    block = leaves[len(leaves) * int(sys.argv[4] if len(sys.argv) > 4 else 50) // 100]
    write(block * BS + 24 + 24 + 20, struct.pack('<H', 60000))
    print('feuille %d, sur %d' % (block, len(leaves)))
elif kind == 'journal':         # une transaction finie, qui designe un bloc hors du volume
    last, offset, mount = struct.unpack('<III', read((first + size) * BS, 12))
    desc = bytearray(BS)
    struct.pack_into('<IIII', desc, 0, last + 1, 1, mount, blocks + 5)
    desc[BS - 12:BS - 4] = b'ReIsErLB'
    commit = bytearray(BS)
    struct.pack_into('<II', commit, 0, last + 1, 1)
    write((first + offset % size) * BS, desc)
    write((first + (offset + 2) % size) * BS, commit)
else:
    sys.exit('mode inconnu')
