"""Reusable raw-X11 synthetic-input and screenshot driver for tests.

Uses only ctypes + the system libX11.so.6 on an Xorg/Xwayland/WSLg display.
The driver sends real X SendEvent packets with send_event=1, so applications
running with PRETTY_TEST_SYNTHETIC_ONLY=1 accept them while ignoring physical
input. It contains no dependency on Python Xlib or PIL.
"""
from __future__ import annotations

import ctypes
import os
import struct
import time
import zlib
from pathlib import Path

_X = None


def _lib():
    global _X
    if _X is not None:
        return _X
    x = ctypes.CDLL("libX11.so.6")
    x.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x.XOpenDisplay.restype = ctypes.c_void_p
    x.XCloseDisplay.argtypes = [ctypes.c_void_p]
    x.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
    x.XDefaultRootWindow.restype = ctypes.c_ulong
    x.XQueryTree.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                             ctypes.POINTER(ctypes.c_ulong),
                             ctypes.POINTER(ctypes.c_ulong),
                             ctypes.POINTER(ctypes.POINTER(ctypes.c_ulong)),
                             ctypes.POINTER(ctypes.c_uint)]
    x.XQueryTree.restype = ctypes.c_int
    x.XFetchName.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                             ctypes.POINTER(ctypes.c_char_p)]
    x.XFetchName.restype = ctypes.c_int
    x.XFree.argtypes = [ctypes.c_void_p]
    x.XStringToKeysym.argtypes = [ctypes.c_char_p]
    x.XStringToKeysym.restype = ctypes.c_ulong
    x.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x.XKeysymToKeycode.restype = ctypes.c_ubyte
    x.XSendEvent.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int,
                             ctypes.c_long, ctypes.c_void_p]
    x.XSendEvent.restype = ctypes.c_int
    x.XFlush.argtypes = [ctypes.c_void_p]
    x.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
    x.XGetGeometry.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                               ctypes.POINTER(ctypes.c_ulong),
                               ctypes.POINTER(ctypes.c_int),
                               ctypes.POINTER(ctypes.c_int),
                               ctypes.POINTER(ctypes.c_uint),
                               ctypes.POINTER(ctypes.c_uint),
                               ctypes.POINTER(ctypes.c_uint),
                               ctypes.POINTER(ctypes.c_uint)]
    x.XGetGeometry.restype = ctypes.c_int
    x.XTranslateCoordinates.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                                       ctypes.c_ulong, ctypes.c_int, ctypes.c_int,
                                       ctypes.POINTER(ctypes.c_int),
                                       ctypes.POINTER(ctypes.c_int),
                                       ctypes.POINTER(ctypes.c_ulong)]
    x.XTranslateCoordinates.restype = ctypes.c_int
    x.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int,
                            ctypes.c_int, ctypes.c_uint, ctypes.c_uint,
                            ctypes.c_ulong, ctypes.c_int]
    x.XGetImage.restype = ctypes.c_void_p
    x.XGetPixel.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
    x.XGetPixel.restype = ctypes.c_ulong
    x.XDestroyImage.argtypes = [ctypes.c_void_p]
    x.XGetWindowAttributes.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_void_p]
    x.XGetWindowAttributes.restype = ctypes.c_int
    x.XFlush.argtypes = [ctypes.c_void_p]
    _X = x
    return x


class _XKeyEvent(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong),
                ("send_event", ctypes.c_int), ("display", ctypes.c_void_p),
                ("window", ctypes.c_ulong), ("root", ctypes.c_ulong),
                ("subwindow", ctypes.c_ulong), ("time", ctypes.c_ulong),
                ("x", ctypes.c_int), ("y", ctypes.c_int),
                ("x_root", ctypes.c_int), ("y_root", ctypes.c_int),
                ("state", ctypes.c_uint), ("keycode", ctypes.c_uint),
                ("same_screen", ctypes.c_int)]


class _XButtonEvent(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong),
                ("send_event", ctypes.c_int), ("display", ctypes.c_void_p),
                ("window", ctypes.c_ulong), ("root", ctypes.c_ulong),
                ("subwindow", ctypes.c_ulong), ("time", ctypes.c_ulong),
                ("x", ctypes.c_int), ("y", ctypes.c_int),
                ("x_root", ctypes.c_int), ("y_root", ctypes.c_int),
                ("state", ctypes.c_uint), ("button", ctypes.c_uint),
                ("same_screen", ctypes.c_int)]


class _XMotionEvent(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong),
                ("send_event", ctypes.c_int), ("display", ctypes.c_void_p),
                ("window", ctypes.c_ulong), ("root", ctypes.c_ulong),
                ("subwindow", ctypes.c_ulong), ("time", ctypes.c_ulong),
                ("x", ctypes.c_int), ("y", ctypes.c_int),
                ("x_root", ctypes.c_int), ("y_root", ctypes.c_int),
                ("state", ctypes.c_uint), ("is_hint", ctypes.c_char),
                ("same_screen", ctypes.c_int)]


