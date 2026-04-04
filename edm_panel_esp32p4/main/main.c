#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_check.h"

#include "lvgl.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "bsp_board_extra.h"

#include "edm_ui.h"
#include "edm_transport.h"

static const char *TAG = "edm_panel";

#ifndef EDM_UART_NUM
#define EDM_UART_NUM UART_NUM_0
#endif

#ifndef EDM_UART_TX_PIN
#define EDM_UART_TX_PIN 37
#endif

#ifndef EDM_UART_RX_PIN
#define EDM_UART_RX_PIN 38
#endif

#ifndef EDM_TRANSPORT_USE_USB_HOST
#define EDM_TRANSPORT_USE_USB_HOST 1
#endif

static void stat_refresh_timer_cb(lv_timer_t *t)
{
    (void)t;
    edm_stat_t stat;
    edm_transport_get_stat(&stat);
    ui_update_stat(&stat);
    ui_set_conn(edm_transport_conn_state());
}

static void evt_poll_timer_cb(lv_timer_t *t)
{
    (void)t;
    edm_evt_t evt;
    while (edm_transport_pop_event(&evt)) {
        ui_add_event(&evt);
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());

    bsp_display_cfg_t disp_cfg = {
        .lvgl_port_cfg = ESP_LVGL_PORT_INIT_CONFIG(),
        .buffer_size = BSP_LCD_DRAW_BUFF_SIZE,
        .double_buffer = BSP_LCD_DRAW_BUFF_DOUBLE,
        .flags = {
            .buff_dma = true,
            .buff_spiram = true,
            .sw_rotate = false,
        }
    };
    bsp_display_start_with_config(&disp_cfg);

    bsp_display_backlight_on();

    edm_transport_cfg_t transport_cfg = {
        .uart_num = EDM_UART_NUM,
        .tx_pin = EDM_UART_TX_PIN,
        .rx_pin = EDM_UART_RX_PIN,
        .baud = 115200,
        .use_usb_host = (EDM_TRANSPORT_USE_USB_HOST != 0),
        .usb_vid = 0,
        .usb_pid = 0,
        .usb_interface_idx = 0,
    };

    esp_err_t err = edm_transport_start(&transport_cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "transport start failed (%s), running UI without serial", esp_err_to_name(err));
    }

    bsp_display_lock(0);
    ui_build(BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_refr_now(NULL);
    lv_timer_create(stat_refresh_timer_cb, 100, NULL);
    lv_timer_create(evt_poll_timer_cb, 200, NULL);
    bsp_display_unlock();

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
