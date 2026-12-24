#include <stdbool.h>
#include <stdint.h>

#include "cli.h"
#include "cli_cdc_acm.h"

#include "app.h"
#include "app_config.h"
#include "app_error.h"
#include "color_pallete.h"
#include "nrf_cli.h"
#include "nrf_log.h"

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

/* -------------------------- палитра цветов -------------------------- */
#define PALETTE_NAME_MAX (COLOR_NAME_MAX_LEN - 1)

static bool color_name_valid(char const *p_name) {
  if ((p_name == NULL) || (p_name[0] == '\0')) {
    return false;
  }
  return strlen(p_name) <= PALETTE_NAME_MAX;
}

static bool color_name_char_ok(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || (c == '_') || (c == '-');
}

static bool color_name_ok(char const *p_name) {
  if (!color_name_valid(p_name)) {
    return false;
  }
  for (char const *p = p_name; *p != '\0'; p++) {
    if (!color_name_char_ok(*p)) {
      return false;
    }
  }
  return true;
}

static void palette_print_err(nrf_cli_t const *p_cli, ret_code_t code) {
  if (code == NRF_ERROR_NO_MEM) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR, "Palette is full (max %d colors)\r\n",
                    COLOR_PALETTE_MAX);
  } else if (code == NRF_ERROR_NOT_FOUND) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR, "No such color\r\n");
  } else {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "Bad color name (1..%d chars: [A-Za-z0-9_-])\r\n",
                    PALETTE_NAME_MAX);
  }
}

/* add_rgb_color <r> <g> <b> <name> */
static void cmd_add_rgb_color(nrf_cli_t const *p_cli, size_t argc,
                              char **argv) {
  uint32_t r, g, b;

  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }
  if ((argc != 5) || !color_name_ok(argv[4]) || !parse_u32(argv[1], &r) ||
      !parse_u32(argv[2], &g) || !parse_u32(argv[3], &b) || (r > 255) ||
      (g > 255) || (b > 255)) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "Usage: add_rgb_color <r 0..255> <g 0..255> <b 0..255> "
                    "<name>\r\n");
    return;
  }

  hsv_color_t c;
  /* rgb -> hsv: та же формула, что в app.c */
  uint8_t max = (r > g) ? ((r > b) ? (uint8_t)r : (uint8_t)b)
                        : ((g > b) ? (uint8_t)g : (uint8_t)b);
  uint8_t min = (r < g) ? ((r < b) ? (uint8_t)r : (uint8_t)b)
                        : ((g < b) ? (uint8_t)g : (uint8_t)b);
  uint8_t delta = (uint8_t)(max - min);
  c.v = (uint8_t)((max * 100u) / 255u);
  c.s = (max == 0) ? 0 : (uint8_t)((delta * 100u) / max);
  c.h = 0;
  if (delta != 0) {
    int32_t h;
    if (max == r) {
      h = (60 * ((int32_t)g - (int32_t)b)) / (int32_t)delta;
    } else if (max == g) {
      h = 120 + (60 * ((int32_t)b - (int32_t)r)) / (int32_t)delta;
    } else {
      h = 240 + (60 * ((int32_t)r - (int32_t)g)) / (int32_t)delta;
    }
    if (h < 0) {
      h += 360;
    }
    c.h = (uint16_t)(h % 360);
  }

  ret_code_t ret = color_palette_set(argv[4], &c);
  if (ret != NRF_SUCCESS) {
    palette_print_err(p_cli, ret);
    return;
  }
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL,
                  "Color '%s' stored: H=%d S=%d V=%d\r\n", argv[4], (int)c.h,
                  (int)c.s, (int)c.v);
}
NRF_CLI_CMD_REGISTER(add_rgb_color, NULL,
                     "Add RGB color: add_rgb_color <r> <g> <b> <name>",
                     cmd_add_rgb_color);

