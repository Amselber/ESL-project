#include "nvm_storage.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "app_util.h" /* extern uint32_t __etext (уже объявлен в SDK) */
#include "nrf.h"
#include "nrf_log.h"

/* ------------------------------ геометрия Flash --------------------------- */

#define NVM_PAGE_SIZE         0x1000UL
#define NVM_WORDS_PER_PAGE    (NVM_PAGE_SIZE / sizeof(uint32_t)) /* 1024 слова */

/* Отступ вниз от загрузчика: 3 страницы — журнал цвета, 4 — снимки палитры */
#define NVM_COLOR_PAGE_BACK   (3UL * NVM_PAGE_SIZE)
#define NVM_PALETTE_PAGE_BACK (4UL * NVM_PAGE_SIZE)

#define FLASH_WORD_EMPTY      0xFFFFFFFFUL
#define RECORD_MARKER         0xA5UL

/* Конец образа приложения (символ компоновщика) — чтобы страницы журнала
 * не наехали на код. Можно переопределить: -DNVM_APP_END_ADDR=0x000EA000 */
#ifndef NVM_APP_END_ADDR
#if defined(__GNUC__)
#define NVM_APP_END_ADDR ((uint32_t)&__etext)
#elif defined(__CC_ARM)
extern int Image$$ER_IROM1$$Limit;
#define NVM_APP_END_ADDR ((uint32_t)&Image$$ER_IROM1$$Limit)
#else
#define NVM_APP_END_ADDR 0x00080000UL
#endif
#endif

/* В #if нельзя использовать sizeof — только целые константы */
#if (NVM_COLOR_NAME_LEN % 4) != 0
#error "NVM_COLOR_NAME_LEN must be a multiple of 4"
#endif
#if (NVM_PALETTE_MAX > 255)
#error "NVM_PALETTE_MAX must fit into the header byte"
#endif

/* ------------------------ вычисление адресов страниц ---------------------- */

static uint32_t flash_end_addr(void) {
  return (uint32_t)NRF_FICR->CODESIZE * NVM_PAGE_SIZE;
}

static uint32_t app_end_page_addr(void) {
  return (NVM_APP_END_ADDR + NVM_PAGE_SIZE - 1UL) & ~(NVM_PAGE_SIZE - 1UL);
}

/* Адрес загрузчика из MBR (UICR->NRFFW[0]); если поле не прошито или
 * содержит мусор — считаем, что загрузчика нет, и берём верх Flash. */
static uint32_t bootloader_addr(void) {
  uint32_t bl = (uint32_t)NRF_UICR->NRFFW[0];
  uint32_t flash_end = flash_end_addr();

  if ((bl == FLASH_WORD_EMPTY) || (bl == 0UL) ||
      ((bl % NVM_PAGE_SIZE) != 0UL) || (bl > flash_end)) {
    return flash_end;
  }
  return bl;
}

static uint32_t page_below_bootloader(uint32_t back_bytes) {
  uint32_t bl      = bootloader_addr();
  uint32_t app_end = app_end_page_addr();

  if ((bl < back_bytes) || ((bl - back_bytes) < app_end)) {
    NRF_LOG_ERROR("[NVM] No room for storage: bootloader=0x%08X, app_end=0x%08X",
                  bl, app_end);
    return 0UL;
  }
  return (bl - back_bytes) & ~(NVM_PAGE_SIZE - 1UL);
}

/* Журнал текущего цвета */
static uint32_t storage_addr(void) {
  return page_below_bootloader(NVM_COLOR_PAGE_BACK);
}

/* Снимки палитры */
static uint32_t palette_addr(void) {
  return page_below_bootloader(NVM_PALETTE_PAGE_BACK);
}

/* Единственная защитная проверка: выровнено, выше кода, страница целиком
 * ниже загрузчика. Верхняя граница — фактический адрес загрузчика,
 * а не жёсткая константа (из-за неё раньше отсекался весь донгл). */
