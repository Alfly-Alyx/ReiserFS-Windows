"""Appelle urfsd.dll comme le font chkdsk et format, sur des noms sans volume : rien ne doit etre ecrit.
Les images d'autres systemes de fichiers passees en plus doivent rester identiques.
Usage : python -I test_urfsd.py DOSSIER_DES_OUTILS [IMAGE...]"""
import ctypes, hashlib, os, struct, subprocess, sys, tempfile
from ctypes import wintypes as w
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from marques import marques, raid

class String(ctypes.Structure):
    _fields_ = [('table', ctypes.c_void_p), ('reserved', ctypes.c_void_p), ('text', ctypes.c_wchar_p)]
class Param(ctypes.Structure):
    _fields_ = [('major', w.USHORT), ('minor', w.USHORT), ('flags', w.ULONG), ('label', ctypes.POINTER(String)), ('cluster', w.ULONG)]

class Options(ctypes.Structure):
    _fields_ = [('major', ctypes.c_ubyte), ('minor', ctypes.c_ubyte), ('flags', w.ULONG)]

dll = ctypes.WinDLL(os.path.join(os.path.abspath(sys.argv[1]), 'urfsd.dll'), use_last_error=True)
dll.ChkdskEx.restype = w.BOOL
dll.FormatEx.restype = w.BOOLEAN
dll.ChkdskEx.argtypes = [ctypes.POINTER(String), ctypes.c_void_p, w.BOOLEAN, ctypes.POINTER(Options), ctypes.POINTER(w.ULONG)]
dll.FormatEx.argtypes = [ctypes.POINTER(String), ctypes.c_void_p, ctypes.POINTER(Param), w.ULONG]
used = ctypes.windll.kernel32.GetLogicalDrives()
free = next(chr(65 + i) for i in range(25, 2, -1) if not used >> i & 1)	# jamais un vrai volume
failed = 0

def check(name, ok):
    global failed
    failed += not ok
    print('  %s %s' % ('ok   ' if ok else 'ECHEC', name), flush=True)

for text in (None, '', '\\??\\' + free + ':', '\\??\\' + free + ': --rebuild-tree', '"' + free + ':"', 'x' * 200):
    volume = String(None, None, text)
    for fix in (0, 1):
        status = w.ULONG(99)
        check('ChkdskEx %r fix=%d' % (text and text[:30], fix), not dll.ChkdskEx(volume, None, fix, None, status) and status.value == 3)
    check('FormatEx %r' % (text and text[:30]), not dll.FormatEx(volume, None, None, 0))
volume = String(None, None, '\\??\\' + free + ':')
for label, cluster in (('trop long pour ReiserFS', 0), ('a" -h x', 0), ('été', 0), ('bon', 8192), ('bon', 4096)):
    check('FormatEx nom %r unite %d' % (label, cluster), not dll.FormatEx(volume, None, Param(1, 0, 1, ctypes.pointer(String(None, None, label)), cluster), 0))

# Changer la taille : un nom sans volume, et une structure d'une autre taille
class Sizes(ctypes.Structure):
    _fields_ = [('size', w.DWORD), ('kind', w.DWORD), ('volume', ctypes.c_ulonglong), ('smallest', ctypes.c_ulonglong), ('partition', ctypes.c_ulonglong), ('largest', ctypes.c_ulonglong)]
dll.ResizeQuery.argtypes = [w.LPCWSTR, ctypes.POINTER(Sizes)]
dll.ResizeSet.argtypes = [w.LPCWSTR, ctypes.c_ulonglong, ctypes.c_void_p, ctypes.c_void_p]
check('ResizeQuery sans volume', dll.ResizeQuery('\\\\.\\' + free + ':', Sizes(ctypes.sizeof(Sizes))) == 2)
check('ResizeQuery autre structure', dll.ResizeQuery('\\\\.\\' + free + ':', Sizes(4)) == 87)
check('ResizeSet sans volume', dll.ResizeSet('\\\\.\\' + free + ':', 0, None, None) == 2)
tool = os.path.join(os.path.abspath(sys.argv[1]), 'rfsdopt.exe')
for args, code in ((['/SIZE'], 1), ([free + ':', '/SIZE:'], 1), ([free + ':', '/SIZE:0'], 1), ([free + ':', '/SIZE:-5'], 1), ([free + ':', '/SIZE:5x'], 1),
                   ([free + ':', '/SIZE', '/SIZE:MAX'], 1), ([free + ':', '/SIZE:5', '/D'], 1), (['/AUTO', '/SIZE:5'], 1), ([free + ':', '/SIZE:MAX'], 2), ([free + ':', '/SIZE'], 2)):
    result = subprocess.run([tool] + args, stdin=subprocess.DEVNULL, capture_output=True).returncode
    check('rfsdopt %s : code %d' % (' '.join(args), code), result == code)

# ChkdskEx ne touche qu'au ReiserFS : images identiques avant et apres, meme avec une ancienne marque ReiserFS
def chkdsk(path, fix):
    status = w.ULONG(99)
    ctypes.set_last_error(0)
    # Toutes les options, dont /f : seul fix permet d'ecrire
    ok = bool(dll.ChkdskEx(String(None, None, os.path.abspath(path)), None, fix, Options(1, 0, 0x4007), status))
    return ok, status.value, 0 if ok else ctypes.get_last_error()
