#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_OSX\\README.md"
# EDM Panel — LVGL UI for Raspberry Pi 4

Operator touchscreen panel for **ArduinoEDM**, built with
[LVGL 9](https://lvgl.io/) and SDL2.  Runs on a Raspberry Pi 4 connected to a
10-inch HDMI capacitive touchscreen.

```
┌──────────────────────┐         USB Serial (115200)         ┌──────────────────┐
│  Raspberry Pi 4      │ ◄──────────────────────────────────► │ Arduino UNO R4   │
│  LVGL panel app      │                                      │ ArduinoEDM fw    │
│  (this project)      │                                      │                  │
└──────────────────────┘                                      └──────────────────┘
```

## What's implemented

| Feature | File |
|---|---|
| Serial protocol (STAT/EVT/CMD/HB) | `edm_serial.c` |
| Protocol types and constants | `edm_protocol.h` |
| LVGL 9 + SDL2 init | `main.c` |
| Run screen (telemetry, jog, controls) | `edm_ui.c` |
| Setup screen (thresholds, rates) | `edm_ui.c` |
| Alarms screen (event log table) | `edm_ui.c` |
| Service screen (diagnostics, raw console) | `edm_ui.c` |

## Hardware

- Raspberry Pi 4 (2 GB RAM or more)
- 10-inch HDMI capacitive touchscreen (1280 × 800 recommended)
- USB cable to Arduino UNO R4 (`/dev/ttyACM0`)

---

## Setup on Raspberry Pi 4

## macOS + Xcode Debug Workflow

Use CMake to generate an Xcode project so there is only one build system to
maintain.

```bash
cd edm_panel_OSX
cmake -S . -B build-xcode -G Xcode -DCMAKE_BUILD_TYPE=Debug
open build-xcode/edm_panel.xcodeproj
```

Notes:

- The `edm_panel` scheme is generated automatically.
- Default run argument is `--serial /dev/null` so the app can start without hardware.
- Debug builds enable AddressSanitizer + UndefinedBehaviorSanitizer by default.

To disable sanitizers:

```bash
cmake -S . -B build-xcode -G Xcode -DCMAKE_BUILD_TYPE=Debug -DEDM_PANEL_ENABLE_SANITIZERS=OFF
```

### 1 — Install dependencies

```bash
sudo apt update
sudo apt install -y cmake git build-essential libsdl2-dev
```

### 2 — Clone this project

```bash
git clone https://github.com/yourname/ArduinoEDM
cd ArduinoEDM/edm_panel
```

### 3 — Clone LVGL 9 into the project directory

LVGL must live as `edm_panel/lvgl/`.  The `lv_conf.h` in `edm_panel/` is
automatically picked up by LVGL because it is one directory above `lvgl/`.

```bash
# Run from inside edm_panel/
git clone --branch v9.2.2 --depth 1 https://github.com/lvgl/lvgl.git
```

Your directory should look like:

```
edm_panel/
  lvgl/          ← LVGL source (just cloned)
  lv_conf.h      ← our LVGL configuration
  CMakeLists.txt
  main.c
  edm_serial.c / .h
  edm_ui.c / .h
  edm_protocol.h
```

### 4 — Build

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j4
```

### 5 — Run

```bash
# Make sure your user is in the dialout group (for serial access):
sudo usermod -a -G dialout $USER   # log out and back in once

# Run with default port and 1280×800 window:
./edm_panel

# Specify serial port and resolution:
./edm_panel --serial /dev/ttyACM0 --width 1280 --height 800

# Demo mode (no serial hardware needed):
./edm_panel --serial /dev/null
```

---

## Kiosk / no-desktop setup

On a Pi 4 running Raspberry Pi OS Lite (no desktop manager), use the
KMS/DRM SDL driver to render directly to the framebuffer:

```bash
# Add your user to the video and render groups:
sudo usermod -a -G video,render $USER

# Run from a TTY (Ctrl-Alt-F1 on a desktop, or SSH + export DISPLAY):
SDL_VIDEODRIVER=kmsdrm ./edm_panel --serial /dev/ttyACM0

# Auto-start on boot (add to /etc/rc.local before 'exit 0'):
SDL_VIDEODRIVER=kmsdrm /home/pi/edm_panel/build/edm_panel --serial /dev/ttyACM0 &
```

For touch input on an HDMI capacitive display, the touch device typically
appears as `/dev/input/event0`.  SDL2 picks it up automatically via
`SDL_TOUCH_*` evdev handling — no extra configuration needed for most
Waveshare / Elecrow 10-inch displays.

---

## Troubleshooting

| Symptom | Fix |
|---|---|
| `cmake` error: missing lvgl/ | Run the `git clone` step above |
| `lv_conf.h` errors at compile | Check LVGL version matches v9.2.x — see note below |
| `Permission denied` on `/dev/ttyACM0` | `sudo usermod -a -G dialout $USER` |
| Window appears but touch doesn't work | `export SDL_MOUSE_TOUCH_EVENTS=1` |
| No display output (KMS) | Check `sudo dmesg | grep drm`; ensure Pi GPU is not disabled |

### If `lv_conf.h` causes compile errors

The `lv_conf.h` in this project targets LVGL **v9.2.x**.  If you use a
different version, copy the template from LVGL and apply the changes manually:

```bash
cp lvgl/lv_conf_template.h lv_conf.h
# then open lv_conf.h and:
#   1. Change line 1 from:  #if 0
#                       to:  #if 1
#   2. Set LV_COLOR_DEPTH 32
#   3. Set LV_USE_SDL 1
#   4. Enable the Montserrat fonts you need
#   5. Set LV_THEME_DEFAULT_DARK 1  (optional but recommended)
```

---

## Protocol summary

The panel communicates with ArduinoEDM firmware over USB serial at **115200 baud**.

| Direction | Message | Description |
|---|---|---|
| Controller → Panel | `STAT,...` | 10 Hz telemetry snapshot |
| Controller → Panel | `EVT,...` | Fault / info event |
| Controller → Panel | `ACK,...` | Command accepted |
| Controller → Panel | `ERR,...` | Command rejected |
| Panel → Controller | `CMD,id,OP,args` | Structured command |
| Panel → Controller | `HB,ms` | Heartbeat every 500 ms |

See [Panel Serial Protocol Spec.md](../Panel%20Serial%20Protocol%20Spec.md) for
the full field definitions.

---

## UI screens

| Tab | Contents |
|---|---|
| **Run** | Live telemetry cards, gap signal chart, jog buttons, Start EDM / Sim / Cycle Done toggles, Tare |
| **Setup** | Gap thresholds, step rates — send with Apply; Read Config to pull current values |
| **Alarms** | Scrollable event log (EVT frames), colour-coded by severity |
| **Service** | Connection diagnostics, raw command console for commissioning |

Bottom bar (always visible): **E-STOP**, **Reset Fault**, **Home**

---

## Architecture notes

- The serial I/O runs in its own POSIX thread (`edm_serial.c`).
- LVGL is **single-threaded** — UI updates happen exclusively in the LVGL
  timer callbacks in the main loop.
- Communication between threads is via a mutex-protected `edm_stat_t`
  snapshot (polled at 10 Hz) and an EVT ring buffer (drained at 5 Hz).
- Safety interlocks remain in Arduino firmware — the panel only requests
  actions and displays state.  A disconnected or crashed panel cannot
  override firmware safety behaviour.
