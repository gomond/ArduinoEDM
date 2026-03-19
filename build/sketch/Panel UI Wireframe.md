#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\Panel UI Wireframe.md"
# Panel UI Wireframe

## Overview

Target device: 10 inch touchscreen (1280x800 recommended).

Design goals:

1. Glanceable status and clear machine state.
2. Large touch targets for gloves.
3. One-tap access to Stop/Reset/Home.
4. Parameter edits with range validation.

## Global layout

### Top bar (persistent)

- Left: machine state pill (`LOCKED`, `RUN`, `FAULT`)
- Center: position and gap state summary
- Right: connection status (`ONLINE`, `LINK LOST`) and timestamp

### Main body

Split into two columns:

1. Left column (control actions)
2. Right column (live telemetry and trends)

### Bottom bar (persistent)

- E-Stop software button (red)
- Reset fault button (amber)
- Home button (blue)
- Screen navigation tabs

## Screen 1: Run

Primary operator screen.

Left panel controls:

1. `Start EDM` toggle
2. `Cycle Complete` toggle
3. Feed direction selector (`toward lower` / `toward upper`)
4. Jog up / jog down buttons (hold-to-jog)
5. Tare button

Right panel telemetry cards:

1. Position (mm)
2. Target (mm)
3. Command speed (steps/s)
4. Gap state (`OPEN/SPARK/SHORT`)
5. Gap signal (signed)
6. HX absolute delta
7. Limits and alarm indicators

Trend plots (small):

1. Gap signal vs time
2. Position vs time

## Screen 2: Setup

Process configuration and recipe control.

Sections:

1. Thresholds
- Spark enter
- Spark exit
- Short enter
- Short exit

2. Rates
- Feed rate
- Spark rate
- Retract rate

3. Horizon and retract
- Horizon ticks
- Retract pulse ticks

4. HX settings
- Invert HX toggle
- HX factor

5. Recipe management
- Recipe dropdown
- Save recipe
- Load recipe
- Duplicate recipe

Validation behavior:

1. Show inline range errors.
2. Disable apply if invalid values.
3. On apply, send command batch and show ACK/ERR per field.

## Screen 3: Alarms and events

1. Event table (latest first)
- Timestamp
- Severity
- Code
- Message

2. Filters
- INFO
- WARN
- FAULT

3. Buttons
- Clear view (local UI only)
- Export log (CSV)

## Screen 4: Service

For commissioning and maintenance.

1. Connection diagnostics
- Protocol version
- Message counters
- CRC error count
- Last heartbeat age

2. Manual command console (guarded)

3. IO monitor
- Live raw states for limits/alarm

4. Firmware info
- Controller firmware version
- Protocol version

## Interaction details

### Touch targets

- Minimum 12 mm equivalent touch targets.
- Primary buttons at least 56 px high.

### Color semantics

- Green: ready/running
- Amber: warning/locked
- Red: fault/stop
- Blue: navigation/informational actions

### State lockouts

1. During fault:
- Disable Start EDM.
- Keep Stop and Reset active.

2. During homing:
- Disable parameter edits.

3. Link lost:
- Disable motion controls.
- Keep local UI visible with stale-data badge.

## Navigation map

1. `Run` (default)
2. `Setup`
3. `Alarms`
4. `Service`

## MVP implementation order

1. Build top/bottom bars and Run screen read-only telemetry.
2. Add Stop/Reset/Home and Start EDM controls.
3. Add Setup parameter edits.
4. Add Alarms screen.
5. Add trends and recipe management.
