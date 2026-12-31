"""Change s_fs_state d'un volume ReiserFS, demonte pendant ce temps.  Usage : etat-fs.py \\\\.\\X: VALEUR"""
import ctypes, msvcrt, sys

f = open(sys.argv[1], 'r+b', buffering=0)
h, n = ctypes.c_void_p(msvcrt.get_osfhandle(f.fileno())), ctypes.c_ulong()
for code in (0x90018, 0x90020):     # FSCTL_LOCK_VOLUME, FSCTL_DISMOUNT_VOLUME
    if not ctypes.windll.kernel32.DeviceIoControl(h, code, None, 0, None, 0, ctypes.byref(n), None):
        sys.exit('refuse %x : %d' % (code, ctypes.windll.kernel32.GetLastError()))
f.seek(65536)
b = bytearray(f.read(4096))
assert b[52:58] == b'ReIsEr'
b[62:64] = int(sys.argv[2]).to_bytes(2, 'little')
f.seek(65536)
f.write(b)
