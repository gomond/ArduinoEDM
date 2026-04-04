/**
 * edm_ui.c — LVGL UI implementation for EDM Panel
 *
 * Layout (1280 × 800 target, scales with window size):
 *
 *  ┌─────────────────────────────────────────────────────────┐
 *  │  TOP BAR   [state pill]  [pos / gap]  [conn / time]  60px│
 *  ├─────────────────────────────────────────────────────────┤
 *  │  TABVIEW  ┌─Run─┬─Setup─┬─Alarms─┬─Service─┐           │
 *  │           │                                  │  (fills)  │
 *  │           │  left: controls  right: telem   │           │
 *  │           └──────────────────────────────────┘           │
 *  ├─────────────────────────────────────────────────────────┤
 *  │  BOTTOM BAR    [■ E-STOP]  [↺ RESET]  [⌂ HOME]       80px│
 *  └─────────────────────────────────────────────────────────┘
 *
 * Screens:  Run | Setup | Alarms | Service
 */

#include "edm_ui.h"
#include "edm_transport.h"

#include "lvgl.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---------------------------------------------------------------------------
 * Colour palette
 * ------------------------------------------------------------------------ */

#define C_BG        0x1A1A2E   /* very dark blue — background              */
#define C_BAR       0x16213E   /* slightly lighter — top/bottom bars       */
#define C_CARD      0x0F3460   /* telemetry card background                */
#define C_ACCENT    0x00D4AA   /* cyan-green — highlights                  */
#define C_GREEN     0x2ECC71   /* ready / running                          */
#define C_AMBER     0xF39C12   /* warning / locked                         */
#define C_RED       0xE74C3C   /* fault / stop                             */
#define C_BLUE      0x3498DB   /* info / navigation                        */
#define C_TEXT      0xF0F0F0   /* primary text                             */
#define C_MUTED     0x95A5A6   /* secondary text                           */

#define COL(hex)    lv_color_hex(hex)

/* ---------------------------------------------------------------------------
 * Dimensions
 * ------------------------------------------------------------------------ */

#define TOP_H       60
#define BOT_H       80
#define TAB_BAR_H   50
#define BTN_H       56         /* minimum touch target height              */

/* ---------------------------------------------------------------------------
 * Globals — handles needed by update functions
 * ------------------------------------------------------------------------ */

/* Top bar */
static lv_obj_t *g_state_pill;
static lv_obj_t *g_top_pos_label;
static lv_obj_t *g_top_gap_label;
static lv_obj_t *g_conn_label;
static lv_obj_t *g_clock_label;

/* Run screen — telemetry */
static lv_obj_t *g_val_pos;
static lv_obj_t *g_val_target;
static lv_obj_t *g_val_sps;
static lv_obj_t *g_val_gap_state;
static lv_obj_t *g_val_gap_sig;
static lv_obj_t *g_val_hx;

/* Run screen — LEDs */
static lv_obj_t *g_led_lim_l;
static lv_obj_t *g_led_lim_u;
static lv_obj_t *g_led_alarm;
static lv_obj_t *g_led_fault;
static lv_obj_t *g_led_locked;
static lv_obj_t *g_led_sim;

/* Run screen — controls */
static lv_obj_t *g_sw_start;
static lv_obj_t *g_sw_sim;
static lv_obj_t *g_sw_cycle;

/* Run screen — gap chart */
static lv_obj_t        *g_chart;
static lv_chart_series_t *g_chart_ser;

/* Alarms screen */
static lv_obj_t *g_evt_table;
static int       g_evt_row = 0;

/* Service screen */
static lv_obj_t *g_svc_info;
static lv_obj_t *g_svc_cmd_ta;
static lv_obj_t *g_svc_log;
static lv_obj_t *g_svc_uart_ta;
static lv_obj_t *g_svc_tx_ta;
static lv_obj_t *g_svc_rx_ta;
static lv_obj_t *g_svc_baud_ta;
static lv_obj_t *g_svc_uart_status;
static lv_obj_t *g_popup_kb;

/* Clock update timer */
static lv_timer_t *g_clock_timer;

static void refresh_service_info(void)
{
    if (!g_svc_info) {
        return;
    }

    edm_transport_cfg_t cfg;
    edm_transport_get_config(&cfg);

    const char *conn_str = "Disconnected";
    edm_conn_t c = edm_transport_conn_state();
    if (c == CONN_ONLINE) {
        conn_str = "Online";
    } else if (c == CONN_LINK_LOST) {
        conn_str = "Link Lost";
    }

    if (cfg.use_usb_host) {
        lv_label_set_text_fmt(g_svc_info,
            "Protocol: ArduinoEDM Panel v1\n"
            "Link:     USB1 Host CDC\n"
            "VID/PID:  %04X / %04X (0=ANY)\n"
            "IF:       %u\n"
            "Status:   %s",
            (unsigned)cfg.usb_vid, (unsigned)cfg.usb_pid, (unsigned)cfg.usb_interface_idx, conn_str);
    } else {
        lv_label_set_text_fmt(g_svc_info,
            "Protocol: ArduinoEDM Panel v1\n"
            "Link:     UART\n"
            "UART:     %d\n"
            "TX/RX:    %d / %d\n"
            "Baud:     %d\n"
            "Status:   %s",
            (int)cfg.uart_num, cfg.tx_pin, cfg.rx_pin, cfg.baud, conn_str);
    }
}

/* Jog state */
static lv_timer_t *g_jog_timer = NULL;
static float       g_jog_dir   = 0.0f;

/* ---------------------------------------------------------------------------
 * Helper: style presets
 * ------------------------------------------------------------------------ */

static void style_card(lv_obj_t *obj)
{
    lv_obj_set_style_bg_color(obj,   COL(C_CARD),  0);
    lv_obj_set_style_bg_opa(obj,     LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 0,           0);
    lv_obj_set_style_radius(obj,     8,             0);
    lv_obj_set_style_pad_all(obj,    8,             0);
}

static void style_label_small(lv_obj_t *lbl)
{
    lv_obj_set_style_text_color(lbl, COL(C_MUTED),           0);
    lv_obj_set_style_text_font(lbl,  &lv_font_montserrat_14, 0);
}

static void style_label_value(lv_obj_t *lbl)
{
    lv_obj_set_style_text_color(lbl, COL(C_ACCENT),          0);
    lv_obj_set_style_text_font(lbl,  &lv_font_montserrat_20, 0);
}

static void style_btn(lv_obj_t *btn, uint32_t color)
{
    lv_obj_set_style_bg_color(btn,   COL(color),   0);
    lv_obj_set_style_radius(btn,     8,             0);
    lv_obj_set_style_border_width(btn, 0,           0);
    lv_obj_set_height(btn, BTN_H);
}

