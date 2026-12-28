"""Compte les blocs marques occupes dans les zones donnees (debut:longueur, en octets) du ReiserFS de V:."""
import sys

n = t = 0
with open('\\\\.\\V:', 'rb', buffering=0) as f:
    for z in sys.argv[1:]:
        debut, longueur = map(int, z.split(':'))
        for b in range(debut // 4096, (debut + longueur + 4095) // 4096):
            f.seek((b // 32768 * 32768 or 17) * 4096)
            n += f.read(4096)[b % 32768 // 8] >> (b & 7) & 1
            t += 1
print(n, 'sur', t)
