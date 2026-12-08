"""The map tracker, started from the Archipelago Launcher ("Super Paper Mario Tracker").

It shows the map viewer and hands the page the running game's state. The map's pictures are renders of
the game's own rooms, so they aren't in the APworld: the tracker draws them on this computer, from the
player's own extracted game (the folder the patcher uses), the first time it opens and again after an
update. What the APworld carries (tracker/, made by tools/build_apworld.py) is only data and code: the
viewer page, the room scripts and settings the renderer reads, the overviews' drawing steps, and the
renderer itself (tools/maprender/web), which runs in the page.

  - the game folder: remembered from the patcher, or asked for once (local_settings.py: "disc")
  - the pictures: %LOCALAPPDATA%/SPM_Archipelago/maps (rooms/, icons/, overview/), with version.json
    saying which tracker version and game folder they were drawn from. While that doesn't match, the
    viewer page sends the window to render.html, which draws them all and saves them here.

An APworld without tracker/ (Archipelago run from source without building it) still opens a map folder
built by tools/maprender, the older way ("maps").

The map opens in its own window (pywebview). The Launcher's own Python can't add packages, so unless
Archipelago runs from source, the window is run by a Python on the computer that has pywebview and
dolphin_memory_engine (found through the py launcher), importing this package straight from the APworld.
With no such Python, it serves the map on http://localhost:8765 and opens the browser there.

game_state() is also what tools/maprender/serve.py and tracker.pyw send the page (/game.json).
"""

import email.utils
import http.server
import json
import os
import pkgutil
import struct
import threading

import dolphin_memory_engine as dme

from . import app_icon, local_settings
from .game_link import GP_PTR, GSWF_OFFSET, Mailbox, read_server_checks
from .locations import LOCATION_LIST, location_id

SETTINGS_PATH = local_settings.SETTINGS_PATH
CACHE = os.path.join(local_settings.FOLDER, "maps")  # the pictures drawn from the player's game
PICTURE_FOLDERS = ("rooms", "icons", "overview")      # what the renderer saves (the viewer's layout)
PORT = 8765
WINDOW_PORT = 8766  # the window's own server: fixed, so the page's saved settings (per address) stay

GAME_ID = b"R8PE01"        # Super Paper Mario (USA)
MAP_NAME_OFFSET = 0x44     # in the game's main state: the current map's name
GSW_OFFSET = 0x544         # in it: the save bytes
STORY_SLOTS_GSW = 1792     # each chapter's own story value, 2 bytes, high first (mod save_data.h AP_GSW_STORY_SLOTS)
LSWF_OFFSET = 0xD44        # in it: the level's own save flags (spmario.h lswf) ...
LSW_OFFSET = 0xD84         # ... and save bytes (lsw), for rooms shown by them (stages.py 'choice')
LSW_COUNT = 32
MARIO_WORK = 0x804CD458    # Mario's state (US 1.0)
MARIO_POSITION = 0x5C      # in it: his position, x, y, z
MARIO_GRAV_UP = 0x1370     # the unit vector pointing "up" under his gravity (mario.h gravUnitUp)
MARIO_CHARACTER = 0x38     # who's being played, 0 Mario, 1 Peach, 2 Bowser, 3 Luigi (mario.h)
CHARACTERS = ["Mario", "Peach", "Bowser", "Luigi"]
HEART_FLAG_BASE = 7168 + 24  # Pure Heart 1's save flag (mod save_data.h AP_GSWF_HEART)
HEART_COUNT = 8

_lock = threading.Lock()  # one Dolphin read at a time


def _connect():
    if not dme.is_hooked():
        dme.hook()
    if not dme.is_hooked():
        raise RuntimeError("Dolphin isn't running, or no game is loaded")
    if dme.read_bytes(0x80000000, 6) != GAME_ID:
        raise RuntimeError("Super Paper Mario (USA) isn't running")


