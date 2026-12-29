#include "usb.h"
#include "cli_cdc_acm.h"

#include "app_usbd.h"
#include "nrf_log.h"
#include "nrf_log_backend_usb.h"
#include "nrf_log_ctrl.h"
#include "nrf_log_default_backends.h"

void usb_log_cdc_init(void) {
  ret_code_t ret = NRF_LOG_INIT(NULL);
  APP_ERROR_CHECK(ret);

  NRF_LOG_DEFAULT_BACKENDS_INIT(); /* LOG_BACKEND_USB_INIT_STACK=1 — тут стартует стек USB */

  /* Второй CDC ACM (интерфейсы 2/3) — транспорт CLI.
   * Добавляем после инициализации стека и до app_usbd_start(). */
  cli_cdc_acm_class_append();

  NRF_LOG_INFO("USB logging started, CLI on second CDC ACM");
}

bool usb_log_cdc_process(void) {
  bool did_work = false;

  while (app_usbd_event_queue_process()) {
    did_work = true;
  }
  LOG_BACKEND_USB_PROCESS();
  NRF_LOG_PROCESS();

  return did_work;
}
