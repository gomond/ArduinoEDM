#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\Firmware Panel Integration Checklist.md"
# Firmware Panel Integration Checklist

## Goal

Prepare ArduinoEDM firmware for robust touchscreen panel integration while preserving safety and deterministic behavior.

## Phase 1: protocol foundation

- [ ] Add structured telemetry `STAT` frame output at 5-10 Hz.
- [ ] Add `EVT` event messages for major transitions and faults.
- [ ] Implement parser for `CMD` message wrapper.
- [ ] Add `ACK` and `ERR` responses with `cmd_id` correlation.
- [ ] Add protocol version handshake (`HELLO` / `HELLO_ACK`).

## Phase 2: command model hardening

- [ ] Add explicit setters for panel use (avoid toggles):
  - [ ] `SIM,0|1`
  - [ ] `CYCLE_DONE,0|1`
  - [ ] `INVERT_HX,0|1`
  - [ ] `FEED_DIR,0|1`
- [ ] Preserve existing single-letter commands for bench use.
- [ ] Ensure all panel commands validate args and return clear errors.

## Phase 3: safety behavior under comms faults

- [ ] Add heartbeat receiver (`HB`) timeout logic.
- [ ] Define timeout action (recommended hold + lock).
- [ ] Emit `EVT` on link loss and link recovery.
- [ ] Ensure STOP command path remains immediate and independent of parser load.

## Phase 4: telemetry quality

- [ ] Include all operator-critical fields in `STAT`:
  - [ ] position
  - [ ] target
  - [ ] command speed
  - [ ] gap state
  - [ ] gap signal
  - [ ] limits/alarm
  - [ ] locked/fault bits
  - [ ] sim and cycle flags
- [ ] Add sequence counter or timestamp for drop detection.
- [ ] Add optional CRC and reject invalid frames.

## Phase 5: state machine enforcement

- [ ] Centralize state transitions (locked/run/fault/homing).
- [ ] Reject invalid commands by state (`INVALID_STATE`).
- [ ] Keep all interlocks (limits, alarm, stall) in firmware authority path.

## Phase 6: test coverage

- [ ] Unit-style parser tests (on host or simulated input stream).
- [ ] Bench tests:
  - [ ] normal command flow with ACK/ERR
  - [ ] malformed packet rejection
  - [ ] heartbeat timeout handling
  - [ ] serial disconnect/reconnect while running
  - [ ] fault and reset behavior under panel control
- [ ] Soak test at least 2 hours with panel connected.

## Compatibility notes

- [ ] Keep serial monitor usability for service technicians.
- [ ] Keep README and TESTING docs synced with protocol changes.
- [ ] Version protocol (`proto_ver`) and document changes in changelog.

## Suggested implementation order in code

1. Add message structs and serializer/deserializer helpers.
2. Add parser with strict validation and range checks.
3. Wrap existing command handlers with new op mapping.
4. Add telemetry publisher scheduler.
5. Add heartbeat monitor and fail-safe transition.
6. Add event emission points.

## Acceptance criteria

- [ ] Panel can fully operate machine without legacy single-letter commands.
- [ ] Controller safely handles panel crash/unplug with defined behavior.
- [ ] No regression to homing, limits, stall, or EDM simulation behavior.
- [ ] Documentation updated and reproducible bench procedure available.
