#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_OSX\\edm_serial.c"
/**
 * edm_serial.c
 *
 * Background serial I/O thread for the ArduinoEDM panel.
 * Handles STAT parsing, CMD queuing, heartbeat, and connection supervision.
 */

#include "edm_serial.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <pthread.h>
#include <time.h>

/* -------------------------------------------------------------------------
 * Helpers
 * ---------------------------------------------------------------------- */

static uint64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

/* -------------------------------------------------------------------------
 * Shared state  (mutex-protected)
 * ---------------------------------------------------------------------- */

static pthread_mutex_t g_stat_mtx  = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_evt_mtx   = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_cmd_mtx   = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_conn_mtx  = PTHREAD_MUTEX_INITIALIZER;

static edm_stat_t  g_stat;
static edm_conn_t  g_conn = CONN_DISCONNECTED;

/* EVT ring buffer */
static edm_evt_t   g_evt_ring[EDM_EVT_RINGBUF_LEN];
static int         g_evt_head = 0;   /* next write position */
static int         g_evt_tail = 0;   /* next read  position */
static int         g_evt_count = 0;

/* CMD queue */
typedef struct {
    char line[EDM_MAX_LINE + 2];     /* formatted CMD line incl. '\n' */
} cmd_entry_t;

static cmd_entry_t g_cmd_queue[EDM_CMD_QUEUE_LEN];
static int         g_cmd_head  = 0;
static int         g_cmd_tail  = 0;
static int         g_cmd_count = 0;
static int         g_cmd_id    = 1;  /* incrementing command ID */

/* Thread control */
static volatile int g_running = 0;
static pthread_t    g_thread;

/* -------------------------------------------------------------------------
 * EVT ring buffer  (internal use, must hold g_evt_mtx)
 * ---------------------------------------------------------------------- */

static void push_event_locked(const edm_evt_t *e)
{
    if (g_evt_count == EDM_EVT_RINGBUF_LEN) {
        /* Overwrite oldest */
        g_evt_tail = (g_evt_tail + 1) % EDM_EVT_RINGBUF_LEN;
        g_evt_count--;
    }
    g_evt_ring[g_evt_head] = *e;
    g_evt_head = (g_evt_head + 1) % EDM_EVT_RINGBUF_LEN;
    g_evt_count++;
}

/* -------------------------------------------------------------------------
 * Line parsers
 * ---------------------------------------------------------------------- */

static void parse_stat(const char *line)
{
    edm_stat_t s;
    memset(&s, 0, sizeof(s));

    char gap_str[16] = {0};
    int  lim_l, lim_u, alarm, locked, fault, sim, cycle_done;

    /* STAT,ts_ms,pos_mm,target_mm,cmd_sps,gap_state,gap_signal,hx_abs,
     *      lim_l,lim_u,alarm,locked,fault,sim,cycle_done */
    int n = sscanf(line,
        "STAT,%u,%f,%f,%f,%15[^,],%d,%d,%d,%d,%d,%d,%d,%d,%d",
        &s.ts_ms, &s.pos_mm, &s.target_mm, &s.cmd_sps,
        gap_str, &s.gap_signal, &s.hx_abs,
        &lim_l, &lim_u, &alarm, &locked, &fault, &sim, &cycle_done);

    if (n < 14)
        return;

    if      (strncmp(gap_str, "SPARK", 5) == 0) s.gap_state = GAP_SPARK;
    else if (strncmp(gap_str, "SHORT", 5) == 0) s.gap_state = GAP_SHORT;
    else                                          s.gap_state = GAP_OPEN;

    s.lim_l      = (bool)lim_l;
    s.lim_u      = (bool)lim_u;
    s.alarm      = (bool)alarm;
    s.locked     = (bool)locked;
    s.fault      = (bool)fault;
    s.sim        = (bool)sim;
    s.cycle_done = (bool)cycle_done;
    s.valid      = true;
    s.rx_time_ms = mono_ms();

    pthread_mutex_lock(&g_stat_mtx);
    g_stat = s;
    pthread_mutex_unlock(&g_stat_mtx);

    /* Update connection state */
    pthread_mutex_lock(&g_conn_mtx);
    g_conn = CONN_ONLINE;
    pthread_mutex_unlock(&g_conn_mtx);
}

