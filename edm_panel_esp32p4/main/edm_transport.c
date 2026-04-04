#include "edm_transport.h"

#include <stdio.h>
#include <string.h>
#include <inttypes.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "bsp/esp32_p4_function_ev_board.h"

#if __has_include("usb/cdc_acm_host.h")
#include "usb/cdc_acm_host.h"
#define EDM_HAS_USB_CDC_HOST 1
#else
#define EDM_HAS_USB_CDC_HOST 0
#endif

static const char *TAG = "edm_transport";

static SemaphoreHandle_t g_stat_mtx;
static SemaphoreHandle_t g_evt_mtx;
static SemaphoreHandle_t g_cmd_mtx;
static SemaphoreHandle_t g_conn_mtx;

static edm_stat_t g_stat;
static edm_conn_t g_conn = CONN_DISCONNECTED;

static edm_evt_t g_evt_ring[EDM_EVT_RINGBUF_LEN];
static int g_evt_head = 0;
static int g_evt_tail = 0;
static int g_evt_count = 0;

typedef struct {
    char line[EDM_MAX_LINE + 2];
} cmd_entry_t;

static cmd_entry_t g_cmd_queue[EDM_CMD_QUEUE_LEN];
static int g_cmd_head = 0;
static int g_cmd_tail = 0;
static int g_cmd_count = 0;
static int g_cmd_id = 1;

static TaskHandle_t g_task = NULL;
static volatile bool g_running = false;
static uart_port_t g_uart_num = UART_NUM_1;
static edm_transport_cfg_t g_cfg;
static bool g_use_usb_host = false;
static volatile uint64_t g_last_stat_ms = 0;

#if EDM_HAS_USB_CDC_HOST
static cdc_acm_dev_hdl_t g_usb_hdl = NULL;
static SemaphoreHandle_t g_usb_mtx;
static bool g_usb_host_started = false;
static uint64_t g_last_usb_open_log_ms = 0;
#endif

static void process_line(const char *line);

static uint64_t mono_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000ULL);
}

static void process_rx_bytes(const uint8_t *data, size_t len, volatile uint64_t *last_stat_ms)
{
    static char linebuf[EDM_MAX_LINE + 4];
    static int linelen = 0;

    for (size_t i = 0; i < len; i++) {
        char c = (char)data[i];
        if (c == '\n' || c == '\r') {
            if (linelen > 0) {
                linebuf[linelen] = '\0';
                process_line(linebuf);
                if (strncmp(linebuf, "STAT,", 5) == 0 && last_stat_ms) {
                    *last_stat_ms = mono_ms();
                }
                linelen = 0;
            }
        } else if (linelen < EDM_MAX_LINE) {
            linebuf[linelen++] = c;
        }
    }
}

static void send_panel_enable(void)
{
    static const char p1_cmd[] = "P1\n";
    if (g_use_usb_host) {
#if EDM_HAS_USB_CDC_HOST
        xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
        cdc_acm_dev_hdl_t hdl = g_usb_hdl;
        xSemaphoreGive(g_usb_mtx);
        if (hdl) {
            cdc_acm_host_data_tx_blocking(hdl, (const uint8_t *)p1_cmd, sizeof(p1_cmd) - 1, 100);
        }
#endif
    } else {
        uart_write_bytes(g_uart_num, p1_cmd, sizeof(p1_cmd) - 1);
    }
}

static void transport_write_line(const char *line)
{
    if (!line) {
        return;
    }

    if (g_use_usb_host) {
#if EDM_HAS_USB_CDC_HOST
        xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
        cdc_acm_dev_hdl_t hdl = g_usb_hdl;
        xSemaphoreGive(g_usb_mtx);
        if (hdl) {
            cdc_acm_host_data_tx_blocking(hdl, (const uint8_t *)line, strlen(line), 200);
        }
#endif
    } else {
        uart_write_bytes(g_uart_num, line, strlen(line));
    }
}

