#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_OSX\\edm_protocol.h"
/**
 * edm_protocol.h
 *
 * Shared data structures and constants for the ArduinoEDM panel serial
 * protocol. Matches the definitions in Panel Serial Protocol Spec.md.
 */

#ifndef EDM_PROTOCOL_H
#define EDM_PROTOCOL_H

#include <stdint.h>
#include <stdbool.h>

/* -------------------------------------------------------------------------
 * Constants
 * ---------------------------------------------------------------------- */

#define EDM_BAUD            115200
#define EDM_MAX_LINE        192     /* max line length per protocol spec   */
#define EDM_HB_INTERVAL_MS  500     /* heartbeat period                    */
#define EDM_LINK_TIMEOUT_MS 2000    /* STAT silence → LINK_LOST            */
#define EDM_EVT_RINGBUF_LEN 64      /* max queued EVT frames               */
#define EDM_CMD_QUEUE_LEN   32      /* max queued outbound CMD lines       */

/* -------------------------------------------------------------------------
 * Gap state
 * ---------------------------------------------------------------------- */

typedef enum {
    GAP_OPEN  = 0,
    GAP_SPARK = 1,
    GAP_SHORT = 2
} edm_gap_state_t;

static inline const char *edm_gap_state_str(edm_gap_state_t s) {
    switch (s) {
        case GAP_SPARK: return "SPARK";
        case GAP_SHORT: return "SHORT";
        default:        return "OPEN";
    }
}

/* -------------------------------------------------------------------------
 * Event severity
 * ---------------------------------------------------------------------- */

typedef enum {
    SEV_INFO  = 0,
    SEV_WARN  = 1,
    SEV_FAULT = 2
} edm_severity_t;

static inline const char *edm_severity_str(edm_severity_t s) {
    switch (s) {
        case SEV_WARN:  return "WARN";
        case SEV_FAULT: return "FAULT";
        default:        return "INFO";
    }
}

/* -------------------------------------------------------------------------
 * Connection state
 * ---------------------------------------------------------------------- */

typedef enum {
    CONN_DISCONNECTED = 0,  /* serial port not open          */
    CONN_ONLINE       = 1,  /* receiving STAT frames         */
    CONN_LINK_LOST    = 2   /* port open but STAT went silent */
} edm_conn_t;

/* -------------------------------------------------------------------------
 * STAT frame  (matches firmware output)
 *
 * STAT,ts_ms,pos_mm,target_mm,cmd_sps,gap_state,gap_signal,
 *      hx_abs,lim_l,lim_u,alarm,locked,fault,sim,cycle_done
 * ---------------------------------------------------------------------- */

typedef struct {
    uint32_t        ts_ms;
    float           pos_mm;
    float           target_mm;
    float           cmd_sps;
    edm_gap_state_t gap_state;
    int             gap_signal;
    int             hx_abs;
    bool            lim_l;
    bool            lim_u;
    bool            alarm;
    bool            locked;
    bool            fault;
    bool            sim;
    bool            cycle_done;
    bool            valid;          /* set once a STAT has been received */
    uint64_t        rx_time_ms;     /* local monotonic time of last STAT */
} edm_stat_t;

/* -------------------------------------------------------------------------
 * EVT frame
 *
 * EVT,ts_ms,code,severity,message[,crc]
 * ---------------------------------------------------------------------- */

typedef struct {
    uint32_t       ts_ms;
    char           code[32];
    edm_severity_t severity;
    char           message[128];
} edm_evt_t;

#endif /* EDM_PROTOCOL_H */
