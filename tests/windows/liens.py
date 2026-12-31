# Liens symboliques vers des chemins de toutes les longueurs, en octets UTF-8 sur le disque.
#   liens.py ecrit DOSSIER [limite]  : les cree, les relit, et verifie qu'un lien trop long est refuse
#   liens.py relit DOSSIER           : les relit
#   liens.py liste FICHIER           : ce que Linux doit lire, "nom cible" par ligne
import os
import sys

LONGUEURS = [1, 2, 20, 30, 31, 32, 58, 59, 60, 61, 62, 64, 100, 127, 128, 255, 256, 259, 260, 261, 500, 1000, 1023, 1024, 2000, 3000, 3900, 3975, 3976]
TROP = [3977, 4000, 4096]


def cible(n, accents):
    """Un chemin relatif de n octets, avec des noms de 200 octets au plus."""
    c = ""
    if accents and n > 4:
        c = "\u00e9"
    while len(c.encode()) < n:
        c += "/" if len(c.encode()) % 100 == 99 and len(c.encode()) + 1 < n else "x"
    assert len(c.encode()) == n
    return c


def tous():
    for n in LONGUEURS:
        yield "f%04d" % n, cible(n, False), False
        yield "e%04d" % n, cible(n, True), False
        yield "d%04d" % n, cible(n, False), True


def relit(d):
    faux = []
    for nom, c, _ in tous():
        try:
            lu = os.readlink(os.path.join(d, nom)).replace("\\", "/")
        except OSError as e:
            lu = "%s" % e
        if lu != c:
            faux.append("%s : %d caracteres, %s" % (nom, len(lu), ascii(lu[:60])))
    return faux


quoi, d = sys.argv[1], sys.argv[2]
faux = []
if quoi == "liste":
    with open(d, "w", encoding="utf-8", newline="\n") as f:
        for nom, c, _ in sorted(tous()):
            f.write("%s %s\n" % (nom, c))
    sys.exit(0)
if quoi == "ecrit":
    os.makedirs(d)
    for nom, c, dossier in tous():
        try:
            os.symlink(c.replace("/", "\\"), os.path.join(d, nom), dossier)
        except OSError as e:
            faux.append("%s : creation refusee, %s" % (nom, e.winerror))
    for n in TROP:
        nom = os.path.join(d, "trop%d" % n)
        try:
            os.symlink(cible(n, False).replace("/", "\\"), nom)
            faux.append("%d octets : accepte" % n)
        except OSError as e:
            print("%d octets : refuse, %s" % (n, e.winerror))
        if os.path.lexists(nom):
            faux.append("%d octets : il reste quelque chose" % n)
            os.remove(nom)
faux += relit(d)
print("%d liens, de %d a %d octets, %d faux" % (3 * len(LONGUEURS), LONGUEURS[0], LONGUEURS[-1], len(faux)))
for f in faux[:12]:
    print("  " + f)
sys.exit(1 if faux else 0)
