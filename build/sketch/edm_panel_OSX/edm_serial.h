#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_OSX\\edm_serial.h"
/**
 * edm_serial.h
 *
 * Serial I/O layer for the ArduinoEDM panel application.
 * Runs a background POSIX thread that:
 *   - reads and parses STAT / EVT / ACK / ERR lines
 *   - writes queued CMD lines
 *   - sends HB heartbeat every 500 ms
 *
 * All public functions are thread-safe. LVGL UI code should never call
 * these from the LVGL draw thread — read shared state with the getters
 * instead, using the periodic LVGL timer approach shown in main.c.
 */

#ifndef EDM_SERIAL_H
#define EDM_SERIAL_H

#include "edm_protocol.h"
#include <stdbool.h>
#include <stdint.h>

/* -------------------------------------------------------------------------
 * Initialisation
 * ---------------------------------------------------------------------- */

typedef struct {
    const char *port;       /* e.g. "/dev/ttyACM0"  */
    int         baud;       /* 115200               */
} edm_serial_cfg_t;

/**
 * Open the serial port and start the background I/O thread.
 * Returns 0 on success, -1 on failure (port not found / permission error).
 */
int  edm_serial_start(const edm_serial_cfg_t *cfg);

/** Stop the background thread and close the port. */
void edm_serial_stop(void);

/* -------------------------------------------------------------------------
 * Thread-safe state accessors  (safe to call from LVGL timer callbacks)
 * ---------------------------------------------------------------------- */

/** Copy the latest STAT snapshot into *out. */
void       edm_serial_get_stat(edm_stat_t *out);

/** Return current connection state. */
edm_conn_t edm_serial_conn_state(void);

/**
 * Pop the oldest queued EVT from the ring buffer.
 * Returns true and fills *out if an event was pending; false if empty.
 */
bool edm_serial_pop_event(edm_evt_t *out);

/* -------------------------------------------------------------------------
 * Outbound commands
 * ---------------------------------------------------------------------- */

/**
 * Format and queue a CMD line:
 *   CMD,<id>,<op>,<args>\n
 *
 * op   — operation token, e.g. "STOP", "HOME", "MOVE"
 * args — comma-separated arg string, or NULL / "" for no args
 *
 * Returns the cmd_id used (>0) for ACK/ERR correlation, or -1 if the
 * queue is full.
 */
int edm_serial_send_cmd(const char *op, const char *args);

#endif /* EDM_SERIAL_H */
