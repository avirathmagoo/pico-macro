"""
Central configuration for the macropad PC service.

Most values here don't need to change. The one thing worth double-checking
after first flashing the firmware is SERIAL_PORT_OVERRIDE, only if
auto-detection (by USB VID:PID) doesn't find your device for some reason
(e.g. you changed idVendor/idProduct in usb_descriptors.c).
"""

# USB identity of the Pico as declared in usb_descriptors.c
# (idVendor = 0xCafe, idProduct = 0x4011)
USB_VID = 0xCAFE
USB_PID = 0x4011

# Set to a fixed string like "COM5" to skip auto-detection entirely.
SERIAL_PORT_OVERRIDE = None

BAUD_RATE = 115200

# --- Update cadences (seconds) --------------------------------------------
# Different data changes at different rates; polling everything at the same
# interval either makes the volume knob feel laggy or hammers slower APIs
# needlessly (see project design notes).
VOLUME_POLL_INTERVAL = 0.3      # felt directly via the encoder
CPU_RAM_POLL_INTERVAL = 1.0
GPU_POLL_INTERVAL = 1.0
DISK_POLL_INTERVAL = 1.0
MEDIA_POLL_INTERVAL = 2.0       # now-playing info via Windows Media Session

# How often a full STATS line is assembled and sent to the Pico, regardless
# of which individual values changed since the last send.
SEND_INTERVAL = 0.3

# Enable/disable optional subsystems gracefully - if GPU stat collection
# fails to initialize (e.g. no NVIDIA GPU / driver), the service should
# keep running with gpu_pct reported as 0 rather than crashing.
ENABLE_GPU_STATS = True
ENABLE_MEDIA_SESSION = True
