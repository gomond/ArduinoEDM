#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\Panel Serial Protocol Spec.md"
# Panel Serial Protocol Spec

## Purpose

Defines the serial communications contract between ArduinoEDM firmware (controller) and the 10 inch touchscreen panel (operator UI).

Goals:

1. Keep controller deterministic and safety-first.
2. Provide machine-readable telemetry for UI.
3. Ensure command reliability with ACK/ERR semantics.
4. Detect link loss with heartbeat.

## Current implementation status (firmware today)

Implemented now:

1. Panel protocol toggle command: `P1` enable, `P0` disable.
2. `STAT` telemetry frames emitted at 10 Hz when panel mode is enabled.
3. `ACK` / `ERR` responses for legacy single-letter commands.
4. Structured `CMD` parser for:
	- `STOP`, `HOME`, `RESET`, `SIM`, `MOVE`, `GET_STATUS`
	- `CYCLE_DONE`, `FEED_DIR`, `THRESH`, `RATES`, `HORIZON`
	- `RETRACT_PULSE`, `RETRACT_PULSE_MM`, `SHORT_PAUSE_MS`
	- `INVERT_HX`, `TARE`, `GET_CFG`

Not implemented yet:

1. `EVT` event frames.
2. CRC validation and CRC fields.

Current ACK/ERR line formats:

- `ACK,<cmd>,OK`
- `ERR,<cmd>,<code>,<reason>`

Structured CMD ACK/ERR formats (currently implemented):

- `ACK,<cmd_id>,<op>,OK`
- `ERR,<cmd_id>,<op>,<code>,<reason>`

## Transport

- Physical: USB CDC serial
- Baud: 115200
- Encoding: UTF-8 ASCII-safe line protocol
- Framing: one message per line, terminated by `\n`
- Maximum line length: 180 characters

## Message format

General format:

`TYPE,field1,field2,...,crc`

- `TYPE` is an uppercase token.
- Fields are comma-separated.
- `crc` is optional in early development, required for production.
- Recommended CRC: CRC-16/IBM as 4 hex chars.

Example:

`CMD,104,MOVE,25.000,2.500,7A31`

## Controller telemetry messages

### STAT (periodic, 5-10 Hz)

Target format:

`STAT,ts_ms,pos_mm,target_mm,cmd_sps,gap_state,gap_signal,hx_abs,lim_l,lim_u,alarm,locked,fault,sim,cycle_done,crc`

Current firmware format:

`STAT,ts_ms,pos_mm,target_mm,cmd_sps,gap_state,gap_signal,hx_abs,lim_l,lim_u,alarm,locked,fault,sim,cycle_done`

Field definitions:

1. `ts_ms`: controller uptime in milliseconds
2. `pos_mm`: current position (float)
3. `target_mm`: current target (float)
4. `cmd_sps`: current commanded step rate (float)
5. `gap_state`: `OPEN|SPARK|SHORT`
6. `gap_signal`: signed processed gap signal (int)
7. `hx_abs`: absolute HX delta (int)
8. `lim_l`: `0|1`
9. `lim_u`: `0|1`
10. `alarm`: `0|1`
11. `locked`: `0|1`
12. `fault`: `0|1`
13. `sim`: EDM simulation enabled `0|1`
14. `cycle_done`: cycle complete hold `0|1`
15. `crc`: checksum

### EVT (event-driven)

`EVT,ts_ms,code,severity,message,crc`

Examples:

- `EVT,15234,HOME_DONE,INFO,Home complete,21F8`
- `EVT,17890,STALL,FAULT,No encoder movement,8A44`

Severity values:

- `INFO`
- `WARN`
- `FAULT`

## Panel to controller command messages

### CMD generic wrapper

`CMD,cmd_id,op,arg1,arg2,arg3,crc`

- `cmd_id`: panel-generated incrementing integer.
- `op`: command operation token.
- Missing args are left empty.

Examples:

