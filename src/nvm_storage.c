#include "nvm_storage.h"
#include "nrf_log.h"

#define NVM_PAGE_SIZE         0x1000UL // Размер одной страницы Flash (4096 байт)
#define NVM_BOOTLOADER_MARGIN (3 * NVM_PAGE_SIZE) // Тройной запас от бутлоадера (12 КБ)
#define NVM_WORDS_PER_PAGE    (NVM_PAGE_SIZE / sizeof(uint32_t)) // 1024 слота

// Безопасные границы Flash: выше конца кода (0x80000) и ниже буферной зоны (0xDF000)
#define NVM_MIN_SAFE_ADDR     0x00080000UL
#define NVM_MAX_SAFE_ADDR     0x000DF000UL

// Читаем адрес загрузчика из UICR->NRFFW[0] (если регистр не задан, берём 0x000E0000)
#define NVM_BOOTLOADER_ADDR   ((NRF_UICR->NRFFW[0] != 0xFFFFFFFFUL) ? (uint32_t)NRF_UICR->NRFFW[0] : 0x000E0000UL)
#define NVM_STORAGE_ADDR      (NVM_BOOTLOADER_ADDR - NVM_BOOTLOADER_MARGIN)

#define RECORD_MARKER         0xA5UL // Метка валидной записи в старшем байте

#define PALETTE_MARKER       0x5AUL
#define PALETTE_REC_WORDS    6
#define PALETTE_NAME_WORDS   4   /* 16 байт */


/* --- классификация первого слова --- */
static inline bool is_hsv_word(uint32_t w) {
  return ((w >> 24) & 0xFF) == RECORD_MARKER;
}
static inline bool is_palette_word(uint32_t w) {
  return ((w >> 24) & 0xFF) == PALETTE_MARKER;
}

/* Запись палитры: слово 0 = маркер | V | S | H,
 * слово 1 = len (0..15), слова 2..5 = name (NUL-дополнено). */
static uint32_t pack_hsv_word(uint32_t marker, const hsv_color_t *c) {
  return (marker << 24) |
         ((uint32_t)(c->v & 0x7F) << 16) |
         ((uint32_t)(c->s & 0x7F) << 9)  |
         ((uint32_t)(c->h & 0x1FF));
}

static bool unpack_palette_record(const uint32_t *w, nvm_named_color_t *out) {
  if (!is_palette_word(w[0])) {
    return false;
  }
  uint16_t h = (uint16_t)(w[0] & 0x1FF);
  uint8_t  s = (uint8_t)((w[0] >> 9) & 0x7F);
  uint8_t  v = (uint8_t)((w[0] >> 16) & 0x7F);
  uint8_t  len = (uint8_t)(w[1] & 0x0F);

  if (len == 0) {
    return false; /* надгробие или мусор */
  }
  if (h >= 360 || s > 100 || v > 100 || len > NVM_COLOR_NAME_MAX - 1) {
    return false;
  }

  /* Имя: 4 слова, little-endian, в ASCII */
  const uint8_t *p_name_bytes = (const uint8_t *)&w[2];
  int n = 0;
  while (n < len && p_name_bytes[n] != 0) {
    out->name[n] = (char)p_name_bytes[n];
    n++;
  }
  out->name[n] = '\0';
  out->hsv.h = h;
  out->hsv.s = s;
  out->hsv.v = v;
  return true;
}

static void nvmc_wait_ready(void) {
  while (NRF_NVMC->READY == NVMC_READY_READY_Busy) {
  }
}

// Защитная проверка на этапе выполнения: запрещаем работу за пределами безопасного окна
static bool is_storage_addr_safe(uint32_t addr) {
  if (addr < NVM_MIN_SAFE_ADDR || addr >= NVM_MAX_SAFE_ADDR || (addr % NVM_PAGE_SIZE) != 0) {
    NRF_LOG_ERROR("[NVM] Unsafe or unaligned flash address: 0x%08X!", addr);
    return false;
  }
  return true;
}

