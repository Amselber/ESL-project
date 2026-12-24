#ifndef CLI_CDC_ACM_H
#define CLI_CDC_ACM_H

#include <stdbool.h>
#include <stddef.h>

#if APP_CLI_ENABLED
#include "nrf_cli.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const nrf_cli_transport_api_t cli_cdc_acm_transport_api;

typedef struct {
  nrf_cli_transport_handler_t handler;
  void *p_context;
} cli_cdc_acm_cb_t;

typedef struct {
  nrf_cli_transport_t transport;
  cli_cdc_acm_cb_t *p_cb;
} cli_cdc_acm_transport_t;

/** @brief Определение транспорта CLI поверх второго CDC ACM (аналог NRF_CLI_CDC_ACM_DEF). */
#define NRF_CLI_CDC_ACM_TRANSPORT_DEF(_name)                          \
  static cli_cdc_acm_cb_t _name##_cb;                                 \
  static const cli_cdc_acm_transport_t _name = {                      \
      .transport = {.p_api = &cli_cdc_acm_transport_api},             \
      .p_cb = &_name##_cb,                                            \
  }

/** @brief Добавить CDC-класс CLI в конфигурацию USB-устройства.
 *  Вызывать после инициализации USB-стека и до app_usbd_start(). */
void cli_cdc_acm_class_append(void);

/** @brief Периодический «дожим» TX из главного цикла. */
void cli_cdc_acm_process(void);

#ifdef __cplusplus
}
#endif
#endif /* APP_CLI_ENABLED */

/* Прототипы нужны всегда — при APP_CLI_ENABLED == 0 это заглушки */
void cli_cdc_acm_class_append(void);

#if APP_CLI_ENABLED
void cli_cdc_acm_process(void);
#endif

#endif // CLI_CDC_ACM_H
