"""Appelle beaucoup de fois les fonctions de urfsd.dll dans un meme programme, comme VolFormat : ni memoire ni objet ne doit rester.
Avec un volume d'essai, dont la taille change puis revient, l'essai compte aussi le changement de taille.
Usage : python -I fuites_outils.py DOSSIER_DES_OUTILS [VOLUME: PETIT_MO GRAND_MO]"""
import ctypes, os, subprocess, sys, tempfile
from ctypes import wintypes as w

class String(ctypes.Structure):
    _fields_ = [('table', ctypes.c_void_p), ('reserved', ctypes.c_void_p), ('text', ctypes.c_wchar_p)]
class Options(ctypes.Structure):
    _fields_ = [('major', ctypes.c_ubyte), ('minor', ctypes.c_ubyte), ('flags', w.ULONG)]
class Param(ctypes.Structure):
    _fields_ = [('major', w.USHORT), ('minor', w.USHORT), ('flags', w.ULONG), ('label', ctypes.POINTER(String)), ('cluster', w.ULONG)]
Progress = ctypes.WINFUNCTYPE(w.BOOL, ctypes.c_void_p, w.ULONG)
class Request(ctypes.Structure):
    _fields_ = [('Size', w.ULONG), ('Flags', w.ULONG), ('Volume', ctypes.c_wchar_p), ('FileSystem', ctypes.c_wchar_p),
                ('Label', ctypes.c_wchar_p), ('BlockSize', w.ULONG), ('Progress', Progress), ('Context', ctypes.c_void_p)]
class Sizes(ctypes.Structure):
    _fields_ = [('size', w.DWORD), ('kind', w.DWORD), ('volume', ctypes.c_ulonglong), ('smallest', ctypes.c_ulonglong), ('partition', ctypes.c_ulonglong), ('largest', ctypes.c_ulonglong)]
class Counters(ctypes.Structure):
    _fields_ = [('cb', w.DWORD), ('faults', w.DWORD)] + [(n, ctypes.c_size_t) for n in ('peak', 'working', 'pp', 'p', 'np', 'n', 'pagefile', 'peakfile', 'private')]

tools = os.path.abspath(sys.argv[1])
dll = ctypes.WinDLL(os.path.join(tools, 'urfsd.dll'), use_last_error=True)
dll.ChkdskEx.argtypes = [ctypes.POINTER(String), ctypes.c_void_p, w.BOOLEAN, ctypes.POINTER(Options), ctypes.POINTER(w.ULONG)]
dll.FormatEx.argtypes = [ctypes.POINTER(String), ctypes.c_void_p, ctypes.POINTER(Param), w.ULONG]
dll.FormatEx.restype = w.BOOLEAN
dll.FormatVolume.argtypes = [ctypes.POINTER(Request)]
dll.ResizeQuery.argtypes = [w.LPCWSTR, ctypes.POINTER(Sizes)]
dll.ResizeSet.argtypes = [w.LPCWSTR, ctypes.c_ulonglong, ctypes.c_void_p, ctypes.c_void_p]
kernel = ctypes.windll.kernel32
kernel.GetCurrentProcess.restype = w.HANDLE
kernel.K32GetProcessMemoryInfo.argtypes = [w.HANDLE, ctypes.POINTER(Counters), w.DWORD]
kernel.GetProcessHandleCount.argtypes = [w.HANDLE, ctypes.POINTER(w.DWORD)]
used = kernel.GetLogicalDrives()
free = next(chr(65 + i) for i in range(25, 2, -1) if not used >> i & 1)     # jamais un vrai volume
failed, progress = 0, Progress(lambda context, percent: 1)

def usage():
    c, h = Counters(ctypes.sizeof(Counters)), w.DWORD()
    kernel.K32GetProcessMemoryInfo(kernel.GetCurrentProcess(), c, ctypes.sizeof(c))
    kernel.GetProcessHandleCount(kernel.GetCurrentProcess(), h)
    return c.private, h.value

