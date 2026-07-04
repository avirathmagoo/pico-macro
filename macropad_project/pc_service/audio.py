"""
audio.py - the single source of truth for "what is the system volume/mute
state right now" (see project design notes). The Pico never guesses its
own volume level; it only ever displays what this module reports.

Also owns the *reliable* mic-mute toggle path: the firmware's dedicated
Mic Mute switch sends a "CMD,MICMUTE" line over the same CDC connection
the stats flow out on, and this module is what actually flips the real
Windows capture-device mute state via pycaw.
"""

import logging

from ctypes import cast, POINTER
from comtypes import CLSCTX_ALL
from pycaw.pycaw import AudioUtilities, IAudioEndpointVolume, EDataFlow, ERole

log = logging.getLogger("macropad.audio")


def _get_endpoint_volume(data_flow):
    """Return an IAudioEndpointVolume interface for the default device of
    the given data flow (eRender = speakers, eCapture = microphone)."""
    devices = AudioUtilities.GetDeviceEnumerator()
    device = devices.GetDefaultAudioEndpoint(data_flow, ERole.eMultimedia.value)
    interface = device.Activate(IAudioEndpointVolume._iid_, CLSCTX_ALL, None)
    return cast(interface, POINTER(IAudioEndpointVolume))


def get_speaker_volume_and_mute():
    """Return (volume_percent: int, muted: bool) for the default output
    device. This is what actually gets displayed on the OLED and must
    stay correct no matter how volume was changed (this device, media
    keys, an app's own slider, or Windows' own OSD)."""
    try:
        vol = _get_endpoint_volume(EDataFlow.eRender.value)
        level = vol.GetMasterVolumeLevelScalar()
        muted = bool(vol.GetMute())
        return round(level * 100), muted
    except Exception:
        log.exception("Failed to read speaker volume/mute")
        return 0, False


def get_mic_muted():
    """Return whether the default microphone is currently muted."""
    try:
        vol = _get_endpoint_volume(EDataFlow.eCapture.value)
        return bool(vol.GetMute())
    except Exception:
        log.exception("Failed to read microphone mute state")
        return False


def toggle_mic_mute():
    """Flip the real OS-level microphone mute state. This is the
    authoritative mic-mute action - it's what every app on the system
    actually sees, unlike a bare HID key that only some apps listen for."""
    try:
        vol = _get_endpoint_volume(EDataFlow.eCapture.value)
        current = bool(vol.GetMute())
        vol.SetMute(not current, None)
        log.info("Microphone mute toggled: %s -> %s", current, not current)
        return not current
    except Exception:
        log.exception("Failed to toggle microphone mute")
        return None
