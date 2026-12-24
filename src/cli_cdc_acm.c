#include "cli_cdc_acm.h"

#include <stdint.h>

#include "app_error.h"
#include "app_usbd.h"
#include "app_usbd_cdc_acm.h"
#include "nrf_assert.h"
#include "nrf_drv_usbd.h"
#include "nrf_log.h"
#include "nrf_queue.h"
#include "app_config.h"

#if APP_CLI_ENABLED

/* ------------------------------------------------------------------ *
 * Интерфейсы и эндпоинты CLI-порта (не пересекаются с лог-портом:
 * интерфейсы 0/1, EPIN1, EPIN2, EPOUT1)
 * ------------------------------------------------------------------ */
#define CLI_CDC_COMM_INTERFACE 2
#define CLI_CDC_DATA_INTERFACE 3
#define CLI_CDC_COMM_EPIN NRF_DRV_USBD_EPIN3
#define CLI_CDC_DATA_EPIN NRF_DRV_USBD_EPIN4
#define CLI_CDC_DATA_EPOUT NRF_DRV_USBD_EPOUT4

/* Защита от случайного пересечения с USB-логбэкендом */
#if defined(LOG_BACKEND_USB_CDC_ACM_COMM_INTERFACE)
STATIC_ASSERT(CLI_CDC_COMM_INTERFACE != LOG_BACKEND_USB_CDC_ACM_COMM_INTERFACE);
STATIC_ASSERT(CLI_CDC_DATA_INTERFACE != LOG_BACKEND_USB_CDC_ACM_DATA_INTERFACE);
STATIC_ASSERT(CLI_CDC_COMM_EPIN != LOG_BACKEND_USB_CDC_ACM_COMM_EPIN);
STATIC_ASSERT(CLI_CDC_DATA_EPIN != LOG_BACKEND_USB_CDC_ACM_DATA_EPIN);
STATIC_ASSERT(CLI_CDC_DATA_EPOUT != LOG_BACKEND_USB_CDC_ACM_DATA_EPOUT);
#endif

#define CLI_RX_QUEUE_SIZE (4 * NRF_DRV_USBD_EPSIZE)
#define CLI_TX_BUFFER_SIZE 512 /* должно быть >= 2 * NRF_DRV_USBD_EPSIZE */
#define CLI_TX_WAIT_ITERS                                                      \
  200 /* сколько раз прогнать очередь событий, прежде чем сдаться */

static void cli_cdc_acm_user_ev_handler(app_usbd_class_inst_t const *p_inst,
                                        app_usbd_cdc_acm_user_event_t event);

APP_USBD_CDC_ACM_GLOBAL_DEF(m_cli_cdc_acm, cli_cdc_acm_user_ev_handler,
                            CLI_CDC_COMM_INTERFACE, CLI_CDC_DATA_INTERFACE,
                            CLI_CDC_COMM_EPIN, CLI_CDC_DATA_EPIN,
                            CLI_CDC_DATA_EPOUT,
                            APP_USBD_CDC_COMM_PROTOCOL_AT_V250);

/* ------------------------------- RX ------------------------------- */
NRF_QUEUE_DEF(uint8_t, m_rx_queue, CLI_RX_QUEUE_SIZE, NRF_QUEUE_MODE_OVERFLOW);
static uint8_t m_rx_buffer[NRF_DRV_USBD_EPSIZE];

/* ------------------------------- TX ------------------------------- *
 * Кольцо: байты остаются в нём, пока USB не подтвердит передачу
 * (TX_DONE). Поэтому nrf_cli может свободно переиспользовать свой
 * внутренний буфер сразу после возврата из write().
 * ------------------------------------------------------------------ */
static uint8_t m_tx_ring[CLI_TX_BUFFER_SIZE];
static uint16_t m_tx_head;     /* индекс записи */
static uint16_t m_tx_tail;     /* индекс чтения */
static uint16_t m_tx_count;    /* байт в очереди */
static uint16_t m_tx_inflight; /* отдано в USB, ждём TX_DONE */
static bool m_tx_busy;
static bool m_port_open;

static cli_cdc_acm_cb_t *m_cli_cb;

/* --------------------------- утилиты ------------------------------ */
static void cli_notify(nrf_cli_transport_evt_t evt) {
  if (m_cli_cb != NULL && m_cli_cb->handler != NULL) {
    m_cli_cb->handler(evt, m_cli_cb->p_context);
  }
}

static uint16_t tx_ring_put(void const *p_src, size_t length) {
  uint8_t const *p = (uint8_t const *)p_src;
  uint16_t put = 0;

  while (((size_t)put < length) && (m_tx_count < CLI_TX_BUFFER_SIZE)) {
    m_tx_ring[m_tx_head] = p[put++];
    m_tx_head = (uint16_t)((m_tx_head + 1) % CLI_TX_BUFFER_SIZE);
    m_tx_count++;
  }
  return put;
}