def leak(name, turns, call, expected):
    global failed
    wrong = 0
    def rounds(n):
        nonlocal wrong
        for _ in range(n):
            wrong += call() != expected
        return usage()
    a, b, c = rounds(max(5, turns // 10)), rounds(turns), rounds(turns)
    grown = (c[0] - b[0]) / turns
    # Une vraie fuite grossit pendant les deux series ; un objet de Windows en plus, une seule fois, n'en est pas une
    ok = not wrong and (grown < 16 or b[0] <= a[0]) and not (c[1] - b[1] >= turns / 2 and b[1] - a[1] >= turns / 2)
    failed += not ok
    print('  %s %s : 2 x %d appels ; memoire %d > %d > %d Kio ; objets %d > %d > %d%s' % ('ok   ' if ok else 'ECHEC', name, turns,
          a[0] >> 10, b[0] >> 10, c[0] >> 10, a[1], b[1], c[1], ' ; %d reponses inattendues' % wrong if wrong else ''), flush=True)

nowhere, status = '\\??\\' + free + ':', w.ULONG()
leak('ResizeQuery sans volume', 2000, lambda: dll.ResizeQuery('\\\\.\\' + free + ':', Sizes(ctypes.sizeof(Sizes))), 2)
leak('ResizeSet sans volume', 2000, lambda: dll.ResizeSet('\\\\.\\' + free + ':', 0, None, None), 2)
leak('ChkdskEx sans volume', 500, lambda: dll.ChkdskEx(String(None, None, nowhere), None, 1, None, status), 0)
leak('FormatVolume sans volume', 500, lambda: dll.FormatVolume(Request(ctypes.sizeof(Request), 1, nowhere, 'ReiserFS', 'bon', 4096, progress, None)) in (2, 3), True)
leak('FormatVolume, nom refuse', 2000, lambda: dll.FormatVolume(Request(ctypes.sizeof(Request), 1, nowhere, 'ReiserFS', 'a b', 4096, progress, None)), 123)
leak('FormatEx, nom refuse', 500, lambda: dll.FormatEx(String(None, None, nowhere), None, Param(1, 0, 1, ctypes.pointer(String(None, None, 'a" -h x')), 0), 0), 0)
tempfile._RandomNameSequence.characters = 'abcdefghijklmnopqrstuvwxyz'      # la DLL refuse '_' dans un nom
with tempfile.TemporaryDirectory(dir=tools, prefix='img') as folder:
    good, bad = os.path.join(folder, 'bon.img'), os.path.join(folder, 'vide.img')
    for path in good, bad:
        with open(path, 'wb') as f:
            f.truncate(64 << 20)
    subprocess.run([os.path.join(tools, 'mkreiserfs.exe'), '-f', '-f', good], check=True, stdin=subprocess.DEVNULL, capture_output=True)
    leak('ChkdskEx, volume sain', 60, lambda: (bool(dll.ChkdskEx(String(None, None, good), None, 1, Options(1, 0, 7), status)), status.value), (True, 0))
    leak('ChkdskEx, autre systeme', 500, lambda: dll.ChkdskEx(String(None, None, bad), None, 1, None, status), 0)
if len(sys.argv) == 5:
    volume, small, large = '\\\\.\\' + sys.argv[2], int(sys.argv[3]) << 20, int(sys.argv[4]) << 20
    leak('ResizeQuery', 300, lambda: dll.ResizeQuery(volume, Sizes(ctypes.sizeof(Sizes))), 0)
    leak('ResizeSet, taille impossible', 60, lambda: dll.ResizeSet(volume, 1 << 20, None, None) != 0, True)
    leak('ResizeSet, petit puis grand', 10, lambda: (dll.ResizeSet(volume, small, None, None), dll.ResizeSet(volume, large, None, None)), (0, 0))
print('ECHEC' if failed else 'Rien ne reste.')
sys.exit(bool(failed))
