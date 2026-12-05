"""Мелочи для Windows: заставка запускалки и правильное закрепление на панели задач."""
from __future__ import annotations

import os
import sys

APP_ID = "Laserbik.LasSubbik"


def set_app_id() -> None:
    """Своя иконка на панели задач вместо значка Python."""
    if sys.platform != "win32":
        return
    try:
        import ctypes
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID(APP_ID)
    except Exception:  # noqa: BLE001 — без этого программа работает, просто значок будет общий
        pass


def close_splash() -> None:
    """Окно программы показано — сообщаем запускалке LasSubbik.exe, что заставку можно убирать."""
    name = os.environ.get("LASSUBBIK_SPLASH")
    if sys.platform != "win32" or not name:
        return
    try:
        import ctypes
        kernel = ctypes.windll.kernel32
        kernel.OpenEventW.restype = ctypes.c_void_p
        handle = kernel.OpenEventW(0x0002, False, name)          # EVENT_MODIFY_STATE
        if handle:
            kernel.SetEvent(ctypes.c_void_p(handle))
            kernel.CloseHandle(ctypes.c_void_p(handle))
    except Exception:  # noqa: BLE001 — заставка закроется сама по времени
        pass


def set_relaunch(hwnd: int) -> None:
    """Говорит Windows, что «закрепить на панели задач» должно закреплять LasSubbik.exe с его иконкой, а не python.exe."""
    exe = os.environ.get("LASSUBBIK_EXE")
    if sys.platform != "win32" or not exe or not os.path.exists(exe):
        return
    try:
        import ctypes
        from ctypes import wintypes

        class GUID(ctypes.Structure):
            _fields_ = [("a", wintypes.DWORD), ("b", wintypes.WORD), ("c", wintypes.WORD), ("d", ctypes.c_ubyte * 8)]

        class PROPERTYKEY(ctypes.Structure):
            _fields_ = [("fmtid", GUID), ("pid", wintypes.DWORD)]

        class PROPVARIANT(ctypes.Structure):
            _fields_ = [("vt", ctypes.c_ushort), ("r1", ctypes.c_ushort), ("r2", ctypes.c_ushort), ("r3", ctypes.c_ushort),
                        ("value", ctypes.c_wchar_p), ("pad", ctypes.c_void_p)]

        def guid(a: int, b: int, c: int, d: bytes) -> GUID:
            return GUID(a, b, c, (ctypes.c_ubyte * 8)(*d))

        iid_store = guid(0x886D8EEB, 0x8CF2, 0x4446, bytes((0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99)))     # IPropertyStore
        app_model = (0x9F4C2855, 0x9F79, 0x4B39, bytes((0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3)))        # System.AppUserModel.*
        store = ctypes.c_void_p()
        shell = ctypes.windll.shell32
        shell.SHGetPropertyStoreForWindow.argtypes = [wintypes.HWND, ctypes.POINTER(GUID), ctypes.POINTER(ctypes.c_void_p)]
        shell.SHGetPropertyStoreForWindow.restype = ctypes.c_long
        if shell.SHGetPropertyStoreForWindow(hwnd, ctypes.byref(iid_store), ctypes.byref(store)) != 0 or not store:
            return
        vtable = ctypes.cast(ctypes.cast(store, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
        set_value = ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.POINTER(PROPERTYKEY), ctypes.POINTER(PROPVARIANT))(vtable[6])
        commit = ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p)(vtable[7])
        release = ctypes.WINFUNCTYPE(ctypes.c_ulong, ctypes.c_void_p)(vtable[2])
        # 5 — идентификатор, 2 — чем запускать, 3 — откуда брать иконку, 4 — название
        for pid, text in ((5, APP_ID), (2, f'"{exe}"'), (3, f"{exe},0"), (4, "LasSubbik")):
            key = PROPERTYKEY(guid(*app_model), pid)
            value = PROPVARIANT(31, 0, 0, 0, text, None)             # 31 = VT_LPWSTR
            set_value(store, ctypes.byref(key), ctypes.byref(value))
        commit(store)
        release(store)
    except Exception:  # noqa: BLE001 — не получилось: закрепление останется как у обычной программы на Python
        pass
