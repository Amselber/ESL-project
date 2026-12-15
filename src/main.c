/** @file
 *
 * @brief Application entry point.
 *
 */

#include "app.h"
#include "app_error.h"
#include "app_timer.h"
#include "app_usbd.h"
#include "log.h"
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
 * @brief Function for application main entry.
 */
int main(void) {
  lfclk_init();
  timer_init();
  gpiote_init();

  usb_init();
  log_init();
  cli_init();

  usb_start();

  app_init();

  while (true) {
    while (app_usbd_event_queue_process()) {
      /* Разбираем события USB-стека */
    };
    app_process();
    log_usb_process();
    // cli_process();
  }
}
