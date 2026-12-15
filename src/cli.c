#include "cli.h"
#include "app_error.h"
#include "nrf_cli.h"
#include "nrf_cli_cdc_acm.h"
#include "nrf_log_types.h"
#include "sdk_errors.h"
#include <stdbool.h>

NRF_CLI_CDC_ACM_DEF(m_cli_cdc_acm_transport);

NRF_CLI_DEF(m_cli_cdc_acm, "nrf> ", &m_cli_cdc_acm_transport.transport, '\r',
    256);


void cli_init(void) {
  ret_code_t err;
  // Регистрирует 2-й CDC ACM (интерфейсы 2, 3) в уже инициализированном
  // USB-стеке добавить CLI CDC ACM в USB
  err =
      app_usbd_class_append(app_usbd_cdc_acm_class_inst_get(&nrf_cli_cdc_acm));
  APP_ERROR_CHECK(err);

  ret_code_t err_code =
      nrf_cli_init(&m_cli_cdc_acm, NULL, true, true, NRF_LOG_SEVERITY_INFO);
  APP_ERROR_CHECK(err_code);

  err_code = nrf_cli_start(&m_cli_cdc_acm);
  APP_ERROR_CHECK(err_code);
}

void cli_process(void) {
  nrf_cli_process(&m_cli_cdc_acm);
  nrf_cli_cdc_acm_process();
}
