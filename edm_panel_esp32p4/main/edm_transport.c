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

static uint64_t mono_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000ULL);
}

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

    char linebuf[EDM_MAX_LINE + 4];
    int linelen = 0;
    uint64_t last_hb_ms = 0;
    uint64_t last_stat_ms = mono_ms();

    uint8_t chunk[128];

    while (g_running) {
        int nr = uart_read_bytes(g_uart_num, chunk, sizeof(chunk), pdMS_TO_TICKS(20));
        if (nr > 0) {
            for (int i = 0; i < nr; i++) {
                char c = (char)chunk[i];
                if (c == '\n' || c == '\r') {
                    if (linelen > 0) {
                        linebuf[linelen] = '\0';
                        process_line(linebuf);
                        if (strncmp(linebuf, "STAT,", 5) == 0) {
                            last_stat_ms = mono_ms();
                        }
                        linelen = 0;
                    }
                } else if (linelen < EDM_MAX_LINE) {
                    linebuf[linelen++] = c;
                }
            }
        }

        xSemaphoreTake(g_cmd_mtx, portMAX_DELAY);
        while (g_cmd_count > 0) {
            cmd_entry_t *e = &g_cmd_queue[g_cmd_tail];
            uart_write_bytes(g_uart_num, e->line, strlen(e->line));
            g_cmd_tail = (g_cmd_tail + 1) % EDM_CMD_QUEUE_LEN;
            g_cmd_count--;
        }
        xSemaphoreGive(g_cmd_mtx);

        uint64_t now = mono_ms();
        if (now - last_hb_ms >= EDM_HB_INTERVAL_MS) {
            char hb[32];
            snprintf(hb, sizeof(hb), "HB,%" PRIu64 "\n", now);
            uart_write_bytes(g_uart_num, hb, strlen(hb));
            last_hb_ms = now;
        }

        if (now - last_stat_ms > EDM_LINK_TIMEOUT_MS) {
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

    memset(&g_stat, 0, sizeof(g_stat));
    g_evt_head = g_evt_tail = g_evt_count = 0;
    g_cmd_head = g_cmd_tail = g_cmd_count = 0;
    g_cmd_id = 1;
    g_conn = CONN_DISCONNECTED;

    g_uart_num = cfg->uart_num;

    esp_err_t err = uart_driver_install(g_uart_num, 4096, 0, 0, NULL, 0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    err = uart_apply_config(cfg);
    if (err != ESP_OK) {
        return err;
    }

    g_running = true;
    if (xTaskCreate(transport_task, "edm_transport", 8192, NULL, 8, &g_task) != pdPASS) {
        g_running = false;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "transport started on UART%d", g_uart_num);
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
    uart_driver_delete(g_uart_num);
}

esp_err_t edm_transport_reconfigure(const edm_transport_cfg_t *cfg)
{
    if (!cfg) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->baud <= 0) {
        return ESP_ERR_INVALID_ARG;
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
