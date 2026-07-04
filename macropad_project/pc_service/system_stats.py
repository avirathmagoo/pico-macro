"""
system_stats.py - CPU/RAM (psutil), GPU (pynvml), and disk *activity*
(Windows Performance Counters via wmi).

IMPORTANT (documented pitfall from this project's build history):
psutil.disk_usage().percent is "how full is the drive" - a completely
different metric from what Task Manager labels "Disk" (percentage of time
the disk has been busy servicing I/O). Only the Win32_PerfFormattedData
performance counters expose the activity metric. This module deliberately
never touches psutil.disk_usage() for the dashboard's Disk row.
"""

import logging

import psutil

log = logging.getLogger("macropad.system_stats")

# --- GPU (NVIDIA via pynvml) ------------------------------------------------
_nvml_ok = False
try:
    import pynvml

    pynvml.nvmlInit()
    _nvml_handle = pynvml.nvmlDeviceGetHandleByIndex(0)
    _nvml_ok = True
except Exception:
    log.warning("pynvml unavailable or no NVIDIA GPU found - GPU stat will read 0")

# --- Disk activity (WMI performance counters) -------------------------------
_wmi_ok = False
try:
    import wmi

    _wmi_conn = wmi.WMI()
    _wmi_ok = True
except Exception:
    log.warning("wmi unavailable - disk activity stat will read 0")


def get_cpu_percent():
    # interval=None -> non-blocking, uses the delta since the last call.
    # The very first call in the process will return 0.0; that's expected
    # and self-corrects on the next poll.
    return psutil.cpu_percent(interval=None)


def get_ram_percent():
    return psutil.virtual_memory().percent


def get_gpu_percent():
    if not _nvml_ok:
        return 0.0
    try:
        util = pynvml.nvmlDeviceGetUtilizationRates(_nvml_handle)
        return float(util.gpu)
    except Exception:
        log.exception("Failed to read GPU utilization")
        return 0.0


def get_disk_activity_percent():
    """Matches Task Manager's 'Disk' percentage (active I/O time), NOT
    psutil.disk_usage() (storage space used)."""
    if not _wmi_ok:
        return 0.0
    try:
        counters = _wmi_conn.Win32_PerfFormattedData_PerfDisk_PhysicalDisk(Name="_Total")
        if counters:
            return float(counters[0].PercentDiskTime)
        return 0.0
    except Exception:
        log.exception("Failed to read disk activity via WMI")
        return 0.0
