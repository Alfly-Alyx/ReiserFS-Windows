"""Marques d'autres systemes, posees sur une image ReiserFS : l'ancien superbloc est encore la, le disque sert a autre chose."""
import struct


def raid(offset, version, cree=0, utilise=0):
    if version == 0:
        return struct.pack('<4I8xI', 0xa92b4efc, 0, 90, 0, cree) + bytes(100) + struct.pack('<I', utilise)
    return struct.pack('<2I64xQ64xQ40xQ', 0xa92b4efc, 1, cree, offset // 512, utilise)


def marques(size):
    """Nom, position et octets, pour un volume de cette taille."""
    fin = (size // 512 - 16 & ~7) * 512
    ancien = (size & ~0xffff) - 0x10000
    return [('RAID md 1.2', 4096, raid(4096, 1)), ('RAID md 1.1', 0, raid(0, 1)), ('RAID md 1.0', fin, raid(fin, 1)),
            ('RAID md 0.90', ancien, raid(ancien, 0)), ('RAID md 0.90 gros-boutiste', ancien, struct.pack('>4I', 0xa92b4efc, 0, 90, 0)),
            ('LVM', 512, b'LABELONE'), ('LVM au secteur 0', 0, b'LABELONE'), ('LVM au secteur 3', 1536, b'LABELONE'), ('LVM 1', 0, b'HM\1\0'),
            ('LUKS', 0, b'LUKS\xba\xbe'), ('LUKS 2, copie', 16384, b'SKUL\xba\xbe'),
            ('bcache', 4120, bytes.fromhex('c68573f64e1a45ca8265f57f48ba6d81')),
            ('NTFS', 3, b'NTFS    '), ('exFAT', 3, b'EXFAT   '), ('ReFS', 3, b'ReFS'), ('BitLocker', 3, b'-FVE-FS-'), ('FAT16', 54, b'FAT16   '),
            ('FAT32', 82, b'FAT32   '), ('XFS', 0, b'XFSB'), ('ext', 1080, b'\x53\xef'), ('HFS+', 1024, b'H+'), ('F2FS', 1024, b'\x10\x20\xf5\xf2'),
            ('JFS', 32768, b'JFS1'), ('ISO', 32769, b'CD001'), ('swap', 4086, b'SWAPSPACE2')]


def anciens_raid(size, date):
    """Marques laissees a la fin du disque, `date` etant celle du formatage en ReiserFS : nom, position, octets, refuse."""
    fin = (size // 512 - 16 & ~7) * 512
    ancien = (size & ~0xffff) - 0x10000
    return [(nom + ', ' + cas, offset, raid(offset, version, cree, utilise), refuse)
            for nom, offset, version in (('1.0', fin, 1), ('0.90', ancien, 0))
            for cas, cree, utilise, refuse in (('plus ancien', date - 9000, date - 5000, False), ('cree apres', date + 5000, date + 9000, True),
                                               ('utilise apres', date - 9000, date + 5000, True), ('sans horloge', 5, 9, True))]


if __name__ == '__main__':      # marques.py IMAGE DEBUT TAILLE NOM
    import sys
    image, debut, taille, nom = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
    with open(image, 'r+b') as f:
        f.seek(debut + 65536 + 120)
        date = int.from_bytes(f.read(4), 'little')
        offset, mark = next(m[1:3] for m in marques(taille) + anciens_raid(taille, date) if m[0] == nom)
        f.seek(debut + offset)
        f.write(mark)
