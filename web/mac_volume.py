"""Reads and sets the Mac's output volume, 0..100, through CoreAudio."""
import ctypes
import ctypes.util

_audio = ctypes.CDLL(ctypes.util.find_library("CoreAudio"))


class _Address(ctypes.Structure):
    _fields_ = [("selector", ctypes.c_uint32), ("scope", ctypes.c_uint32), ("element", ctypes.c_uint32)]


def _code(text):
    return int.from_bytes(text.encode(), "big")


_DEFAULT_OUTPUT = _Address(_code("dOut"), _code("glob"), 0)
_MAIN_VOLUME = _Address(_code("vmvc"), _code("outp"), 0)
_audio.AudioObjectGetPropertyData.argtypes = [
    ctypes.c_uint32, ctypes.POINTER(_Address), ctypes.c_uint32, ctypes.c_void_p,
    ctypes.POINTER(ctypes.c_uint32), ctypes.c_void_p]
_audio.AudioObjectSetPropertyData.argtypes = [
    ctypes.c_uint32, ctypes.POINTER(_Address), ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p]


def _read(item, address, value):
    size = ctypes.c_uint32(ctypes.sizeof(value))
    error = _audio.AudioObjectGetPropertyData(item, ctypes.byref(address), 0, None, ctypes.byref(size), ctypes.byref(value))
    return None if error else value.value


def _device():
    return _read(1, _DEFAULT_OUTPUT, ctypes.c_uint32())  # 1 = the audio system itself


def get():
    """The volume, or None if this output (HDMI, some USB) has none."""
    volume = _read(_device() or 0, _MAIN_VOLUME, ctypes.c_float())
    return None if volume is None else round(volume * 100)


def set(percent):
    value = ctypes.c_float(max(0, min(100, percent)) / 100)
    return _audio.AudioObjectSetPropertyData(_device() or 0, ctypes.byref(_MAIN_VOLUME), 0, None, 4, ctypes.byref(value)) == 0
