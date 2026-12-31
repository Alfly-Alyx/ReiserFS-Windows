"""Compte les secteurs qui contiennent la marque en clair.  Usage : clair.py FICHIER_OU_DISQUE MARQUE"""
import sys

mark, found, rest = sys.argv[2].encode('ascii'), 0, b''
with open(sys.argv[1], 'rb', buffering=0) as f:
    while True:
        try:
            data = f.read(1 << 20)
        except OSError:         # la fin d'un disque
            break
        if not data:
            break
        found += sum(mark in data[i:i + 512] for i in range(0, len(data), 512)) if mark in data else 0
print(found)