#if EDM_HAS_USB_CDC_HOST
static bool usb_data_cb(const uint8_t *data, size_t data_len, void *user_arg)
{
    (void)user_arg;
    if (data && data_len > 0) {
        process_rx_bytes(data, data_len, NULL);
    }
    return true;
}

static void usb_event_cb(const cdc_acm_host_dev_event_data_t *event, void *user_ctx)
{
    (void)user_ctx;
    if (!event) {
        return;
    }

    if (event->type == CDC_ACM_HOST_DEVICE_DISCONNECTED) {
        xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
        g_usb_hdl = NULL;
        xSemaphoreGive(g_usb_mtx);

        xSemaphoreTake(g_conn_mtx, portMAX_DELAY);
        g_conn = CONN_DISCONNECTED;
        xSemaphoreGive(g_conn_mtx);
    }
}

static esp_err_t usb_host_init_once(void)
{
    if (g_usb_host_started) {
        return ESP_OK;
    }

    esp_err_t err = bsp_usb_host_start(BSP_USB_HOST_POWER_MODE_USB_DEV, true);
    if (err != ESP_OK) {
        return err;
    }

    err = cdc_acm_host_install(NULL);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    g_usb_host_started = true;
    return ESP_OK;
}

static esp_err_t usb_try_open(void)
{
    xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
    bool already_open = (g_usb_hdl != NULL);
    xSemaphoreGive(g_usb_mtx);
    if (already_open) {
        return ESP_OK;
    }

    cdc_acm_host_device_config_t dev_cfg = {
        .connection_timeout_ms = 250,
        .out_buffer_size = 64,
        .in_buffer_size = 64,
        .event_cb = usb_event_cb,
        .data_cb = usb_data_cb,
        .user_arg = NULL,
    };

    cdc_acm_dev_hdl_t hdl = NULL;
    esp_err_t err = cdc_acm_host_open(
        g_cfg.usb_vid ? g_cfg.usb_vid : CDC_HOST_ANY_VID,
        g_cfg.usb_pid ? g_cfg.usb_pid : CDC_HOST_ANY_PID,
        g_cfg.usb_interface_idx,
        &dev_cfg,
        &hdl);
    if (err != ESP_OK) {
        uint64_t now = mono_ms();
        if (now - g_last_usb_open_log_ms >= 2000) {
            ESP_LOGW(TAG, "USB CDC open pending (vid=0x%04X pid=0x%04X if=%u): %s",
                     g_cfg.usb_vid, g_cfg.usb_pid, (unsigned)g_cfg.usb_interface_idx,
                     esp_err_to_name(err));
            g_last_usb_open_log_ms = now;
        }
        return err;
    }

    // Some CDC devices (including Arduino native USB) behave better with DTR/RTS asserted.
    cdc_acm_host_set_control_line_state(hdl, true, true);

    xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
    g_usb_hdl = hdl;
    xSemaphoreGive(g_usb_mtx);
    ESP_LOGI(TAG, "USB CDC connected (vid=0x%04X pid=0x%04X if=%u)",
             g_cfg.usb_vid, g_cfg.usb_pid, (unsigned)g_cfg.usb_interface_idx);
    return ESP_OK;
}

static void usb_close_and_deinit(void)
{
    if (!g_usb_host_started) {
        return;
    }

    xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
    cdc_acm_dev_hdl_t hdl = g_usb_hdl;
    g_usb_hdl = NULL;
    xSemaphoreGive(g_usb_mtx);

    if (hdl) {
        cdc_acm_host_close(hdl);
    }

    cdc_acm_host_uninstall();
    bsp_usb_host_stop();
    g_usb_host_started = false;
}
#endif

static void push_event_locked(const edm_evt_t *e)
{
    if (g_evt_count == EDM_EVT_RINGBUF_LEN) {
        g_evt_tail = (g_evt_tail + 1) % EDM_EVT_RINGBUF_LEN;
        g_evt_count--;
    }
    g_evt_ring[g_evt_head] = *e;
    g_evt_head = (g_evt_head + 1) % EDM_EVT_RINGBUF_LEN;
    g_evt_count++;
}

