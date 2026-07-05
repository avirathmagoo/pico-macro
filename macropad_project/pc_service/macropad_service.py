"""
macropad_service.py - the only file that touches the serial port.

Responsibilities:
  - Find and (re)connect to the Pico's CDC virtual COM port automatically.
  - Poll audio / system / media data at their own appropriate cadences
    (see config.py) rather than one fixed interval for everything.
  - Assemble one STATS line per send cycle and write it to the Pico.
  - Read any command lines the Pico sends back (currently just
    "CMD,MICMUTE") and act on them via audio.py.
  - Never crash the whole service because one subsystem (Spotify/media,
    GPU, disk) hiccupped - every reader degrades to a safe default instead.

Run this with pythonw.exe (no console window) for daily use; see
install_startup_shortcut.py for wiring it to run automatically at login.
"""

import logging
import sys
import time

import serial
import serial.tools.list_ports

import config
import audio
import system_stats
import media_session

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
    handlers=[
        logging.StreamHandler(sys.stdout),
        logging.FileHandler("macropad_service.log", encoding="utf-8"),
    ],
)
log = logging.getLogger("macropad.service")


def find_serial_port():
    if config.SERIAL_PORT_OVERRIDE:
        return config.SERIAL_PORT_OVERRIDE

    for port in serial.tools.list_ports.comports():
        if port.vid == config.USB_VID and port.pid == config.USB_PID:
            return port.device

    return None


def sanitize_field(text, max_len=31):
    """The Pico's line parser is a single sscanf() call on a flat
    comma-separated line (deliberate simplicity tradeoff - see project
    design notes). Any comma, newline, or overlength field in a track/
    artist name would desync every field after it, so scrub those out
    here rather than adding a more complex protocol on the firmware."""
    if not text:
        return ""
    cleaned = text.replace(",", " ").replace("\n", " ").replace("\r", " ")
    return cleaned[:max_len]


class MacropadService:
    def __init__(self):
        self.ser = None
        self.last_volume_poll = 0.0
        self.last_cpu_ram_poll = 0.0
        self.last_gpu_poll = 0.0
        self.last_disk_poll = 0.0
        self.last_media_poll = 0.0
        self.last_send = 0.0

        # Cached latest values - refreshed at each subsystem's own cadence,
        # sent to the Pico at SEND_INTERVAL regardless of which changed.
        self.cpu_pct = 0.0
        self.ram_pct = 0.0
        self.gpu_pct = 0.0
        self.disk_pct = 0.0
        self.volume_pct = 0
        self.muted = False
        self.media = {"track": "", "artist": "", "progress_sec": 0, "duration_sec": 0, "playing": 0}

        self._rx_buf = ""

    def connect(self):
        port = find_serial_port()
        if not port:
            return False
        try:
            self.ser = serial.Serial(port, config.BAUD_RATE, timeout=0)
            log.info("Connected to macropad on %s", port)
            return True
        except Exception:
            log.exception("Failed to open serial port %s", port)
            self.ser = None
            return False

    def ensure_connected(self):
        if self.ser is not None:
            return True
        return self.connect()

    def poll_subsystems(self, now):
        if now - self.last_volume_poll >= config.VOLUME_POLL_INTERVAL:
            self.volume_pct, self.muted = audio.get_speaker_volume_and_mute()
            self.last_volume_poll = now

        if now - self.last_cpu_ram_poll >= config.CPU_RAM_POLL_INTERVAL:
            self.cpu_pct = system_stats.get_cpu_percent()
            self.ram_pct = system_stats.get_ram_percent()
            self.last_cpu_ram_poll = now

        if config.ENABLE_GPU_STATS and now - self.last_gpu_poll >= config.GPU_POLL_INTERVAL:
            self.gpu_pct = system_stats.get_gpu_percent()
            self.last_gpu_poll = now

        if now - self.last_disk_poll >= config.DISK_POLL_INTERVAL:
            self.disk_pct = system_stats.get_disk_activity_percent()
            self.last_disk_poll = now

        if config.ENABLE_MEDIA_SESSION and now - self.last_media_poll >= config.MEDIA_POLL_INTERVAL:
            self.media = media_session.get_media_info()
            self.last_media_poll = now

    def build_stats_line(self):
        track = sanitize_field(self.media.get("track", "")) or "-"
        artist = sanitize_field(self.media.get("artist", "")) or "-"
        return (
            f"STATS,{self.cpu_pct:.1f},{self.gpu_pct:.1f},{self.ram_pct:.1f},"
            f"{self.disk_pct:.1f},{self.volume_pct},{int(self.muted)},"
            f"{track},{artist},{self.media.get('progress_sec', 0)},"
            f"{self.media.get('duration_sec', 0)},{self.media.get('playing', 0)}\n"
        )

    def send_stats(self):
        if self.ser is None:
            return
        line = self.build_stats_line()
        try:
            self.ser.write(line.encode("ascii", errors="replace"))
        except Exception:
            log.exception("Serial write failed - dropping connection for reconnect")
            self._disconnect()

    def read_commands(self):
        """Drain any incoming bytes from the Pico (currently just the
        mic-mute toggle command) without blocking."""
        if self.ser is None:
            return
        try:
            waiting = self.ser.in_waiting
        except Exception:
            log.exception("Serial read failed - dropping connection for reconnect")
            self._disconnect()
            return

        if not waiting:
            return

        try:
            chunk = self.ser.read(waiting).decode("ascii", errors="replace")
        except Exception:
            log.exception("Serial decode failed")
            return

        self._rx_buf += chunk
        while "\n" in self._rx_buf:
            line, self._rx_buf = self._rx_buf.split("\n", 1)
            line = line.strip()
            if line == "CMD,MICMUTE":
                audio.toggle_mic_mute()

    def _disconnect(self):
        try:
            if self.ser:
                self.ser.close()
        except Exception:
            pass
        self.ser = None

    def run_forever(self):
        log.info("Macropad service starting - looking for the device...")
        while True:
            if not self.ensure_connected():
                time.sleep(2.0)
                continue

            now = time.monotonic()
            self.poll_subsystems(now)
            self.read_commands()

            if now - self.last_send >= config.SEND_INTERVAL:
                self.send_stats()
                self.last_send = now

            time.sleep(0.05)  # keep this loop light; nothing here is truly time-critical


def main():
    service = MacropadService()
    try:
        service.run_forever()
    except KeyboardInterrupt:
        log.info("Shutting down")
    except Exception:
        log.exception("Service crashed unexpectedly")


if __name__ == "__main__":
    main()