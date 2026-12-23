#include <stdbool.h>
#include <stdint.h>

#include "cli.h"
#include "cli_cdc_acm.h"

#include "app.h"
#include "app_error.h"
#include "nrf_cli.h"
#include "nrf_log.h"

#define CLI_LOG_QUEUE_SIZE 4

NRF_CLI_CDC_ACM_TRANSPORT_DEF(m_cli_cdc_acm_transport);

NRF_CLI_DEF(m_cli_cdc_acm, "hsv_cli:~$ ", &m_cli_cdc_acm_transport.transport,
            '\r', CLI_LOG_QUEUE_SIZE);

/* ------------------------------ команды ---------------------------- */
static bool parse_u32(char const *p_str, uint32_t *p_out) {
  uint32_t val = 0;

  if (p_str == NULL || *p_str == '\0') {
    return false;
  }
  while (*p_str != '\0') {
    if (*p_str < '0' || *p_str > '9') {
      return false;
    }
    val = val * 10u + (uint32_t)(*p_str - '0');
    if (val > 100000u) {
      return false;
    }
    p_str++;
  }
  *p_out = val;
  return true;
}

static void cmd_hsv(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  uint16_t h;
  uint8_t s, v;

  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }

  if (argc == 1) { /* показать текущий цвет */
    app_hsv_get(&h, &s, &v);
    nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "HSV(%d, %d, %d)\r\n", h, s, v);
    return;
  }

  if (argc != 4) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "Usage: hsv <H 0..359> <S 0..100> <V 0..100>\r\n");
    return;
  }

  uint32_t hh, ss, vv;
  if (!parse_u32(argv[1], &hh) || !parse_u32(argv[2], &ss) ||
      !parse_u32(argv[3], &vv) || hh > 359 || ss > 100 || vv > 100) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR, "Bad arguments\r\n");
    return;
  }

  app_hsv_set((uint16_t)hh, (uint8_t)ss, (uint8_t)vv);
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "HSV(%d, %d, %d)\r\n", hh, ss, vv);
}
NRF_CLI_CMD_REGISTER(hsv, NULL, "Get/set HSV color: hsv [<H> <S> <V>]", cmd_hsv);

/* ------------------------------ init/process ----------------------- */
void cli_init(void) {
  ret_code_t ret;

  /* blocking = false (enable(true) транспортом не поддерживается),
   * logging_enable = false — логи остаются на USB-логбэкенде. */
  ret = nrf_cli_init(&m_cli_cdc_acm, NULL, false, false, NRF_LOG_SEVERITY_INFO);
  APP_ERROR_CHECK(ret);

  ret = nrf_cli_start(&m_cli_cdc_acm);
  APP_ERROR_CHECK(ret);
}

void cli_process(void) {
  cli_cdc_acm_process();
  nrf_cli_process(&m_cli_cdc_acm);
}