static bool page_addr_ok(uint32_t addr) {
  if ((addr == 0UL) || ((addr % NVM_PAGE_SIZE) != 0UL)) {
    NRF_LOG_ERROR("[NVM] Bad page address: 0x%08X", addr);
    return false;
  }
  if (addr < app_end_page_addr()) {
    NRF_LOG_ERROR("[NVM] Page 0x%08X overlaps application (ends 0x%08X)", addr,
                  app_end_page_addr());
    return false;
  }
  if ((addr + NVM_PAGE_SIZE) > bootloader_addr()) {
    NRF_LOG_ERROR("[NVM] Page 0x%08X overlaps bootloader at 0x%08X", addr,
                  bootloader_addr());
    return false;
  }
  return true;
}

/* ------------------------------ NVMC примитивы --------------------------- */

static void nvmc_wait_ready(void) {
  while (NRF_NVMC->READY == NVMC_READY_READY_Busy) {
  }
}

/* Смена режима NVMC с обязательными барьерами */
static void nvmc_config_set(uint32_t config) {
  NRF_NVMC->CONFIG = config;
  __DSB();
  __ISB();
}

/* Стирание страницы + проверка, что все слова действительно 0xFFFFFFFF */
static bool nvmc_page_erase_verify(uint32_t page_addr) {
  volatile uint32_t *p_words = (volatile uint32_t *)page_addr;

  nvmc_config_set(NVMC_CONFIG_WEN_Een);
  NRF_NVMC->ERASEPAGE = page_addr;
  __DSB();
  __ISB();
  nvmc_wait_ready();
  nvmc_config_set(NVMC_CONFIG_WEN_Ren);

  __DSB();
  for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; i++) {
    if (p_words[i] != FLASH_WORD_EMPTY) {
      NRF_LOG_ERROR("[NVM] Erase verify failed: page 0x%08X, slot %d = 0x%08X",
                    page_addr, (int)i, p_words[i]);
      return false;
    }
  }
  return true;
}

/* Запись одного 32-битного слова + контрольное чтение */
static bool nvmc_word_write_verify(uint32_t addr, uint32_t value) {
  volatile uint32_t *p_word = (volatile uint32_t *)addr;
  uint32_t readback;

  nvmc_config_set(NVMC_CONFIG_WEN_Wen);
  *p_word = value;
  __DSB();
  __ISB();
  nvmc_wait_ready();
  nvmc_config_set(NVMC_CONFIG_WEN_Ren);

  __DSB();
  readback = *p_word;
  if (readback != value) {
    NRF_LOG_ERROR("[NVM] Write verify failed at 0x%08X: wrote 0x%08X, read 0x%08X",
                  addr, value, readback);
    return false;
  }
  return true;
}

/* ------------------------------- упаковка HSV ---------------------------- */

/* [31:24] = 0xA5 | [23:16] = V | [15:9] = S | [8:0] = H */
static uint32_t pack_hsv(const hsv_color_t *p_color) {
  return (RECORD_MARKER << 24)                  |
         ((uint32_t)(p_color->v & 0x7FU) << 16) |
         ((uint32_t)(p_color->s & 0x7FU) << 9)  |
         ((uint32_t)(p_color->h & 0x1FFU));
}

static bool unpack_hsv(uint32_t raw, hsv_color_t *p_color) {
  uint16_t h;
  uint8_t  s;
  uint8_t  v;

  if (((raw >> 24) & 0xFFUL) != RECORD_MARKER) {
    return false;
  }

  h = (uint16_t)(raw & 0x1FFUL);
  s = (uint8_t)((raw >> 9) & 0x7FUL);
  v = (uint8_t)((raw >> 16) & 0x7FUL);

  if ((h >= 360U) || (s > 100U) || (v > 100U)) {
    return false; /* мусор после сбоя питания / прерванной записи */
  }

  p_color->h = h;
  p_color->s = s;
  p_color->v = v;
  return true;
}

/* -------------------------- текущий цвет (страница 1) --------------------- */

