#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\TESTING.md"
# ArduinoEDM Testing Procedures

## 1. Basic bring-up

1. Wire hardware per README pin map.
2. Open Serial Monitor at **115200 baud**.
3. Send `r` — clears any fault from a previous session.
4. Confirm status line prints `[LOCKED]` and no `!! FAULT !!`.

---

## 2. Limit switch and alarm verification

Before any motion:

1. Manually actuate the lower limit switch.  
   Expected: `LIM L:ON` appears in the status line.
2. Manually actuate the upper limit switch.  
   Expected: `LIM U:ON` appears in the status line.
3. If the polarity is wrong (ON when open, off when pressed), toggle `LIMIT_ACTIVE_LOW` in the sketch.
4. Confirm both limits are **not** simultaneously ON at rest — that triggers an immediate fault.
5. If an alarm line is connected, verify `ALARM_ACTIVE_LOW` matches your drive's output polarity.

---

## 3. Homing

1. Send `h`.
2. Axis should move toward the lower end-stop at `HOME_STEP_RATE` (18000 st/s).
3. On contact it backs off, re-approaches slowly, backs off `HOME_BACKOFF_MM` (1 mm), then zeros.
4. Expected output:
   ```
   >> HOMING to LOWER end-stop...
   >> Home done. Absolute zero set. Positive moves go away from home.
   ```
5. If homing times out, check:
   - Lower limit wiring and active-low setting.
   - Motor direction (`STEP_DIR_SWAP`).

---

## 4. Manual move (m command)

1. After homing, send `m20`.  
   Expected: axis moves to 20 mm, position reported in status line converges to 20.000 mm.
2. Send `m0` to return to home position.
3. Test with explicit speed: `m50,2` (move to 50 mm at 2 mm/s).
4. Send `s` at any time to stop motion immediately.

**Note:** `m` requires a successful home first. If `isHomed` is false, the command prints:
```
!! Move rejected: home first with 'h' !!
```
Use `z` to manually zero position without homing if needed for bench testing.

---

## 5. Jog testing

1. Send `j` — jogs +0.50 mm from current position.
2. Send `k` — jogs -0.50 mm from current position.
3. Check position increments/decrements correctly.
4. Jog is blocked by soft limits (0–255 mm). Attempting to jog past a limit prints:
   ```
   !! Jog blocked by soft limits !!
   ```

---

## 6. Encoder scale calibration

1. Home the axis (`h`).
2. Send `m50` and let it settle.
3. Measure actual travel with calipers.
4. Send `c[measured_mm]` — e.g. `c48.7`.
5. Confirm the `Scale:` field in the status line updates to the new value.
6. Alternatively, set scale directly: `C[ticks_per_mm]` — e.g. `C53.4`.

---

## 7. Stall detection

The stall detector trips if the encoder does not move within `STALL_DETECT_MS` (1800 ms) of
commanded motion, after an initial grace period of `STALL_ARM_DELAY_MS` (1200 ms).

To verify it works:
1. Command a move while physically blocking the axis.
2. Expected after ~3 s:
   ```
   !! STALL DETECTED: no encoder movement for XXXX ms !!
   ```
3. Send `r` to reset, then `h` to re-home before resuming.

---

## 8. HX711 load cell

**Prerequisite:** EDM simulation must be disabled (`g` toggles it off) for these tests to avoid
unintended axis motion.

1. Wire HX711 DOUT → D10, SCK → D11.
2. Send `u` — prints one raw sample:
   ```
   >> HX711 sample (centi-g): XXXX | tare: 0 | abs delta: XXXX
   ```
3. Apply a reference weight. Verify the reading changes proportionally.
4. Send `t` with no load to set the tare baseline.
5. Send `u` again — `abs delta` should now read ~0 at rest.
6. Send `U` to stream samples for 5 s. Watch for stable noise floor.
7. If `HX711 not ready (DOUT high)` is reported, check power and DOUT/SCK wiring.
8. Adjust calibration factor at runtime with `f[units_per_gram]` — e.g. `f230`.

---

## 9. EDM gap simulation — safe test procedure

**Goal:** verify the gap state machine responds to load cell input without risking hardware damage.
The sim only moves the axis — it does not control any EDM power circuitry.

### Setup
1. Home axis (`h`) and move to mid-travel: `m100`.
2. Reduce horizon distance to limit max axis excursion:
   ```
   q200
   ```
   This caps target offset to ~3.8 mm (200 ticks ÷ 53 t/mm) instead of the default 47 mm.
3. Set slow rates:
   ```
   v200,80,1000
   ```
   Feed: 200 st/s (~0.5 mm/s), spark: 80 st/s, retract: 1000 st/s.
4. Verify feed direction will move axis away from nearest end-stop:
   - Check `x` output for `feed direction`.
   - Toggle with `d0` (toward upper) or `d1` (toward lower) as needed.
5. Tare the load cell:
   ```
   t
   ```

### Enable and observe
6. Enable EDM simulation:
   ```
   g
   ```
7. Send `x` to confirm:
   ```
   current gap: OPEN
   ```
   Axis should begin creeping slowly in the feed direction.
8. Apply gentle increasing load to the load cell to simulate spark/short conditions.
   - Watch `x` report gap state change: `OPEN → SPARK → SHORT`.
   - In SHORT state, axis should reverse (retract).
9. Release load — gap should return to OPEN and resume feed.

### Stop
10. Send `s` at any time to stop motion.
11. Send `g` to disable EDM simulation.

### Thresholds (adjust with `p` command)
```
p[sparkEnter,sparkExit,shortEnter,shortExit]
```
Example with tighter hysteresis:
```
p1000,700,3000,2200
```
Rule: `sparkExit < sparkEnter < shortEnter` and `shortExit < shortEnter`.

---

## 10. Fault reset

After any fault:
1. Send `r`.
2. Send `h` to re-home (position is unknown after a fault).
3. Resume normal operation.

---

## Known failure modes and fixes

| Symptom | Likely cause | Fix |
|---|---|---|
| `m` command accepted but no motion, stall fault after ~2 s | HX711 blocking main loop via long timeout | Ensure `edmSimEnabled` is false, or verify HX711 wiring |
| Homing timeout | Wrong motor direction or limit switch wiring | Toggle `STEP_DIR_SWAP` or `LIMIT_ACTIVE_LOW` |
| Both limits ON at rest | Wiring short or wrong active-level polarity | Check `LIMIT_ACTIVE_LOW` and wiring |
| Jog works but `m` does not | `isHomed` is false | Send `h` or `z` first |
| Position drifts after stopping | Encoder noise or missed edges | Check A/B signal shielding and pull-up values |
| Stall false-trips at move start | Long acceleration / slow drive response | Increase `STALL_ARM_DELAY_MS` in sketch |
