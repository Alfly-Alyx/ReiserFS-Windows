"""Met une image ReiserFS dans un disque virtuel VHD de taille fixe.

Usage : python -I disque.py IMAGE DISQUE.vhd [mbr|gpt] [attributs GPT en hexadecimal] [type : linux|windows]
"""
import struct
import sys
import uuid
import zlib

SECTOR, START, SIZE = 512, 2048, 32 << 20
image = open(sys.argv[1], "rb").read()
style = sys.argv[3] if len(sys.argv) > 3 else "mbr"
flags = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0
linux = (sys.argv[5] if len(sys.argv) > 5 else "linux") == "linux"
assert len(image) % SECTOR == 0 and START * SECTOR + len(image) + 34 * SECTOR <= SIZE
disk = bytearray(SIZE)
disk[START * SECTOR:START * SECTOR + len(image)] = image
count, last = len(image) // SECTOR, SIZE // SECTOR - 1

if style == "mbr":
    struct.pack_into("<I", disk, 440, 0x52465344)
    struct.pack_into("<B3sB3sII", disk, 446, 0, b"\xfe\xff\xff", 0x83 if linux else 7, b"\xfe\xff\xff", START, count)
else:
    struct.pack_into("<B3sB3sII", disk, 446, 0, b"\0\2\0", 0xEE, b"\xff\xff\xff", 1, last)
    kind = uuid.UUID("0FC63DAF-8483-4772-8E79-3D69D8477DE4" if linux else "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")
    table = bytearray(128 * 128)
    struct.pack_into("<16s16sQQQ72s", table, 0, kind.bytes_le, uuid.uuid4().bytes_le, START, START + count - 1, flags, "essai".encode("utf-16-le"))
    disk_id = uuid.uuid4().bytes_le
    for here, other, where in ((1, last, 2), (last, 1, last - 32)):
        head = bytearray(struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92, 0, 0, here, other, 34, last - 33, disk_id, where, 128, 128, zlib.crc32(table)))
        struct.pack_into("<I", head, 16, zlib.crc32(head))
        disk[here * SECTOR:here * SECTOR + 92] = head
        disk[where * SECTOR:where * SECTOR + len(table)] = table
disk[510:512] = b"\x55\xaa"

footer = bytearray(512)
struct.pack_into(">8sIIQI4sI4sQQHBBI", footer, 0, b"conectix", 2, 0x10000, 0xFFFFFFFFFFFFFFFF, 0, b"rfsd", 0x10000, b"Wi2k",
                 SIZE, SIZE, SIZE // SECTOR // (4 * 17), 4, 17, 2)
footer[68:84] = uuid.uuid4().bytes
struct.pack_into(">I", footer, 64, ~sum(footer) & 0xFFFFFFFF)
with open(sys.argv[2], "wb") as f:
    f.write(disk)
    f.write(footer)