bool nvm_load_hsv(hsv_color_t *p_color) {
  uint32_t addr;
  const volatile uint32_t *p_slots;
  hsv_color_t last = {0, 0, 0};
  uint32_t last_idx = 0;
  bool found = false;

  if (p_color == NULL) {
    return false;
  }

  addr = storage_addr();
  if (!page_addr_ok(addr)) {
    return false;
  }

  p_slots = (const volatile uint32_t *)addr;

  /* Берём последнюю ВАЛИДНУЮ запись: битый слот не должен прятать
   * предыдущую (например, при пропаже питания посреди записи). */
  for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; i++) {
    uint32_t raw = p_slots[i];
    hsv_color_t candidate;

    if (raw == FLASH_WORD_EMPTY) {
      break; /* дошли до чистой области Flash */
    }
    if (unpack_hsv(raw, &candidate)) {
      last = candidate;
      last_idx = i;
      found = true;
    } else {
      NRF_LOG_WARNING("[NVM] Skip broken record at slot %d (0x%08X)", (int)i, raw);
    }
  }

  if (!found) {
    NRF_LOG_INFO("[NVM] No saved color (page 0x%08X is empty)", addr);
    return false;
  }

  *p_color = last;
  NRF_LOG_INFO("[NVM] Loaded HSV(%d, %d, %d) from slot %d (page 0x%08X)",
               (int)last.h, (int)last.s, (int)last.v, (int)last_idx, addr);
  return true;
}

static bool nvm_save_hsv_impl(const hsv_color_t *p_color) {
  uint32_t addr;
  volatile uint32_t *p_slots;
  uint32_t new_word;
  uint32_t free_idx = NVM_WORDS_PER_PAGE;

  if (p_color == NULL) {
    return false;
  }
  if ((p_color->h >= 360U) || (p_color->s > 100U) || (p_color->v > 100U)) {
    NRF_LOG_ERROR("[NVM] Refuse to save invalid HSV(%d, %d, %d)",
                  (int)p_color->h, (int)p_color->s, (int)p_color->v);
    return false;
  }

  addr = storage_addr();
  if (!page_addr_ok(addr)) {
    return false;
  }

  new_word = pack_hsv(p_color);
  p_slots  = (volatile uint32_t *)addr;

  /* Ищем первый свободный слот */
  for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; i++) {
    if (p_slots[i] == FLASH_WORD_EMPTY) {
      free_idx = i;
      break;
    }
  }

  /* Тот же цвет уже последним — писать (и тем более стирать) не нужно */
  if ((free_idx > 0) && (p_slots[free_idx - 1] == new_word)) {
    NRF_LOG_INFO("[NVM] Color unchanged, skip write");
    return true;
  }

  /* Журнал заполнен — стираем страницу и пишем в слот 0 */
  if (free_idx >= NVM_WORDS_PER_PAGE) {
    NRF_LOG_INFO("[NVM] Color page 0x%08X is full, erasing", addr);
    if (!nvmc_page_erase_verify(addr)) {
      return false;
    }
    free_idx = 0;
  }

  if (!nvmc_word_write_verify(addr + free_idx * (uint32_t)sizeof(uint32_t),
                              new_word)) {
    return false;
  }

  NRF_LOG_INFO("[NVM] Saved HSV(%d, %d, %d) to slot %d (0x%08X)",
               (int)p_color->h, (int)p_color->s, (int)p_color->v, (int)free_idx,
               addr + free_idx * (uint32_t)sizeof(uint32_t));
  return true;
}

/* Публичная обёртка — сигнатура из nvm_storage.h не изменена */
void nvm_save_hsv(const hsv_color_t *p_color) {
  if (!nvm_save_hsv_impl(p_color)) {
    NRF_LOG_ERROR("[NVM] Save failed");
  }
}

/* --------------------------- палитра (страница 2) ------------------------- */
/* Слот снимка (фиксированный размер, чтобы сканировать страницу):
 *   word 0                : header = (0xA6 << 24) | count
 *   words 1 .. MAX*5      : записи (5 слов: HSV + 4 слова имени)
 *   word 1 + MAX*5        : commit = 0xA7  (пишется ПОСЛЕДНИМ)
 */
#define PALETTE_HEADER_MARKER 0xA6UL
#define PALETTE_COMMIT_MARKER 0xA7UL
#define PALETTE_NAME_WORDS    (NVM_COLOR_NAME_LEN / 4U)               /* 4 */
#define PALETTE_ENTRY_WORDS   (1UL + PALETTE_NAME_WORDS)              /* 5 */
#define PALETTE_SLOT_WORDS \
  (1UL + NVM_PALETTE_MAX * PALETTE_ENTRY_WORDS + 1UL)                 /* 52 */
