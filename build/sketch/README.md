#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\README.md"
# ArduinoEDM
Effectively this is an EDM starting point,
or hardware simulator for building an EDM using an Arduino UNO R4 

I plan to make it a fully fledged desktop RAM EDM,
with a GUI display similar to the one on Andys Machines. 
Though using the Ben Fleming Power supply.
Feel free to fork and contribute if you like it. 

Closed-loop STEP/DIR axis controller for an Arduino UNO R4 (Minima/WiFi), 
using a quadrature scale encoder and optional 
EDM gap simulation based on an HX711 load-cell interface.

## What this project does

- Drives a servo/stepper interface with STEP/DIR signals.
- Uses encoder feedback for position tracking and stall detection.
- Supports homing with dual end-stop logic and a repeatable backoff sequence.
- Provides serial commands for motion, calibration, jog testing, and fault reset.
- Includes EDM gap simulation mode:
  - `OPEN` gap: feed toward work.
  - `SPARK` gap: slow feed.
  - `SHORT` condition: short retract pulse, then re-approach.

## Hardware targets

- Board: Arduino UNO R4 Minima or UNO R4 WiFi.
- Sketch: [ArduinoEDM.ino](ArduinoEDM.ino)
- HX front-end library: `7semi_HX711` 

## Pin map (default)

### Servo / drive interface

- STEP: D5
- DIR: D6
- ALARM: D7 (active-low by default)

### Limit switches

- LOWER limit: D8 (active-low by default)
- UPPER limit: D9 (active-low by default)

### Encoder scale

- A: D2 (interrupt)
- B: D3 (interrupt)
- Z (index): D4

### Load cell front-end (EDM simulation)

- HX DOUT: D10
- HX SCK: D11

## Wiring schematic

### Embedded diagram

```mermaid
flowchart LR
  U[Arduino UNO R4 Minima/WiFi ]

  D[Motor Driver / Servo Interface]
  L1[Lower Limit Switch<br/>NO to GND]
  L2[Upper Limit Switch<br/>NO to GND]
  E[Linear Scale Encoder<br/>A/B/Z]
  H[HX711 Module]
  LC[Load Cell]
  AL[Driver Alarm Output]

  U -- D5 STEP --> D
  U -- D6 DIR --> D
  AL -- D7 ALARM --> U

  U -- D8 LOWER_LIMIT --> L1
  U -- D9 UPPER_LIMIT --> L2

  U -- D2 --> E
  U -- D3 --> E
  U -- D4 --> E

  U -- D10 HX_DOUT --> H
  U -- D11 HX_SCK --> H
  H --- LC

  U --- GND
  D --- GND
  H --- GND
  E --- GND
  L1 --- GND
  L2 --- GND

  U --- 5V
  H --- 5V
  E --- 5V
```

### Connection table (netlist style)

| From | Signal | To | Notes |
|---|---|---|---|
| UNO R4 D5 | STEP | Driver STEP+ (or STEP input) | Pulse output |
| UNO R4 D6 | DIR | Driver DIR+ (or DIR input) | Direction output |
| Driver ALARM output | ALARM | UNO R4 D7 | Active-low by default in firmware |
| UNO R4 D8 | LOWER_LIMIT | Lower switch NO contact | Other side of switch to GND |
| UNO R4 D9 | UPPER_LIMIT | Upper switch NO contact | Other side of switch to GND |
| Encoder A | A | UNO R4 D2 | Interrupt-capable input |
| Encoder B | B | UNO R4 D3 | Interrupt-capable input |
| Encoder Z (optional) | Z | UNO R4 D4 | Set ENC_HAS_Z=true only when wired |
| HX711 DOUT | HX_DOUT | UNO R4 D10 | Data from HX711 |
| HX711 SCK | HX_SCK | UNO R4 D11 | Clock to HX711 |
| Load cell | E+/E-/A+/A- | HX711 terminals | Per HX711 board labeling |
| UNO R4 5V | +5V | HX711 VCC, Encoder VCC | Keep current budget in mind |
| UNO R4 GND | GND | Driver logic GND, HX711 GND, Encoder GND, switch returns | Common reference ground required |

### Panel wiring labels (suggested)

Use these labels on terminal blocks and harnesses for faster setup/debug:

- TB1 Motor driver: STEP, DIR, ALARM, GND
- TB2 Limits: LIM_LOWER, LIM_UPPER, GND
- TB3 Encoder: ENC_A, ENC_B, ENC_Z, +5V, GND
- TB4 HX711 digital: HX_DOUT, HX_SCK, +5V, GND
- TB5 Load cell to HX711: LC_E+, LC_E-, LC_A+, LC_A-

Electrical safety guidance:

- Keep logic grounds and high-current EDM discharge return paths separated; tie at a controlled star point.
- Route HX711 and encoder wiring away from motor power leads.
- Use twisted/shielded cable for encoder A/B/Z where possible.

## Important configuration values

From [ArduinoEDM.ino](ArduinoEDM.ino):

- `ticksPerMm = 53.0` (runtime-calibrated using `c[actual_mm]`)
- `STEPS_PER_MM = 400.0`
- Soft limits: `0.0 mm` to `255.0 mm`
- Default max step rate: `50000 steps/s`
- Position deadband: `1 tick`

EDM simulation defaults:

- Gap thresholds:
  - `sparkEnter = 1200`
  - `sparkExit = 900`
  - `shortEnter = 3500`
  - `shortExit = 2500`
