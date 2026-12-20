"""Where things are: this folder (the workshop, or the mod itself) and the game's."""
from pathlib import Path
_here = Path(__file__).resolve().parent.parent
ROOT = _here.as_posix()
GAME = next((p.as_posix() for p in (_here.parent.parent, _here.parent/'DarkCloudPC') if (p/'Chronicle/port/run/data').is_dir()), '')
assert GAME, 'the game folder (with Chronicle and mods in it) was not found beside this one'
DATA = GAME+'/Chronicle/port/run/data'; HD = GAME+'/mods/HD Textures/data/textures/commenu/weapon'
OUT = ROOT+('/data_mod' if (_here/'data_mod').is_dir() else '/data')+'/weapons'


def _awake():
    """Windows keeps programs without a window on its slow cores; these tools ask for the fast ones (ten times as fast)."""
    import ctypes, sys
    if sys.platform != 'win32': return
    class S(ctypes.Structure): _fields_ = [('version', ctypes.c_ulong), ('mask', ctypes.c_ulong), ('state', ctypes.c_ulong)]
    k = ctypes.windll.kernel32; k.GetCurrentProcess.restype = ctypes.c_void_p; s = S(1, 1, 0)
    k.SetProcessInformation(ctypes.c_void_p(k.GetCurrentProcess()), 4, ctypes.byref(s), ctypes.sizeof(s))
_awake()
