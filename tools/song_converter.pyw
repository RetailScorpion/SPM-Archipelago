"""The Custom Music window (apworld/spm/custom_music/app.py) on the dev "Custom Songs" and "Custom
Fanfares" folders: what players get from the Launcher as "Super Paper Mario Custom Music", but its
re-patch button puts the folders' files on the dev disc (make_dev_disc.py's copy_custom_songs) instead
of patching a player's game folder.

It only copies the music, so it works from a double-click too, where Python can't see Pillow (the full
rebuild needs it for the Options buttons; that's what rebuild_dev_disc.bat is for). With the error box
broken, the full rebuild's failure there only showed "Not re-patched" (user, 2026-12-01).

Double-click it, or: pyw -3 -E tools/song_converter.pyw (a .pyw opens no console window: user, 2026-12-01)
"""

import io
import os
import sys
from contextlib import redirect_stdout

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.dirname(os.path.abspath(__file__))
# (at the top level, not under __main__: the encoding processes import custom_music too)
sys.path.insert(0, os.path.join(ROOT, "apworld", "spm"))
sys.path.insert(0, TOOLS)

from custom_music import app  # noqa: E402

FOLDER = os.path.join(ROOT, "Custom Songs")
FANFARE_FOLDER = os.path.join(ROOT, "Custom Fanfares")


def update_dev_disc(window=None) -> str:
    """Puts the songs and fanfares on build/devdisc; returns what it printed."""
    import make_dev_disc
    if not os.path.isdir(make_dev_disc.DEV):
        raise RuntimeError(f"There's no dev disc yet ({make_dev_disc.DEV}): build it once with rebuild_dev_disc.bat")
    out = io.StringIO()
    with redirect_stdout(out):
        make_dev_disc.copy_custom_songs()
    return "Dev disc music updated.\n\n" + out.getvalue().strip() + "\n\nReboot Dolphin to load it."


if __name__ == "__main__":
    app.run(FOLDER, FANFARE_FOLDER, update_dev_disc, "Update dev disc music")