static void parse_stat(const char *line)
{
    edm_stat_t s;
    memset(&s, 0, sizeof(s));

    char gap_str[16] = {0};
    int lim_l, lim_u, alarm, locked, fault, sim, cycle_done;

    int n = sscanf(line,
        "STAT,%" SCNu32 ",%f,%f,%f,%15[^,],%d,%d,%d,%d,%d,%d,%d,%d,%d",
        &s.ts_ms, &s.pos_mm, &s.target_mm, &s.cmd_sps,
        gap_str, &s.gap_signal, &s.hx_abs,
        &lim_l, &lim_u, &alarm, &locked, &fault, &sim, &cycle_done);

    if (n < 14) {
        return;
    }

    if (strncmp(gap_str, "SPARK", 5) == 0) {
        s.gap_state = GAP_SPARK;
    } else if (strncmp(gap_str, "SHORT", 5) == 0) {
        s.gap_state = GAP_SHORT;
    } else {
        s.gap_state = GAP_OPEN;
    }

    s.lim_l = (bool)lim_l;
    s.lim_u = (bool)lim_u;
    s.alarm = (bool)alarm;
    s.locked = (bool)locked;
    s.fault = (bool)fault;
    s.sim = (bool)sim;
    s.cycle_done = (bool)cycle_done;
    s.valid = true;
    s.rx_time_ms = mono_ms();

    xSemaphoreTake(g_stat_mtx, portMAX_DELAY);
    g_stat = s;
    xSemaphoreGive(g_stat_mtx);

    xSemaphoreTake(g_conn_mtx, portMAX_DELAY);
    g_conn = CONN_ONLINE;
    xSemaphoreGive(g_conn_mtx);

    g_last_stat_ms = mono_ms();
}

static void parse_evt(const char *line)
{
    edm_evt_t e;
    memset(&e, 0, sizeof(e));
    char sev_str[16] = {0};

    int n = sscanf(line, "EVT,%" SCNu32 ",%31[^,],%15[^,],%127[^,\n]",
                   &e.ts_ms, e.code, sev_str, e.message);
    if (n < 4) {
        return;
    }

    if (strncmp(sev_str, "FAULT", 5) == 0) {
        e.severity = SEV_FAULT;
    } else if (strncmp(sev_str, "WARN", 4) == 0) {
        e.severity = SEV_WARN;
    } else {
        e.severity = SEV_INFO;
    }

    xSemaphoreTake(g_evt_mtx, portMAX_DELAY);
    push_event_locked(&e);
    xSemaphoreGive(g_evt_mtx);
}

static void process_line(const char *line)
{
    if (strncmp(line, "STAT,", 5) == 0) {
        parse_stat(line);
    } else if (strncmp(line, "EVT,", 4) == 0) {
        parse_evt(line);
    }
}

