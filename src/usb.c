#include "usb.h"
#include "nrf_log.h"
#include "nrf_log_ctrl.h"
#include "nrf_log_default_backends.h"

#include "nrf_log_backend_usb.h"

#include "app_usbd.h"
#include "app_usbd_cdc_acm.h"

#include "cli.h"

#define CLI_RX_CHUNK 64
static uint8_t m_cli_rx_buffer[CLI_RX_CHUNK];

#define READ_SIZE 1

static char m_rx_buffer[READ_SIZE];

static void usb_ev_handler(app_usbd_class_inst_t const *p_inst,
                           app_usbd_cdc_acm_user_event_t event);

/* Make sure that they don't intersect with LOG_BACKEND_USB_CDC_ACM */
#define CDC_ACM_COMM_INTERFACE 2
#define CDC_ACM_COMM_EPIN NRF_DRV_USBD_EPIN3

#define CDC_ACM_DATA_INTERFACE 3
#define CDC_ACM_DATA_EPIN NRF_DRV_USBD_EPIN4
#define CDC_ACM_DATA_EPOUT NRF_DRV_USBD_EPOUT4

APP_USBD_CDC_ACM_GLOBAL_DEF(usb_cdc_acm, usb_ev_handler, CDC_ACM_COMM_INTERFACE,
                            CDC_ACM_DATA_INTERFACE, CDC_ACM_COMM_EPIN,
                            CDC_ACM_DATA_EPIN, CDC_ACM_DATA_EPOUT,
                            APP_USBD_CDC_COMM_PROTOCOL_NONE);

ret_code_t usb_cli_cdc_write(uint8_t const * p_data, size_t length) {
  return app_usbd_cdc_acm_write(&usb_cdc_acm, p_data, length);
}

static void usb_ev_handler(app_usbd_class_inst_t const *p_inst,
                           app_usbd_cdc_acm_user_event_t event) {
  switch (event) {
  case APP_USBD_CDC_ACM_USER_EVT_PORT_OPEN:
    cli_usb_port_open();
    (void)app_usbd_cdc_acm_read(&usb_cdc_acm, m_cli_rx_buffer,
                                sizeof(m_cli_rx_buffer));
    break;

  case APP_USBD_CDC_ACM_USER_EVT_PORT_CLOSE:
    cli_usb_port_close();
    break;

  case APP_USBD_CDC_ACM_USER_EVT_TX_DONE:
    cli_usb_tx_done();
    break;

  case APP_USBD_CDC_ACM_USER_EVT_RX_DONE: {
    ret_code_t ret;
    do {
      size_t size = app_usbd_cdc_acm_rx_size(&usb_cdc_acm);
      if (size > 0) {
        cli_usb_rx(m_cli_rx_buffer, size);
      }
      /* Взводим следующее чтение, пока внутренний буфер не пуст */
      ret = app_usbd_cdc_acm_read(&usb_cdc_acm, m_cli_rx_buffer,
                                  sizeof(m_cli_rx_buffer));
    } while (ret == NRF_SUCCESS);
    break;
  }
  default:
    break;
  }
}

void logs_init() {
  ret_code_t ret = NRF_LOG_INIT(NULL);
  APP_ERROR_CHECK(ret);

  NRF_LOG_DEFAULT_BACKENDS_INIT();
}

void usb_log_cdc_init() {
  logs_init();

  NRF_LOG_INFO("Starting up the test project with USB logging");

  app_usbd_class_inst_t const *class_cdc_acm =
      app_usbd_cdc_acm_class_inst_get(&usb_cdc_acm);
  ret_code_t ret = app_usbd_class_append(class_cdc_acm);
  APP_ERROR_CHECK(ret);
}

void usb_log_cdc_process() {
  while (app_usbd_event_queue_process()) {
    /* Nothing to do */
  }

  LOG_BACKEND_USB_PROCESS();
  NRF_LOG_PROCESS();
}
