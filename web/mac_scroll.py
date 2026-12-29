"""Scrolls whatever is under the Mac's pointer, through Quartz events."""
import ctypes
import ctypes.util

_app = ctypes.CDLL(ctypes.util.find_library("ApplicationServices"))
_app.AXIsProcessTrusted.restype = ctypes.c_bool
# The "2" version is not variadic, so ctypes can call it safely on Apple silicon.
_app.CGEventCreateScrollWheelEvent2.restype = ctypes.c_void_p
_app.CGEventCreateScrollWheelEvent2.argtypes = [
    ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_int32, ctypes.c_int32, ctypes.c_int32]
_app.CGEventPost.argtypes = [ctypes.c_uint32, ctypes.c_void_p]
_app.CGEventPost.restype = None
_app.CFRelease.argtypes = [ctypes.c_void_p]
_app.CFRelease.restype = None

_PIXELS = 0
_HID_TAP = 0


def allowed():
    """Whether macOS lets this process control the pointer's window. Never shows a prompt."""
    return _app.AXIsProcessTrusted()


def make(pixels):
    return _app.CGEventCreateScrollWheelEvent2(None, _PIXELS, 1, pixels, 0, 0)


def scroll(pixels):
    """Positive = down the page."""
    event = make(-pixels)
    if event:
        _app.CGEventPost(_HID_TAP, event)
        _app.CFRelease(event)