class _XEvent(ctypes.Union):
    _fields_ = [("type", ctypes.c_int), ("xkey", _XKeyEvent),
                ("xbutton", _XButtonEvent), ("xmotion", _XMotionEvent),
                ("pad", ctypes.c_ulong * 24)]


class _XWindowAttributes(ctypes.Structure):
    _fields_ = [("x", ctypes.c_int), ("y", ctypes.c_int),
                ("width", ctypes.c_int), ("height", ctypes.c_int),
                ("border_width", ctypes.c_int), ("depth", ctypes.c_int),
                ("visual", ctypes.c_void_p), ("root", ctypes.c_ulong),
                ("class_", ctypes.c_int), ("bit_gravity", ctypes.c_int),
                ("win_gravity", ctypes.c_int), ("backing_store", ctypes.c_int),
                ("backing_planes", ctypes.c_ulong), ("backing_pixel", ctypes.c_ulong),
                ("save_under", ctypes.c_int), ("colormap", ctypes.c_ulong),
                ("map_installed", ctypes.c_int), ("map_state", ctypes.c_int),
                ("all_event_masks", ctypes.c_long), ("your_event_mask", ctypes.c_long),
                ("do_not_propagate_mask", ctypes.c_long), ("override_redirect", ctypes.c_int),
                ("screen", ctypes.c_void_p)]


def png_from_rgb(path: Path, width: int, height: int, rgb_rows: list[bytes]) -> None:
    """Write an 8-bit RGB PNG using only zlib (rows already RGB triples)."""
    raw = b"".join(b"\x00" + row for row in rgb_rows)

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff))

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                           chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