- Home: `CMD,201,HOME,,,,B1C4`
- Stop: `CMD,202,STOP,,,,A122`
- Move absolute at speed: `CMD,203,MOVE,25.0,2.0,,9FD0`
- Set EDM thresholds: `CMD,204,THRESH,1200,900,3500:2500,2BC1`

## Command set

### Core motion and state

1. `RESET` -> equivalent to `r`
2. `HOME` -> equivalent to `h`
3. `STOP` -> equivalent to `s`
4. `MOVE,pos_mm,speed_mmps` -> equivalent to `m[pos],[speed]`
5. `JOG,delta_mm` -> equivalent to `j`/`k` style jog
6. `ZERO` -> equivalent to `z`

### EDM simulation

1. `SIM,0|1` -> explicit on/off (avoid toggle ambiguity)
2. `CYCLE_DONE,0|1` -> explicit cycle complete latch
3. `FEED_DIR,0|1` -> 0 upper, 1 lower
4. `THRESH,se,sx,he,hx` -> gap thresholds
5. `RATES,feed,spark,retract` -> steps/s
6. `HORIZON,ticks`
7. `RETRACT_PULSE,ticks`
8. `RETRACT_PULSE_MM,mm`
9. `SHORT_PAUSE_MS,ms`
10. `INVERT_HX,0|1`
11. `TARE`

### HX711 and diagnostics

1. `HX_FACTOR,val`
2. `GET_STATUS` -> immediate one-shot STAT
3. `GET_CFG` -> current parameter snapshot

## Controller responses

### ACK

`ACK,cmd_id,op,OK,crc`

### ERR

`ERR,cmd_id,op,code,reason,crc`

Error codes:

1. `BAD_CRC`
2. `BAD_FORMAT`
3. `BAD_ARG`
4. `INVALID_STATE`
5. `SAFETY_LOCKED`
6. `NOT_HOMED`
7. `OUT_OF_RANGE`
8. `UNKNOWN_OP`

### RSP (for query commands)

`RSP,cmd_id,op,key1=val1;key2=val2,crc`

Current firmware `RSP` format (no CRC yet):

`RSP,cmd_id,op,key1=val1;key2=val2`

Current `GET_CFG` payload keys:

- `ticksPerMm`
- `stepPerMm`
- `feedDir`
- `sparkEnter`, `sparkExit`, `shortEnter`, `shortExit`
- `feedRate`, `sparkRate`, `retractRate`
- `horizon`
- `retractPulse`
- `retractPulseMm`
- `shortPauseMs`
- `invertHx`
- `sim`
- `cycleDone`
- `hxFactor`
- `jamThresh`

## Heartbeat

Panel sends every 500 ms:

`HB,panel_ts_ms,crc`

Controller behavior:

1. Track last valid heartbeat time.
2. If timeout > 2000 ms while under panel protocol mode, transition to hold-safe state (stop pulses, lock motion) and force `SIM=0`.
3. Firmware currently emits plain event-like lines:
	- `EVT,0,LINK_LOST,WARN,panel heartbeat timeout hold-lock sim-off`
	- `EVT,0,LINK_RECOVERED,INFO,panel heartbeat recovered`

Current heartbeat reply format:

- `ACK,0,HB,OK`

## Safety and authority model

1. Controller is source of truth for interlocks and allowed transitions.
2. Panel requests actions; controller validates and accepts/rejects.
3. STOP always overrides and is immediate.
4. Invalid commands must not alter machine state.

## Suggested parser behavior

1. Ignore blank lines.
2. Reject lines longer than max length.
3. Validate token count by message type.
4. Validate numeric ranges before state changes.
5. Return `ERR` with useful reason text.

## Versioning

Add protocol header on panel connect:

`HELLO,panel_name,panel_ver,proto_ver,crc`

Controller reply:

`HELLO_ACK,controller_name,fw_ver,proto_ver,crc`

Start with:

- `proto_ver = 1`

## Migration from current single-letter commands

1. Keep single-letter commands active for serial monitor debugging.
2. Internally map structured `CMD` ops to existing handlers.
3. Prefer explicit on/off operations (`SIM,1`) over toggles for panel use.
