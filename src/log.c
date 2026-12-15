#include "log.h"

#include "nrf_log.h"
#include "nrf_log_backend_usb.h"
#include "nrf_log_ctrl.h"
#include "nrf_log_default_backends.h"

void log_init(void) {
  ret_code_t err_code = NRF_LOG_INIT(NULL);
  APP_ERROR_CHECK(err_code);

  NRF_LOG_INFO("Starting up the project with USB logging");

  NRF_LOG_DEFAULT_BACKENDS_INIT();
}

void log_usb_process(void) {

  while (NRF_LOG_PROCESS()) {
    LOG_BACKEND_USB_PROCESS();
  }

  LOG_BACKEND_USB_PROCESS();
}
