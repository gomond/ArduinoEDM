#ifndef EDM_TRANSPORT_H
#define EDM_TRANSPORT_H

#include "edm_protocol.h"

#include <stdbool.h>
#include "esp_err.h"
#include "driver/uart.h"

typedef struct {
    uart_port_t uart_num;
    int tx_pin;
    int rx_pin;
    int baud;
    bool use_usb_host;
    uint16_t usb_vid;
    uint16_t usb_pid;
    uint8_t usb_interface_idx;
} edm_transport_cfg_t;

esp_err_t edm_transport_start(const edm_transport_cfg_t *cfg);
void edm_transport_stop(void);
esp_err_t edm_transport_reconfigure(const edm_transport_cfg_t *cfg);
void edm_transport_get_config(edm_transport_cfg_t *out_cfg);

void edm_transport_get_stat(edm_stat_t *out);
edm_conn_t edm_transport_conn_state(void);
bool edm_transport_pop_event(edm_evt_t *out);

int edm_transport_send_cmd(const char *op, const char *args);

#endif