def game_state(locations=None) -> dict:
    """What the map's panels show, read from the running game (it only reads):
      {"ok": true, "map", "pos": [x, y, z], "up": [x, y, z], "character", "story": [Chapters 1-8],
       "lswf", "lsw", "checked": [location ids the save collected], "server": [ids the server has, while
       the client runs], "hearts": [Pure Hearts held], "flags": "<the 8192 save flags, hex>"}
    or {"ok": false, "error": "..."} while Dolphin or the game isn't running.
    locations: [(location id, save flag)], the APworld's own list if not given."""
    if locations is None:
        locations = [(location_id(i), loc.flag) for i, loc in enumerate(LOCATION_LIST)]
    with _lock:
        try:
            _connect()
            gp = dme.read_word(GP_PTR)
            flags = dme.read_bytes(gp + GSWF_OFFSET, 1024)
            state = {
                "ok": True,
                "map": dme.read_bytes(gp + MAP_NAME_OFFSET, 32).split(b"\0")[0].decode(errors="replace"),
                "pos": list(struct.unpack(">3f", dme.read_bytes(MARIO_WORK + MARIO_POSITION, 12))),
                "up": list(struct.unpack(">3f", dme.read_bytes(MARIO_WORK + MARIO_GRAV_UP, 12))),
                "character": CHARACTERS[dme.read_bytes(MARIO_WORK + MARIO_CHARACTER, 1)[0] & 3],
                "story": list(struct.unpack(">8H", dme.read_bytes(gp + GSW_OFFSET + STORY_SLOTS_GSW, 16))),
                "lswf": dme.read_word(gp + LSWF_OFFSET),
                "lsw": list(dme.read_bytes(gp + LSW_OFFSET, LSW_COUNT)),
            }
        except RuntimeError as e:
            dme.un_hook()
            return {"ok": False, "error": str(e)}
    server = read_server_checks()
    state["checked"] = [i for i, flag in locations if Mailbox.flag_set(flags, flag)]
    state["server"] = [i for i, flag in locations if flag in server]
    state["hearts"] = [n for n in range(1, HEART_COUNT + 1) if Mailbox.flag_set(flags, HEART_FLAG_BASE + n - 1)]
    state["flags"] = flags.hex()  # every save flag, for the map's staged rooms: word n >> 5, bit n & 31
    return state


def logic(received, slot_data) -> dict:
    """The locations the received items reach, by the APworld's own rules (tracker_logic.py): the items tab
    greys out items whose locations aren't reachable yet. Also each location's requirements in words, met or
    not ("needs"), shown on hovering a check."""
    from .tracker_logic import evaluate
    return evaluate(received or [], slot_data or {})


# ---- What the APworld carries (tracker/) ----

def bundled(rel: str) -> bytes | None:
    """A file from the APworld's tracker/ folder (works from the .apworld zip too), or None."""
    try:
        return pkgutil.get_data(__name__, "tracker/" + rel)
    except OSError:
        return None


def bundle_version() -> str | None:
    """The pictures' version (tracker/version.txt): it changes when anything they're drawn from does."""
    data = bundled("version.txt")
    return data.decode().strip() if data else None


# ---- Where the game and the map are ----

def _ask_folder(title, check):
    """Asks for a folder until check(folder) passes (it returns the folder to use, or raises ValueError with
    the reason). None if the player cancels."""
    import tkinter
    from tkinter import filedialog, messagebox
    root = tkinter.Tk()
    root.withdraw()
    icon = app_icon.icon_file("icon.ico")
    if icon:
        try:
            root.iconbitmap(default=icon)  # the folder picker and message boxes
        except tkinter.TclError:
            pass
    try:
        while True:
            folder = filedialog.askdirectory(title=title)
            if not folder:
                return None
            try:
                return check(folder)
            except ValueError as e:
                messagebox.showerror("Super Paper Mario Tracker", str(e))
    finally:
        root.destroy()


def _game_folder(path) -> str:
    """The folder holding sys/ and files/ (patcher.find_game_folder), or ValueError."""
    from .patcher import PatchError, find_game_folder
    try:
        return find_game_folder(path)
    except PatchError as e:
        raise ValueError(str(e))


def disc_folder() -> str | None:
    """The extracted game: the patcher's folder (remembered), or asks for it once."""
    saved = local_settings.load().get("disc")
    if saved:
        try:
            return _game_folder(saved)
        except ValueError:
            pass
    folder = _ask_folder("Super Paper Mario Tracker: your extracted game folder (the one you patched)", _game_folder)
    if folder:
        local_settings.remember(disc=folder)
    return folder


def _has_viewer(folder) -> bool:
    return bool(folder) and os.path.isfile(os.path.join(folder, "viewer.html"))


def maps_folder() -> str | None:
    """A map folder built by tools/maprender (the older way): the remembered one, or asks for it."""
    folder = local_settings.load().get("maps")
    if _has_viewer(folder):
        return folder

    def check(folder):
        if not _has_viewer(folder):
            raise ValueError(f"There's no viewer.html in\n{folder}")
        return folder
    folder = _ask_folder("Super Paper Mario Tracker: the map folder (with viewer.html)", check)
    if folder:
        local_settings.remember(maps=folder)
    return folder


# ---- Serving it ----

_TYPES = {".html": "text/html; charset=utf-8", ".js": "text/javascript", ".json": "application/json",
          ".png": "image/png", ".txt": "text/plain"}


def _inside(root, rel) -> str | None:
    """root/rel, if rel stays inside root (no "..", no drive or absolute path)."""
    rel = os.path.normpath(rel.lstrip("/\\"))  # (no file the page asks for has an escaped character: none taken)
    if not rel or rel == "." or rel.startswith("..") or os.path.isabs(rel) or ":" in rel or "%" in rel:
        return None
    return os.path.join(root, rel)


