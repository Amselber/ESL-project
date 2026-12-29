/** @file
 *
 * @brief Application entry point.
 *
 */

#include "app.h"
#include "app_error.h"
#include "app_timer.h"
#include "cli.h"
#include "nrf_drv_clock.h"
#include "nrf_drv_gpiote.h"
#include "usb.h"
#include <stdbool.h>

// Включаем низкочастотный генератор LFCLK (обязательно для app_timer!)
static void lfclk_init(void) {
  ret_code_t err_code = nrf_drv_clock_init();
  APP_ERROR_CHECK(err_code);

  nrf_drv_clock_lfclk_request(NULL);
  while (!nrf_drv_clock_lfclk_is_running()) {
    // Ждём запуска генератора 32.768 кГц
  }
}

// Инициализируем AppTimer
static void timer_init(void) {
  ret_code_t err_code = app_timer_init();
  APP_ERROR_CHECK(err_code);
}

// Инициализируем GPIOTE
static void gpiote_init(void) {
  ret_code_t err_code = app_timer_init();
  if (!nrf_drv_gpiote_is_init()) {
    err_code = nrf_drv_gpiote_init();
    APP_ERROR_CHECK(err_code);
  }
}

/**
 * @brief Усыпляет ядро до ближайшего события (прерывания).
 *
 * Последовательность WFE/SEV/WFE — та же, что в nrf_pwr_mgmt_run() из SDK:
 *   - первый WFE: если событие уже накоплено, вернётся сразу, иначе уснёт;
 *   - SEV + WFE: гасим событие, чтобы следующий вызов WFE точно спал.
 *
 * Безопасно, потому что все источники работы (RTC app_timer, USBD, GPIOTE)
 * поднимают прерывание: если прерывание уже ожидает обработки, WFE не
 * усыпит ядро, а вернётся сразу и цикл ещё раз всё обработает.
 */
static void sleep_until_event(void) {
  __WFE();
  __SEV();
  __WFE();
}

/**
 * @brief Function for application main entry.
 */
int main(void) {
  lfclk_init();
  timer_init();
  gpiote_init();

  usb_log_cdc_init();
  cli_init();
  app_init();

  while (true) {
    bool work = false;

    work |= app_process();
    work |= usb_log_cdc_process();
    cli_process();

    if (!work) {
      sleep_until_event();
    }
  }
}