// Упаковка HSV в одно 32-битное слово:
// [31:24] = 0xA5 (маркер) | [23:16] = V (0..100) | [15:9] = S (0..100) | [8:0] = H (0..359)
static uint32_t pack_hsv(const hsv_color_t *p_color) {
  return (RECORD_MARKER << 24)                 |
         ((uint32_t)(p_color->v & 0x7F) << 16) |
         ((uint32_t)(p_color->s & 0x7F) << 9)  |
         ((uint32_t)(p_color->h & 0x1FF));
}

// Распаковка 32-битного слова обратно в HSV
static bool unpack_hsv(uint32_t raw, hsv_color_t *p_color) {
  if (((raw >> 24) & 0xFF) != RECORD_MARKER) {
    return false;
  }

  uint16_t h = (uint16_t)(raw & 0x1FF);
  uint8_t  s = (uint8_t)((raw >> 9) & 0x7F);
  uint8_t  v = (uint8_t)((raw >> 16) & 0x7F);

  if (h >= 360 || s > 100 || v > 100) {
    return false;
  }

  p_color->h = h;
  p_color->s = s;
  p_color->v = v;
  return true;
}

bool nvm_load_hsv(hsv_color_t *p_color) {
  // uint32_t storage_addr = NVM_STORAGE_ADDR;
  // if (!is_storage_addr_safe(storage_addr)) {
  //   return false;
  // }

  // const uint32_t *p_slots = (const uint32_t *)storage_addr;
  // uint32_t last_valid_word = 0xFFFFFFFFUL;

  // // Ищем последнюю непустую ячейку на странице
  // for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; i++) {
  //   if (p_slots[i] == 0xFFFFFFFFUL) {
  //     break; // Дошли до чистой области Flash
  //   }
  //   last_valid_word = p_slots[i];
  // }

  // if (last_valid_word == 0xFFFFFFFFUL) {
  //   return false; // Страница полностью пуста (первый запуск)
  // }

  // return unpack_hsv(last_valid_word, p_color);

  uint32_t storage_addr = NVM_STORAGE_ADDR;
  if (!is_storage_addr_safe(storage_addr)) {
    return false;
  }

  const uint32_t *p_slots = (const uint32_t *)storage_addr;
  uint32_t last_hsv = 0xFFFFFFFFUL;

  for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; ) {
    if (p_slots[i] == 0xFFFFFFFFUL) {
      break;
    }
    if (is_palette_word(p_slots[i])) {
      if (i + PALETTE_REC_WORDS > NVM_WORDS_PER_PAGE) {
        break;
      }
      i += PALETTE_REC_WORDS; /* пропускаем запись палитры */
    } else if (is_hsv_word(p_slots[i])) {
      last_hsv = p_slots[i];
      i++;
    } else {
      i++; /* неизвестное слово игнорируем */
    }
  }

  if (last_hsv == 0xFFFFFFFFUL) {
    return false;
  }
  return unpack_hsv(last_hsv, p_color);
}

void nvm_save_hsv(const hsv_color_t *p_color) {
  uint32_t storage_addr = NVM_STORAGE_ADDR;
  if (!is_storage_addr_safe(storage_addr)) {
    return;
  }

  uint32_t new_word = pack_hsv(p_color);
  uint32_t *p_slots = (uint32_t *)storage_addr;

  // Ищем первый свободный слот (0xFFFFFFFF)
  uint32_t free_idx = NVM_WORDS_PER_PAGE;
  for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; i++) {
    if (p_slots[i] == 0xFFFFFFFFUL) {
      free_idx = i;
      break;
    }
  }

  // Если цвет совпадает с уже записанным в предыдущем слоте — ничего не пишем
  if (free_idx > 0 && p_slots[free_idx - 1] == new_word) {
    NRF_LOG_INFO("[NVM] Color unchanged, skip write");
    return;
  }

  // Если все 1024 слота заняты — стираем страницу и пишем в слот 0
  if (free_idx >= NVM_WORDS_PER_PAGE) {
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een;
    nvmc_wait_ready();
    NRF_NVMC->ERASEPAGE = storage_addr;
    nvmc_wait_ready();
    free_idx = 0;
    NRF_LOG_INFO("[NVM] Page full, erased 0x%08X", storage_addr);
  }

  // Пишем одно 32-битное слово в свободный слот
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
  nvmc_wait_ready();

  p_slots[free_idx] = new_word;
  nvmc_wait_ready();

  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
  nvmc_wait_ready();

  NRF_LOG_INFO("[NVM] Saved HSV(%d, %d, %d) to slot %d (0x%08X)",
               p_color->h, p_color->s, p_color->v,
               free_idx, (uint32_t)&p_slots[free_idx]);
}