def _drawn_from(disc) -> dict:
    return {"version": bundle_version(), "disc": os.path.normcase(os.path.abspath(disc))}


def pictures_ready(disc) -> bool:
    """Whether the pictures in CACHE were drawn by this version of the tracker, from this game folder."""
    try:
        with open(os.path.join(CACHE, "version.json")) as f:
            return json.load(f) == _drawn_from(disc)
    except (OSError, ValueError):
        return False


def _handler(source):
    """The page's server. source: {"disc": game folder} (pages and code from the APworld, game files from
    the game folder under /disc/, pictures from CACHE, which the page fills) or {"maps": a built map folder}.
    Plus /game.json and /logic.json. "no-cache": the window asks each time and gets "not modified" for files
    that haven't changed, so it uses its cached copy only while it's current."""
    disc = source.get("disc")
    maps = source.get("maps")

    class Handler(http.server.BaseHTTPRequestHandler):
        def _send(self, body, kind, status=200, modified=None):
            self.send_response(status)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-cache")
            if modified is not None:
                self.send_header("Last-Modified", email.utils.formatdate(modified, usegmt=True))
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(body)

        def _json(self, value):
            self._send(json.dumps(value).encode(), "application/json")

        def _file(self, path, rel):
            """A file from disk (path None or missing: 404), "not modified" if the window has it already."""
            if not path or not os.path.isfile(path):
                return self.send_error(404)
            modified = int(os.path.getmtime(path))
            since = self.headers.get("If-Modified-Since")
            if since:
                try:
                    if email.utils.parsedate_to_datetime(since).timestamp() >= modified:
                        self.send_response(304)
                        self.send_header("Cache-Control", "no-cache")
                        self.end_headers()
                        return
                except (TypeError, ValueError):
                    pass
            with open(path, "rb") as f:
                body = f.read()
            self._send(body, _TYPES.get(os.path.splitext(rel)[1].lower(), "application/octet-stream"), modified=modified)

        def do_HEAD(self):
            self.do_GET()

        def do_GET(self):
            path = self.path.split("?")[0].split("#")[0]
            if path == "/game.json":
                return self._json(game_state())
            if path == "/":
                path = "/viewer.html"
            if maps:  # a built map folder: everything from it
                return self._file(_inside(maps, path), path)
            if path == "/viewer.html" and not pictures_ready(disc):
                self.send_response(302)  # the pictures first
                self.send_header("Location", "/render.html")
                self.send_header("Cache-Control", "no-cache")
                self.end_headers()
                return
            if path.startswith("/disc/"):
                # the game's own files; a file the patcher changed is read from its untouched copy
                # (wicon.tpl: the patcher adds pictures to it, so the original is the safe one to read)
                target = _inside(os.path.join(disc, "files"), path[len("/disc/"):])
                if target and os.path.isfile(target + ".orig"):
                    target += ".orig"
                return self._file(target, path)
            if path.split("/")[1] in PICTURE_FOLDERS:
                return self._file(_inside(CACHE, path), path)
            body = bundled(path.lstrip("/")) if ".." not in path else None
            if body is None:
                return self.send_error(404)
            self._send(body, _TYPES.get(os.path.splitext(path)[1].lower(), "application/octet-stream"))

        def do_POST(self):
            path = self.path.split("?")[0]
            body = self.rfile.read(int(self.headers.get("Content-Length", 0) or 0))
            if path == "/logic.json":
                ask = json.loads(body or b"{}")
                return self._json(logic(ask.get("received"), ask.get("slot_data")))
            if disc and path.startswith("/save/"):  # a picture the page drew: PNGs, into the picture folders
                rel = path[len("/save/"):]
                target = _inside(CACHE, rel)
                if not target or not rel.endswith(".png") or rel.split("/")[0] not in PICTURE_FOLDERS:
                    return self.send_error(403)
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with open(target + ".part", "wb") as f:
                    f.write(body)
                os.replace(target + ".part", target)
                return self._send(b"", "text/plain", 204)
            if disc and path == "/problem":  # what the page couldn't draw, kept for a bug report
                os.makedirs(CACHE, exist_ok=True)
                with open(os.path.join(CACHE, "render_problems.txt"), "a", encoding="utf-8") as f:
                    f.write(body[:100000].decode("utf-8", "replace") + "\n")
                return self._send(b"", "text/plain", 204)
            if disc and path == "/done":  # every picture drawn: the viewer can open
                os.makedirs(CACHE, exist_ok=True)
                with open(os.path.join(CACHE, "version.json"), "w") as f:
                    json.dump(_drawn_from(disc), f)
                return self._send(b"", "text/plain", 204)
            self.send_error(404)

        def log_message(self, *args):  # quiet: the panels ask twice a second
            pass

    return Handler


