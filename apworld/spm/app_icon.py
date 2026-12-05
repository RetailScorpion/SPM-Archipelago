"""The SPM Archipelago icon (icon.png, icon.ico) for the Launcher entries and the windows.

The Launcher reads icon.png straight from the APworld ("ap:" path, see __init__.py). The windows need a
real file, so icon_file copies the icon out to %LOCALAPPDATA%/SPM_Archipelago. Only the standard library:
the tracker's window runs on a Python of its own, without Archipelago.
"""

import os
import pkgutil

from . import local_settings


def icon_file(name: str = "icon.ico") -> str | None:
    """The path of a copy of this icon file on disk (icon.png or icon.ico), or None if it can't be made."""
    try:
        data = pkgutil.get_data(__name__, name)
        if not data:
            return None
        path = os.path.join(local_settings.FOLDER, name)
        try:
            with open(path, "rb") as f:
                if f.read() == data:
                    return path
        except OSError:
            pass
        os.makedirs(local_settings.FOLDER, exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
        return path
    except (OSError, ValueError):
        return None


def use_own_taskbar_entry(app_id: str):
    """Windows: gives this process its own taskbar button, which shows the window's icon instead of the
    program's (python.exe's). Call before the window opens."""
    try:
        import ctypes
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID(app_id)
    except (AttributeError, OSError):
        pass


def set_window_icon(title: str) -> bool:
    """Windows: puts the icon on the open window with this title (big and small icon). True if it did."""
    try:
        import ctypes
        user32 = ctypes.windll.user32
        user32.FindWindowW.restype = ctypes.c_void_p
        user32.LoadImageW.restype = ctypes.c_void_p
        user32.SendMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_void_p]
        hwnd = user32.FindWindowW(None, title)
        path = icon_file("icon.ico")
        if not hwnd or not path:
            return False
        IMAGE_ICON, LR_LOADFROMFILE, WM_SETICON = 1, 0x10, 0x80
        for kind, size in ((1, 0), (0, 16)):  # ICON_BIG (default size, 32), ICON_SMALL
            size = size or user32.GetSystemMetrics(11)  # SM_CXICON
            icon = user32.LoadImageW(None, path, IMAGE_ICON, size, size, LR_LOADFROMFILE)
            if icon:
                user32.SendMessageW(hwnd, WM_SETICON, kind, icon)
        return True
    except (AttributeError, OSError):
        return False
