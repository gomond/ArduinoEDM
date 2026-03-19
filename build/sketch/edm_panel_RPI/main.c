#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_RPI\\main.c"
/**
 * main.c — EDM Panel entry point
 *
 * Initialises LVGL, creates an SDL2 window, starts the serial I/O thread,
 * builds the UI, then runs the LVGL timer loop.
 *
 * Usage:
 *   ./edm_panel [--serial /dev/ttyACM0] [--width 1280] [--height 800]
 *
 * For kiosk / no-desktop-manager use:
 *   SDL_VIDEODRIVER=kmsdrm ./edm_panel --serial /dev/ttyACM0
 */

#include "lvgl.h"
#include "edm_serial.h"
#include "edm_ui.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------
 * Defaults (overridden by CLI args)
 * ------------------------------------------------------------------------ */

static const char *g_serial_port = "/dev/ttyACM0";
static int         g_width       = 1280;
static int         g_height      = 800;

/* ---------------------------------------------------------------------------
 * LVGL periodic timers
 * ------------------------------------------------------------------------ */

/** Refresh all telemetry labels at 10 Hz from the shared STAT snapshot. */
static void stat_refresh_timer_cb(lv_timer_t *t)
{
    (void)t;
    edm_stat_t stat;
    edm_serial_get_stat(&stat);
    ui_update_stat(&stat);
    ui_set_conn(edm_serial_conn_state());
}

/** Poll the EVT ring buffer at 5 Hz and forward to the Alarms screen. */
static void evt_poll_timer_cb(lv_timer_t *t)
{
    (void)t;
    edm_evt_t evt;
    while (edm_serial_pop_event(&evt)) {
        ui_add_event(&evt);
    }
}

/* ---------------------------------------------------------------------------
 * Argument parsing
 * ------------------------------------------------------------------------ */

static void parse_args(int argc, char *argv[])
{
    for (int i = 1; i < argc - 1; i++) {
        if (strcmp(argv[i], "--serial") == 0)
            g_serial_port = argv[++i];
        else if (strcmp(argv[i], "--width") == 0)
            g_width = atoi(argv[++i]);
        else if (strcmp(argv[i], "--height") == 0)
            g_height = atoi(argv[++i]);
    }
}

/* ---------------------------------------------------------------------------
 * Main
 * ------------------------------------------------------------------------ */

int main(int argc, char *argv[])
{
    parse_args(argc, argv);

    /* --- LVGL initialisation --- */
    lv_init();

    /* --- SDL2 window (display driver is part of LVGL when LV_USE_SDL=1) --- */
    lv_display_t *disp = lv_sdl_window_create(g_width, g_height);
    lv_display_set_default(disp);

    /* --- Input devices --- */
    lv_indev_t *mouse = lv_sdl_mouse_create();
    lv_sdl_keyboard_create();          /* enables keyboard navigation */
    lv_sdl_mousewheel_create();        /* scroll wheels / encoders    */

    /* Software cursor — LVGL renders this, no X11 cursor needed */
    lv_obj_t *cursor_obj = lv_image_create(lv_screen_active());
    lv_image_set_src(cursor_obj, LV_SYMBOL_UP);
    lv_indev_set_cursor(mouse, cursor_obj);

    /* --- Build UI --- */
    ui_build(g_width, g_height);

    /* --- Start serial thread --- */
    edm_serial_cfg_t serial_cfg = {
        .port = g_serial_port,
        .baud = 115200,
    };
    if (edm_serial_start(&serial_cfg) != 0) {
        fprintf(stderr,
            "Warning: could not open serial port '%s'. "
            "Running in demo mode (no live data).\n",
            g_serial_port);
    }

    /* --- Periodic LVGL timers --- */
    lv_timer_create(stat_refresh_timer_cb, 100,  NULL);  /* 10 Hz */
    lv_timer_create(evt_poll_timer_cb,     200,  NULL);  /*  5 Hz */

    /* --- Main loop --- */
    while (1) {
        /*
         * lv_timer_handler() processes all LVGL timers, animations, and
         * display refresh.  SDL events are pumped internally by the SDL
         * display driver when LV_USE_SDL is enabled.
         *
         * We sleep for 5 ms to yield the CPU; the SDL driver signals
         * LVGL when input events arrive so there is no latency penalty.
         */
        lv_timer_handler();
        SDL_Delay(5);
    }

    edm_serial_stop();
    return 0;
}
