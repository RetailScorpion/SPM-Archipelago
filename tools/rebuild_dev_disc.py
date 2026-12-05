"""Builds the mod (configure.py, ninja), then updates the dev disc (make_dev_disc.py).

Run by rebuild_dev_disc.bat. It first turns off Windows' error popups for itself and everything it starts:
devkitPPC's nm tries to load every file in lib/bfd-plugins as a plugin, and libdep.a there (not a DLL)
pops up a "Bad Image" box on each try. nm carries on without it, so the popup is only in the way.

Usage: py -3 -E tools/rebuild_dev_disc.py   (from anywhere)
"""

import ctypes
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MOD = os.path.join(ROOT, "mod")

SEM_FAILCRITICALERRORS = 0x1
SEM_NOOPENFILEERRORBOX = 0x8000


def run(args, cwd):
    print(">", " ".join(args), flush=True)
    return subprocess.run(args, cwd=cwd).returncode == 0


def main() -> int:
    # Inherited by the processes started below (ninja, the compiler, nm)
    ctypes.windll.kernel32.SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX)
    py = sys.executable
    print("=== Building the mod ===", flush=True)
    if not (run([py, "-E", "configure.py"], MOD) and run([py, "-m", "ninja"], MOD)):
        return 1
    print("\n=== Updating the dev disc ===", flush=True)
    if not run([py, "-E", os.path.join("tools", "make_dev_disc.py")], ROOT):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
