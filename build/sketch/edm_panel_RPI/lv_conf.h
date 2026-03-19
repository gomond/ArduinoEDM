#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_RPI\\lv_conf.h"
/**
 * lv_conf.h — LVGL 9 configuration for EDM Panel (Raspberry Pi 4 + SDL2)
 *
 * Place this file at the same level as the lvgl/ directory:
 *   edm_panel/
 *     lvgl/          <- cloned LVGL source
 *     lv_conf.h      <- this file
 *     main.c
 *     ...
 *
 * LVGL 9 uses lv_conf_internal.h to supply defaults for any option not
 * defined here, so we only need to override what we care about.
 *
 * Based on LVGL v9.2.x template — check lv_conf_template.h in your LVGL
 * checkout if you need to add or adjust options.
 */

/* clang-format off */
#if 1   /* Set to "1" to enable this file — LVGL checks this guard */
#ifndef LV_CONF_H
#define LV_CONF_H

#include <stdint.h>

/*===========================================================================
 * COLOUR
 *=========================================================================*/

/** 32-bit color (RGBA8888) — best for SDL2 on Pi 4 */
#define LV_COLOR_DEPTH          32

/** Screen DPI (controls physical-size calculations) */
#define LV_DPI_DEF              130

/*===========================================================================
 * MEMORY
 *=========================================================================*/

/**
 * Internal heap pool for lv_malloc / lv_free.
 * SDL frame buffers at 1280x800x32bpp need multiple megabytes.
 */
#define LV_MEM_SIZE             (16U * 1024U * 1024U)

/** 0 = use libc heap (malloc). Non-zero = a fixed address. */
#define LV_MEM_ADR              0

/*===========================================================================
 * RENDERING
 *=========================================================================*/

/** Software renderer — the only option without GPU acceleration on Pi 4 */
#define LV_USE_DRAW_SW          1
#define LV_DRAW_SW_DRAW_UNIT_CNT 1

/** Buffer alignment (bytes) */
#define LV_DRAW_BUF_STRIDE_ALIGN 4
#define LV_DRAW_BUF_ALIGN        4

/*===========================================================================
 * OS / THREADING
 *=========================================================================*/

/**
 * LV_OS_NONE     — single-threaded, no LVGL mutex (we guard our own state)
 * LV_OS_PTHREAD  — LVGL acquires pthread mutexes around its internals
 *
 * Use LV_OS_PTHREAD if you ever call lv_async_call() from a non-LVGL thread.
 */
#define LV_USE_OS               LV_OS_PTHREAD

/*===========================================================================
 * LOGGING
 *=========================================================================*/

#define LV_USE_LOG              1
#define LV_LOG_LEVEL            LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF           1
#define LV_LOG_USE_TIMESTAMP    0
#define LV_LOG_USE_FILE_LINE    1

/*===========================================================================
 * ASSERTS
 *=========================================================================*/

#define LV_USE_ASSERT_NULL      1
#define LV_USE_ASSERT_MALLOC    1
#define LV_USE_ASSERT_STYLE     0
#define LV_USE_ASSERT_OBJ       0
#define LV_USE_ASSERT_MEM_INTEGRITY 0

/*===========================================================================
 * FONTS
 *=========================================================================*/

/* Montserrat glyphs for the sizes we use in the UI */
#define LV_FONT_MONTSERRAT_14   1   /* small card labels    */
#define LV_FONT_MONTSERRAT_16   1   /* body text (default)  */
#define LV_FONT_MONTSERRAT_20   1   /* telemetry values     */
#define LV_FONT_MONTSERRAT_24   1   /* headings             */
#define LV_FONT_MONTSERRAT_32   1   /* large position value */

#define LV_FONT_DEFAULT         &lv_font_montserrat_16

/*===========================================================================
 * WIDGETS
 *=========================================================================*/

/* Core widgets always needed */
#define LV_USE_LABEL            1
#define LV_USE_BUTTON           1   /* lv_button_create()  */
#define LV_USE_BTNMATRIX        1
#define LV_USE_IMAGE            1
#define LV_USE_LINE             1

/* Status / indicator */
#define LV_USE_LED              1
#define LV_USE_ARC              1
#define LV_USE_BAR              1
#define LV_USE_SPINNER          1

/* Input */
#define LV_USE_SWITCH           1
#define LV_USE_SLIDER           1
#define LV_USE_CHECKBOX         1
#define LV_USE_DROPDOWN         1
#define LV_USE_TEXTAREA         1
#define LV_USE_KEYBOARD         1   /* on-screen keyboard for Setup screen */
#define LV_USE_SPINBOX          1
#define LV_USE_ROLLER           1

/* Structure */
#define LV_USE_TABVIEW          1
#define LV_USE_LIST             1
#define LV_USE_TABLE            1
#define LV_USE_MSGBOX           1

/* Trend chart on Run screen */
#define LV_USE_CHART            1

/* Unused in this project */
#define LV_USE_CALENDAR         0
#define LV_USE_CANVAS           0
#define LV_USE_IMAGEBUTTON      0
#define LV_USE_MENU             0
#define LV_USE_SCALE            0
#define LV_USE_TILEVIEW         0
#define LV_USE_WIN              0
#define LV_USE_SPANGROUP        0
#define LV_USE_ANIMIMG          0

/*===========================================================================
 * LAYOUTS
 *=========================================================================*/

#define LV_USE_FLEX             1
#define LV_USE_GRID             1

/*===========================================================================
 * THEMES
 *=========================================================================*/

#define LV_USE_THEME_DEFAULT    1
#define LV_THEME_DEFAULT_DARK   1       /* dark theme — better for machine UI */
#define LV_THEME_DEFAULT_GROW   1
#define LV_THEME_DEFAULT_TRANSITION_TIME 80

#define LV_USE_THEME_SIMPLE     0
#define LV_USE_THEME_MONO       0

/*===========================================================================
 * SDL2 DISPLAY + INPUT DRIVER
 *=========================================================================*/

#define LV_USE_SDL              1
#define LV_SDL_INCLUDE_PATH     <SDL2/SDL.h>
#define LV_SDL_RENDER_MODE      LV_DISPLAY_RENDER_MODE_PARTIAL
#define LV_SDL_BUF_COUNT        2
#define LV_SDL_FULLSCREEN       0       /* set to 1 for kiosk mode */
#define LV_SDL_DIRECT_EXIT      1       /* exit on window close     */
#define LV_SDL_MOUSEWHEEL_MODE  LV_SDL_MOUSEWHEEL_MODE_ENCODER

/*===========================================================================
 * MISC
 *=========================================================================*/

#define LV_SPRINTF_USE_FLOAT    1

#endif /* LV_CONF_H */
#endif /* Enable content */
