"""Appelle urfsd.dll comme le font chkdsk et format, sur des noms sans volume : rien ne doit etre ecrit.
Les images d'autres systemes de fichiers passees en plus doivent rester identiques.
Usage : python -I test_urfsd.py DOSSIER_DES_OUTILS [IMAGE...]"""
import ctypes, hashlib, os, struct, subprocess, sys, tempfile
from ctypes import wintypes as w

class String(ctypes.Structure):
    _fields_ = [('table', ctypes.c_void_p), ('reserved', ctypes.c_void_p), ('text', ctypes.c_wchar_p)]
class Param(ctypes.Structure):
    _fields_ = [('major', w.USHORT), ('minor', w.USHORT), ('flags', w.ULONG), ('label', ctypes.POINTER(String)), ('cluster', w.ULONG)]

dll = ctypes.WinDLL(os.path.join(os.path.abspath(sys.argv[1]), 'urfsd.dll'))
dll.ChkdskEx.restype = dll.FormatEx.restype = w.BOOLEAN
dll.ChkdskEx.argtypes = [ctypes.POINTER(String), ctypes.c_void_p, w.BOOLEAN, ctypes.c_void_p, ctypes.POINTER(w.ULONG)]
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

# ChkdskEx ne touche qu'au ReiserFS : images identiques avant et apres, meme avec une ancienne marque ReiserFS
def chkdsk(path, fix):
    status = w.ULONG(99)
    return bool(dll.ChkdskEx(String(None, None, os.path.abspath(path)), None, fix, None, status)), status.value
def digest(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').digest()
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
    for name, offset, mark in (('NTFS', 3, b'NTFS    '), ('exFAT', 3, b'EXFAT   '), ('ReFS', 3, b'ReFS'), ('BitLocker', 3, b'-FVE-FS-'),
                               ('FAT16', 54, b'FAT16   '), ('FAT32', 82, b'FAT32   '), ('XFS', 0, b'XFSB'), ('ext', 1080, b'\x53\xef'),
                               ('ISO', 32769, b'CD001'), ('LUKS', 0, b'LUKS\xba\xbe'), ('LVM', 512, b'LABELONE'), ('swap', 4086, b'SWAPSPACE2')):
        samples[name + ' avec une ancienne marque ReiserFS'] = good[:offset] + mark + good[offset + len(mark):]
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
            check('ChkdskEx %s fix=%d : refuse, image identique' % (name, fix), chkdsk(path, fix) == (False, 3) and digest(path) == before)
    before = digest(real)
    check('ChkdskEx ReiserFS fix=0 : sain, image identique', chkdsk(real, 0) == (True, 0) and digest(real) == before)
    check('ChkdskEx ReiserFS fix=1', chkdsk(real, 1)[0])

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