def digest(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').digest()
tempfile._RandomNameSequence.characters = 'abcdefghijklmnopqrstuvwxyz'      # la DLL refuse '_' dans un nom
with tempfile.TemporaryDirectory(dir=os.path.abspath(sys.argv[1]), prefix='img') as folder:
    folder = os.path.join(folder, 'x')
    os.mkdir(folder)
    real = os.path.join(folder, 'reiserfs.img')
    with open(real, 'wb') as f:
        f.truncate(64 << 20)
    subprocess.run([os.path.join(sys.argv[1], 'mkreiserfs.exe'), '-f', '-f', real], check=True, stdin=subprocess.DEVNULL, capture_output=True)
    with open(real, 'rb') as f:
        good = f.read()
    samples = {'vide': bytes(1 << 20), 'hasard': os.urandom(1 << 20), 'trop petit': good[:65536 + 512], 'coupe': good[:32 << 20]}
    for name, offset, mark in marques(len(good)):
        samples[name + ' avec une ancienne marque ReiserFS'] = good[:offset] + mark + good[offset + len(mark):]
    # Un morceau de RAID recopie ailleurs, dans un fichier par exemple, ne dit rien du volume
    moved = good[:len(good) - 65536] + raid(4096, 1) + good[len(good) - 65536 + 152:]
    paths = []
    for i, (name, data) in enumerate(samples.items()):
        paths.append((name, os.path.join(folder, '%d.img' % i)))
        with open(paths[-1][1], 'wb') as f:
            f.write(data)
    # Le nom doit passer le controle de la DLL, sinon les refus ne prouveraient rien
    check('chemin accepte', len(real) < 90 and '_' not in real)
    for name, path in paths + [(os.path.basename(p), p) for p in sys.argv[2:]]:
        before = digest(path)
        for fix in (0, 1):
            check('ChkdskEx %s fix=%d : refuse, image identique' % (name, fix), chkdsk(path, fix) == (False, 3, 1005) and digest(path) == before)
    before = digest(real)
    check('ChkdskEx ReiserFS fix=0 : sain, image identique', chkdsk(real, 0) == (True, 0, 0) and digest(real) == before)
    check('ChkdskEx ReiserFS fix=1 : sain, image identique', chkdsk(real, 1) == (True, 0, 0) and digest(real) == before)
    with open(real, 'wb') as f:
        f.write(moved)
    check('ChkdskEx ReiserFS, marque de RAID hors de sa place : sain', chkdsk(real, 0) == (True, 0, 0))
    # Un nombre de blocs libres faux : signale, puis corrige une fois
    count = os.path.join(folder, 'compte.img')
    with open(count, 'wb') as f:
        f.write(good[:65540] + bytes([good[65540] ^ 1]) + good[65541:])
    before = digest(count)
    check('ChkdskEx ReiserFS compte faux fix=0 : signale, image identique', chkdsk(count, 0) == (True, 3, 0) and digest(count) == before)
    check('ChkdskEx ReiserFS compte faux fix=1 : corrige', chkdsk(count, 1) == (True, 1, 0))
    check('ChkdskEx ReiserFS compte corrige : sain', chkdsk(count, 1) == (True, 0, 0) and chkdsk(count, 0) == (True, 0, 0))
    # Racine de l'arbre detruite : verifie, mais il reste des erreurs
    root = struct.unpack_from('<I', good, 65536 + 8)[0] * 4096
    broken = os.path.join(folder, 'abime.img')
    with open(broken, 'wb') as f:
        f.write(good[:root] + bytes(4096) + good[root + 4096:])
    before = digest(broken)
    check('ChkdskEx ReiserFS abime fix=0 : erreurs signalees, image identique', chkdsk(broken, 0) == (True, 3, 0) and digest(broken) == before)
    check('ChkdskEx ReiserFS abime fix=1 : erreurs signalees', chkdsk(broken, 1)[:2] == (True, 3))

# Interface de VolFormat
Progress = ctypes.WINFUNCTYPE(w.BOOL, ctypes.c_void_p, w.ULONG)
class Request(ctypes.Structure):
    _fields_ = [('Size', w.ULONG), ('Flags', w.ULONG), ('Volume', ctypes.c_wchar_p), ('FileSystem', ctypes.c_wchar_p),
                ('Label', ctypes.c_wchar_p), ('BlockSize', w.ULONG), ('Progress', Progress), ('Context', ctypes.c_void_p)]
calls = []
progress = Progress(lambda context, percent: calls.append(percent) or 1)
dll.FormatVolume.restype = w.DWORD
dll.FormatVolume.argtypes = [ctypes.POINTER(Request)]
def volformat(volume='\\??\\' + free + ':', label='', block=0, size=ctypes.sizeof(Request)):
    return dll.FormatVolume(Request(size, 1, volume, 'ReiserFS', label, block, progress, None))
check('FormatVolume sans demande', dll.FormatVolume(None) == 87)
check('FormatVolume structure trop courte', volformat(size=16) == 87)
check('FormatVolume volume invalide', volformat(volume='"' + free + ':" -x') == 87)
check('FormatVolume unite 8192', volformat(block=8192) == 87)
check('FormatVolume nom trop long', volformat(label='x' * 17) == 154)
check('FormatVolume nom invalide', volformat(label='a b') == 123)
check('FormatVolume volume absent', volformat(label='bon', block=4096) in (2, 3))
check('FormatVolume sans progression annoncee', not calls)
print('ECHEC' if failed else 'Tous les tests passent.')
sys.exit(bool(failed))
