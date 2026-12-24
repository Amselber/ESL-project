#include <stdbool.h>
#include <stdint.h>

#include "cli.h"
#include "cli_cdc_acm.h"

#include "app.h"
#include "app_error.h"
#include "nrf_cli.h"
#include "nrf_log.h"
#include "app_config.h"

#if APP_CLI_ENABLED

#if !NRF_CLI_ENABLED
#error "APP_CLI_ENABLED is 1, but NRF_CLI_ENABLED is 0"
#endif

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

/* ------------------------------- help ------------------------------ *
 * nrf_cli_help_print() печатает справку только по активной команде и её
 * подкомандам (active_cmd.p_subcmd), поэтому для вывода списка всех команд
 * перечисляем секцию cli_command — ту же, из которой nrf_cli ищет команды
 * при разборе строки.
 * ------------------------------------------------------------------ */
NRF_SECTION_DEF(cli_command, nrf_cli_cmd_entry_t);
#define CLI_CMD_COUNT NRF_SECTION_ITEM_COUNT(cli_command, nrf_cli_cmd_entry_t)
#define CLI_CMD_GET(i)                                                         \
  NRF_SECTION_ITEM_GET(cli_command, nrf_cli_cmd_entry_t, (i))

#define HELP_MAX_CMDS 16 /* запас на будущие команды */

static void cmd_help(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  nrf_cli_static_entry_t const *cmds[HELP_MAX_CMDS];
  size_t cnt = 0;

  UNUSED_PARAMETER(argc);
  UNUSED_PARAMETER(argv);

  for (size_t i = 0; i < CLI_CMD_COUNT; i++) {
    nrf_cli_cmd_entry_t const *p_cmd = CLI_CMD_GET(i);

    if (p_cmd->is_dynamic) { /* корневые команды только статические */
      continue;
    }
    if ((p_cmd->u.p_static == NULL) || (p_cmd->u.p_static->p_syntax == NULL)) {
      continue;
    }
    if (cnt < HELP_MAX_CMDS) {
      cmds[cnt++] = p_cmd->u.p_static;
    }
  }

  /* Сортировка вставками по имени — порядок в секции зависит от линковки */
  for (size_t i = 1; i < cnt; i++) {
    nrf_cli_static_entry_t const *key = cmds[i];
    size_t j = i;
    while ((j > 0) && (strcmp(cmds[j - 1]->p_syntax, key->p_syntax) > 0)) {
      cmds[j] = cmds[j - 1];
      j--;
    }
    cmds[j] = key;
  }

  /* Ширина колонки имён — как в nrf_cli_help_print() */
  size_t width = 0;
  for (size_t i = 0; i < cnt; i++) {
    size_t len = strlen(cmds[i]->p_syntax);
    if (len > width) {
      width = len;
    }
  }
  width += 2;

  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "Available commands:\r\n");
  for (size_t i = 0; i < cnt; i++) {
    nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "  %-*s - %s\r\n", (int)width,
                    cmds[i]->p_syntax,
                    (cmds[i]->p_help != NULL) ? cmds[i]->p_help : "");
  }
}
NRF_CLI_CMD_REGISTER(help, NULL, "Print available commands", cmd_help);

/* ------------------------------- help ------------------------------ */
// static void cmd_help(nrf_cli_t const *p_cli, size_t argc, char **argv) {
//   // UNUSED_PARAMETER(argc);
//   // UNUSED_PARAMETER(argv);

//   // /* Печатает "Available commands:" и список всех зарегистрированных
//   //  * через NRF_CLI_CMD_REGISTER команд с их описаниями. */
//   // nrf_cli_help_print(p_cli, NULL, 0);
//   UNUSED_PARAMETER(argc);
//   UNUSED_PARAMETER(argv);

//   nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "Available commands:\r\n");

//   for (size_t i = 0; i < CLI_CMD_COUNT; i++) {
//     nrf_cli_cmd_entry_t const *p_cmd = CLI_CMD_GET(i);
//     if (p_cmd->is_dynamic || (p_cmd->u.p_static == NULL) ||
//         (p_cmd->u.p_static->p_syntax == NULL)) {
//       continue;
//     }
//     nrf_cli_fprintf(
//         p_cli, NRF_CLI_NORMAL, "  %-12s - %s\r\n",
//         p_cmd->u.p_static->p_syntax, (p_cmd->u.p_static->p_help != NULL) ?
//         p_cmd->u.p_static->p_help : "");
//   }
// }
// NRF_CLI_CMD_REGISTER(help, NULL, "Print available commands", cmd_help);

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
    nrf_cli_fprintf(
        p_cli, NRF_CLI_ERROR,
        "HSV: bad arguments, expected H=0..359 S=0..100 V=0..100\r\n");
    return;
  }

  app_hsv_set((uint16_t)hh, (uint8_t)ss, (uint8_t)vv);
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "Color set to H=%d S=%d V=%d\r\n",
                  (int)hh, (int)ss, (int)vv);
}
NRF_CLI_CMD_REGISTER(HSV, NULL,
                     "Set color in HSV: HSV <hue> <saturation> <value>",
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

#else /* APP_CLI_ENABLED == 0 */

void cli_init(void) {}
void cli_process(void) {}

#endif /* APP_CLI_ENABLED */
