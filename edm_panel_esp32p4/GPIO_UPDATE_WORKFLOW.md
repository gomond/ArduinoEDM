# GPIO Configuration Update Workflow

## How to Use This Workflow

This document explains how to correct GPIO pin assignments using pinout images and have the source files automatically updated.

## Step 1: Obtain a Pinout Image

Get a clear PNG image of the ESP32-P4 board pinout that shows:
- GPIO pin numbers
- Pin functions and labels
- Clear labeling of UART0, UART1, I2C, SPI, etc.

## Step 2: Share the Image with Copilot

1. Open this folder in VS Code
2. Upload or paste the pinout image (PNG format)
3. Ask: "Can you read this pinout and update the GPIO table?"

## Step 3: Copilot Will Analyze the Image

I will:
1. **Read the PNG image** using image analysis tools
2. **Extract all GPIO assignments** from the pinout
3. **Identify correct pin functions** (UART, I2C, PWM, RST, etc.)
4. **Compare** against current README.md GPIO table
5. **Report findings** with any corrections needed

## Step 4: Copilot Will Auto-Update Files

Based on the image analysis, I will automatically:

1. **Update README.md** - Correct GPIO table with verified values
2. **Update source files** with any pin corrections:
   - `main/main.c` - UART pins (EDM_UART_TX_PIN, EDM_UART_RX_PIN, EDM_UART_NUM)
   - `components/esp32_p4_function_ev_board/include/bsp/esp32_p4_function_ev_board.h` - Display pins (BSP_LCD_TOUCH_RST, BSP_LCD_TOUCH_INT, etc.)
3. **Rebuild and flash** the firmware with corrected pins
4. **Verify** no compilation errors

## Current Known Values (As of April 4, 2026)

These values are currently in use:

| Component | Pin | GPIO | Confidence |
|-----------|-----|------|------------|
| UART0 TXD | TXD | 37 | ✓ HIGH |
| UART0 RXD | RXD | 38 | ✓ HIGH |
| I2C SDA | SDA | 7 | ✓ HIGH |
| I2C SCL | SCL | 8 | ✓ HIGH |
| LCD Reset | RST_LCD | 27 | ✓ HIGH |
| LCD Backlight (1024×600) | PWM | 26 | ✓ HIGH |
| LCD Backlight (1280×800) | PWM | 23 | ✓ HIGH |
| **Touch Reset** | TOUCH_RST | ? | ❌ UNKNOWN |
| **Touch Interrupt** | TOUCH_INT | ? | ❌ UNKNOWN |

## What We Need From Your Schematic

Please verify or provide:
1. ✓ UART0 pins (TXD=37, RXD=38) - confirm correct
2. ✓ I2C pins (SDA=7, SCL=8) - confirm correct
3. ✓ Display pins (RST=27, BL=26/23) - confirm correct
4. ❌ **Touch GSL3680 RST pin** - currently unknown
5. ❌ **Touch GSL3680 INT pin** - currently unknown
6. Any other GPIO assignments we may have missed

## Example Image Analysis

When you provide a pinout image, Copilot will:

```
Image Analysis Result:
- Successfully extracted 44 GPIO pins
- UART0 confirmed: TXD=37, RXD=38 ✓
- I2C confirmed: SDA=7, SCL=8 ✓
- Display RST: GPIO=27 ✓
- Display BL: GPIO=26 (1024×600), GPIO=23 (1280×800) ✓
- Touch GSL3680 RST: GPIO=XX (NEW!)
- Touch GSL3680 INT: GPIO=YY (NEW!)

Changes to apply:
- ✓ No changes needed for UART/I2C/Display
- ✓ UPDATE: TOUCH_RST = GPIO_XX
- ✓ UPDATE: TOUCH_INT = GPIO_YY

Updating files...
```

## Files That Will Be Modified

1. **README.md** - GPIO configuration tables
2. **main/main.c** - UART defines (if changed)
3. **components/esp32_p4_function_ev_board/include/bsp/esp32_p4_function_ev_board.h** - Pin defines
4. **components/esp32_p4_function_ev_board/esp32_p4_function_ev_board.c** - Pin initialization code (if needed)

## Build & Flash After Updates

After updates, the workflow will:
```bash
idf.py -p COM33 flash -b 921600
```

## Troubleshooting

**If image upload doesn't work:**
- Try a different image format or resolution
- Ensure the pinout is clear and unobstructed
- Try a zoomed-in crop of the critical pins

**If pins look wrong after update:**
- Verify the original image/schematic accuracy
- Cross-reference with board documentation
- Revert changes if needed (git history available)

## Questions?

Ask Copilot directly in VS Code - I can answer questions about GPIO assignments while analyzing your schematic!