#define PALETTE_SLOTS         (NVM_WORDS_PER_PAGE / PALETTE_SLOT_WORDS) /* 19 */
#define PALETTE_COMMIT_IDX    (1UL + NVM_PALETTE_MAX * PALETTE_ENTRY_WORDS)

static nvm_palette_entry_t m_snap[NVM_PALETTE_MAX]; /* буфер для сверки */

static void palette_name_pack(char const *p_name, uint32_t *p_words) {
  for (uint32_t w = 0; w < PALETTE_NAME_WORDS; w++) {
    uint32_t v = 0;
    for (uint32_t b = 0; b < 4UL; b++) {
      v |= (uint32_t)(uint8_t)p_name[w * 4UL + b] << (8UL * b);
    }
    p_words[w] = v;
  }
}

static bool palette_name_unpack(const volatile uint32_t *p_words, char *p_name) {
  bool terminated = false;

  for (uint32_t w = 0; w < PALETTE_NAME_WORDS; w++) {
    uint32_t v = p_words[w];
    for (uint32_t b = 0; b < 4UL; b++) {
      char c = (char)((v >> (8UL * b)) & 0xFFUL);
      p_name[w * 4UL + b] = c;
      if (c == '\0') {
        terminated = true;
      }
    }
  }
  return terminated && (p_name[0] != '\0');
}

/* Читает и валидирует один слот; в p_out копирует данные (если не NULL) */
static bool palette_slot_read(const volatile uint32_t *p_slot,
                              nvm_palette_entry_t *p_out, size_t max_count,
                              size_t *p_count) {
  uint32_t header = p_slot[0];
  uint32_t count;

  if ((header >> 24) != PALETTE_HEADER_MARKER) {
    return false;
  }
  count = header & 0xFFUL;
  if ((count > NVM_PALETTE_MAX) || (count > max_count)) {
    return false;
  }
  if (p_slot[PALETTE_COMMIT_IDX] != PALETTE_COMMIT_MARKER) {
    return false; /* запись прервана (нет commit-слова) */
  }

  for (uint32_t i = 0; i < count; i++) {
    const volatile uint32_t *p_e = &p_slot[1UL + i * PALETTE_ENTRY_WORDS];
    hsv_color_t c;
    char name[NVM_COLOR_NAME_LEN];

    if (!unpack_hsv(p_e[0], &c)) {
      return false;
    }
    if (!palette_name_unpack(&p_e[1], name)) {
      return false;
    }
    if (p_out != NULL) {
      memcpy(p_out[i].name, name, NVM_COLOR_NAME_LEN);
      p_out[i].hsv = c;
    }
  }

  if (p_count != NULL) {
    *p_count = count;
  }
  return true;
}