static void tx_ring_skip(uint16_t length) {
  m_tx_tail = (uint16_t)((m_tx_tail + length) % CLI_TX_BUFFER_SIZE);
  m_tx_count = (uint16_t)(m_tx_count - length);
}

static void tx_reset(void) {
  m_tx_head = 0;
  m_tx_tail = 0;
  m_tx_count = 0;
  m_tx_inflight = 0;
  m_tx_busy = false;
}

/* Отправить очередной кусок кольца. Кусок не пересекает конец буфера. */
static void tx_kick(void) {
  if (!m_port_open || m_tx_busy || (m_tx_count == 0)) {
    return;
  }

  uint16_t chunk = m_tx_count;
  uint16_t to_end = (uint16_t)(CLI_TX_BUFFER_SIZE - m_tx_tail);

  if (chunk > to_end) {
    chunk = to_end;
  }
  if (chunk > NRF_DRV_USBD_EPSIZE) {
    chunk = NRF_DRV_USBD_EPSIZE;
  }

  ret_code_t ret =
      app_usbd_cdc_acm_write(&m_cli_cdc_acm, &m_tx_ring[m_tx_tail], chunk);
  if (ret == NRF_SUCCESS) {
    m_tx_busy = true;
    m_tx_inflight = chunk;
  }
  /* NRF_ERROR_BUSY / NRF_ERROR_INVALID_STATE — повторим из
   * cli_cdc_acm_process() или после следующего события. */
}

/* ------------------- обработка событий CDC ACM -------------------- */
static void rx_prepare(app_usbd_cdc_acm_t const *p_cdc_acm) {
  for (;;) {
    ret_code_t ret = app_usbd_cdc_acm_read_any(&m_cli_cdc_acm, m_rx_buffer,
                                               sizeof(m_rx_buffer));
    if (ret == NRF_ERROR_IO_PENDING) {
      break; /* эндпоинт вооружён, ждём данные */
    } else if (ret == NRF_SUCCESS) {
      size_t size = app_usbd_cdc_acm_rx_size(p_cdc_acm);
      /* Если очередь переполнена — лишние байты отбрасываем, но
       * устройство не останавливаем (в отличие от ASSERT в SDK). */
      size_t qsize = nrf_queue_in(&m_rx_queue, m_rx_buffer, size);
      UNUSED_VARIABLE(qsize);
    } else {
      /* NRF_ERROR_INVALID_STATE — порт закрыт */
      break;
    }
  }
}

static void cli_cdc_acm_user_ev_handler(app_usbd_class_inst_t const *p_inst,
                                        app_usbd_cdc_acm_user_event_t event) {
  app_usbd_cdc_acm_t const *p_cdc_acm = app_usbd_cdc_acm_class_get(p_inst);

  switch (event) {
  case APP_USBD_CDC_ACM_USER_EVT_PORT_OPEN:
    m_port_open = true;
    tx_reset();
    nrf_queue_reset(&m_rx_queue);
    rx_prepare(p_cdc_acm);
    break;

  case APP_USBD_CDC_ACM_USER_EVT_PORT_CLOSE:
    m_port_open = false;
    tx_reset();
    nrf_queue_reset(&m_rx_queue);
    cli_notify(NRF_CLI_TRANSPORT_EVT_TX_RDY);
    break;

  case APP_USBD_CDC_ACM_USER_EVT_TX_DONE:
    m_tx_busy = false;
    if (m_tx_inflight > 0) {
      tx_ring_skip(m_tx_inflight);
      m_tx_inflight = 0;
    }
    if (m_tx_count > 0) {
      tx_kick();
    } else {
      cli_notify(NRF_CLI_TRANSPORT_EVT_TX_RDY);
    }
    break;

  case APP_USBD_CDC_ACM_USER_EVT_RX_DONE: {
    size_t size = app_usbd_cdc_acm_rx_size(p_cdc_acm);
    if (size > 0) {
      size_t qsize = nrf_queue_in(&m_rx_queue, m_rx_buffer, size);
      UNUSED_VARIABLE(qsize);
    }
    rx_prepare(p_cdc_acm); /* заново вооружить чтение */
    cli_notify(NRF_CLI_TRANSPORT_EVT_RX_RDY);
    break;
  }

  default:
    break;
  }
}