static void parse_evt(const char *line)
{
    edm_evt_t e;
    memset(&e, 0, sizeof(e));

    char sev_str[16] = {0};

    /* EVT,ts_ms,code,severity,message[,crc] */
    int n = sscanf(line, "EVT,%u,%31[^,],%15[^,],%127[^,\n]",
                   &e.ts_ms, e.code, sev_str, e.message);
    if (n < 4)
        return;

    if      (strncmp(sev_str, "FAULT", 5) == 0) e.severity = SEV_FAULT;
    else if (strncmp(sev_str, "WARN",  4) == 0)  e.severity = SEV_WARN;
    else                                           e.severity = SEV_INFO;

    pthread_mutex_lock(&g_evt_mtx);
    push_event_locked(&e);
    pthread_mutex_unlock(&g_evt_mtx);
}

static void process_line(const char *line)
{
    if (strncmp(line, "STAT,", 5) == 0) {
        parse_stat(line);
    } else if (strncmp(line, "EVT,",  4) == 0) {
        parse_evt(line);
    }
    /* ACK / ERR / RSP could be matched here for future use */
}

/* -------------------------------------------------------------------------
 * Serial port
 * ---------------------------------------------------------------------- */

static int serial_open(const char *port, int baud)
{
    int fd = open(port, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        perror("serial_open: open");
        return -1;
    }

    struct termios tty;
    if (tcgetattr(fd, &tty) < 0) {
        perror("serial_open: tcgetattr");
        close(fd);
        return -1;
    }

    speed_t speed;
    switch (baud) {
        case 115200: speed = B115200; break;
        case 57600:  speed = B57600;  break;
        default:     speed = B115200; break;
    }
    cfsetospeed(&tty, speed);
    cfsetispeed(&tty, speed);

    /* 8N1, raw mode */
    tty.c_cflag  = (tty.c_cflag & ~CSIZE) | CS8;
    tty.c_cflag &= ~(PARENB | CSTOPB | CRTSCTS);
    tty.c_cflag |= CLOCAL | CREAD;
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | ICRNL | INLCR | IGNCR);
    tty.c_oflag &= ~OPOST;
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 1;    /* 100 ms read timeout */

    if (tcsetattr(fd, TCSANOW, &tty) < 0) {
        perror("serial_open: tcsetattr");
        close(fd);
        return -1;
    }

    return fd;
}

/* -------------------------------------------------------------------------
 * Background I/O thread
 * ---------------------------------------------------------------------- */

