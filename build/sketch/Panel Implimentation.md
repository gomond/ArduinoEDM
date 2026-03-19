#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\Panel Implimentation.md"
# Panel Implimentation

## Best path forward

Use a split architecture:

1. Keep Arduino as the real-time motion and safety controller.
2. Add a separate 10 inch touchscreen computer as the operator panel.
3. Connect panel to Arduino over a robust serial protocol.

## Why this is the best approach

1. Arduino loop remains deterministic for motion, limits, stall checks, and EDM logic.
2. UI lag or app crashes cannot directly break low-level safety behavior.
3. Panel UI can evolve quickly without reflashing motion firmware every time.
4. A 10 inch UX is much easier on Linux + modern UI framework than on MCU display stacks.

## Recommended hardware

1. Panel computer: Raspberry Pi 4 or Pi 5.
2. Display: 10 inch HDMI capacitive touchscreen.
3. Link to controller: USB serial (Pi to UNO R4).
4. Power: separate clean logic and motor/EDM domains, with proper reference strategy.

## Software stack recommendation

1. Arduino firmware:
- Owns state machine for homing, motion, EDM cycle, and safety interlocks.
- Validates and executes commands.

2. Panel app:
- Python with PySide6 or Kivy for touchscreen UI.
- Handles operator workflows, recipe management, and telemetry display.

3. Communications:
- Line-based serial protocol with acknowledgments and error responses.

## Protocol upgrades to add first

1. Structured telemetry frame at fixed rate (example 10 Hz):

`STAT,ts,pos_mm,target_mm,cmd_sps,gap_state,gap_signal,hx_abs,fault,locked,sim_enabled,cycle_complete,crc`

2. Keep current command set for backward compatibility.
3. Add command acknowledgment: `ACK,cmd_id`.
4. Add explicit failures: `ERR,cmd_id,reason`.
5. Add heartbeat from panel every 500 ms.
6. Define controller behavior on heartbeat timeout (recommended: hold + lock).
7. Separate operator commands from service/calibration commands.

## Operator panel MVP scope

1. Large touch controls:
- Home
- Start EDM
- Stop
- Reset fault
- Tare
- Sim on/off

2. Jog controls:
- Up/Down jog with hold-to-jog behavior

3. Parameter controls:
- Feed, spark, retract rates
- Thresholds
- Retract pulse ticks

4. Live status indicators:
- Position
- Target
- Gap state
- Gap signal
- Limits
- Alarm
- Locked/fault state

5. Event log:
- Rolling list of latest events with timestamps

6. Recipes:
- Save/load parameter sets per material/electrode

## Safety rules to lock in before rollout

1. Stop must always be local and immediate in Arduino.
2. Limits, alarm, stall logic must never depend on panel software.
3. Firmware must reject invalid commands with explicit reasons.
4. Panel requests actions; firmware decides whether action is allowed.
5. On serial disconnect, firmware must enter a predictable safe mode.

## Phased implementation plan

### Phase 1: protocol and telemetry

1. Add machine-readable status output.
2. Add ACK/ERR responses.
3. Add heartbeat supervision.

### Phase 2: minimal panel

1. Build status dashboard.
2. Add Home, Stop, Reset, Tare, Sim toggle.
3. Validate serial reconnect behavior.

### Phase 3: controls and recipes

1. Add editable process parameters.
2. Add recipe save/load.
3. Add basic trends for gap signal and position.

### Phase 4: guided operations

1. Add operator workflow screens.
2. Add alarm-guided recovery prompts.
3. Add startup checks and lockout reasons.

### Phase 5: hardening and validation

1. Run long-duration soak tests.
2. Test cable pull/serial drop behavior.
3. Test power-cycle and restart recovery.
4. Verify that safety behaviors are preserved in all fault modes.

## What not to do

1. Do not run full 10 inch GUI directly on UNO R4.
2. Do not move safety interlocks into panel software.
3. Do not tie control-loop timing to UI refresh timing.

## Suggested next deliverables

1. Formal serial protocol spec (commands + telemetry + state model).
2. Panel wireframe with exact controls and screen flow.
3. Firmware telemetry additions required for panel MVP.
