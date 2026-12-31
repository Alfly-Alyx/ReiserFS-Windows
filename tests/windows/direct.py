"""Formate un volume par la DLL, sans passer par format.com, qui retire d'abord BitLocker.
Usage : python -I direct.py \\??\\V: FAT32|NTFS|exFAT        (FormatEx de fmifs.dll, comme VolFormat)
        python -I direct.py \\??\\V: URFSD.DLL FormatEx|FormatVolume"""
import ctypes, sys
from ctypes import wintypes as w

volume = sys.argv[1]
if len(sys.argv) == 3:
    result = []
    @ctypes.WINFUNCTYPE(w.BOOLEAN, ctypes.c_int, w.ULONG, ctypes.c_void_p)
    def told(command, action, data):
        if command != 0:
            print('fmifs', command, ctypes.c_ubyte.from_address(data).value if data else '')
        if command == 11 and data:
            result.append(ctypes.c_ubyte.from_address(data).value)
        return 1
    dll = ctypes.WinDLL('fmifs.dll')
    dll.FormatEx.restype = None
    dll.FormatEx.argtypes = [w.LPCWSTR, w.ULONG, w.LPCWSTR, w.LPCWSTR, w.BOOL, w.ULONG, ctypes.c_void_p]
    dll.FormatEx(volume[4:] + '\\', 12, sys.argv[2], '', 1, 0, ctypes.cast(told, ctypes.c_void_p))
    sys.exit(0 if result == [1] else 1)

class String(ctypes.Structure):
    _fields_ = [('table', ctypes.c_void_p), ('reserved', ctypes.c_void_p), ('text', ctypes.c_wchar_p)]
class Param(ctypes.Structure):
    _fields_ = [('major', w.USHORT), ('minor', w.USHORT), ('flags', w.ULONG), ('label', ctypes.POINTER(String)), ('cluster', w.ULONG)]
Progress = ctypes.WINFUNCTYPE(w.BOOL, ctypes.c_void_p, w.ULONG)
class Request(ctypes.Structure):
    _fields_ = [('Size', w.ULONG), ('Flags', w.ULONG), ('Volume', w.LPCWSTR), ('FileSystem', w.LPCWSTR), ('Label', w.LPCWSTR),
                ('BlockSize', w.ULONG), ('Progress', Progress), ('Context', ctypes.c_void_p)]

dll = ctypes.WinDLL(sys.argv[2])
if sys.argv[3] == 'FormatEx':
    dll.FormatEx.restype = w.BOOLEAN
    dll.FormatEx.argtypes = [ctypes.POINTER(String), ctypes.c_void_p, ctypes.POINTER(Param), w.ULONG]
    sys.exit(0 if dll.FormatEx(String(None, None, volume), None, Param(1, 0, 1, None, 0), 12) else 1)
dll.FormatVolume.restype = w.DWORD
dll.FormatVolume.argtypes = [ctypes.POINTER(Request)]
code = dll.FormatVolume(Request(ctypes.sizeof(Request), 1, volume, 'ReiserFS', '', 0, Progress(lambda context, percent: 1), None))
print('FormatVolume', code)
sys.exit(min(code, 255))