# ---- Showing it ----

class _Api:
    """What the page can call in the pywebview window (window.pywebview.api.*)."""

    def game_state(self):
        return game_state()

    def logic(self, received, slot_data):
        return logic(received, slot_data)

    def toggle_fullscreen(self):
        if _window is not None:
            _window.toggle_fullscreen()


_window = None  # the tracker window, kept out of _Api so pywebview doesn't hand it to the page


def _open_window(source) -> bool:
    """The map in its own window, if pywebview is there."""
    try:
        import webview
    except ImportError:
        return False
    storage = os.path.join(local_settings.FOLDER, "tracker_window")
    # The page comes from our own server rather than pywebview's: it tells the window to check every file
    # before using its cached copy, so a rebuilt viewer.html shows at once while the pictures, unchanged,
    # come from the cache (pywebview's let it keep an old viewer.html, 2026-11-08). Same address as
    # pywebview's (127.0.0.1:8766), so the page's saved settings stay.
    server = http.server.ThreadingHTTPServer(("127.0.0.1", WINDOW_PORT), _handler(source))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    app_icon.use_own_taskbar_entry("SPMArchipelago.Tracker")
    global _window
    window = _window = webview.create_window("SPM Tracker", f"http://127.0.0.1:{WINDOW_PORT}/viewer.html", js_api=_Api(),
                                   width=1400, height=900)
    # pywebview can't set a window icon on Windows (it shows python's): put ours on once the window is up
    window.events.shown += lambda: app_icon.set_window_icon("SPM Tracker")
    webview.start(private_mode=False, storage_path=storage)
    return True


def _serve(source):
    """Serves the map plus /game.json on localhost and opens the browser there."""
    import webbrowser
    try:
        server = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), _handler(source))
    except OSError:
        # already serving (another tracker, or serve.py): just open the page
        webbrowser.open(f"http://localhost:{PORT}/viewer.html")
        return
    webbrowser.open(f"http://localhost:{PORT}/viewer.html")
    server.serve_forever()


_NO_WINDOW = 0x08000000  # CREATE_NO_WINDOW: no console flashing up for the checks
_DETACHED = 0x00000008   # DETACHED_PROCESS: the window outlives the Launcher's process for it


def _windowed_python() -> str | None:
    """A Python on this computer (from the py launcher's list) that has pywebview and
    dolphin_memory_engine: its pythonw.exe, or None."""
    import subprocess
    try:
        listing = subprocess.run(["py", "-0p"], capture_output=True, text=True, timeout=10,
                                 creationflags=_NO_WINDOW).stdout
    except (OSError, subprocess.SubprocessError):
        return None
    for line in listing.splitlines():
        python = line.split()[-1] if line.strip() else ""
        if not python.lower().endswith("python.exe") or not os.path.isfile(python):
            continue
        try:
            found = subprocess.run([python, "-c", "import webview, dolphin_memory_engine"], capture_output=True,
                                   timeout=20, creationflags=_NO_WINDOW).returncode == 0
        except (OSError, subprocess.SubprocessError):
            continue
        if found:
            pythonw = os.path.join(os.path.dirname(python), "pythonw.exe")
            return pythonw if os.path.isfile(pythonw) else python
    return None


# Run by that Python: this package straight from the APworld (a zip Python can import from), without its
# __init__ (that one needs Archipelago), then the window.
_BOOTSTRAP = """
import sys, types
package = types.ModuleType("spm_tracker")
package.__path__ = [{package!r}]
sys.modules["spm_tracker"] = package
from spm_tracker.tracker_app import window_main
window_main({source!r})
"""


def _open_window_elsewhere(source) -> bool:
    """The map in its own window through another Python (the Launcher's own can't add pywebview)."""
    import subprocess
    python = _windowed_python()
    if python is None:
        return False
    code = _BOOTSTRAP.format(package=os.path.dirname(os.path.abspath(__file__)), source=source)
    subprocess.Popen([python, "-c", code], creationflags=_DETACHED | _NO_WINDOW, close_fds=True)
    return True


def window_main(source):
    """The window, run by _open_window_elsewhere's Python. With no console, an error goes to a message box."""
    try:
        _open_window(source)
    except Exception:
        import ctypes
        import traceback
        ctypes.windll.user32.MessageBoxW(0, traceback.format_exc()[-1500:], "Super Paper Mario Tracker: error", 0x10)


def launch(*args):
    if bundle_version():  # the map data is in the APworld: draw the pictures from the player's game
        disc = disc_folder()
        source = {"disc": disc} if disc else None
    else:
        folder = maps_folder()
        source = {"maps": folder} if folder else None
    if source and not _open_window(source) and not _open_window_elsewhere(source):
        _serve(source)