/* add_hsv_color <h> <s> <v> <name> */
static void cmd_add_hsv_color(nrf_cli_t const *p_cli, size_t argc,
                              char **argv) {
  uint32_t h, s, v;

  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }
  if ((argc != 5) || !color_name_ok(argv[4]) || !parse_u32(argv[1], &h) ||
      !parse_u32(argv[2], &s) || !parse_u32(argv[3], &v) || (h > 359) ||
      (s > 100) || (v > 100)) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "Usage: add_hsv_color <h 0..359> <s 0..100> <v 0..100> "
                    "<name>\r\n");
    return;
  }

  hsv_color_t c = {.h = (uint16_t)h, .s = (uint8_t)s, .v = (uint8_t)v};
  ret_code_t ret = color_palette_set(argv[4], &c);
  if (ret != NRF_SUCCESS) {
    palette_print_err(p_cli, ret);
    return;
  }
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL,
                  "Color '%s' stored: H=%d S=%d V=%d\r\n", argv[4], (int)h,
                  (int)s, (int)v);
}
NRF_CLI_CMD_REGISTER(add_hsv_color, NULL,
                     "Add HSV color: add_hsv_color <h> <s> <v> <name>",
                     cmd_add_hsv_color);

/* add_current_color <name> */
static void cmd_add_current_color(nrf_cli_t const *p_cli, size_t argc,
                                  char **argv) {
  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }
  if ((argc != 2) || !color_name_ok(argv[1])) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR,
                    "Usage: add_current_color <name>\r\n");
    return;
  }

  hsv_color_t c;
  app_hsv_get(&c.h, &c.s, &c.v);
  ret_code_t ret = color_palette_set(argv[1], &c);
  if (ret != NRF_SUCCESS) {
    palette_print_err(p_cli, ret);
    return;
  }
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL,
                  "Current color stored as '%s': H=%d S=%d V=%d\r\n", argv[1],
                  (int)c.h, (int)c.s, (int)c.v);
}
NRF_CLI_CMD_REGISTER(
    add_current_color, NULL,
    "Save current color under a name: add_current_color <name>",
    cmd_add_current_color);

/* del_color <name> */
static void cmd_del_color(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }
  if (argc != 2) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR, "Usage: del_color <name>\r\n");
    return;
  }

  ret_code_t ret = color_palette_remove(argv[1]);
  if (ret != NRF_SUCCESS) {
    palette_print_err(p_cli, ret);
    return;
  }
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "Color '%s' removed\r\n", argv[1]);
}
NRF_CLI_CMD_REGISTER(del_color, NULL, "Delete saved color: del_color <name>",
                     cmd_del_color);

/* apply_color <name> */
static void cmd_apply_color(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }
  if (argc != 2) {
    nrf_cli_fprintf(p_cli, NRF_CLI_ERROR, "Usage: apply_color <name>\r\n");
    return;
  }

  hsv_color_t c;
  ret_code_t ret = color_palette_find(argv[1], &c);
  if (ret != NRF_SUCCESS) {
    palette_print_err(p_cli, ret);
    return;
  }

  app_hsv_set(c.h, c.s, c.v);
  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL,
                  "Color set to '%s': H=%d S=%d V=%d\r\n", argv[1], (int)c.h,
                  (int)c.s, (int)c.v);
}
NRF_CLI_CMD_REGISTER(apply_color, NULL, "Apply saved color: apply_color <name>",
                     cmd_apply_color);

/* list_colors */
static void cmd_list_colors(nrf_cli_t const *p_cli, size_t argc, char **argv) {
  UNUSED_PARAMETER(argc);
  UNUSED_PARAMETER(argv);

  if (nrf_cli_help_requested(p_cli)) {
    nrf_cli_help_print(p_cli, NULL, 0);
    return;
  }

  size_t n = color_palette_count();
  if (n == 0) {
    nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "No saved colors\r\n");
    return;
  }

  nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "Saved colors (%d/%d):\r\n", (int)n,
                  COLOR_PALETTE_MAX);
  for (size_t i = 0; i < n; i++) {
    named_color_t e;
    if (color_palette_get(i, &e)) {
      nrf_cli_fprintf(p_cli, NRF_CLI_NORMAL, "  %d. %-12s H=%d S=%d V=%d\r\n",
                      (int)(i + 1), e.name, (int)e.hsv.h, (int)e.hsv.s,
                      (int)e.hsv.v);
    }
  }
}
NRF_CLI_CMD_REGISTER(list_colors, NULL, "List saved colors", cmd_list_colors);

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
