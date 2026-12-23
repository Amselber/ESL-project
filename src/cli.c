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

/* ------------------------- разбор аргументов ----------------------- */
static bool parse_u32(char const *p_str, uint32_t *p_out) {
  uint32_t val = 0;

  if ((p_str == NULL) || (*p_str == '\0')) {
    return false;
  }

  while (*p_str != '\0') {
    if ((*p_str < '0') || (*p_str > '9')) {
      return false;
    }
    val = val * 10u + (uint32_t)(*p_str - '0');
    if (val > 100000u) {
      return false; /* защита от переполнения */
    }
    p_str++;
  }

  *p_out = val;
  return true;
}

/* ------------------------------- help ------------------------------ */
static void cmd_help(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  UNUSED_PARAMETER(argc);
  UNUSED_PARAMETER(argv);

  /* Печатает "Available commands:" и список всех зарегистрированных
   * через NRF_CLI_CMD_REGISTER команд с их описаниями. */
  nrf_cli_help_print(p_cli, NULL, 0);
}
NRF_CLI_CMD_REGISTER(help, NULL, "Print available commands", cmd_help);

/* -------------------------------- HSV ------------------------------ */
static void cmd_hsv(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  uint16_t h;
  uint8_t s, v;
  uint32_t hh, ss, vv;

  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }

  if (argc == 1) { /* без аргументов — показать текущий цвет */
    app_hsv_get(&h, &s, &v);
    nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "HSV(%d, %d, %d)\r\n", (int)h,
                    (int)s, (int)v);
    return;
  }

  if (argc != 4) {
    nrf_cli_fprintf(
        p_cli, NRF_CLI_ERROR,
        "Usage: HSV <hue 0..359> <saturation 0..100> <value 0..100>\r\n");
    return;
  }

  if (!parse_u32(argv[1], &hh) || !parse_u32(argv[2], &ss) ||
      !parse_u32(argv[3], &vv) || (hh > 359) || (ss > 100) || (vv > 100)) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "HSV: bad arguments, expected H=0..359 S=0..100 V=0..100\r\n");
    return;
  }

  app_hsv_set((uint16_t)hh, (uint8_t)ss, (uint8_t)vv);
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "Color set to H=%d S=%d V=%d\r\n",
                  (int)hh, (int)ss, (int)vv);
}
NRF_CLI_CMD_REGISTER(HSV, NULL, "Set color in HSV: HSV <hue> <saturation> <value>",
                     cmd_hsv);
/* При желании принимать и нижний регистр (nrf_cli различает регистр):
 * NRF_CLI_CMD_REGISTER(hsv, NULL, "Set color in HSV (alias)", cmd_hsv);
 */

/* -------------------------------- RGB ------------------------------ */
static void cmd_rgb(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  uint32_t r, g, b;

  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }

  if (argc != 4) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "Usage: RGB <red 0..255> <green 0..255> <blue 0..255>\r\n");
    return;
  }

  if (!parse_u32(argv[1], &r) || !parse_u32(argv[2], &g) ||
      !parse_u32(argv[3], &b) || (r > 255) || (g > 255) || (b > 255)) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "RGB: bad arguments, expected 0..255\r\n");
    return;
  }

  app_rgb_set((uint8_t)r, (uint8_t)g, (uint8_t)b);
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "Color set to R=%d G=%d B=%d\r\n",
                  (int)r, (int)g, (int)b);
}
NRF_CLI_CMD_REGISTER(RGB, NULL, "Set color in RGB: RGB <red> <green> <blue>",
                     cmd_rgb);
/* NRF_CLI_CMD_REGISTER(rgb, NULL, "Set color in RGB (alias)", cmd_rgb); */

/* ------------------------------ init/process ----------------------- */
void cli_init(void) {
  ret_code_t ret;

  ret = nrf_cli_init(&m_cli_cdc_acm, NULL, false, false, NRF_LOG_SEVERITY_INFO);
  APP_ERROR_CHECK(ret);

  ret = nrf_cli_start(&m_cli_cdc_acm);
  APP_ERROR_CHECK(ret);
}

void cli_process(void) {
  cli_cdc_acm_process();
  nrf_cli_process(&m_cli_cdc_acm);
}
