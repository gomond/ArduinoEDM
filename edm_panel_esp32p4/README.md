# EDM Panel for ESP32-P4 (LVGL C)

This target ports the EDM panel behavior from the Python Qt app to an LVGL C firmware app for ESP32-P4 using ESP-IDF + BSP display support.

## Features
- Run / Setup / Alarms / Service tabs
- UART serial protocol to ArduinoEDM firmware
- Live telemetry cards + gap trend chart
- Event log table and manual service command console

## Build
1. Open this folder in an ESP-IDF environment.
2. Ensure BSP and LVGL managed components are present (as in your lvgl_demo_v9 project).
3. Adjust the UART startup defaults in `main/main.c` if needed. Current defaults: UART0 on TX=37, RX=38.
4. This project uses I2C bus 1 (`CONFIG_BSP_I2C_NUM=1`), with `SDA1/SCL1` shared by touch + RTC.
5. Run `idf.py set-target esp32p4 build flash monitor`.

## Transport Mode (USB1 vs UART)

- Default is USB1 host CDC mode (`EDM_TRANSPORT_USE_USB_HOST=1` in `main/main.c`).
- This is intended for native USB devices like Arduino Uno R4 Minima.
- To force legacy UART transport instead, set `EDM_TRANSPORT_USE_USB_HOST` to `0`.

USB1 mode uses the same line protocol (`P1`, `HB`, `CMD`, `STAT`, `EVT`) over CDC.
The panel auto-sends `P1` until `STAT` is received.

## GPIO Pin Configuration

### Active Pins (Currently Used & Verified)

| GPIO | Function   | Status | Source File | Notes |
|:----:|----------  |:------:|-------------|-------|
| 7    | I2C SDA1   | ✓ OK | esp32_p4_function_ev_board.h | I2C bus 1 shared with RTC + Touch |
| 8    | I2C SCL1   | ✓ OK | esp32_p4_function_ev_board.h | I2C bus 1 shared with RTC + Touch |
| 21   | TOUCH INT  | ✓ OK | esp32_p4_function_ev_board.h | GSL3680 interrupt |
| 22   | TOUCH RST  | ✓ OK | esp32_p4_function_ev_board.h | GSL3680 reset |
| 27   | LCD Reset  | ✓ OK | esp32_p4_function_ev_board.h | Display reset |
| 26   | LCDPWM(BL) | ✓ OK | esp32_p4_function_ev_board.h | 1024×600 mode |
| 23   | LCDPWM(BL) | ✓ OK | esp32_p4_function_ev_board.h | 1280×800 mode |
| 37   | UART0 TXD  | ✓ OK | main/main.c | Programming TX |
| 38   | UART0 RXD  | ✓ OK | main/main.c | Programming RX |

### Touch Controller (GSL3680)

| GPIO | Function | Status | Source File | Notes |
|:----:|----------|:------:|-------------|-------|
|22    | TOUCH RST| ✓ OK | esp32_p4_function_ev_board.h | GSL3680 reset |
|21    | TOUCH INT| ✓ OK | esp32_p4_function_ev_board.h | GSL3680 interrupt |

### Reserved Peripherals (Future/Optional)

| GPIO Range | Function | Status | Notes |
|:----------:|----------|:------:|-------|
| 39–44 | SD Card (D0–D3, CLK, CMD) | N/A | Reserved, not used |
| 9–13, 20 | Audio (I2S + Amp) | N/A | Reserved, not used |

**To Update GPIO Values:**
- Edit the tables above with corrected GPIO numbers from your schematic
- I'll auto-update the source files based on your corrections

## Notes
- Safety logic stays in the ArduinoEDM controller firmware.
- Panel is HMI only; loss of panel link must not bypass controller safety behavior.
