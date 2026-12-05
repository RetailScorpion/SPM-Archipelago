"""The Custom Music window ("Super Paper Mario Custom Music" in the Archipelago Launcher).

One place for custom music: "Add songs..." converts MP3s (convert.py: smart loop points, the song's own
volume, double speed) straight into the custom songs folder, and "Add fanfares..." converts jingles
that play once (no loop, kept whole) into the custom fanfares folder (user, 2026-12-01), for Shuffle
fanfares. The lists show what's there and "Remove" takes files out. After either, it offers to re-patch
the game, which is what puts the folders' files on the disc (the patcher's patch_with_songs: the game
folder is the one the patcher remembered, or it asks once). The song converter the user started with
(tools/song_converter.pyw) is this same window, on the dev "Custom Songs" and "Custom Fanfares" folders
(user, 2026-11-29: "one custom music program that converts the songs, then moves them into the correct
folder. Then it should just prompt re-patching").

The bar at the bottom shows how far through all the files being converted it is (user, 2026-12-01).
Each song reports its steps (convert.py's progress); the bar moves on through a step by its expected
time, stopping short of the step's end until the step really ends.

Encoding runs in separate processes (one per channel, SONGS_AT_ONCE songs at a time); if processes
can't be started, it falls back to threads (one core: slower).
"""

import os
import threading
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor

from . import convert

TITLE = "Super Paper Mario Custom Music"
PROGRESS_EVERY_MS = 200
STEP_MOST = 0.95  # how far through a step its expected time can take the bar


def _start_pool(say):
    """A process pool for the encoders, checked to work; else a thread pool."""
    try:
        pool = ProcessPoolExecutor(max_workers=convert.ENCODERS)
        pool.submit(abs, -1).result(timeout=120)
        return pool
    except Exception as error:  # (BrokenProcessPool, a timeout, a frozen build that can't spawn...)
        say(f"(Couldn't start separate processes ({error}); encoding on one core, which is slower.)")
        return ThreadPoolExecutor(max_workers=2)


