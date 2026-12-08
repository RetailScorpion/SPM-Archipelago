"""Zips apworld/spm into build/spm.apworld (regenerating data.py and the patcher's bin/ files first).

Usage: py -3 -E tools/build_apworld.py [--install]   (--install copies it to Archipelago's custom_worlds)
"""

import os
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "apworld", "spm")
OUT = os.path.join(ROOT, "build", "spm.apworld")
CUSTOM_WORLDS = r"F:\Tools\Archipelago\custom_worlds"


MOD_REL = os.path.join(ROOT, "mod", "out", "us0.rel")
LOADER = os.path.join(ROOT, "ref", "spm-rel-loader", "spm-rel-loader", "loader", "loader us0.txt")
BIN = os.path.join(SRC, "bin")
OPTIONS_BUTTON = os.path.join(ROOT, "assets", "pause", "options_button.png")  # the pause menu's Options button
SOUNDS = os.path.join(ROOT, "assets", "sounds")  # MIDI files the patcher turns into sounds (sound_patch.py)


def copy_sounds(bin_folder: str):
    """Copies the sound MIDI files into the patcher's bin/ (also used by tools/make_dev_disc.py)."""
    os.makedirs(bin_folder, exist_ok=True)
    for name in os.listdir(SOUNDS):
        if name.lower().endswith(".mid"):
            shutil.copyfile(os.path.join(SOUNDS, name), os.path.join(bin_folder, name))


MAPS = os.path.join(ROOT, "build", "maps")
WEB = os.path.join(ROOT, "tools", "maprender", "web")
TRACKER = os.path.join(SRC, "tracker")  # generated, gitignored (like bin/)
# The map tracker's own files: the viewer page (overview.py: the room graph, checks and area layouts, all
# facts about the game, no pictures), what the in-browser renderer reads (the room scripts' doors, objects and
# hidden parts; its settings; the overviews' drawing steps), and the renderer itself. The pictures are drawn on
# the player's PC from their own disc (tools/maprender/web/render_all.js), so no Nintendo art ships.
TRACKER_FILES = {
    "viewer.html": os.path.join(MAPS, "viewer.html"),
    "render.html": os.path.join(WEB, "render.html"),  # the page that draws the pictures (tracker_app.py)
    "scripts.json": os.path.join(MAPS, "scripts.json"),
    "job.json": os.path.join(WEB, "job.json"),
    "overview_draw.json": os.path.join(MAPS, "overview", "draw.json"),  # how overview.py draws each area overview
    **{f"web/{f}": os.path.join(WEB, f) for f in ("spmread.js", "mapdat.js", "animgroup.js", "roomgl.js", "compose.js",
                                                  "render_all.js", "icons.js",
                                                  "overview.js")},
}


def bundle_tracker():
    """Copies the map tracker's files into apworld/spm/tracker/ (job.json written fresh first)."""
    subprocess.run([sys.executable, "-E", os.path.join(WEB, "make_job.py")], check=True)
    missing = [p for p in TRACKER_FILES.values() if not os.path.exists(p)]
    if missing:
        sys.exit("Build the maps first (tools/maprender: render.py, graph.py, checks.py, overview.py): missing "
                 + ", ".join(missing))
    if os.path.isdir(TRACKER):
        shutil.rmtree(TRACKER)
    sys.path.insert(0, WEB)
    from make_job import own_icon_files  # the icons of our own (assets/icons), copied by the icon step
    import hashlib
    stamp = hashlib.sha1()
    for name, path in sorted({**TRACKER_FILES, **own_icon_files()}.items()):
        os.makedirs(os.path.dirname(os.path.join(TRACKER, name)), exist_ok=True)
        shutil.copyfile(path, os.path.join(TRACKER, name))
        if name not in ("viewer.html", "render.html"):  # what the pictures are drawn from (not the pages)
            stamp.update(name.encode() + b"\0" + open(path, "rb").read())
    # the pictures' version: the tracker draws them again when this changes (tracker_app.py)
    open(os.path.join(TRACKER, "version.txt"), "w").write(stamp.hexdigest())


def main():
    """Regenerates the data, copies the mod and loader into bin/, encodes the pictures, and zips the APworld."""
    subprocess.run([sys.executable, "-E", os.path.join(ROOT, "tools", "gen_ap_data.py")], check=True)
    # What the patcher bundles: the built mod, the rel loader's Gecko code and the encoded AP icons
    if not os.path.exists(MOD_REL):
        sys.exit(f"Build the mod first: {MOD_REL} is missing")
    os.makedirs(BIN, exist_ok=True)
    shutil.copyfile(MOD_REL, os.path.join(BIN, "mod.rel"))
    shutil.copyfile(LOADER, os.path.join(BIN, "loader_us0.txt"))
    copy_sounds(BIN)
    subprocess.run([sys.executable, "-E", os.path.join(ROOT, "tools", "wicon.py")], check=True)
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    from tpl import encode_rgb5a3
    from PIL import Image
    open(os.path.join(BIN, "options_button.bin"), "wb").write(encode_rgb5a3(Image.open(OPTIONS_BUTTON)))
    # The file select's Options button: only its lettering; the patcher builds the button from the disc
    subprocess.run([sys.executable, "-E", os.path.join(ROOT, "tools", "fileselect_lettering.py")], check=True)
    old = os.path.join(BIN, "fileselect_options_button.bin")
    if os.path.exists(old):
        os.remove(old)
    bundle_tracker()
    with zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED) as z:
        for folder, dirs, files in os.walk(SRC):
            dirs[:] = [d for d in dirs if d != "__pycache__"]
            for f in files:
                path = os.path.join(folder, f)
                z.write(path, os.path.join("spm", os.path.relpath(path, SRC)))
    print(f"Wrote {OUT}")
    if "--install" in sys.argv:
        shutil.copyfile(OUT, os.path.join(CUSTOM_WORLDS, "spm.apworld"))
        print(f"Installed to {CUSTOM_WORLDS}")


if __name__ == "__main__":
    main()