static void *serial_thread(void *arg)
{
    const edm_serial_cfg_t *cfg = (const edm_serial_cfg_t *)arg;

    int fd = serial_open(cfg->port, cfg->baud);
    if (fd < 0) {
        fprintf(stderr, "serial_thread: cannot open %s\n", cfg->port);
        return NULL;
    }

    /* Flush any stale data */
    tcflush(fd, TCIOFLUSH);

    char     linebuf[EDM_MAX_LINE + 4];
    int      linelen     = 0;
    uint64_t last_hb_ms  = 0;
    uint64_t last_stat_ms = mono_ms();

    while (g_running) {
        /* --- Read available bytes --- */
        char chunk[128];
        ssize_t nr = read(fd, chunk, sizeof(chunk));
        if (nr > 0) {
            for (ssize_t i = 0; i < nr; i++) {
                char c = chunk[i];
                if (c == '\n' || c == '\r') {
                    if (linelen > 0) {
                        linebuf[linelen] = '\0';
                        process_line(linebuf);
                        if (strncmp(linebuf, "STAT,", 5) == 0)
                            last_stat_ms = mono_ms();
                        linelen = 0;
                    }
                } else if (linelen < EDM_MAX_LINE) {
                    linebuf[linelen++] = c;
                }
            }
        } else if (nr < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            /* Port disconnected */
            fprintf(stderr, "serial_thread: read error (%s)\n", strerror(errno));
            break;
        }

        /* --- Write queued CMD lines --- */
        pthread_mutex_lock(&g_cmd_mtx);
        while (g_cmd_count > 0) {
            cmd_entry_t *e = &g_cmd_queue[g_cmd_tail];
            ssize_t len    = (ssize_t)strlen(e->line);
            write(fd, e->line, (size_t)len);
            g_cmd_tail  = (g_cmd_tail + 1) % EDM_CMD_QUEUE_LEN;
            g_cmd_count--;
        }
        pthread_mutex_unlock(&g_cmd_mtx);

        /* --- Heartbeat --- */
        uint64_t now = mono_ms();
        if (now - last_hb_ms >= EDM_HB_INTERVAL_MS) {
            char hb[32];
            snprintf(hb, sizeof(hb), "HB,%llu\n", (unsigned long long)now);
            write(fd, hb, strlen(hb));
            last_hb_ms = now;
        }

        /* --- Link-lost supervision --- */
        if (now - last_stat_ms > EDM_LINK_TIMEOUT_MS) {
            pthread_mutex_lock(&g_conn_mtx);
            if (g_conn == CONN_ONLINE)
                g_conn = CONN_LINK_LOST;
            pthread_mutex_unlock(&g_conn_mtx);
        }

        usleep(10000);   /* 10 ms sleep to avoid busy-wait */
    }

    close(fd);

    pthread_mutex_lock(&g_conn_mtx);
    g_conn = CONN_DISCONNECTED;
    pthread_mutex_unlock(&g_conn_mtx);

    return NULL;
}

/* -------------------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------------- */

int edm_serial_start(const edm_serial_cfg_t *cfg)
{
    memset(&g_stat, 0, sizeof(g_stat));
    g_evt_head = g_evt_tail = g_evt_count = 0;
    g_cmd_head = g_cmd_tail = g_cmd_count = 0;
    g_cmd_id   = 1;
    g_conn     = CONN_DISCONNECTED;
    g_running  = 1;

    if (pthread_create(&g_thread, NULL, serial_thread, (void *)cfg) != 0) {
        g_running = 0;
        return -1;
    }
    return 0;
}

void edm_serial_stop(void)
{
    g_running = 0;
    pthread_join(g_thread, NULL);
}

void edm_serial_get_stat(edm_stat_t *out)
{
    pthread_mutex_lock(&g_stat_mtx);
    *out = g_stat;
    pthread_mutex_unlock(&g_stat_mtx);
}

edm_conn_t edm_serial_conn_state(void)
{
    edm_conn_t c;
    pthread_mutex_lock(&g_conn_mtx);
    c = g_conn;
    pthread_mutex_unlock(&g_conn_mtx);
    return c;
}

bool edm_serial_pop_event(edm_evt_t *out)
{
    bool got = false;
    pthread_mutex_lock(&g_evt_mtx);
    if (g_evt_count > 0) {
        *out       = g_evt_ring[g_evt_tail];
        g_evt_tail = (g_evt_tail + 1) % EDM_EVT_RINGBUF_LEN;
        g_evt_count--;
        got = true;
    }
    pthread_mutex_unlock(&g_evt_mtx);
    return got;
}

int edm_serial_send_cmd(const char *op, const char *args)
{
    if (!op || !*op)
        return -1;

    pthread_mutex_lock(&g_cmd_mtx);
    if (g_cmd_count >= EDM_CMD_QUEUE_LEN) {
        pthread_mutex_unlock(&g_cmd_mtx);
        return -1;
    }

    int id = g_cmd_id++;
    cmd_entry_t *e = &g_cmd_queue[g_cmd_head];

    if (args && *args)
        snprintf(e->line, sizeof(e->line), "CMD,%d,%s,%s\n", id, op, args);
    else
        snprintf(e->line, sizeof(e->line), "CMD,%d,%s\n", id, op);

    g_cmd_head  = (g_cmd_head + 1) % EDM_CMD_QUEUE_LEN;
    g_cmd_count++;

    pthread_mutex_unlock(&g_cmd_mtx);
    return id;
}
