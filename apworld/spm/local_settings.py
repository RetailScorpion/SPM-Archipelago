"""Settings kept on this computer between runs, in %LOCALAPPDATA%/SPM_Archipelago/tracker.json:
  "disc": the extracted game folder (the patcher's), which the map tracker draws its pictures from
  "maps": a map folder built by tools/maprender (the tracker's older way, when the APworld has no map data)
Only the standard library: the tracker's window runs on a Python of its own, without Archipelago.
"""

import json
import os

FOLDER = os.path.join(os.environ.get("LOCALAPPDATA") or os.path.expanduser("~"), "SPM_Archipelago")
SETTINGS_PATH = os.path.join(FOLDER, "tracker.json")


def load() -> dict:
    try:
        with open(SETTINGS_PATH) as f:
            data = json.load(f)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def remember(**values):
    """Sets these settings, keeping the others."""
    data = load()
    data.update(values)
    os.makedirs(FOLDER, exist_ok=True)
    with open(SETTINGS_PATH, "w") as f:
        json.dump(data, f, indent=1)
