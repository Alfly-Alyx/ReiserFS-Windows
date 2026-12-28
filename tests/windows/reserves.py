"""Compte les blocs marques occupes dans les zones donnees (octets, 64 Kio chacune) du ReiserFS de V:."""
import sys

n = t = 0
with open('\\\\.\\V:', 'rb', buffering=0) as f:
    for z in sys.argv[1:]:
        for b in range(int(z) // 4096, int(z) // 4096 + 16):
            f.seek((b // 32768 * 32768 or 17) * 4096)
            n += f.read(4096)[b % 32768 // 8] >> (b & 7) & 1
            t += 1
print(n, 'sur', t)