- Rates:
  - `feed = 800 steps/s`
  - `spark = 120 steps/s`
  - `retract = 3000 steps/s`
- Horizon distance: `2500 ticks`

## Serial command reference

Open Serial Monitor at `115200 baud`.

- `h` Home axis to lower end-stop, then back off and set zero.
- `e` Arm software motion.
- `s` Stop motion.
- `r` Reset fault and state.
- `z` Zero encoder position counter.
- `m[mm]` Move absolute to position in mm.
- `m[mm],[mm/s]` Move absolute with explicit speed.
- `c[actual_mm]` Recompute `ticksPerMm` from last move.
- `C[ticks_per_mm]` Set `ticksPerMm` directly.
- `j` Jog +0.50 mm.
- `k` Jog -0.50 mm.

EDM simulation commands:

- `g` Toggle EDM simulation mode on/off.
- `o` Toggle EDM cycle completion (hold position when complete).
- `b[ticks]` Set short retract pulse size (ticks).
- `br[mm]` Set short retract pulse size in millimeters (converted using current scale).
- `bp[ms]` Set short retract dwell after pulse (`0..2000` ms, default `30`).
- `F` Toggle HX711 signal inversion for gap detection.
- `P1` Enable panel protocol mode (machine-readable `STAT` + `ACK/ERR`).
- `P0` Disable panel protocol mode (return to classic human-readable status lines).
- Panel op `RETRACT_PULSE_MM` sets retract pulse directly in mm.
- Panel op `SHORT_PAUSE_MS` sets post-retract dwell directly in ms.
- `t` Tare load cell baseline.
- `u` Print one HX711 sample (`centi-g`, `tare`, `abs delta`).
- `U` Stream HX711 samples for 5 seconds (`s` to stop early).
- `f[units_per_gram]` Set HX711 calibration factor at runtime.
- `d[0|1]` Set feed direction (`0` toward upper, `1` toward lower). If no value is sent, direction toggles.
- `p[se,sx,he,hx]` Set thresholds: spark enter/exit, short enter/exit.
- `v[f,s,r]` Set rates in steps/s: feed, spark, retract.
- `q[steps]` Set horizon distance in ticks (`100..20000`).
- `x` Print current EDM settings and live gap state.

## Recommended bring-up sequence

1. Verify wiring and polarity for ALARM/limits/encoder.
2. Power on and connect serial at `115200`.
3. Send `r`.
4. Send `h` and verify homing direction and switch behavior.
5. Send `e`.
6. Test short moves with `m10`, `m20`, and jog with `j` / `k`.
7. Calibrate scale after a known move using `c[actual_mm]`.
8. For EDM simulation:
   - Send `t` with no load.
  - Send `g` to enable simulation (this arms motion).
   - Use `x` to inspect current settings.
   - Tune `p`, `v`, and `q` as needed.
  - If gap states never change under load, toggle `F` to invert the HX signal.
  - Use `o` to hold position when your algorithm reports completion.

## Safety notes

- This sketch is motion-control software and can move unexpectedly if misconfigured.
- Keep clear of moving axes during testing.
- Start with low speeds and short travel.
- Keep EDM high-energy circuitry electrically isolated from logic/MCU while developing simulation logic.
- Confirm end-stop behavior before enabling unattended motion.

## Troubleshooting

- Homing times out:
  - Check lower limit wiring and active-low setting.
  - Verify motor direction relative to `STEP_DIR_SWAP`.
- Immediate fault:
  - Check ALARM line polarity and wiring.
  - Ensure both limit switches are not simultaneously active.
- EDM tare fails:
  - Confirm HX DOUT/SCK pin wiring.
  - Verify sensor is powered and DOUT is not permanently high.
- Poor EDM state stability:
  - Raise hysteresis gap (`se-sx` and `he-hx`).
  - Increase retract rate or horizon.

## Project structure

- [ArduinoEDM.ino](ArduinoEDM.ino): main firmware.
- [build](build): Arduino build artifacts generated by tooling.
- [edm_panel_OSX](edm_panel_OSX): LVGL-based panel UI for embedded/macOS displays.
- [edm_panel_RPI](edm_panel_RPI): LVGL-based panel UI for Raspberry Pi.
- [edm_panel_qtpy](edm_panel_qtpy): **QtPy/PySide6 cross-platform panel — editable in Qt Designer**.

## Control Panel Implementations

### [QtPy Panel (Recommended for Desktop)](edm_panel_qtpy)

**For Windows/macOS/Linux desktop control.**

- Built with **PySide6** (Qt for Python)
- **Qt Designer** visual editor for UI customization
- Dark theme matching LVGL design
- Screens: Run | Setup | Alarms | Service
- Easy to edit and extend

**Quick start:**
```bash
cd edm_panel_qtpy
pip install -r requirements.txt
python build_ui.py
python run.py COM3  # Windows: change COM3 to your port
```

See [edm_panel_qtpy/README.md](edm_panel_qtpy/README.md) for full documentation and Qt Designer workflow.

### LVGL Panels (Embedded/Display)

- **edm_panel_OSX**: Build for embedded 10" touchscreen on macOS/Linux host
- **edm_panel_RPI**: Optimized for Raspberry Pi + 7" touchscreen display

Both use lightweight LVGL UI framework for resource-constrained environments.
