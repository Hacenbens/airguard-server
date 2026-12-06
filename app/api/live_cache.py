from threading import Lock
from .schemas import DetectionOut

_lock = Lock()
_frames: dict[str, bytes] = {}
_visions: dict[str, DetectionOut] = {}
_fan_overrides: dict[str, str] = {}


def set_fan_override(device_id: str, mode: str) -> str:
    """Set manual fan override mode ('auto', 'on', 'off') for a device."""
    normalized = mode if mode in ("auto", "on", "off") else "auto"
    with _lock:
        _fan_overrides[device_id] = normalized
    return normalized


def get_fan_override(device_id: str) -> str:
    """Return current fan override mode ('auto', 'on', 'off') for a device."""
    with _lock:
        return _fan_overrides.get(device_id, "auto")


def update_live(device_id: str, jpeg_bytes: bytes, detection: DetectionOut) -> None:
    """Store the latest raw JPEG frame and its YOLOv8 detection for live dashboard viewing."""
    with _lock:
        _frames[device_id] = jpeg_bytes
        _visions[device_id] = detection


def get_live_frame(device_id: str) -> bytes | None:
    """Return the most recent JPEG frame for a device, if available."""
    with _lock:
        return _frames.get(device_id)


def get_live_vision(device_id: str) -> DetectionOut | None:
    """Return the most recent YOLOv8 detection result for a device, if available."""
    with _lock:
        return _visions.get(device_id)