/* ---------------------------------------------------------------------------
 * Text input helpers
 * ------------------------------------------------------------------------ */

static void hide_popup_keyboard(void)
{
    if (!g_popup_kb) {
        return;
    }

    lv_keyboard_set_textarea(g_popup_kb, NULL);
    lv_obj_add_flag(g_popup_kb, LV_OBJ_FLAG_HIDDEN);
}

static void popup_keyboard_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        hide_popup_keyboard();
    }
}

static void textarea_keyboard_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *ta = lv_event_get_target(e);

    if (!g_popup_kb) {
        return;
    }

    if (code == LV_EVENT_FOCUSED || code == LV_EVENT_CLICKED) {
        lv_keyboard_mode_t mode = (lv_keyboard_mode_t)(uintptr_t)lv_event_get_user_data(e);
        lv_keyboard_set_mode(g_popup_kb, mode);
        lv_keyboard_set_textarea(g_popup_kb, ta);
        lv_obj_remove_flag(g_popup_kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_popup_kb);
        lv_obj_scroll_to_view_recursive(ta, LV_ANIM_OFF);
    } else if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        hide_popup_keyboard();
    }
}

static void enable_text_input(lv_obj_t *ta, lv_keyboard_mode_t mode)
{
    lv_obj_add_event_cb(ta, textarea_keyboard_event_cb, LV_EVENT_ALL, (void *)(uintptr_t)mode);
}

/* ---------------------------------------------------------------------------
 * Telemetry card helper: returns the value label
 * ------------------------------------------------------------------------ */

static lv_obj_t *make_telem_card(lv_obj_t *parent,
                                  const char *title,
                                  const char *initial)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    style_card(card);
    lv_obj_set_style_pad_top(card,    4, 0);
    lv_obj_set_style_pad_bottom(card, 4, 0);

    lv_obj_t *lbl = lv_label_create(card);
    lv_label_set_text(lbl, title);
    style_label_small(lbl);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *val = lv_label_create(card);
    lv_label_set_text(val, initial);
    style_label_value(val);
    lv_obj_align(val, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    return val;
}

/* ---------------------------------------------------------------------------
 * LED indicator helper
 * ------------------------------------------------------------------------ */

static lv_obj_t *make_led_indicator(lv_obj_t *parent, const char *label_text,
                                     uint32_t on_color)
{
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_set_size(cont, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cont, 0, 0);
    lv_obj_set_style_pad_all(cont, 2, 0);
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *led = lv_led_create(cont);
    lv_obj_set_size(led, 16, 16);
    lv_led_set_color(led, COL(on_color));
    lv_led_off(led);

    lv_obj_t *lbl = lv_label_create(cont);
    lv_label_set_text(lbl, label_text);
    style_label_small(lbl);
    lv_obj_set_style_pad_left(lbl, 4, 0);

    return led;
}

/* ---------------------------------------------------------------------------
 * Jog timer callback — fires every 200 ms while button is held
 * ------------------------------------------------------------------------ */

static void jog_timer_cb(lv_timer_t *t)
{
    (void)t;
    char arg[16];
    snprintf(arg, sizeof(arg), "%.2f", g_jog_dir * 0.1f);
    edm_transport_send_cmd("JOG", arg);
}

static void jog_btn_event_cb(lv_event_t *e)
{
    float dir = *(float *)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        g_jog_dir = dir;
        /* Send first increment immediately, then repeat */
        char arg[16];
        snprintf(arg, sizeof(arg), "%.2f", dir * 0.1f);
        edm_transport_send_cmd("JOG", arg);
        if (!g_jog_timer)
            g_jog_timer = lv_timer_create(jog_timer_cb, 200, NULL);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_jog_timer) {
            lv_timer_delete(g_jog_timer);
            g_jog_timer = NULL;
        }
        edm_transport_send_cmd("STOP", NULL);
    }
}

/* Static direction values so the pointer in user_data stays valid */
static float g_jog_up_dir   =  1.0f;
static float g_jog_down_dir = -1.0f;

/* ---------------------------------------------------------------------------
 * Run screen — command button callbacks
 * ------------------------------------------------------------------------ */

static void stop_cb(lv_event_t *e)
{
    (void)e;
    edm_transport_send_cmd("STOP", NULL);
}

static void home_cb(lv_event_t *e)
{
    (void)e;
    edm_transport_send_cmd("HOME", NULL);
}

static void reset_cb(lv_event_t *e)
{
    (void)e;
    edm_transport_send_cmd("RESET", NULL);
}

static void tare_cb(lv_event_t *e)
{
    (void)e;
    edm_transport_send_cmd("TARE", NULL);
}

static void start_sw_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    edm_transport_send_cmd("SIM", on ? "1" : "0");
    /* Real 'start EDM' would map to your firmware's cycle-start mechanism */
}

static void sim_sw_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    edm_transport_send_cmd("SIM", on ? "1" : "0");
}

static void cycle_sw_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    edm_transport_send_cmd("CYCLE_DONE", on ? "1" : "0");
}

/* ---------------------------------------------------------------------------
 * Service screen — manual command console
 * ------------------------------------------------------------------------ */