class X11Driver:
    def __init__(self, display: str | None = None):
        self.X = _lib()
        name = display if display is not None else os.environ.get("DISPLAY")
        self.dpy = self.X.XOpenDisplay(name.encode() if name else None)
        if not self.dpy:
            raise RuntimeError(f"cannot open X display {name!r}; run under Xorg/Xvfb/WSLg")
        self.root = self.X.XDefaultRootWindow(self.dpy)

    def close(self) -> None:
        if self.dpy:
            self.X.XCloseDisplay(self.dpy)
            self.dpy = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def window_name(self, win: int) -> str:
        name = ctypes.c_char_p()
        if self.X.XFetchName(self.dpy, win, ctypes.byref(name)) and name.value:
            s = name.value.decode("utf-8", "replace")
            self.X.XFree(name)
            return s
        return ""

    def find_window(self, needle: str, timeout: float = 8.0) -> int:
        """Depth-first search the root tree until a title contains needle."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            found = self._find(self.root, needle, 0)
            if found:
                return found
            self.X.XSync(self.dpy, 0)
            time.sleep(0.06)
        raise RuntimeError(f"no X window title containing {needle!r}")

    def _find(self, win: int, needle: str, depth: int) -> int:
        if depth > 7:
            return 0
        if needle.lower() in self.window_name(win).lower() and self.is_viewable(win):
            return win
        r = ctypes.c_ulong()
        p = ctypes.c_ulong()
        children = ctypes.POINTER(ctypes.c_ulong)()
        n = ctypes.c_uint()
        if not self.X.XQueryTree(self.dpy, win, ctypes.byref(r), ctypes.byref(p),
                                 ctypes.byref(children), ctypes.byref(n)):
            return 0
        try:
            for i in range(n.value):
                got = self._find(children[i], needle, depth + 1)
                if got:
                    return got
        finally:
            if children:
                self.X.XFree(children)
        return 0

    def is_viewable(self, win: int) -> bool:
        """True when the window is mapped/viewable (2 = IsViewable)."""
        attrs = _XWindowAttributes()
        if not self.X.XGetWindowAttributes(self.dpy, win, ctypes.byref(attrs)):
            return False
        return attrs.map_state == 2

    def geometry(self, win: int) -> tuple[int, int]:
        r = ctypes.c_ulong()
        x = ctypes.c_int()
        y = ctypes.c_int()
        w = ctypes.c_uint()
        h = ctypes.c_uint()
        bw = ctypes.c_uint()
        depth = ctypes.c_uint()
        self.X.XGetGeometry(self.dpy, win, ctypes.byref(r), ctypes.byref(x),
                            ctypes.byref(y), ctypes.byref(w), ctypes.byref(h),
                            ctypes.byref(bw), ctypes.byref(depth))
        return int(w.value), int(h.value)

    def _send(self, win: int, ev, mask: int, delay: float = 0.012) -> None:
        self.X.XSendEvent(self.dpy, win, 0, mask, ctypes.byref(ev))
        self.X.XFlush(self.dpy)
        time.sleep(delay)

    def keycode(self, name: str) -> int:
        ks = self.X.XStringToKeysym(name.encode())
        kc = self.X.XKeysymToKeycode(self.dpy, ks)
        if not kc:
            raise RuntimeError(f"no keycode for {name!r}")
        return int(kc)

    def key(self, win: int, name: str, ctrl: bool = False, shift: bool = False,
            wait: float = 0.08) -> None:
        kc = self.keycode(name)
        state = (1 if shift else 0) | (4 if ctrl else 0)
        for typ, mask in ((2, 1), (3, 2)):
            ev = _XEvent()
            ev.xkey.type = typ
            ev.xkey.display = self.dpy
            ev.xkey.window = win
            ev.xkey.root = self.root
            ev.xkey.state = state
            ev.xkey.keycode = kc
            ev.xkey.same_screen = 1
            ev.xkey.send_event = 1
            self._send(win, ev, mask)
            time.sleep(0.018)
        time.sleep(wait)

    def type_text(self, win: int, text: str, wait: float = 0.04) -> None:
        for ch in text:
            if ch.isalpha() and ch.isupper():
                self.key(win, ch, shift=True, wait=wait)
            elif ch == " ":
                self.key(win, "space", wait=wait)
            else:
                self.key(win, ch, wait=wait)

    def _button(self, win: int, typ: int, x: int, y: int, button: int, state: int) -> None:
        ev = _XEvent()
        ev.xbutton.type = typ
        ev.xbutton.display = self.dpy
        ev.xbutton.window = win
        ev.xbutton.root = self.root
        ev.xbutton.x = ev.xbutton.x_root = int(x)
        ev.xbutton.y = ev.xbutton.y_root = int(y)
        ev.xbutton.state = state
        ev.xbutton.button = button
        ev.xbutton.same_screen = 1
        ev.xbutton.send_event = 1
        self._send(win, ev, 4 if typ == 4 else 8)

    def click(self, win: int, x: int, y: int, button: int = 1,
              wait: float = 0.14, hold: float = 0.04) -> None:
        self._button(win, 4, x, y, button, 0)
        time.sleep(hold)
        self._button(win, 5, x, y, button, 256 if button == 1 else 0)
        time.sleep(wait)

    def motion(self, win: int, x: int, y: int, state: int = 256) -> None:
        ev = _XEvent()
        ev.xmotion.type = 6
        ev.xmotion.display = self.dpy
        ev.xmotion.window = win
        ev.xmotion.root = self.root
        ev.xmotion.x = ev.xmotion.x_root = int(x)
        ev.xmotion.y = ev.xmotion.y_root = int(y)
        ev.xmotion.state = state
        ev.xmotion.is_hint = b"\0"
        ev.xmotion.same_screen = 1
        ev.xmotion.send_event = 1
        self._send(win, ev, 64)

    def drag(self, win: int, points: list[tuple[int, int]], wait: float = 0.16) -> None:
        if not points:
            return
        x0, y0 = points[0]
        self._button(win, 4, x0, y0, 1, 0)
        for x, y in points[1:]:
            self.motion(win, x, y)
            time.sleep(0.025)
        x1, y1 = points[-1]
        self._button(win, 5, x1, y1, 1, 256)
        time.sleep(wait)

    @staticmethod
    def _split(v: int, mask: int) -> int:
        if not mask:
            return 0
        shift = (mask & -mask).bit_length() - 1
        maximum = mask >> shift
        value = (v & mask) >> shift
        return (value * 255 + maximum // 2) // maximum if maximum else 0

    def screenshot_png(self, win: int, path: Path) -> tuple[int, int]:
        """Capture the window drawable with XGetImage and save 8-bit RGB PNG."""
        w, h = self.geometry(win)
        if w <= 0 or h <= 0:
            raise RuntimeError(f"window {win:#x} has empty geometry {w}x{h}")
        image = self.X.XGetImage(self.dpy, win, 0, 0, w, h, 0xffffffff, 2)
        if not image:
            raise RuntimeError("XGetImage failed")
        try:
            # XImage's leading fields: width, height, xoffset, format, data,
            # byte_order, bitmap_unit, bitmap_bit_order, bitmap_pad, depth,
            # bytes_per_line, bits_per_pixel, then red/green/blue masks.
            raw = ctypes.string_at(image, 80)
            width, height, _xoff, _fmt = struct.unpack_from("iiii", raw, 0)
            _bo, _bu, _bbo, _bp, _depth, _bpl, _bpp = struct.unpack_from("iiiiiii", raw, 24)
            rmask, gmask, bmask = struct.unpack_from("QQQ", raw, 56)
            rows: list[bytes] = []
            for y in range(height):
                row = bytearray()
                for x in range(width):
                    pixel = int(self.X.XGetPixel(image, x, y))
                    row += bytes((self._split(pixel, rmask),
                                  self._split(pixel, gmask),
                                  self._split(pixel, bmask)))
                rows.append(bytes(row))
            png_from_rgb(Path(path), width, height, rows)
            return width, height
        finally:
            self.X.XDestroyImage(image)
