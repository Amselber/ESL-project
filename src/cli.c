#include <stdbool.h>
#include <stdint.h>

#include "cli.h"
#include "usb.h"
#include "app.h"

#include "app_error.h"
#include "nrf_cli.h"
#include "nrf_log.h"

/* ---------------------------- настройки ---------------------------- */
#define CLI_LOG_QUEUE_SIZE   4
#define CLI_USB_RX_BUF_SIZE  256
#define CLI_USB_TX_BUF_SIZE  1024
#define CLI_USB_TX_CHUNK     64    /* = размер bulk-эндпоинта FS USB */

/* -------------------------- кольцевой буфер ------------------------ */
typedef struct {
  uint8_t *p_buf;
  uint16_t size;
  uint16_t head;   /* запись */
  uint16_t tail;   /* чтение */
  uint16_t count;
} cli_ring_t;

static void ring_init(cli_ring_t *p_r, uint8_t *p_buf, uint16_t size) {
  p_r->p_buf = p_buf;
  p_r->size = size;
  p_r->head = 0;
  p_r->tail = 0;
  p_r->count = 0;
}

static uint16_t ring_put(cli_ring_t *p_r, uint8_t const *p_src, uint16_t len) {
  uint16_t written = 0;
  while (written < len && p_r->count < p_r->size) {
    p_r->p_buf[p_r->head] = p_src[written++];
    p_r->head = (uint16_t)((p_r->head + 1) % p_r->size);
    p_r->count++;
  }
  return written;
}

static uint16_t ring_get(cli_ring_t *p_r, uint8_t *p_dst, uint16_t len) {
  uint16_t read = 0;
  while (read < len && p_r->count > 0) {
    p_dst[read++] = p_r->p_buf[p_r->tail];
    p_r->tail = (uint16_t)((p_r->tail + 1) % p_r->size);
    p_r->count--;
  }
  return read;
}

static void ring_skip(cli_ring_t *p_r, uint16_t len) {
  while (len-- && p_r->count > 0) {
    p_r->tail = (uint16_t)((p_r->tail + 1) % p_r->size);
    p_r->count--;
  }
}

static void ring_flush(cli_ring_t *p_r) {
  p_r->head = 0;
  p_r->tail = 0;
  p_r->count = 0;
}

/* ------------------------------ транспорт -------------------------- */
typedef struct {
  nrf_cli_transport_t transport;
  cli_ring_t rx;
  cli_ring_t tx;
  uint16_t tx_inflight; /* сколько байт уже отдано USB и ждёт TX_DONE */
  bool tx_busy;
  bool port_open;
} cli_usb_cb_t;

static uint8_t m_rx_storage[CLI_USB_RX_BUF_SIZE];
static uint8_t m_tx_storage[CLI_USB_TX_BUF_SIZE];
static cli_usb_cb_t m_cb;

static ret_code_t cli_usb_write(nrf_cli_transport_t const *p_transport,
                                char const *p_buffer, size_t length);
static ret_code_t cli_usb_read(nrf_cli_transport_t const *p_transport,
                               char *p_buffer, size_t length);

static nrf_cli_transport_api_t const m_transport_api = {
    .write = cli_usb_write,
    .read  = cli_usb_read,
};

NRF_CLI_DEF(m_cli_usb, "hsv_cli:~$ ", &m_cb.transport, '\r',
            CLI_LOG_QUEUE_SIZE);

static void cli_usb_notify(nrf_cli_transport_evt_t evt) {
  if (m_cb.transport.handler != NULL) {
    m_cb.transport.handler(evt, m_cb.transport.p_context);
  }
}

/* Отправляем следующий кусок из TX-кольца. Буфер USB нельзя переиспользовать
 * до TX_DONE, поэтому tail сдвигается только в cli_usb_tx_done(). */
