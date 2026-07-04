"""
media_session.py - now-playing info pulled from Windows' own System Media
Transport Controls (SMTC) via the Windows Runtime (winrt) media control
API. This replaces a Spotify Web API / OAuth integration: no developer app
registration, no token refresh, and it works with whatever app currently
owns the OS "now playing" session (Spotify desktop app, Spotify web player
in a browser, YouTube Music, etc.) instead of being tied to one service.

Isolated in its own module deliberately, same reasoning as the Spotify
client would have had: this is the one part of the service that talks to
an external (OS-level async) API, so if it's ever unavailable this module
must degrade to empty now-playing fields rather than taking down the main
service loop.
"""

import asyncio
import logging

log = logging.getLogger("macropad.media_session")

_available = True
try:
    from winsdk.windows.media.control import (
        GlobalSystemMediaTransportControlsSessionManager as MediaManager,
    )
except Exception:
    _available = False
    log.warning("winsdk unavailable - now-playing info will be empty")


async def _get_media_info_async():
    manager = await MediaManager.request_async()
    session = manager.get_current_session()
    if session is None:
        return None

    info = {}
    try:
        props = await session.try_get_media_properties_async()
        info["track"] = (props.title or "")[:31]
        info["artist"] = (props.artist or "")[:31]
    except Exception:
        info["track"] = ""
        info["artist"] = ""

    try:
        playback_info = session.get_playback_info()
        # 4 == PLAYING in the GlobalSystemMediaTransportControlsSessionPlaybackStatus enum
        info["playing"] = int(playback_info.playback_status == 4)
    except Exception:
        info["playing"] = 0

    try:
        timeline = session.get_timeline_properties()
        position = timeline.position.duration / 10_000_000  # 100ns ticks -> seconds
        end = timeline.end_time.duration / 10_000_000
        info["progress_sec"] = int(max(0, position))
        info["duration_sec"] = int(max(0, end))
    except Exception:
        info["progress_sec"] = 0
        info["duration_sec"] = 0

    return info


def get_media_info():
    """Synchronous wrapper - safe to call from the main polling loop.
    Returns a dict with track/artist/progress_sec/duration_sec/playing,
    all zeroed/empty if nothing is playing or the API is unavailable."""
    empty = {"track": "", "artist": "", "progress_sec": 0, "duration_sec": 0, "playing": 0}

    if not _available:
        return empty

    try:
        result = asyncio.run(_get_media_info_async())
        return result if result is not None else empty
    except Exception:
        log.exception("Failed to read media session info")
        return empty