bool nvm_palette_save(const nvm_palette_entry_t *p_entries, size_t count) {
  uint32_t addr;
  volatile uint32_t *p_slots;
  uint32_t free_slot = PALETTE_SLOTS;
  uint32_t last_valid = PALETTE_SLOTS;

  if ((count > NVM_PALETTE_MAX) || ((p_entries == NULL) && (count > 0))) {
    NRF_LOG_ERROR("[NVM] Palette save: bad args");
    return false;
  }
  for (size_t i = 0; i < count; i++) {
    if ((p_entries[i].name[0] == '\0') ||
        (memchr(p_entries[i].name, '\0', NVM_COLOR_NAME_LEN) == NULL) ||
        (p_entries[i].hsv.h >= 360U) || (p_entries[i].hsv.s > 100U) ||
        (p_entries[i].hsv.v > 100U)) {
      NRF_LOG_ERROR("[NVM] Palette save: invalid entry %d", (int)i);
      return false;
    }
  }

  addr = palette_addr();
  if (!page_addr_ok(addr)) {
    return false;
  }

  p_slots = (volatile uint32_t *)addr;

  for (uint32_t s = 0; s < PALETTE_SLOTS; s++) {
    const volatile uint32_t *p_slot = &p_slots[s * PALETTE_SLOT_WORDS];
    if (p_slot[0] == FLASH_WORD_EMPTY) {
      free_slot = s;
      break; /* дальше все слоты чистые */
    }
    if (palette_slot_read(p_slot, NULL, NVM_PALETTE_MAX, NULL)) {
      last_valid = s;
    }
  }

  /* Такой снимок уже записан — не тратим слот и не стираем страницу */
  if (last_valid < PALETTE_SLOTS) {
    size_t cmp_count = 0;
    if (palette_slot_read(&p_slots[last_valid * PALETTE_SLOT_WORDS], m_snap,
                          NVM_PALETTE_MAX, &cmp_count) &&
        (cmp_count == count)) {
      bool same = true;
      for (size_t i = 0; i < count; i++) {
        if ((m_snap[i].hsv.h != p_entries[i].hsv.h) ||
            (m_snap[i].hsv.s != p_entries[i].hsv.s) ||
            (m_snap[i].hsv.v != p_entries[i].hsv.v) ||
            (strncmp(m_snap[i].name, p_entries[i].name, NVM_COLOR_NAME_LEN) !=
             0)) {
          same = false;
          break;
        }
      }
      if (same) {
        NRF_LOG_INFO("[NVM] Palette unchanged, skip write");
        return true;
      }
    }
  }

  if (free_slot >= PALETTE_SLOTS) {
    NRF_LOG_INFO("[NVM] Palette page 0x%08X is full, erasing", addr);
    if (!nvmc_page_erase_verify(addr)) {
      return false;
    }
    free_slot = 0;
  }

  {
    volatile uint32_t *p_slot = &p_slots[free_slot * PALETTE_SLOT_WORDS];
    uint32_t w = 1UL;

    /* 1) заголовок (делает слот «занятым») */
    if (!nvmc_word_write_verify((uint32_t)&p_slot[0],
                                (PALETTE_HEADER_MARKER << 24) |
                                    (uint32_t)count)) {
      return false;
    }

    /* 2) записи */
    for (size_t i = 0; i < count; i++) {
      uint32_t name_words[PALETTE_NAME_WORDS];
      palette_name_pack(p_entries[i].name, name_words);

      if (!nvmc_word_write_verify((uint32_t)&p_slot[w++],
                                  pack_hsv(&p_entries[i].hsv))) {
        return false;
      }
      for (uint32_t k = 0; k < PALETTE_NAME_WORDS; k++) {
        if (!nvmc_word_write_verify((uint32_t)&p_slot[w++], name_words[k])) {
          return false;
        }
      }
    }

    /* 3) commit — последним: без него слот считается битым */
    if (!nvmc_word_write_verify((uint32_t)&p_slot[PALETTE_COMMIT_IDX],
                                PALETTE_COMMIT_MARKER)) {
      return false;
    }

    NRF_LOG_INFO("[NVM] Palette saved (%d color(s)) to slot %d (page 0x%08X)",
                 (int)count, (int)free_slot, addr);
  }
  return true;
}

size_t nvm_palette_load(nvm_palette_entry_t *p_entries, size_t max_count) {
  uint32_t addr;
  volatile uint32_t *p_slots;
  uint32_t last_valid = PALETTE_SLOTS;
  size_t count = 0;

  if (p_entries == NULL) {
    return 0;
  }

  addr = palette_addr();
  if (!page_addr_ok(addr)) {
    return 0;
  }

  p_slots = (volatile uint32_t *)addr;

  for (uint32_t s = 0; s < PALETTE_SLOTS; s++) {
    const volatile uint32_t *p_slot = &p_slots[s * PALETTE_SLOT_WORDS];
    if (p_slot[0] == FLASH_WORD_EMPTY) {
      break;
    }
    if (palette_slot_read(p_slot, NULL, NVM_PALETTE_MAX, NULL)) {
      last_valid = s;
    } else {
      NRF_LOG_WARNING("[NVM] Palette slot %d is broken, skip", (int)s);
    }
  }

  if (last_valid >= PALETTE_SLOTS) {
    NRF_LOG_INFO("[NVM] No saved palette (page 0x%08X)", addr);
    return 0;
  }

  if (!palette_slot_read(&p_slots[last_valid * PALETTE_SLOT_WORDS], p_entries,
                         max_count, &count)) {
    return 0;
  }

  NRF_LOG_INFO("[NVM] Palette loaded: %d color(s) from slot %d (page 0x%08X)",
               (int)count, (int)last_valid, addr);
  return count;
}
