"""Ecrit une image sur un volume sans systeme de fichiers.  Usage : brut.py \\\\.\\X: IMAGE"""
import ctypes, msvcrt, sys

f = open(sys.argv[1], 'r+b', buffering=0)
h, n = ctypes.c_void_p(msvcrt.get_osfhandle(f.fileno())), ctypes.c_ulong()
for code in (0x90018, 0x90020):     # FSCTL_LOCK_VOLUME, FSCTL_DISMOUNT_VOLUME
    if not ctypes.windll.kernel32.DeviceIoControl(h, code, None, 0, None, 0, ctypes.byref(n), None):
        sys.exit('refuse %x : %d' % (code, ctypes.windll.kernel32.GetLastError()))
with open(sys.argv[2], 'rb') as image:
    while data := image.read(1 << 20):
        assert f.write(data) == len(data)
f.seek(65536)
assert b'ReIsEr' in f.read(4096), 'ecrit au mauvais endroit'