/* ------------------------ API транспорта --------------------------- */
static ret_code_t cli_cdc_acm_init(nrf_cli_transport_t const *p_transport,
                                   void const *p_config,
                                   nrf_cli_transport_handler_t evt_handler,
                                   void *p_context) {
  UNUSED_PARAMETER(p_config);

  cli_cdc_acm_transport_t const *p_int =
      CONTAINER_OF(p_transport, cli_cdc_acm_transport_t const, transport);

  m_cli_cb = (cli_cdc_acm_cb_t *)p_int->p_cb;
  m_cli_cb->handler = evt_handler;
  m_cli_cb->p_context = p_context;

  tx_reset();
  nrf_queue_reset(&m_rx_queue);

  return NRF_SUCCESS;
}

static ret_code_t cli_cdc_acm_uninit(nrf_cli_transport_t const *p_transport) {
  UNUSED_PARAMETER(p_transport);
  tx_reset();
  nrf_queue_reset(&m_rx_queue);
  return NRF_SUCCESS;
}

static ret_code_t cli_cdc_acm_enable(nrf_cli_transport_t const *p_transport,
                                     bool blocking) {
  UNUSED_PARAMETER(p_transport);
  return blocking ? NRF_ERROR_NOT_SUPPORTED : NRF_SUCCESS;
}

static ret_code_t cli_cdc_acm_read(nrf_cli_transport_t const *p_transport,
                                   void *p_data, size_t length, size_t *p_cnt) {
  UNUSED_PARAMETER(p_transport);
  ASSERT(p_cnt != NULL);

  *p_cnt = nrf_queue_out(&m_rx_queue, p_data, length);
  return NRF_SUCCESS;
}

static ret_code_t cli_cdc_acm_write(nrf_cli_transport_t const *p_transport,
                                    void const *p_data, size_t length,
                                    size_t *p_cnt) {
  // UNUSED_PARAMETER(p_transport);
  // ASSERT(p_cnt != NULL);

  // if (!m_port_open) {
  //   /* Хост не открыл порт — «съедаем» вывод, чтобы CLI не встал. */
  //   *p_cnt = length;
  //   return NRF_SUCCESS;
  // }

  // /* Успели скопировать меньше length — nrf_cli допишет остаток после
  //  * NRF_CLI_TRANSPORT_EVT_TX_RDY. */
  // *p_cnt = tx_ring_put(p_data, length);
  // tx_kick();
  // return NRF_SUCCESS;
  UNUSED_PARAMETER(p_transport);
  ASSERT(p_cnt != NULL);

  uint8_t const *p = (uint8_t const *)p_data;

  if (!m_port_open) {
    /* Хост не открыл порт: «съедаем» вывод, чтобы nrf_cli не встал. */
    *p_cnt = length;
    return NRF_SUCCESS;
  }

  size_t put = 0;
  uint32_t iters = 0;

  while (put < length) {
    put += tx_ring_put(&p[put], length - put);
    tx_kick();

    if (put == length) {
      break;
    }

    /* Кольцо заполнено. ВАЖНО: cli_write() в nrf_cli при p_cnt == 0 уходит
     * в while(tx_rdy == 0) и не выйдет оттуда никогда — события USB
     * разбираются в главном цикле, который мы сейчас и блокируем.
     * Поэтому сами вычерпываем очередь событий: TX_DONE освободит место. */
    if (++iters > CLI_TX_WAIT_ITERS) {
      break; /* хост не забирает данные — теряем остаток, но не вешаемся */
    }

    while (app_usbd_event_queue_process()) {
      /* разбираем события USB: TX_DONE → tx_ring_skip() → место в кольце */
    }
  }

  if (put < length) {
    NRF_LOG_DEBUG("CLI: TX overflow, %d bytes dropped", (int)(length - put));
  }

  /* Всегда сообщаем, что «приняли всё»: остаток отброшен, зато nrf_cli
   * не встанет в бесконечное ожидание NRF_CLI_TRANSPORT_EVT_TX_RDY. */
  *p_cnt = length;
  return NRF_SUCCESS;
}

const nrf_cli_transport_api_t cli_cdc_acm_transport_api = {
    .init = cli_cdc_acm_init,
    .uninit = cli_cdc_acm_uninit,
    .enable = cli_cdc_acm_enable,
    .read = cli_cdc_acm_read,
    .write = cli_cdc_acm_write,
};

/* --------------------------- интеграция --------------------------- */
void cli_cdc_acm_class_append(void) {
  ret_code_t ret =
      app_usbd_class_append(app_usbd_cdc_acm_class_inst_get(&m_cli_cdc_acm));
  APP_ERROR_CHECK(ret);
}

void cli_cdc_acm_process(void) { tx_kick(); }

#else /* APP_CLI_ENABLED == 0 */

/* Заглушки: usb.c продолжает вызывать cli_cdc_acm_class_append(),
 * но класс CDC ACM для CLI не регистрируется — устройство
 * энумерируетcя с одним COM-портом (лог). */
void cli_cdc_acm_class_append(void) {}
void cli_cdc_acm_process(void) {}

#endif /* APP_CLI_ENABLED */
