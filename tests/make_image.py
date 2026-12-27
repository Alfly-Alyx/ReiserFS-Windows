"""Fabrique une petite image ReiserFS 3.6 et les cas de lecture attendus.

Usage : python -I make_image.py DOSSIER_DE_SORTIE

L'image est ecrite d'apres le format documente dans sys/inc/reiserfs.h. Elle ne
remplace pas un essai sur une image creee par mkreiserfs.
"""
import os
import struct
import sys

BS = 4096
NBLOCKS = 128
STAT, INDIRECT, DIRECT = 0, 1, 2
ROOT, LEAF1, LEAF2, FIRST_DATA = 40, 41, 42, 50

image = bytearray(BS * NBLOCKS)
image[:BS] = b"\xEE" * BS       # bloc 0 non nul : une zone creuse ne doit pas le lire
next_data = FIRST_DATA


def pattern(seed, size):
    return bytes((seed * 31 + i * 7 + i // 251) & 0xFF for i in range(size))


def add_block(data):
    global next_data
    n = next_data
    next_data += 1
    image[n * BS:n * BS + len(data)] = data
    return n


def key(objid, offset, ktype):
    return struct.pack("<IIQ", 2, objid, offset | (ktype << 60))


def stat_item(objid, size):
    sd = struct.pack("<HHIQIIIIIII", 0o100644, 0, 1, size, 0, 0, 0, 0, 0, size // 512 + 1, 0)
    return key(objid, 0, STAT), sd, 0xFFFF


def indirect_item(objid, offset, refs):
    return key(objid, offset + 1, INDIRECT), struct.pack("<%dI" % len(refs), *refs), 0


def direct_item(objid, offset, data):
    return key(objid, offset + 1, DIRECT), data, 0xFFFF


def write_leaf(block, items):
    buf = bytearray(BS)
    end = BS
    for i, (k, body, extra) in enumerate(items):
        end -= len(body)
        buf[end:end + len(body)] = body
        struct.pack_into("<16sHHHH", buf, 24 + 24 * i, k, extra, len(body), end, 1)
    free = end - 24 - 24 * len(items)
    assert free >= 0
    struct.pack_into("<HHHH", buf, 0, 1, len(items), free, 0)
    image[block * BS:(block + 1) * BS] = buf


files = {}

# 10 : trois blocs pleins
c = pattern(10, 3 * BS)
files[10] = c
i10 = [stat_item(10, len(c)), indirect_item(10, 0, [add_block(c[i:i + BS]) for i in range(0, len(c), BS)])]

# 11 : un bloc puis une fin en deux morceaux, places dans deux feuilles differentes
c = pattern(11, BS + 1600)
files[11] = c
i11a = [stat_item(11, len(c)), indirect_item(11, 0, [add_block(c[:BS])]), direct_item(11, BS, c[BS:BS + 1000])]
i11b = [direct_item(11, BS + 1000, c[BS + 1000:])]

# 12 : fichier creux, le deuxieme bloc n'est pas alloue
c = pattern(12, 12000)
c = c[:BS] + bytes(BS) + c[2 * BS:]
files[12] = c
i12 = [stat_item(12, len(c)), indirect_item(12, 0, [add_block(c[:BS]), 0, add_block(c[2 * BS:])])]

# 13 : petit fichier entierement dans l'arbre, complete a un multiple de 8
c = pattern(13, 100)
files[13] = c
i13 = [stat_item(13, len(c)), direct_item(13, 0, c + bytes(4))]

# 14 : volume abime, 60 blocs decrits pour un fichier annonce a 100 octets
files[14] = pattern(14, 100)
b = add_block(files[14])
i14 = [stat_item(14, 100), indirect_item(14, 0, [b] * 60)]

# 15 : creux jusqu'a la fin, la taille depasse ce que les elements decrivent
c = pattern(15, BS) + bytes(20000 - BS)
files[15] = c
i15 = [stat_item(15, len(c)), indirect_item(15, 0, [add_block(c[:BS])])]

# 16 : une taille, et aucun contenu
files[16] = bytes(3000)
i16 = [stat_item(16, 3000)]

write_leaf(LEAF1, i10 + i11a)
write_leaf(LEAF2, i11b + i12 + i13 + i14 + i15 + i16)

root = bytearray(BS)
struct.pack_into("<HHHH", root, 0, 2, 1, BS - 24 - 16 - 16, 0)
root[24:40] = i11b[0][0]
struct.pack_into("<IHHIHH", root, 40, LEAF1, 0, 0, LEAF2, 0, 0)
image[ROOT * BS:(ROOT + 1) * BS] = root

sb = struct.pack("<III32sHHHH10sHIHHHH", NBLOCKS, 0, ROOT, bytes(32), BS, 0, 0, 1,
                 b"ReIsEr2Fs\0", 0, 3, 2, 1, 2, 0)
assert len(sb) == 76
image[65536:65536 + len(sb)] = sb

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
with open(os.path.join(out, "reiserfs.img"), "wb") as f:
    f.write(image)

# La meme image arrachee : l'arbre n'est bon que dans le journal
J_FIRST, J_SIZE = 90, 20
MAGIC = b"ReIsErLB"


def log(img, offset, trans, mount, blocks, commit=True):
    """blocks : liste de (bloc du volume, contenu). Renvoie la position suivante."""
    where = lambda n: (J_FIRST + (offset + n) % J_SIZE) * BS
    desc = bytearray(BS)
    struct.pack_into("<III%dI" % len(blocks), desc, 0, trans, len(blocks), mount, *[b for b, _ in blocks])
    desc[BS - 12:BS - 4] = MAGIC
    img[where(0):where(0) + BS] = desc
    for i, (_, data) in enumerate(blocks):
        img[where(1 + i):where(1 + i) + BS] = data
    if commit:
        img[where(1 + len(blocks)):where(1 + len(blocks)) + 8] = struct.pack("<II", trans, len(blocks))
    return (offset + len(blocks) + 2) % J_SIZE


def torn_image():
    img = bytearray(image)
    good = lambda n: bytes(image[n * BS:(n + 1) * BS])
    junk = b"\xA5" * BS
    new_sb = bytearray(sb)
    struct.pack_into("<IIIIII", new_sb, 12, J_FIRST, 0, J_SIZE, 8, 1, 8)
    old_sb = bytearray(new_sb)
    struct.pack_into("<I", old_sb, 8, 99)               # racine fausse, corrigee par le journal
    data_block = FIRST_DATA                             # bloc de donnees du fichier 10
    for n in (ROOT, LEAF1, LEAF2, data_block):
        img[n * BS:(n + 1) * BS] = junk
    img[65536:65536 + 76] = old_sb
    struct.pack_into("<III", img, (J_FIRST + J_SIZE) * BS, 6, 14, 3)
    log(img, 0, 2, 2, [(ROOT, junk)])                   # ancienne transaction, a ignorer
    pos = log(img, 14, 7, 3, [(LEAF1, junk), (LEAF2, good(LEAF2)), (data_block, good(data_block))])
    # la suivante passe par la fin de la zone et reprend au debut
    pos = log(img, pos, 8, 3, [(ROOT, good(ROOT)), (LEAF1, good(LEAF1)),
                               (16, bytes(new_sb) + bytes(BS - 76))])
    log(img, pos, 9, 3, [(ROOT, junk), (LEAF2, junk)], commit=False)    # coupee avant la fin
    return img


# groupe, objet, taille annoncee, position, longueur demandee
cases = []
for obj in (10, 11, 13):
    cases.append(("base", obj, 0, len(files[obj])))
cases += [("base", 10, BS, 2 * BS), ("base", 11, BS, BS), ("base", 11, 0, 2 * BS)]
cases += [("decalage", 10, 512, 1024), ("decalage", 10, 3584, 1024), ("decalage", 10, 4608, 7680),
          ("decalage", 11, 4608, 512), ("decalage", 11, 5120, 512), ("decalage", 13, 8, 50)]
cases += [("creux", 12, 0, 12000), ("creux", 12, BS, BS), ("creux", 12, 5000, 5000),
          ("creux", 15, 0, 20000), ("creux", 15, 3000, 5000), ("creux", 15, 9000, 100), ("creux", 16, 0, 3000)]
cases += [("abime", 14, 0, 100)]
with open(os.path.join(out, "cases.txt"), "w") as f:
    for group, obj, off, length in cases:
        f.write("%s %d %d %d %d\n" % (group, obj, len(files[obj]), off, length))
torn = os.path.join(out, "journal")
os.makedirs(torn, exist_ok=True)
with open(os.path.join(torn, "reiserfs.img"), "wb") as f:
    f.write(torn_image())
with open(os.path.join(torn, "cases.txt"), "w") as f:
    for group, obj, off, length in cases:
        if group != "abime":
            f.write("journal %d %d %d %d\n" % (obj, len(files[obj]), off, length))
for d in (out, torn):
    for obj, data in files.items():
        with open(os.path.join(d, "%d.bin" % obj), "wb") as f:
            f.write(data)
