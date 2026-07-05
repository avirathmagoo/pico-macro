<div align="center">

# Pico Macro - Smart Macropad

**A 6-key + rotary-encoder USB macropad on the Raspberry Pi Pico, with a live OLED dashboard for system stats and now-playing info.**

[![Platform](https://img.shields.io/badge/platform-RP2040-8A2BE2?style=flat-square)](https://www.raspberrypi.com/products/raspberry-pi-pico/)
[![Firmware](https://img.shields.io/badge/firmware-C%2FC%2B%2B%20%7C%20Pico%20SDK-00979D?style=flat-square)](https://github.com/raspberrypi/pico-sdk)
[![PC Service](https://img.shields.io/badge/PC%20service-Python%203.11-3776AB?style=flat-square)](https://www.python.org/)
[![License](https://img.shields.io/badge/license-MIT-green?style=flat-square)](#license)

<img src="images/hero.jpeg" alt="Macropad on a desk next to a keyboard" width="600">

*Plug it in, and it just works — no drivers, no launcher, no manual startup.*

</div>

---

## 📖 Table of Contents

- [What it does](#-what-it-does)
- [Gallery](#-gallery)
- [Hardware](#-hardware)
- [Wiring](#-wiring)
- [Button map](#-button-map)
- [How it works](#-how-it-works)
- [Getting started](#-getting-started)
  - [1. Flash the firmware](#1-flash-the-firmware)
  - [2. Set up the PC service](#2-set-up-the-pc-service)
  - [3. Run it at startup](#3-run-it-at-startup)
- [Configuration](#-configuration)
- [Troubleshooting](#-troubleshooting)
- [Project structure](#-project-structure)
- [Roadmap](#-roadmap)
- [License](#-license)

---

## ✨ What it does

- **6 mechanical switches + 1 rotary encoder**, wired directly (no diode matrix needed)
- **Two switchable layers** — *Music* (media controls, mic mute, Spotify) and *System* (calculator, explorer, task manager, VS Code)
- **128×64 OLED** shows either a live **System dashboard** (CPU / GPU / RAM / disk activity) or a **Music dashboard** (track, artist, progress bar, volume) — flip between them with a long press
- **Works standalone**: every switch/encoder action is compiled into the firmware and needs zero PC software
- **Composite USB device**: enumerates as both a HID keyboard/media device *and* a serial (CDC) port over a single USB-C cable
- **Silent background PC service** that starts automatically at login — no terminal window, no manual step

---

## 🖼️ Gallery

| System dashboard | Music dashboard | Build shot | PC Setup |
|:---:|:---:|:---:|:---:|
| <img src="images/dashboard-system.jpeg" width="220"> | <img src="images/dashboard-music.jpeg" width="220"> | <img src="images/build-shot.jpeg" width="220"> | <img src="images/PC-Setup.jpeg" width="440"> |


---

## 🧰 Hardware

| Part | Notes |
|---|---|
| Raspberry Pi Pico (RP2040) | The original Pico, no wireless needed |
| SSD1306 OLED, 128×64, I2C | Common 0.96" module, address `0x3C` |
| 6× tactile switches | Any momentary NO switch |
| 1× rotary encoder w/ push button | KY-040 style |
| USB-C or micro-USB cable | Whatever your Pico board uses |

No external pull-up resistors needed — the firmware uses the RP2040's internal pull-ups.

---

## 🔌 Wiring

| Function | Pico GPIO |
|---|---|
| Encoder CLK | GPIO 2 |
| Encoder DT | GPIO 3 |
| OLED SDA | GPIO 4 |
| OLED SCL | GPIO 5 |
| Encoder SW (push) | GPIO 6 |
| Switch 1 | GPIO 7 |
| Switch 2 | GPIO 8 |
| Switch 3 | GPIO 9 |
| Switch 4 — Mic Mute | GPIO 10 |
| Switch 5 | GPIO 11 |
| Switch 6 | GPIO 12 |


---

## 🗺️ Button map

Physical layout: 2 rows × 3 switches, matching the pin order above.

| | Switch 1 | Switch 2 | Switch 3 |
|---|---|---|---|
| **Music layer** | Play / Pause | Previous track | Next track |
| **System layer** | Calculator | File Explorer | Task Manager |

| | Switch 4 | Switch 5 | Switch 6 |
|---|---|---|---|
| **Music layer** | **Mic mute** | System mute | Launch Spotify |
| **System layer** | **Mic mute** | Show desktop | Launch VS Code |

Switch 4 (Mic Mute) is identical on both layers.

**Rotary encoder** (same on both layers):

| Action | Result |
|---|---|
| Turn | Volume up / down |
| Short press | Switch Music ↔ System layer |
| Long press (~0.6s) | Switch OLED dashboard (System ↔ Music) |

---

## ⚙️ How it works

```
┌─────────────────┐         USB (composite HID + CDC)         ┌──────────────────┐
│   RP2040 Pico    │ ───────────────────────────────────────► │   Windows PC     │
│                  │   HID: keyboard + consumer control        │                  │
│  · switches      │   CDC: "STATS,..." line every ~300ms   ◄─ │  macropad_       │
│  · encoder       │        "CMD,MICMUTE" on demand         ─► │  service.py      │
│  · OLED dashboard│                                            │  (pycaw, psutil, │
└─────────────────┘                                            │  pynvml, winsdk) │
                                                                 └──────────────────┘
```

- **Firmware** owns all input logic — key presses work with or without the PC service running.
- **PC service** owns anything requiring OS-level access — real volume/mute state, CPU/GPU/RAM/disk, and now-playing info via the Windows Media Session API (works with Spotify, browsers, or anything else that reports now-playing to Windows).
- The two talk over one CDC serial connection layered on the same USB cable as the HID interface.

---

## 🚀 Getting started

### 1. Flash the firmware

1. Install the **Raspberry Pi Pico** extension in VS Code (it installs the SDK/toolchain for you).
2. Open the `macropad_firmware/` folder in VS Code.
3. Build (`CMake: Build` or the extension's Compile button).
4. Hold **BOOTSEL**, plug in the Pico, release BOOTSEL → drag `build/macropad_firmware.uf2` onto the `RPI-RP2` drive.
5. Check Device Manager: you should see **both** a new COM port and a new HID device.

### 2. Set up the PC service

```bash
cd pc_service
py -3.11 -m venv venv
venv\Scripts\activate
pip install -r requirements.txt
python macropad_service.py
```

The OLED should switch from "Waiting for PC service..." to the System dashboard within a couple seconds.

### 3. Run it at startup

```bash
python install_startup_shortcut.py
```

This drops a shortcut into your Windows Startup folder that launches the service silently (`pythonw.exe`, no console window) every time you **sign in**. Test it with a full **sign out → sign in** — sleep/wake doesn't trigger Startup-folder apps, since it's not a fresh login.

---

## 🛠️ Configuration

All tunables live in `pc_service/config.py`:

```python
SERIAL_PORT_OVERRIDE = None   # leave as None for auto-detect by USB VID:PID
VOLUME_POLL_INTERVAL = 0.3
CPU_RAM_POLL_INTERVAL = 1.0
ENABLE_GPU_STATS = True       # set False if you don't have an NVIDIA GPU
ENABLE_MEDIA_SESSION = True
```

Leave `SERIAL_PORT_OVERRIDE` as `None` unless auto-detection fails — hardcoding a COM port breaks the moment Windows assigns a different one.

---

## 🩺 Troubleshooting

<details>
<summary>Only a COM port <em>or</em> only a HID device shows in Device Manager, not both</summary>

Interface/endpoint numbering issue in `usb_descriptors.c`. Double-check `ITF_NUM_*` and `EPNUM_*` stay consistent across the IAD, CDC block, and HID block.
</details>

<details>
<summary>OLED stuck on "Waiting for PC service..." even though the service is running</summary>

Check the service's log output for connection errors, and confirm nothing playing has an empty track/artist field slipping through unsanitized — the firmware's line parser discards any malformed `STATS` line outright.
</details>

<details>
<summary>The Pico isn't plugged in when the PC starts — does the service crash?</summary>

No. It polls every 2 seconds for a matching device and connects automatically the moment you plug it in — no restart needed.
</details>

<details>
<summary>Startup shortcut doesn't seem to run</summary>

Sleep/resume does **not** trigger Startup-folder apps — only a real sign-out/sign-in or reboot does. Test with a full sign-out first.
</details>

---

## 📁 Project structure

```
macropad_project/
├── macropad_firmware/     # Pico C/C++ SDK project — open this in VS Code
│   ├── main.c
│   ├── usb_descriptors.c/.h
│   ├── ssd1306.c/.h
│   └── CMakeLists.txt
└── pc_service/             # Python background service
    ├── macropad_service.py
    ├── audio.py
    ├── system_stats.py
    ├── media_session.py
    ├── config.py
    └── install_startup_shortcut.py
```

---

## 🗺️ Roadmap

- [ ] Per-app volume mixing on the encoder
- [ ] Configurable key mapping via a PC-side config UI instead of recompiling firmware
- [ ] RGB per-key backlighting
- [ ] Linux/macOS PC-service port

---

## 📄 License

MIT — do whatever you want with it, attribution appreciated but not required.

---

<div align="center">

Made with ⌨️, 🔩, and a Raspberry Pi Pico.

</div>
