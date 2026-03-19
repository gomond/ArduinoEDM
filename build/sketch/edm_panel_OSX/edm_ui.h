#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_OSX\\edm_ui.h"
/**
 * edm_ui.h — LVGL UI public interface for EDM Panel
 */

#ifndef EDM_UI_H
#define EDM_UI_H

#include "edm_protocol.h"

/**
 * Build the complete UI on the active LVGL screen.
 * Call once, after lv_init() and the display has been created.
 *
 * @param scr_w  screen width  in pixels
 * @param scr_h  screen height in pixels
 */
void ui_build(int scr_w, int scr_h);

/**
 * Update all live telemetry widgets from the latest STAT snapshot.
 * Called at ~10 Hz from a LVGL timer — safe to call from the LVGL thread.
 */
void ui_update_stat(const edm_stat_t *stat);

/**
 * Update the connection-status indicator in the top bar.
 * Called at ~10 Hz alongside ui_update_stat().
 */
void ui_set_conn(edm_conn_t state);

/**
 * Append an EVT to the Alarms screen event table.
 * Called from the LVGL timer after popping from the EVT ring buffer.
 */
void ui_add_event(const edm_evt_t *evt);

#endif /* EDM_UI_H */