static void svc_send_cb(lv_event_t *e)
{
    (void)e;
    const char *txt = lv_textarea_get_text(g_svc_cmd_ta);
    if (!txt || !*txt) return;

    /* Find the comma between op and args (CMD,id,OP,ARGS format) */
    /* Simple approach: treat as raw op,args pair */
    char buf[EDM_MAX_LINE];
    strncpy(buf, txt, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char *comma = strchr(buf, ',');
    if (comma) {
        *comma = '\0';
        edm_transport_send_cmd(buf, comma + 1);
    } else {
        edm_transport_send_cmd(buf, NULL);
    }

    /* Echo to log */
    char log_line[EDM_MAX_LINE + 32];
    snprintf(log_line, sizeof(log_line), "> %s\n", txt);
    lv_textarea_add_text(g_svc_log, log_line);

    lv_textarea_set_text(g_svc_cmd_ta, "");
}

static void svc_uart_apply_cb(lv_event_t *e)
{
    (void)e;

    edm_transport_cfg_t cfg;
    edm_transport_get_config(&cfg);

    if (cfg.use_usb_host) {
        lv_label_set_text(g_svc_uart_status, "USB host mode active; UART apply disabled");
        lv_obj_set_style_text_color(g_svc_uart_status, COL(C_MUTED), 0);
        return;
    }

    cfg.tx_pin = atoi(lv_textarea_get_text(g_svc_tx_ta));
    cfg.rx_pin = atoi(lv_textarea_get_text(g_svc_rx_ta));
    cfg.baud = atoi(lv_textarea_get_text(g_svc_baud_ta));

    if (cfg.baud <= 0) {
        lv_label_set_text(g_svc_uart_status, "Invalid baud value");
        lv_obj_set_style_text_color(g_svc_uart_status, COL(C_RED), 0);
        return;
    }

    if (cfg.tx_pin < 0 || cfg.rx_pin < 0 || cfg.tx_pin == cfg.rx_pin) {
        lv_label_set_text(g_svc_uart_status, "Invalid TX/RX pins");
        lv_obj_set_style_text_color(g_svc_uart_status, COL(C_RED), 0);
        return;
    }

    /* These pins are used by LCD backlight on supported board variants. */
    if (cfg.tx_pin == 23 || cfg.rx_pin == 23 || cfg.tx_pin == 26 || cfg.rx_pin == 26) {
        lv_label_set_text(g_svc_uart_status, "TX/RX cannot use GPIO23/GPIO26 (LCD backlight)");
        lv_obj_set_style_text_color(g_svc_uart_status, COL(C_RED), 0);
        return;
    }

    esp_err_t err = edm_transport_reconfigure(&cfg);
    if (err == ESP_OK) {
        lv_label_set_text(g_svc_uart_status, "UART settings applied");
        lv_obj_set_style_text_color(g_svc_uart_status, COL(C_GREEN), 0);
        refresh_service_info();
    } else {
        lv_label_set_text_fmt(g_svc_uart_status, "Apply failed: 0x%x", (unsigned int)err);
        lv_obj_set_style_text_color(g_svc_uart_status, COL(C_RED), 0);
    }
}

/* ---------------------------------------------------------------------------
 * Clock update
 * ------------------------------------------------------------------------ */

static void clock_timer_cb(lv_timer_t *t)
{
    (void)t;
    time_t   now = time(NULL);
    struct tm tm_buf;
    localtime_r(&now, &tm_buf);
    char buf[16];
    strftime(buf, sizeof(buf), "%H:%M:%S", &tm_buf);
    lv_label_set_text(g_clock_label, buf);
}

/* ---------------------------------------------------------------------------
 * Screen builders
 * ------------------------------------------------------------------------ */

static void build_run_screen(lv_obj_t *tab)
{
    lv_obj_set_style_bg_color(tab, COL(C_BG), 0);
    lv_obj_set_style_pad_all(tab, 8, 0);

    /* Two-column flex row */
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tab, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* ---- LEFT COLUMN: controls + LEDs ---- */
    lv_obj_t *left = lv_obj_create(tab);
    lv_obj_set_size(left, LV_PCT(42), LV_PCT(100));
    lv_obj_set_style_bg_color(left, COL(C_BG), 0);
    lv_obj_set_style_border_width(left, 0, 0);
    lv_obj_set_style_pad_all(left, 4, 0);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* -- Start EDM switch -- */
    {
        lv_obj_t *row = lv_obj_create(left);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, BTN_H);
        lv_obj_set_style_bg_color(row, COL(C_CARD), 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 8, 0);
        lv_obj_set_style_pad_ver(row, 8, 0);
        lv_obj_set_style_pad_hor(row, 12, 0);

        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, "Start EDM");
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(lbl, COL(C_TEXT), 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 0, 0);

        g_sw_start = lv_switch_create(row);
        lv_obj_align(g_sw_start, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(g_sw_start, start_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

        lv_obj_set_style_bg_color(g_sw_start, COL(C_GREEN),
                                  LV_PART_INDICATOR | LV_STATE_CHECKED);
    }

    /* -- Sim / CycleDone row -- */
    {
        lv_obj_t *row = lv_obj_create(left);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 4, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        /* Sim toggle */
        lv_obj_t *sc = lv_obj_create(row);
        lv_obj_set_size(sc, LV_PCT(48), BTN_H);
        style_card(sc);
        lv_obj_t *sl = lv_label_create(sc);
        lv_label_set_text(sl, "Sim");
        style_label_small(sl);
        lv_obj_align(sl, LV_ALIGN_LEFT_MID, 0, 0);
        g_sw_sim = lv_switch_create(sc);
        lv_obj_align(g_sw_sim, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(g_sw_sim, sim_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

        /* Cycle done toggle */
        lv_obj_t *cc = lv_obj_create(row);
        lv_obj_set_size(cc, LV_PCT(48), BTN_H);
        style_card(cc);
        lv_obj_t *cl = lv_label_create(cc);
        lv_label_set_text(cl, "Cycle Done");
        style_label_small(cl);
        lv_obj_align(cl, LV_ALIGN_LEFT_MID, 0, 0);
        g_sw_cycle = lv_switch_create(cc);
        lv_obj_align(g_sw_cycle, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(g_sw_cycle, cycle_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }

    /* -- Jog controls -- */
    {
        lv_obj_t *jog = lv_obj_create(left);
        lv_obj_set_width(jog, LV_PCT(100));
        lv_obj_set_height(jog, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(jog, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(jog, 0, 0);
        lv_obj_set_style_pad_all(jog, 4, 0);
        lv_obj_set_flex_flow(jog, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(jog, LV_FLEX_ALIGN_SPACE_EVENLY,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *btn_up = lv_button_create(jog);
        lv_obj_set_size(btn_up, LV_PCT(46), BTN_H + 10);
        style_btn(btn_up, C_BLUE);
        lv_obj_t *lu = lv_label_create(btn_up);
        lv_label_set_text(lu, LV_SYMBOL_UP "  Jog Up");
        lv_obj_set_style_text_font(lu, &lv_font_montserrat_16, 0);
        lv_obj_center(lu);
        lv_obj_add_event_cb(btn_up, jog_btn_event_cb,
                            LV_EVENT_ALL, &g_jog_up_dir);

        lv_obj_t *btn_dn = lv_button_create(jog);
        lv_obj_set_size(btn_dn, LV_PCT(46), BTN_H + 10);
        style_btn(btn_dn, C_BLUE);
        lv_obj_t *ld = lv_label_create(btn_dn);
        lv_label_set_text(ld, LV_SYMBOL_DOWN "  Jog Down");
        lv_obj_set_style_text_font(ld, &lv_font_montserrat_16, 0);
        lv_obj_center(ld);
        lv_obj_add_event_cb(btn_dn, jog_btn_event_cb,
                            LV_EVENT_ALL, &g_jog_down_dir);
    }

    /* -- Tare button -- */
    {
        lv_obj_t *btn = lv_button_create(left);
        lv_obj_set_size(btn, LV_PCT(100), BTN_H);
        style_btn(btn, C_CARD);
        lv_obj_set_style_border_color(btn, COL(C_ACCENT), 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, "Tare HX711");
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
        lv_obj_center(lbl);
        lv_obj_add_event_cb(btn, tare_cb, LV_EVENT_CLICKED, NULL);
    }

    /* -- LED indicators -- */
    {
        lv_obj_t *led_row = lv_obj_create(left);
        lv_obj_set_width(led_row, LV_PCT(100));
        lv_obj_set_height(led_row, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(led_row, COL(C_CARD), 0);
        lv_obj_set_style_border_width(led_row, 0, 0);
        lv_obj_set_style_radius(led_row, 8, 0);
        lv_obj_set_style_pad_all(led_row, 8, 0);
        lv_obj_set_flex_flow(led_row, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(led_row, LV_FLEX_ALIGN_SPACE_EVENLY,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        g_led_lim_l  = make_led_indicator(led_row, "Lim L",  C_AMBER);
        g_led_lim_u  = make_led_indicator(led_row, "Lim U",  C_AMBER);
        g_led_alarm  = make_led_indicator(led_row, "Alarm",  C_RED);
        g_led_fault  = make_led_indicator(led_row, "Fault",  C_RED);
        g_led_locked = make_led_indicator(led_row, "Locked", C_AMBER);
        g_led_sim    = make_led_indicator(led_row, "Sim",    C_ACCENT);
    }

    /* ---- RIGHT COLUMN: telemetry cards + chart ---- */
    lv_obj_t *right = lv_obj_create(tab);
    lv_obj_set_size(right, LV_PCT(57), LV_PCT(100));
    lv_obj_set_style_bg_color(right, COL(C_BG), 0);
    lv_obj_set_style_border_width(right, 0, 0);
    lv_obj_set_style_pad_all(right, 4, 0);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* Telemetry cards */
    g_val_pos       = make_telem_card(right, "Position (mm)",     "---");
    g_val_target    = make_telem_card(right, "Target (mm)",       "---");
    g_val_sps       = make_telem_card(right, "Speed (steps/s)",   "---");
    g_val_gap_state = make_telem_card(right, "Gap State",         "---");
    g_val_gap_sig   = make_telem_card(right, "Gap Signal",        "---");
    g_val_hx        = make_telem_card(right, "HX Abs Delta",      "---");

    /* Gap-signal trend chart */
    g_chart = lv_chart_create(right);
    lv_obj_set_width(g_chart, LV_PCT(100));
    lv_obj_set_height(g_chart, 120);
    lv_chart_set_type(g_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(g_chart, 60);          /* 6 s at 10 Hz        */
    lv_chart_set_range(g_chart, LV_CHART_AXIS_PRIMARY_Y, -5000, 5000);
    lv_chart_set_div_line_count(g_chart, 3, 5);
    lv_obj_set_style_bg_color(g_chart, COL(C_CARD),  0);
    lv_obj_set_style_border_width(g_chart, 0,         0);
    lv_obj_set_style_radius(g_chart, 8,               0);
    lv_obj_set_style_size(g_chart, 0, 0, LV_PART_INDICATOR); /* hide dots  */

    g_chart_ser = lv_chart_add_series(g_chart, COL(C_ACCENT),
                                      LV_CHART_AXIS_PRIMARY_Y);

    lv_obj_t *chart_lbl = lv_label_create(right);
    lv_label_set_text(chart_lbl, "Gap Signal (60 s)");
    style_label_small(chart_lbl);
}

/* ---------------------------------------------------------------------------
 * Setup screen builder (parameter entry)
 * ------------------------------------------------------------------------ */

static void apply_thresh_cb(lv_event_t *e);
static lv_obj_t *g_ta_thresh_se, *g_ta_thresh_sx, *g_ta_thresh_he, *g_ta_thresh_hx;
static lv_obj_t *g_ta_rate_feed, *g_ta_rate_spark, *g_ta_rate_retract;

static lv_obj_t *make_param_row(lv_obj_t *parent,
                                 const char *label, const char *placeholder,
                                 lv_obj_t **out_ta)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_ver(row, 4, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *lbl = lv_label_create(row);
    lv_label_set_text(lbl, label);
    lv_obj_set_style_text_color(lbl, COL(C_TEXT), 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_width(lbl, LV_PCT(50));

    lv_obj_t *ta = lv_textarea_create(row);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, placeholder);
    lv_textarea_set_accepted_chars(ta, "0123456789-");
    lv_obj_set_width(ta, LV_PCT(45));
    lv_obj_set_height(ta, BTN_H - 10);
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_16, 0);
    enable_text_input(ta, LV_KEYBOARD_MODE_NUMBER);

    if (out_ta) *out_ta = ta;
    return ta;
}

static void apply_thresh_cb(lv_event_t *e)
{
    (void)e;
    char args[64];
    snprintf(args, sizeof(args), "%s,%s,%s,%s",
             lv_textarea_get_text(g_ta_thresh_se),
             lv_textarea_get_text(g_ta_thresh_sx),
             lv_textarea_get_text(g_ta_thresh_he),
             lv_textarea_get_text(g_ta_thresh_hx));
    edm_transport_send_cmd("THRESH", args);
}

static void apply_rates_cb(lv_event_t *e)
{
    (void)e;
    char args[64];
    snprintf(args, sizeof(args), "%s,%s,%s",
             lv_textarea_get_text(g_ta_rate_feed),
             lv_textarea_get_text(g_ta_rate_spark),
             lv_textarea_get_text(g_ta_rate_retract));
    edm_transport_send_cmd("RATES", args);
}

static void get_cfg_cb(lv_event_t *e)
{
    (void)e;
    edm_transport_send_cmd("GET_CFG", NULL);
}

static void build_setup_screen(lv_obj_t *tab)
{
    lv_obj_set_style_bg_color(tab, COL(C_BG), 0);
    lv_obj_set_style_pad_all(tab, 12, 0);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tab, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* Section: Thresholds */
    lv_obj_t *sec1 = lv_label_create(tab);
    lv_label_set_text(sec1, "Gap Thresholds");
    lv_obj_set_style_text_font(sec1, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(sec1, COL(C_ACCENT), 0);

    make_param_row(tab, "Spark Enter",  "1200", &g_ta_thresh_se);
    make_param_row(tab, "Spark Exit",   "900",  &g_ta_thresh_sx);
    make_param_row(tab, "Short Enter",  "3500", &g_ta_thresh_he);
    make_param_row(tab, "Short Exit",   "2500", &g_ta_thresh_hx);

    lv_obj_t *btn_thresh = lv_button_create(tab);
    lv_obj_set_size(btn_thresh, 200, BTN_H);
    style_btn(btn_thresh, C_ACCENT);
    lv_obj_t *lt = lv_label_create(btn_thresh);
    lv_label_set_text(lt, "Apply Thresholds");
    lv_obj_set_style_text_color(lt, COL(C_BG), 0);
    lv_obj_center(lt);
    lv_obj_add_event_cb(btn_thresh, apply_thresh_cb, LV_EVENT_CLICKED, NULL);

    /* Section: Rates */
    lv_obj_t *sec2 = lv_label_create(tab);
    lv_label_set_text(sec2, "Step Rates (steps/s)");
    lv_obj_set_style_text_font(sec2, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(sec2, COL(C_ACCENT), 0);
    lv_obj_set_style_pad_top(sec2, 12, 0);

    make_param_row(tab, "Feed Rate",    "200",  &g_ta_rate_feed);
    make_param_row(tab, "Spark Rate",   "100",  &g_ta_rate_spark);
    make_param_row(tab, "Retract Rate", "400",  &g_ta_rate_retract);

    lv_obj_t *btn_rates = lv_button_create(tab);
    lv_obj_set_size(btn_rates, 200, BTN_H);
    style_btn(btn_rates, C_ACCENT);
    lv_obj_t *lr = lv_label_create(btn_rates);
    lv_label_set_text(lr, "Apply Rates");
    lv_obj_set_style_text_color(lr, COL(C_BG), 0);
    lv_obj_center(lr);
    lv_obj_add_event_cb(btn_rates, apply_rates_cb, LV_EVENT_CLICKED, NULL);

    /* Get Config button */
    lv_obj_t *btn_cfg = lv_button_create(tab);
    lv_obj_set_size(btn_cfg, 200, BTN_H);
    style_btn(btn_cfg, C_CARD);
    lv_obj_set_style_border_color(btn_cfg, COL(C_MUTED), 0);
    lv_obj_set_style_border_width(btn_cfg, 1, 0);
    lv_obj_set_style_pad_top(btn_cfg, 12, 0);
    lv_obj_t *lc = lv_label_create(btn_cfg);
    lv_label_set_text(lc, "Read Config");
    lv_obj_set_style_text_color(lc, COL(C_TEXT), 0);
    lv_obj_center(lc);
    lv_obj_add_event_cb(btn_cfg, get_cfg_cb, LV_EVENT_CLICKED, NULL);
}

/* ---------------------------------------------------------------------------
 * Alarms screen builder
 * ------------------------------------------------------------------------ */

static void clear_evt_cb(lv_event_t *e)
{
    (void)e;
    lv_table_set_row_count(g_evt_table, 1);   /* keep header */
    g_evt_row = 0;
}

static void build_alarms_screen(lv_obj_t *tab)
{
    lv_obj_set_style_bg_color(tab, COL(C_BG), 0);
    lv_obj_set_style_pad_all(tab, 8, 0);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tab, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *title = lv_label_create(tab);
    lv_label_set_text(title, "Event Log");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, COL(C_ACCENT), 0);

    /* Clear button */
    lv_obj_t *btn = lv_button_create(tab);
    lv_obj_set_size(btn, 160, BTN_H - 10);
    style_btn(btn, C_CARD);
    lv_obj_set_style_border_color(btn, COL(C_MUTED), 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_t *bl = lv_label_create(btn);
    lv_label_set_text(bl, "Clear View");
    lv_obj_set_style_text_color(bl, COL(C_TEXT), 0);
    lv_obj_center(bl);
    lv_obj_add_event_cb(btn, clear_evt_cb, LV_EVENT_CLICKED, NULL);

    /* Event table */
    g_evt_table = lv_table_create(tab);
    lv_obj_set_width(g_evt_table, LV_PCT(100));
    lv_obj_set_flex_grow(g_evt_table, 1);

    lv_table_set_column_count(g_evt_table, 4);
    lv_table_set_column_width(g_evt_table, 0, 100);   /* time     */
    lv_table_set_column_width(g_evt_table, 1,  80);   /* severity */
    lv_table_set_column_width(g_evt_table, 2, 140);   /* code     */
    lv_table_set_column_width(g_evt_table, 3, 400);   /* message  */

    /* Header row */
    lv_table_set_cell_value(g_evt_table, 0, 0, "Time");
    lv_table_set_cell_value(g_evt_table, 0, 1, "Sev");
    lv_table_set_cell_value(g_evt_table, 0, 2, "Code");
    lv_table_set_cell_value(g_evt_table, 0, 3, "Message");

    lv_obj_set_style_bg_color(g_evt_table, COL(C_CARD),  0);
    lv_obj_set_style_border_width(g_evt_table, 0,         0);
    lv_obj_set_style_text_font(g_evt_table, &lv_font_montserrat_14, LV_PART_ITEMS);

    g_evt_row = 0;
}

/* ---------------------------------------------------------------------------
 * Service screen builder
 * ------------------------------------------------------------------------ */

static void build_service_screen(lv_obj_t *tab)
{
    lv_obj_set_style_bg_color(tab, COL(C_BG), 0);
    lv_obj_set_style_pad_all(tab, 12, 0);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tab, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *title = lv_label_create(tab);
    lv_label_set_text(title, "Service / Diagnostics");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, COL(C_ACCENT), 0);

    /* Connection info panel */
    g_svc_info = lv_label_create(tab);
    lv_label_set_text(g_svc_info,
        "Protocol: ArduinoEDM Panel v1\n"
        "Port:      --\n"
        "Status:    Disconnected");
    lv_obj_set_style_text_font(g_svc_info,  &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_svc_info, COL(C_TEXT), 0);
    lv_obj_set_style_pad_all(g_svc_info, 8, 0);
    lv_obj_set_style_bg_color(g_svc_info, COL(C_CARD), 0);
    lv_obj_set_style_bg_opa(g_svc_info,  LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_svc_info,  8, 0);

    edm_transport_cfg_t cfg;
    edm_transport_get_config(&cfg);
    char buf[24];

    /* Manual command console */
    lv_obj_t *cmd_title = lv_label_create(tab);
    lv_label_set_text(cmd_title, "Manual Command (op[,args])");
    lv_obj_set_style_text_color(cmd_title, COL(C_MUTED), 0);
    lv_obj_set_style_text_font(cmd_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_pad_top(cmd_title, 12, 0);

    lv_obj_t *cmd_row = lv_obj_create(tab);
    lv_obj_set_width(cmd_row, LV_PCT(100));
    lv_obj_set_height(cmd_row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(cmd_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cmd_row, 0, 0);
    lv_obj_set_style_pad_all(cmd_row, 0, 0);
    lv_obj_set_flex_flow(cmd_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cmd_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g_svc_cmd_ta = lv_textarea_create(cmd_row);
    lv_textarea_set_one_line(g_svc_cmd_ta, true);
    lv_textarea_set_placeholder_text(g_svc_cmd_ta, "e.g. STOP  or  THRESH,1200,900,3500,2500");
    lv_obj_set_flex_grow(g_svc_cmd_ta, 1);
    lv_obj_set_height(g_svc_cmd_ta, BTN_H - 4);
    lv_obj_set_style_text_font(g_svc_cmd_ta, &lv_font_montserrat_14, 0);
    enable_text_input(g_svc_cmd_ta, LV_KEYBOARD_MODE_TEXT_UPPER);

    lv_obj_t *btn_send = lv_button_create(cmd_row);
    lv_obj_set_size(btn_send, 100, BTN_H);
    style_btn(btn_send, C_BLUE);
    lv_obj_set_style_margin_left(btn_send, 8, 0);
    lv_obj_t *bs = lv_label_create(btn_send);
    lv_label_set_text(bs, "Send");
    lv_obj_set_style_text_color(bs, COL(C_TEXT), 0);
    lv_obj_center(bs);
    lv_obj_add_event_cb(btn_send, svc_send_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *uart_title = lv_label_create(tab);
    lv_label_set_text(uart_title, "UART Link Settings (pins/baud live apply)");
    lv_obj_set_style_text_color(uart_title, COL(C_MUTED), 0);
    lv_obj_set_style_text_font(uart_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_pad_top(uart_title, 10, 0);

    lv_obj_t *uart_row = lv_obj_create(tab);
    lv_obj_set_width(uart_row, LV_PCT(100));
    lv_obj_set_height(uart_row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(uart_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(uart_row, 0, 0);
    lv_obj_set_style_pad_all(uart_row, 0, 0);
    lv_obj_set_flex_flow(uart_row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(uart_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g_svc_uart_ta = lv_textarea_create(uart_row);
    lv_textarea_set_one_line(g_svc_uart_ta, true);
    lv_textarea_set_placeholder_text(g_svc_uart_ta, "UART Port");
    lv_textarea_set_accepted_chars(g_svc_uart_ta, "0123456789");
    lv_obj_set_size(g_svc_uart_ta, 80, BTN_H - 8);
    snprintf(buf, sizeof(buf), "%d", (int)cfg.uart_num);
    lv_textarea_set_text(g_svc_uart_ta, buf);
    lv_obj_add_state(g_svc_uart_ta, LV_STATE_DISABLED);

    g_svc_tx_ta = lv_textarea_create(uart_row);
    lv_textarea_set_one_line(g_svc_tx_ta, true);
    lv_textarea_set_placeholder_text(g_svc_tx_ta, "TX GPIO");
    lv_textarea_set_accepted_chars(g_svc_tx_ta, "0123456789");
    lv_obj_set_size(g_svc_tx_ta, 100, BTN_H - 8);
    snprintf(buf, sizeof(buf), "%d", cfg.tx_pin);
    lv_textarea_set_text(g_svc_tx_ta, buf);
    enable_text_input(g_svc_tx_ta, LV_KEYBOARD_MODE_NUMBER);

    g_svc_rx_ta = lv_textarea_create(uart_row);
    lv_textarea_set_one_line(g_svc_rx_ta, true);
    lv_textarea_set_placeholder_text(g_svc_rx_ta, "RX GPIO");
    lv_textarea_set_accepted_chars(g_svc_rx_ta, "0123456789");
    lv_obj_set_size(g_svc_rx_ta, 100, BTN_H - 8);
    snprintf(buf, sizeof(buf), "%d", cfg.rx_pin);
    lv_textarea_set_text(g_svc_rx_ta, buf);
    enable_text_input(g_svc_rx_ta, LV_KEYBOARD_MODE_NUMBER);

    g_svc_baud_ta = lv_textarea_create(uart_row);
    lv_textarea_set_one_line(g_svc_baud_ta, true);
    lv_textarea_set_placeholder_text(g_svc_baud_ta, "Baud");
    lv_textarea_set_accepted_chars(g_svc_baud_ta, "0123456789");
    lv_obj_set_size(g_svc_baud_ta, 150, BTN_H - 8);
    snprintf(buf, sizeof(buf), "%d", cfg.baud);
    lv_textarea_set_text(g_svc_baud_ta, buf);
    enable_text_input(g_svc_baud_ta, LV_KEYBOARD_MODE_NUMBER);

    lv_obj_t *btn_uart = lv_button_create(uart_row);
    lv_obj_set_size(btn_uart, 120, BTN_H - 4);
    style_btn(btn_uart, C_ACCENT);
    lv_obj_t *lbl_uart = lv_label_create(btn_uart);
    lv_label_set_text(lbl_uart, "Apply UART");
    lv_obj_set_style_text_color(lbl_uart, COL(C_BG), 0);
    lv_obj_center(lbl_uart);
    lv_obj_add_event_cb(btn_uart, svc_uart_apply_cb, LV_EVENT_CLICKED, NULL);

    g_svc_uart_status = lv_label_create(tab);
    lv_label_set_text(g_svc_uart_status, "UART port is fixed; avoid TX/RX on GPIO23/GPIO26 (LCD backlight).");
    lv_obj_set_style_text_color(g_svc_uart_status, COL(C_MUTED), 0);
    lv_obj_set_style_text_font(g_svc_uart_status, &lv_font_montserrat_14, 0);

    /* Response log */
    g_svc_log = lv_textarea_create(tab);
    lv_obj_set_width(g_svc_log, LV_PCT(100));
    lv_obj_set_flex_grow(g_svc_log, 1);
    lv_textarea_set_placeholder_text(g_svc_log, "Command responses will appear here...");
    lv_obj_set_style_text_font(g_svc_log, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_color(g_svc_log, COL(C_CARD), 0);

    refresh_service_info();
}

/* ---------------------------------------------------------------------------
 * Top bar
 * ------------------------------------------------------------------------ */

static void build_top_bar(lv_obj_t *parent, int scr_w)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_size(bar, scr_w, TOP_H);
    lv_obj_align(bar, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(bar, COL(C_BAR), 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_hor(bar, 12, 0);
    lv_obj_set_style_pad_ver(bar, 0, 0);

    /* State pill */
    g_state_pill = lv_label_create(bar);
    lv_label_set_text(g_state_pill, " OFFLINE ");
    lv_obj_set_style_text_font(g_state_pill, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(g_state_pill, COL(C_BG), 0);
    lv_obj_set_style_bg_color(g_state_pill, COL(C_MUTED), 0);
    lv_obj_set_style_bg_opa(g_state_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_state_pill, 12, 0);
    lv_obj_set_style_pad_hor(g_state_pill, 10, 0);
    lv_obj_set_style_pad_ver(g_state_pill, 4, 0);
    lv_obj_align(g_state_pill, LV_ALIGN_LEFT_MID, 0, 0);

    /* Centre: position + gap state */
    lv_obj_t *mid = lv_obj_create(bar);
    lv_obj_set_size(mid, LV_SIZE_CONTENT, LV_PCT(100));
    lv_obj_center(mid);
    lv_obj_set_style_bg_opa(mid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(mid, 0, 0);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g_top_pos_label = lv_label_create(mid);
    lv_label_set_text(g_top_pos_label, "Pos: --- mm");
    lv_obj_set_style_text_font(g_top_pos_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(g_top_pos_label, COL(C_TEXT), 0);

    lv_obj_t *sep = lv_label_create(mid);
    lv_label_set_text(sep, "   |   ");
    lv_obj_set_style_text_color(sep, COL(C_MUTED), 0);

    g_top_gap_label = lv_label_create(mid);
    lv_label_set_text(g_top_gap_label, "Gap: ---");
    lv_obj_set_style_text_font(g_top_gap_label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(g_top_gap_label, COL(C_MUTED), 0);

    /* Right: connection + clock */
    lv_obj_t *right = lv_obj_create(bar);
    lv_obj_set_size(right, LV_SIZE_CONTENT, LV_PCT(100));
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_bg_opa(right, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(right, 0, 0);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g_conn_label = lv_label_create(right);
    lv_label_set_text(g_conn_label, LV_SYMBOL_WARNING " OFFLINE");
    lv_obj_set_style_text_font(g_conn_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_conn_label, COL(C_MUTED), 0);

    lv_obj_t *space = lv_label_create(right);
    lv_label_set_text(space, "  ");

    g_clock_label = lv_label_create(right);
    lv_label_set_text(g_clock_label, "--:--:--");
    lv_obj_set_style_text_font(g_clock_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_clock_label, COL(C_MUTED), 0);
}

/* ---------------------------------------------------------------------------
 * Bottom bar (always-visible persistent controls)
 * ------------------------------------------------------------------------ */

static void build_bottom_bar(lv_obj_t *parent, int scr_w, int scr_h)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_size(bar, scr_w, BOT_H);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(bar, COL(C_BAR), 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_hor(bar, 20, 0);
    lv_obj_set_style_pad_ver(bar, 12, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    (void)scr_h;

    /* E-STOP (red, wide) */
    lv_obj_t *estop = lv_button_create(bar);
    lv_obj_set_size(estop, 180, BTN_H + 4);
    style_btn(estop, C_RED);
    lv_obj_t *le = lv_label_create(estop);
    lv_label_set_text(le, LV_SYMBOL_STOP "  E-STOP");
    lv_obj_set_style_text_font(le, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(le, COL(C_TEXT), 0);
    lv_obj_center(le);
    lv_obj_add_event_cb(estop, stop_cb, LV_EVENT_CLICKED, NULL);

    /* Spacer */
    lv_obj_t *sp1 = lv_obj_create(bar);
    lv_obj_set_size(sp1, 16, 1);
    lv_obj_set_style_bg_opa(sp1, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sp1, 0, 0);

    /* RESET (amber) */
    lv_obj_t *rstbtn = lv_button_create(bar);
    lv_obj_set_size(rstbtn, 150, BTN_H + 4);
    style_btn(rstbtn, C_AMBER);
    lv_obj_t *lr2 = lv_label_create(rstbtn);
    lv_label_set_text(lr2, LV_SYMBOL_REFRESH "  Reset Fault");
    lv_obj_set_style_text_font(lr2, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lr2, COL(C_BG), 0);
    lv_obj_center(lr2);
    lv_obj_add_event_cb(rstbtn, reset_cb, LV_EVENT_CLICKED, NULL);

    /* Spacer */
    lv_obj_t *sp2 = lv_obj_create(bar);
    lv_obj_set_size(sp2, 16, 1);
    lv_obj_set_style_bg_opa(sp2, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sp2, 0, 0);

    /* HOME (blue) */
    lv_obj_t *homebtn = lv_button_create(bar);
    lv_obj_set_size(homebtn, 140, BTN_H + 4);
    style_btn(homebtn, C_BLUE);
    lv_obj_t *lh = lv_label_create(homebtn);
    lv_label_set_text(lh, LV_SYMBOL_HOME "  Home");
    lv_obj_set_style_text_font(lh, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lh, COL(C_TEXT), 0);
    lv_obj_center(lh);
    lv_obj_add_event_cb(homebtn, home_cb, LV_EVENT_CLICKED, NULL);
}

/* ---------------------------------------------------------------------------
 * ui_build — entry point
 * ------------------------------------------------------------------------ */

void ui_build(int scr_w, int scr_h)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, COL(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);

    /* Top and bottom bars */
    build_top_bar(screen, scr_w);
    build_bottom_bar(screen, scr_w, scr_h);

    /* Tabview fills the space between bars */
    int tab_area_h = scr_h - TOP_H - BOT_H;

    lv_obj_t *tabview = lv_tabview_create(screen);
    lv_tabview_set_tab_bar_position(tabview, LV_DIR_TOP);
    lv_tabview_set_tab_bar_size(tabview, TAB_BAR_H);
    lv_obj_set_pos(tabview, 0, TOP_H);
    lv_obj_set_size(tabview, scr_w, tab_area_h);
    lv_obj_set_style_bg_color(tabview, COL(C_BG), 0);
    lv_obj_set_style_border_width(tabview, 0, 0);
    lv_obj_set_style_radius(tabview, 0, 0);

    /* Tab bar styling */
    lv_obj_t *tab_bar = lv_tabview_get_tab_bar(tabview);
    lv_obj_set_style_bg_color(tab_bar, COL(C_BAR), 0);
    lv_obj_set_style_text_font(tab_bar, &lv_font_montserrat_16, 0);

    /* Add the four screens */
    lv_obj_t *tab_run     = lv_tabview_add_tab(tabview, LV_SYMBOL_PLAY    "  Run");
    lv_obj_t *tab_setup   = lv_tabview_add_tab(tabview, LV_SYMBOL_SETTINGS " Setup");
    lv_obj_t *tab_alarms  = lv_tabview_add_tab(tabview, LV_SYMBOL_WARNING " Alarms");
    lv_obj_t *tab_service = lv_tabview_add_tab(tabview, LV_SYMBOL_LIST    " Service");

    build_run_screen(tab_run);
    build_setup_screen(tab_setup);
    build_alarms_screen(tab_alarms);
    build_service_screen(tab_service);

    int kb_h = (scr_h - TOP_H - BOT_H) / 2;
    if (kb_h < 220) {
        kb_h = 220;
    }

    g_popup_kb = lv_keyboard_create(screen);
    lv_obj_set_size(g_popup_kb, scr_w, kb_h);
    lv_obj_set_pos(g_popup_kb, 0, scr_h - BOT_H - kb_h);
    lv_obj_add_flag(g_popup_kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g_popup_kb, popup_keyboard_event_cb, LV_EVENT_ALL, NULL);
    lv_obj_move_foreground(g_popup_kb);

    /* Start with Run screen active */
    lv_tabview_set_active(tabview, 0, LV_ANIM_OFF);

    /* Clock update every second */
    g_clock_timer = lv_timer_create(clock_timer_cb, 1000, NULL);
    clock_timer_cb(g_clock_timer);   /* initial paint */
}

/* ---------------------------------------------------------------------------
 * ui_update_stat
 * ------------------------------------------------------------------------ */

void ui_update_stat(const edm_stat_t *s)
{
    if (!s->valid) return;

    /* Position */
    lv_label_set_text_fmt(g_val_pos,    "%.3f", s->pos_mm);
    lv_label_set_text_fmt(g_val_target, "%.3f", s->target_mm);
    lv_label_set_text_fmt(g_val_sps,    "%.0f", s->cmd_sps);
    lv_label_set_text(g_val_gap_state,  edm_gap_state_str(s->gap_state));
    lv_label_set_text_fmt(g_val_gap_sig, "%d",  s->gap_signal);
    lv_label_set_text_fmt(g_val_hx,     "%d",   s->hx_abs);

    /* Top bar summary */
    lv_label_set_text_fmt(g_top_pos_label, "Pos: %.3f mm", s->pos_mm);
    lv_label_set_text_fmt(g_top_gap_label, "Gap: %s", edm_gap_state_str(s->gap_state));

    /* Gap state colour */
    lv_color_t gap_col;
    switch (s->gap_state) {
        case GAP_SPARK: gap_col = COL(C_AMBER); break;
        case GAP_SHORT: gap_col = COL(C_RED);   break;
        default:        gap_col = COL(C_GREEN);  break;
    }
    lv_obj_set_style_text_color(g_val_gap_state, gap_col, 0);
    lv_obj_set_style_text_color(g_top_gap_label, gap_col, 0);

    /* Chart: append gap signal */
    lv_chart_set_next_value(g_chart, g_chart_ser, (lv_value_precise_t)s->gap_signal);
    lv_chart_refresh(g_chart);

    /* LED indicators */
    s->lim_l  ? lv_led_on(g_led_lim_l)  : lv_led_off(g_led_lim_l);
    s->lim_u  ? lv_led_on(g_led_lim_u)  : lv_led_off(g_led_lim_u);
    s->alarm  ? lv_led_on(g_led_alarm)  : lv_led_off(g_led_alarm);
    s->fault  ? lv_led_on(g_led_fault)  : lv_led_off(g_led_fault);
    s->locked ? lv_led_on(g_led_locked) : lv_led_off(g_led_locked);
    s->sim    ? lv_led_on(g_led_sim)    : lv_led_off(g_led_sim);

    /* State pill and colour  */
    const char *state_str;
    lv_color_t  pill_col;
    if (s->fault) {
        state_str = " FAULT ";  pill_col = COL(C_RED);
    } else if (s->locked) {
        state_str = " LOCKED "; pill_col = COL(C_AMBER);
    } else if (s->sim) {
        state_str = " SIM ";    pill_col = COL(C_BLUE);
    } else {
        state_str = " RUN ";    pill_col = COL(C_GREEN);
    }
    lv_label_set_text(g_state_pill, state_str);
    lv_obj_set_style_bg_color(g_state_pill, pill_col, 0);

    /* Sync switches to firmware state (no feedback loop — remove state first) */
    lv_obj_remove_state(g_sw_sim,   LV_STATE_CHECKED);
    lv_obj_remove_state(g_sw_cycle, LV_STATE_CHECKED);
    if (s->sim)        lv_obj_add_state(g_sw_sim,   LV_STATE_CHECKED);
    if (s->cycle_done) lv_obj_add_state(g_sw_cycle, LV_STATE_CHECKED);

    /* Lockout: disable Start EDM during fault or locked */
    if (s->fault || s->locked)
        lv_obj_add_state(g_sw_start, LV_STATE_DISABLED);
    else
        lv_obj_remove_state(g_sw_start, LV_STATE_DISABLED);
}

/* ---------------------------------------------------------------------------
 * ui_set_conn
 * ------------------------------------------------------------------------ */

void ui_set_conn(edm_conn_t state)
{
    switch (state) {
        case CONN_ONLINE:
            lv_label_set_text(g_conn_label, LV_SYMBOL_WIFI " ONLINE");
            lv_obj_set_style_text_color(g_conn_label, COL(C_GREEN), 0);
            break;
        case CONN_LINK_LOST:
            lv_label_set_text(g_conn_label, LV_SYMBOL_WARNING " LINK LOST");
            lv_obj_set_style_text_color(g_conn_label, COL(C_AMBER), 0);
            lv_label_set_text(g_state_pill, " LINK LOST ");
            lv_obj_set_style_bg_color(g_state_pill, COL(C_AMBER), 0);
            break;
        default:
            lv_label_set_text(g_conn_label, LV_SYMBOL_CLOSE " OFFLINE");
            lv_obj_set_style_text_color(g_conn_label, COL(C_MUTED), 0);
            break;
    }

    refresh_service_info();
}

/* ---------------------------------------------------------------------------
 * ui_add_event
 * ------------------------------------------------------------------------ */

void ui_add_event(const edm_evt_t *evt)
{
    /* Rows after header: 1..N  (header is row 0) */
    int row = g_evt_row + 1;

    char ts[16];
    snprintf(ts, sizeof(ts), "%lu", (unsigned long)evt->ts_ms);

    lv_table_set_cell_value(g_evt_table, (uint16_t)row, 0, ts);
    lv_table_set_cell_value(g_evt_table, (uint16_t)row, 1,
                            edm_severity_str(evt->severity));
    lv_table_set_cell_value(g_evt_table, (uint16_t)row, 2, evt->code);
    lv_table_set_cell_value(g_evt_table, (uint16_t)row, 3, evt->message);

    /* Colour severity cell */
    lv_color_t sev_col;
    switch (evt->severity) {
        case SEV_FAULT: sev_col = COL(C_RED);   break;
        case SEV_WARN:  sev_col = COL(C_AMBER); break;
        default:        sev_col = COL(C_TEXT);  break;
    }
    lv_obj_set_style_text_color(g_evt_table, sev_col,
        LV_PART_ITEMS | (LV_STATE_DEFAULT));

    /* Auto-scroll to latest row */
    lv_obj_scroll_to_y(g_evt_table,
                       LV_COORD_MAX, LV_ANIM_ON);

    /* Cap at 200 visible events (wrap around) */
    g_evt_row = (g_evt_row + 1) % 200;
}