def run(folder: str, fanfare_folder: str, repatch, repatch_label: str = "Re-patch game", icon: str | None = None):
    """The window, on songs folder `folder` and fanfares folder `fanfare_folder`. repatch(window) puts the
    folders' files in the game and returns a message to show (raising an exception with the reason if it
    can't), or None if it was cancelled."""
    import tkinter as tk
    from tkinter import filedialog, messagebox, scrolledtext, ttk

    os.makedirs(folder, exist_ok=True)
    os.makedirs(fanfare_folder, exist_ok=True)
    root = tk.Tk()
    root.title(TITLE)
    root.geometry("720x600")
    if icon:
        try:
            root.iconbitmap(default=icon)
        except tk.TclError:
            pass

    top = tk.Frame(root)
    top.pack(fill="x", padx=10, pady=(10, 4))
    bottom = tk.Frame(root)
    bottom.pack(side="bottom", fill="x", padx=10, pady=(0, 10))
    middle = tk.Frame(root)
    middle.pack(fill="both", expand=True, padx=10)
    lists = {}
    for column, (key, label, where) in enumerate((("songs", "Your custom songs:", folder),
                                                  ("fanfares", "Your custom fanfares:", fanfare_folder))):
        frame = tk.Frame(middle)
        frame.grid(row=0, column=column, sticky="nsew", padx=(0, 6) if column == 0 else (6, 0))
        middle.columnconfigure(column, weight=1)
        head = tk.Frame(frame)
        head.pack(fill="x")
        tk.Label(head, text=label, anchor="w").pack(side="left")
        tk.Button(head, text="Open folder", command=lambda w=where: os.startfile(w)).pack(side="right", pady=(0, 2))
        box = tk.Listbox(frame, selectmode="extended", height=10, exportselection=False)
        box.pack(fill="both", expand=True)
        lists[key] = box
    middle.rowconfigure(0, weight=1)
    log = scrolledtext.ScrolledText(root, height=9, state="disabled", wrap="word")
    log.pack(fill="both", expand=True, padx=10, pady=(6, 6))
    bar = ttk.Progressbar(bottom, mode="determinate", maximum=1000)
    bar.pack(side="left", fill="x", expand=True)
    bar_text = tk.Label(bottom, text="", width=26, anchor="e")
    bar_text.pack(side="right")

    busy = threading.Event()
    state = {"pool": None}
    progress_lock = threading.Lock()
    jobs = {}  # path -> (at, to, seconds, when the step started)

    def say(text: str):
        def add():
            log.configure(state="normal")
            log.insert("end", text + "\n")
            log.see("end")
            log.configure(state="disabled")
        root.after(0, add)

    def folder_of(key: str) -> str:
        return fanfare_folder if key == "fanfares" else folder

    def names(key: str) -> list:
        return sorted((f for f in os.listdir(folder_of(key)) if f.lower().endswith(".brstm")), key=str.lower)

    def refresh():
        for key, box in lists.items():
            box.delete(0, "end")
            for name in names(key):
                box.insert("end", os.path.splitext(name)[0])

    def set_busy(on: bool):
        for button in (add_button, add_fanfare_button, remove_button, patch_button):
            button.configure(state="disabled" if on else "normal")
        (busy.set if on else busy.clear)()

    # ---- The progress bar ----

    def progress(path, at, to, seconds):
        with progress_lock:
            jobs[path] = (at, to, seconds, time.monotonic())

    def update_bar():
        with progress_lock:
            steps = list(jobs.values())
        if steps:
            now = time.monotonic()
            total = 0.0
            done = 0
            for at, to, seconds, started in steps:
                part = min(STEP_MOST, (now - started) / seconds) if seconds > 0 else 0.0
                total += at + (to - at) * part
                done += at >= 1.0
            fraction = total / len(steps)
            bar["value"] = int(fraction * 1000)
            bar_text.configure(text=f"{done} of {len(steps)} done ({fraction:.0%})")
        root.after(PROGRESS_EVERY_MS, update_bar)

    # ---- Re-patching ----

    def offer_repatch(what: str):
        if messagebox.askyesno(TITLE, f"{what}\n\nRe-patch your game now, so they're in it?", parent=root):
            do_repatch()

    def do_repatch():
        set_busy(True)
        say("Re-patching the game...")
        def work():
            try:
                message = repatch(root)
            except Exception as error:
                # (the text is taken now: `error` is gone once this block ends, and the box shows later)
                why = str(error) or type(error).__name__
                say(f"Couldn't re-patch: {why}")
                root.after(0, lambda: messagebox.showerror(TITLE, f"Couldn't re-patch: {why}", parent=root))
            else:
                if message:
                    say("Re-patched.")
                    root.after(0, lambda: messagebox.showinfo(TITLE, message, parent=root))
                else:
                    say("Not re-patched: no game folder was picked.")
            root.after(0, lambda: set_busy(False))
        # (the patcher may ask for the game folder, which needs this thread: run it here, then the rest)
        root.after(10, work)

    # ---- Adding and removing ----

    def convert_files(paths, fanfare: bool):
        if state["pool"] is None:
            state["pool"] = _start_pool(say)
        out = fanfare_folder if fanfare else folder
        done = convert.convert_all(paths, out, state["pool"], say, fanfare, progress)
        def finish():
            refresh()
            set_busy(False)
            if done:
                offer_repatch(f"{done} {'fanfare' if fanfare else 'song'}(s) converted.")
        root.after(0, finish)

    def add(fanfare: bool):
        kind = "fanfares" if fanfare else "songs"
        paths = filedialog.askopenfilenames(title=f"{kind.capitalize()} to add", filetypes=convert.SONG_TYPES,
                                            parent=root)
        if not paths:
            return
        set_busy(True)
        with progress_lock:
            jobs.clear()
            for path in paths:
                jobs[path] = (0.0, 0.0, 0.0, time.monotonic())
        if fanfare:
            say(f"Converting {len(paths)} fanfare(s), to play once, whole...")
        else:
            say(f"Converting {len(paths)} song(s). This takes about a minute per song (several at once)...")
        threading.Thread(target=convert_files, args=(list(paths), fanfare), daemon=True).start()

    def remove():
        picked = [(key, box.get(i)) for key, box in lists.items() for i in box.curselection()]
        if not picked:
            messagebox.showinfo(TITLE, "Pick the songs or fanfares to remove in the lists first.", parent=root)
            return
        shown = [name for _, name in picked]
        if not messagebox.askyesno(TITLE, f"Delete {len(picked)} file(s) from the folders?\n\n" + "\n".join(shown[:10])
                                   + ("\n..." if len(shown) > 10 else ""), parent=root):
            return
        for key, name in picked:
            try:
                os.remove(os.path.join(folder_of(key), name + ".brstm"))
                say(f"Removed {name}")
            except OSError as error:
                say(f"Couldn't remove {name}: {error}")
        refresh()
        offer_repatch(f"{len(picked)} file(s) removed.")

    add_button = tk.Button(top, text="Add songs...", width=14, command=lambda: add(False))
    add_button.pack(side="left")
    add_fanfare_button = tk.Button(top, text="Add fanfares...", width=14, command=lambda: add(True))
    add_fanfare_button.pack(side="left", padx=(6, 0))
    remove_button = tk.Button(top, text="Remove", width=10, command=remove)
    remove_button.pack(side="left", padx=(6, 0))
    patch_button = tk.Button(top, text=repatch_label, command=do_repatch)
    patch_button.pack(side="right")

    refresh()
    say(f"Songs are kept in {folder}")
    say(f"Fanfares are kept in {fanfare_folder}")
    say("Music shuffle mixes the songs in with the game's songs, and Shuffle fanfares the fanfares with its "
        "fanfares. Re-patch the game after adding or removing any.")
    update_bar()

    def close():
        if busy.is_set() and not messagebox.askyesno(TITLE, "Still working: close anyway (stops it)?", parent=root):
            return
        if state["pool"] is not None:
            state["pool"].shutdown(wait=False, cancel_futures=True)
        root.destroy()

    root.protocol("WM_DELETE_WINDOW", close)
    root.mainloop()


def launch(*args):
    """Launcher component: the window on the players' custom songs and fanfares folders; re-patching uses
    the game folder the patcher remembered (or asks for it, on top of the window)."""
    from .. import app_icon, local_settings, patcher

    def repatch(window):
        disc = local_settings.load().get("disc")
        try:
            if disc:
                patcher.find_game_folder(disc)
        except patcher.PatchError:
            disc = None
        if not disc:
            from tkinter import filedialog
            disc = filedialog.askdirectory(title="Your extracted Super Paper Mario (USA) game folder", parent=window)
            if not disc:
                return None
        return patcher.patch_with_songs(disc)

    run(patcher.custom_songs_folder(), patcher.custom_songs_folder(True), repatch, icon=app_icon.icon_file("icon.ico"))
