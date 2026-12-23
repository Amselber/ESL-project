/** @file
 *
 * @brief Application entry point.
 *
 */

#include "app.h"
#include "app_error.h"
#include "app_timer.h"
#include "nrf_drv_clock.h"
#include "nrf_drv_gpiote.h"
#include "usb.h"
#include <stdbool.h>
#include "cli.h"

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
    app_process();
    usb_log_cdc_process();
    cli_process();
  }
}
