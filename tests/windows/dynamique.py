"""Change un VHD de taille fixe en VHD qui grandit. Usage : python -I dynamique.py FIXE.vhd DYNAMIQUE.vhd DEBUT-FIN ... [sauf]
Les places DEBUT-FIN (en Mio) sont prises dans le fichier des maintenant ; avec "sauf", tout l'est, sauf elles. Le reste
ne l'est que s'il n'est pas a zero. Sur un volume plein, une ecriture ailleurs est refusee par le disque."""
import struct, sys
BLOCK = 2 << 20
source = open(sys.argv[1], 'rb').read()
footer, disk = bytearray(source[-512:]), source[:-512]
ranges = [tuple(int(x) << 20 for x in a.split('-')) for a in sys.argv[3:] if a != 'sauf']
count = (len(disk) + BLOCK - 1) // BLOCK

def seal(b, where):
    struct.pack_into('>I', b, where, 0)
    struct.pack_into('>I', b, where, ~sum(b) & 0xFFFFFFFF)
    return b

struct.pack_into('>Q', footer, 16, 512)
struct.pack_into('>I', footer, 60, 3)
seal(footer, 64)
header = bytearray(1024)
struct.pack_into('>8sQQIII', header, 0, b'cxsparse', 0xFFFFFFFFFFFFFFFF, 1536, 0x10000, count, BLOCK)
seal(header, 36)
size = (4 * count + 511) // 512 * 512
table, place, taken = bytearray(b'\xff' * size), 1536 + size, []
for i in range(count):
    data = disk[i * BLOCK:(i + 1) * BLOCK].ljust(BLOCK, b'\0')
    inside = any(a < (i + 1) * BLOCK and i * BLOCK < b for a, b in ranges)
    keep = not inside if 'sauf' in sys.argv else inside or any(data)
    if keep:
        struct.pack_into('>I', table, 4 * i, place // 512)
        place += 512 + BLOCK
        taken.append(data)
    elif any(data):
        print('bloc', i, 'oublie, il contenait quelque chose')
with open(sys.argv[2], 'wb') as f:
    f.write(footer + header + table)
    for data in taken:
        f.write(b'\xff' * 512 + data)
    f.write(footer)
print(len(taken), 'blocs de 2 Mio sur', count)