static void cli_usb_tx_kick(void) {
  if (!m_cb.port_open || m_cb.tx_busy || m_cb.tx.count == 0) {
    return;
  }

  uint16_t chunk = m_cb.tx.count;
  uint16_t to_end = (uint16_t)(m_cb.tx.size - m_cb.tx.tail);
  if (chunk > to_end) {
    chunk = to_end;
  }
  if (chunk > CLI_USB_TX_CHUNK) {
    chunk = CLI_USB_TX_CHUNK;
  }

  if (usb_cli_cdc_write(&m_cb.tx.p_buf[m_cb.tx.tail], chunk) == NRF_SUCCESS) {
    m_cb.tx_busy = true;
    m_cb.tx_inflight = chunk;
  }
  /* NRF_ERROR_BUSY — попробуем ещё раз из cli_process() */
}

/* --- API транспорта, вызывается из nrf_cli --- */

static ret_code_t cli_usb_write(nrf_cli_transport_t const *p_transport,
                                char const *p_buffer, size_t length) {
  (void)p_transport;

  if (!m_cb.port_open) {
    return NRF_SUCCESS; /* хост ещё не открыл порт — вывод теряем */
  }

  uint16_t written =
      ring_put(&m_cb.tx, (uint8_t const *)p_buffer, (uint16_t)length);
  cli_usb_tx_kick();

  return (written == (uint16_t)length) ? NRF_SUCCESS : NRF_ERROR_NO_MEM;
}

static ret_code_t cli_usb_read(nrf_cli_transport_t const *p_transport,
                               char *p_buffer, size_t length) {
  (void)p_transport;

  uint16_t got = ring_get(&m_cb.rx, (uint8_t *)p_buffer, (uint16_t)length);
  return (got > 0) ? NRF_SUCCESS : NRF_ERROR_NOT_FOUND;
}

/* --- события из usb.c --- */

void cli_usb_port_open(void) {
  m_cb.port_open = true;
  m_cb.tx_busy = false;
  m_cb.tx_inflight = 0;
  ring_flush(&m_cb.rx);
  ring_flush(&m_cb.tx);
}

void cli_usb_port_close(void) {
  m_cb.port_open = false;
  m_cb.tx_busy = false;
  m_cb.tx_inflight = 0;
  ring_flush(&m_cb.rx);
  ring_flush(&m_cb.tx);
}

void cli_usb_tx_done(void) {
  m_cb.tx_busy = false;

  if (m_cb.tx_inflight > 0) {
    ring_skip(&m_cb.tx, m_cb.tx_inflight);
    m_cb.tx_inflight = 0;
  }

  if (m_cb.tx.count > 0) {
    cli_usb_tx_kick();
  } else {
    cli_usb_notify(NRF_CLI_TRANSPORT_EVT_TX_RDY);
  }
}

void cli_usb_rx(uint8_t const *p_data, size_t length) {
  (void)ring_put(&m_cb.rx, p_data, (uint16_t)length);
  cli_usb_notify(NRF_CLI_TRANSPORT_EVT_RX_RDY);
}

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

  if (argc == 1) { /* hsv — показать текущий цвет */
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

  ring_init(&m_cb.rx, m_rx_storage, CLI_USB_RX_BUF_SIZE);
  ring_init(&m_cb.tx, m_tx_storage, CLI_USB_TX_BUF_SIZE);
  m_cb.tx_busy = false;
  m_cb.tx_inflight = 0;
  m_cb.port_open = false;

  m_cb.transport.p_api = &m_transport_api;
  m_cb.transport.p_context = NULL; /* заполнит nrf_cli_init() */
  m_cb.transport.handler = NULL;

  /* logging_enable = false — логи остаются на USB-логбэкенде (первый COM-порт) */
  ret = nrf_cli_init(&m_cli_usb, NULL, true, false, NRF_LOG_SEVERITY_INFO);
  APP_ERROR_CHECK(ret);

  ret = nrf_cli_start(&m_cli_usb);
  APP_ERROR_CHECK(ret);
}

void cli_process(void) {
  cli_usb_tx_kick(); /* дотягиваем TX, если USB был занят */
  nrf_cli_process(&m_cli_usb);
}