/* Возвращает индекс первого свободного слова и признак конца страницы.
 * Считает «слово занято», если это маркер или любое слово внутри записи
 * палитры — для этого нужно знать, где начинается реальный свободный блок.
 * Простой обход: занятый индекс — всё, что != 0xFFFFFFFF. */
static uint32_t find_free_word(const uint32_t *p_slots) {
  for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; i++) {
    if (p_slots[i] == 0xFFFFFFFFUL) {
      /* Проверяем, что после i достаточно места под одну запись палитры */
      uint32_t free_run = 0;
      for (uint32_t j = i; j < NVM_WORDS_PER_PAGE &&
                              p_slots[j] == 0xFFFFFFFFUL; j++) {
        free_run++;
      }
      /* Тут возвращаем «i», а вызывающий решает, помещается ли запись */
      return i;
    }
  }
  return NVM_WORDS_PER_PAGE;
}

/* Сколько слов свободно подряд начиная с позиции idx. */
static uint32_t free_run_len(const uint32_t *p_slots, uint32_t idx) {
  uint32_t len = 0;
  for (uint32_t j = idx; j < NVM_WORDS_PER_PAGE &&
                          p_slots[j] == 0xFFFFFFFFUL; j++) {
    len++;
  }
  return len;
}

/* Стирает страницу и возвращает 0 — начало для новой записи. */
static uint32_t erase_page(const uint32_t *p_slots) {
  uint32_t storage_addr = NVM_STORAGE_ADDR;
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een;
  nvmc_wait_ready();
  NRF_NVMC->ERASEPAGE = storage_addr;
  nvmc_wait_ready();
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
  nvmc_wait_ready();
  NRF_LOG_INFO("[NVM] Page erased");
  return 0;
}

static bool nvmc_write_words(uint32_t *p_slots, uint32_t idx,
                             const uint32_t *p_words, uint32_t n) {
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
  nvmc_wait_ready();
  for (uint32_t k = 0; k < n; k++) {
    p_slots[idx + k] = p_words[k];
    nvmc_wait_ready();
  }
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
  nvmc_wait_ready();
  return true;
}

bool nvm_palette_save(char const *p_name, const hsv_color_t *p_color) {
  uint32_t storage_addr = NVM_STORAGE_ADDR;
  if (!is_storage_addr_safe(storage_addr) || p_name == NULL || p_color == NULL) {
    return false;
  }
  size_t len = strlen(p_name);
  if (len == 0 || len >= NVM_COLOR_NAME_MAX) {
    return false;
  }

  uint32_t *p_slots = (uint32_t *)storage_addr;

  /* Находим место: слово 0 = маркер, слово 1 = len, слова 2..5 = name */
  uint32_t free_idx = find_free_word(p_slots);
  if (free_idx + PALETTE_REC_WORDS > NVM_WORDS_PER_PAGE) {
    free_idx = erase_page(p_slots);
  }

  uint32_t words[PALETTE_REC_WORDS];
  memset(words, 0, sizeof(words));
  words[0] = pack_hsv_word(PALETTE_MARKER, p_color);
  words[1] = (uint32_t)len & 0x0F;

  char name_padded[NVM_COLOR_NAME_MAX];
  memset(name_padded, 0, sizeof(name_padded));
  strncpy(name_padded, p_name, NVM_COLOR_NAME_MAX - 1);
  memcpy(&words[2], name_padded, sizeof(name_padded));

  nvmc_write_words(p_slots, free_idx, words, PALETTE_REC_WORDS);
  NRF_LOG_INFO("[NVM] Palette save '%s' HSV(%d,%d,%d) @slot %d",
               p_name, p_color->h, p_color->s, p_color->v, free_idx);
  return true;
}

