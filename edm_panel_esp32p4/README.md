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
3. Configure serial UART pins in `main/edm_transport.c` if needed.
4. Run `idf.py set-target esp32p4 build flash monitor`.

## Notes
- Safety logic stays in the ArduinoEDM controller firmware.
- Panel is HMI only; loss of panel link must not bypass controller safety behavior.
