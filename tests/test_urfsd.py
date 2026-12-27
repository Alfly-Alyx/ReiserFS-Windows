"""Appelle urfsd.dll comme le font chkdsk et format, sur des noms sans volume : rien ne doit etre ecrit.
Usage : python -I test_urfsd.py DOSSIER_DES_OUTILS"""
import ctypes, os, sys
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