bool nvm_palette_delete(char const *p_name) {
  uint32_t storage_addr = NVM_STORAGE_ADDR;
  if (!is_storage_addr_safe(storage_addr) || p_name == NULL) {
    return false;
  }
  size_t len = strlen(p_name);
  if (len == 0 || len >= NVM_COLOR_NAME_MAX) {
    return false;
  }

  uint32_t *p_slots = (uint32_t *)storage_addr;

  uint32_t free_idx = find_free_word(p_slots);
  if (free_idx + PALETTE_REC_WORDS > NVM_WORDS_PER_PAGE) {
    free_idx = erase_page(p_slots);
  }

  /* Надгробие: маркер + len=0 → при чтении запись игнорируется */
  uint32_t words[PALETTE_REC_WORDS];
  memset(words, 0, sizeof(words));
  words[0] = (PALETTE_MARKER << 24);
  words[1] = 0; /* len = 0 */
  char name_padded[NVM_COLOR_NAME_MAX];
  memset(name_padded, 0, sizeof(name_padded));
  strncpy(name_padded, p_name, NVM_COLOR_NAME_MAX - 1);
  memcpy(&words[2], name_padded, sizeof(name_padded));

  nvmc_write_words(p_slots, free_idx, words, PALETTE_REC_WORDS);
  NRF_LOG_INFO("[NVM] Palette delete '%s'", p_name);
  return true;
}

size_t nvm_palette_load(nvm_named_color_t *out, size_t max) {
  uint32_t storage_addr = NVM_STORAGE_ADDR;
  if (!is_storage_addr_safe(storage_addr) || out == NULL || max == 0) {
    return 0;
  }

  const uint32_t *p_slots = (const uint32_t *)storage_addr;
  size_t count = 0;
  for (uint32_t i = 0; i < NVM_WORDS_PER_PAGE; ) {
    if (p_slots[i] == 0xFFFFFFFFUL) {
      break;
    }
    if (is_palette_word(p_slots[i])) {
      if (i + PALETTE_REC_WORDS > NVM_WORDS_PER_PAGE) {
        break;
      }
      nvm_named_color_t tmp;
      if (unpack_palette_record(&p_slots[i], &tmp)) {
        /* upsert по имени */
        bool found = false;
        for (size_t k = 0; k < count; k++) {
          if (strncmp(out[k].name, tmp.name, NVM_COLOR_NAME_MAX) == 0) {
            out[k] = tmp;
            found = true;
            break;
          }
        }
        if (!found && count < max) {
          out[count++] = tmp;
        }
      } else if ((p_slots[i + 1] & 0x0F) == 0) {
        /* надгробие: удаляем совпадающее имя, если оно есть */
        char delname[NVM_COLOR_NAME_MAX];
        memcpy(delname, &p_slots[i + 2], NVM_COLOR_NAME_MAX);
        delname[NVM_COLOR_NAME_MAX - 1] = '\0';
        for (size_t k = 0; k < count; k++) {
          if (strncmp(out[k].name, delname, NVM_COLOR_NAME_MAX) == 0) {
            for (size_t m = k + 1; m < count; m++) {
              out[m - 1] = out[m];
            }
            count--;
            break;
          }
        }
      }
      i += PALETTE_REC_WORDS;
    } else if (is_hsv_word(p_slots[i])) {
      i++;
    } else {
      i++;
    }
  }
  return count;
}

bool nvm_palette_exists(char const *p_name) {
  if (p_name == NULL) {
    return false;
  }
  nvm_named_color_t tmp[NVM_COLOR_NAME_MAX];
  size_t n = nvm_palette_load(tmp, NVM_COLOR_NAME_MAX);
  for (size_t i = 0; i < n; i++) {
    if (strncmp(tmp[i].name, p_name, NVM_COLOR_NAME_MAX) == 0) {
      return true;
    }
  }
  return false;
}