static void transport_task(void *arg)
{
    (void)arg;
    uint64_t last_hb_ms = 0;
    uint64_t last_p1_ms = 0;
    uint64_t last_usb_open_try_ms = 0;
    g_last_stat_ms = mono_ms();

    uint8_t chunk[128];

    while (g_running) {
        if (!g_use_usb_host) {
            int nr = uart_read_bytes(g_uart_num, chunk, sizeof(chunk), pdMS_TO_TICKS(20));
            if (nr > 0) {
                process_rx_bytes(chunk, (size_t)nr, &g_last_stat_ms);
            }
#if EDM_HAS_USB_CDC_HOST
        } else {
            uint64_t now_open = mono_ms();
            xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
            bool usb_open = (g_usb_hdl != NULL);
            xSemaphoreGive(g_usb_mtx);
            if (!usb_open && (now_open - last_usb_open_try_ms >= 500)) {
                usb_try_open();
                xSemaphoreTake(g_usb_mtx, portMAX_DELAY);
                usb_open = (g_usb_hdl != NULL);
                xSemaphoreGive(g_usb_mtx);
                if (usb_open) {
                    xSemaphoreTake(g_conn_mtx, portMAX_DELAY);
                    g_conn = CONN_DISCONNECTED;
                    xSemaphoreGive(g_conn_mtx);
                }
                last_usb_open_try_ms = now_open;
            }
#endif
        }

        xSemaphoreTake(g_cmd_mtx, portMAX_DELAY);
        while (g_cmd_count > 0) {
            cmd_entry_t *e = &g_cmd_queue[g_cmd_tail];
            transport_write_line(e->line);
            g_cmd_tail = (g_cmd_tail + 1) % EDM_CMD_QUEUE_LEN;
            g_cmd_count--;
        }
        xSemaphoreGive(g_cmd_mtx);

        uint64_t now = mono_ms();

        if (now - last_p1_ms >= 1000) {
            edm_conn_t conn;
            xSemaphoreTake(g_conn_mtx, portMAX_DELAY);
            conn = g_conn;
            xSemaphoreGive(g_conn_mtx);

            // Keep requesting protocol mode until valid STAT frames are received.
            if (conn != CONN_ONLINE) {
                send_panel_enable();
            }
            last_p1_ms = now;
        }

        if (now - last_hb_ms >= EDM_HB_INTERVAL_MS) {
            char hb[32];
            snprintf(hb, sizeof(hb), "HB,%" PRIu64 "\n", now);
            transport_write_line(hb);
            last_hb_ms = now;
        }

        if (now - g_last_stat_ms > EDM_LINK_TIMEOUT_MS) {
            xSemaphoreTake(g_conn_mtx, portMAX_DELAY);
            if (g_conn == CONN_ONLINE) {
                g_conn = CONN_LINK_LOST;
            }
            xSemaphoreGive(g_conn_mtx);
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }

    g_task = NULL;
    vTaskDelete(NULL);
}

static esp_err_t uart_apply_config(const edm_transport_cfg_t *cfg)
{
    const uart_config_t uart_cfg = {
        .baud_rate = cfg->baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t err = uart_param_config(g_uart_num, &uart_cfg);
    if (err != ESP_OK) {
        return err;
    }

    // Explicitly set TX/RX only, disable CTS/RTS to avoid GPIO 8 conflict with I2C
    err = uart_set_pin(g_uart_num, cfg->tx_pin, cfg->rx_pin,
                       GPIO_NUM_NC, GPIO_NUM_NC);
    if (err != ESP_OK) {
        return err;
    }

    g_cfg = *cfg;
    return ESP_OK;
}

esp_err_t edm_transport_start(const edm_transport_cfg_t *cfg)
{
    if (!cfg) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!g_stat_mtx) g_stat_mtx = xSemaphoreCreateMutex();
    if (!g_evt_mtx) g_evt_mtx = xSemaphoreCreateMutex();
    if (!g_cmd_mtx) g_cmd_mtx = xSemaphoreCreateMutex();
    if (!g_conn_mtx) g_conn_mtx = xSemaphoreCreateMutex();
    if (!g_stat_mtx || !g_evt_mtx || !g_cmd_mtx || !g_conn_mtx) {
        return ESP_ERR_NO_MEM;
    }

#if EDM_HAS_USB_CDC_HOST
    if (!g_usb_mtx) g_usb_mtx = xSemaphoreCreateMutex();
    if (!g_usb_mtx) {
        return ESP_ERR_NO_MEM;
    }
#endif

    memset(&g_stat, 0, sizeof(g_stat));
    g_evt_head = g_evt_tail = g_evt_count = 0;
    g_cmd_head = g_cmd_tail = g_cmd_count = 0;
    g_cmd_id = 1;
    g_conn = CONN_DISCONNECTED;

    g_cfg = *cfg;
    g_use_usb_host = cfg->use_usb_host;

    g_uart_num = cfg->uart_num;

    esp_err_t err = ESP_OK;
    if (!g_use_usb_host) {
        err = uart_driver_install(g_uart_num, 4096, 0, 0, NULL, 0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            return err;
        }

        err = uart_apply_config(cfg);
        if (err != ESP_OK) {
            return err;
        }
    } else {
#if EDM_HAS_USB_CDC_HOST
        err = usb_host_init_once();
        if (err != ESP_OK) {
            return err;
        }
#else
        ESP_LOGE(TAG, "USB CDC host requested but component header not found");
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }

    g_running = true;
    if (xTaskCreate(transport_task, "edm_transport", 8192, NULL, 8, &g_task) != pdPASS) {
        g_running = false;
        return ESP_FAIL;
    }

    if (g_use_usb_host) {
        ESP_LOGI(TAG, "transport started on USB1 CDC host");
    } else {
        ESP_LOGI(TAG, "transport started on UART%d", g_uart_num);
    }
    return ESP_OK;
}

void edm_transport_stop(void)
{
    g_running = false;
    if (g_task) {
        while (g_task != NULL) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    if (!g_use_usb_host) {
        uart_driver_delete(g_uart_num);
    }

#if EDM_HAS_USB_CDC_HOST
    if (g_use_usb_host) {
        usb_close_and_deinit();
    }
#endif
}

esp_err_t edm_transport_reconfigure(const edm_transport_cfg_t *cfg)
{
    if (!cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->baud <= 0) {
        return ESP_ERR_INVALID_ARG;
    }

    g_cfg = *cfg;

    if (cfg->use_usb_host != g_use_usb_host) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (g_use_usb_host) {
#if EDM_HAS_USB_CDC_HOST
        return ESP_OK;
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }

    if (cfg->uart_num != g_uart_num) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    esp_err_t err = uart_apply_config(cfg);
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(g_conn_mtx, portMAX_DELAY);
    g_conn = CONN_DISCONNECTED;
    xSemaphoreGive(g_conn_mtx);
    return ESP_OK;
}

void edm_transport_get_config(edm_transport_cfg_t *out_cfg)
{
    if (!out_cfg) {
        return;
    }
    *out_cfg = g_cfg;
}

void edm_transport_get_stat(edm_stat_t *out)
{
    if (!out) {
        return;
    }
    xSemaphoreTake(g_stat_mtx, portMAX_DELAY);
    *out = g_stat;
    xSemaphoreGive(g_stat_mtx);
}

edm_conn_t edm_transport_conn_state(void)
{
    edm_conn_t c;
    xSemaphoreTake(g_conn_mtx, portMAX_DELAY);
    c = g_conn;
    xSemaphoreGive(g_conn_mtx);
    return c;
}

bool edm_transport_pop_event(edm_evt_t *out)
{
    bool got = false;
    if (!out) {
        return false;
    }

    xSemaphoreTake(g_evt_mtx, portMAX_DELAY);
    if (g_evt_count > 0) {
        *out = g_evt_ring[g_evt_tail];
        g_evt_tail = (g_evt_tail + 1) % EDM_EVT_RINGBUF_LEN;
        g_evt_count--;
        got = true;
    }
    xSemaphoreGive(g_evt_mtx);
    return got;
}

int edm_transport_send_cmd(const char *op, const char *args)
{
    if (!op || !*op) {
        return -1;
    }

    xSemaphoreTake(g_cmd_mtx, portMAX_DELAY);
    if (g_cmd_count >= EDM_CMD_QUEUE_LEN) {
        xSemaphoreGive(g_cmd_mtx);
        return -1;
    }

    cmd_entry_t *e = &g_cmd_queue[g_cmd_head];
    int cmd_id = g_cmd_id++;
    if (args && *args) {
        snprintf(e->line, sizeof(e->line), "CMD,%d,%s,%s\n", cmd_id, op, args);
    } else {
        snprintf(e->line, sizeof(e->line), "CMD,%d,%s\n", cmd_id, op);
    }

    g_cmd_head = (g_cmd_head + 1) % EDM_CMD_QUEUE_LEN;
    g_cmd_count++;
    xSemaphoreGive(g_cmd_mtx);

    return cmd_id;
}
