#include "color_pallete.h"

#include <stddef.h>
#include <string.h>

#include "nrf_log.h"
#include "sdk_errors.h"

static named_color_t m_entries[COLOR_PALETTE_MAX];
static size_t m_count;

/* Буфер для обмена с NVM: держим статически, чтобы не класть ~200 байт на стек.
 * Тип — nvm_palette_entry_t (из nvm_storage.h), он же используется в
 * nvm_palette_save()/nvm_palette_load(). */
static nvm_palette_entry_t m_scratch[NVM_PALETTE_MAX];

/* ------------------------- обмен с NVM ------------------------- */

/* Снимок палитры RAM -> Flash. Вызывается только из CLI, поэтому запись
 * редкая и блокирующая работа с NVMC здесь допустима. */
static void palette_persist(void) {
  for (size_t i = 0; i < m_count; i++) {
    memset(m_scratch[i].name, 0, NVM_COLOR_NAME_LEN);
    strncpy(m_scratch[i].name, m_entries[i].name, NVM_COLOR_NAME_LEN - 1);
    m_scratch[i].hsv = m_entries[i].hsv;
  }

  if (!nvm_palette_save(m_scratch, m_count)) {
    NRF_LOG_ERROR("[PALETTE] Failed to save palette to NVM");
  }
}

/* ------------------------- публичный API ------------------------ */

void color_palette_init(void) {
  size_t n = nvm_palette_load(m_scratch, NVM_PALETTE_MAX);

  m_count = 0;
  for (size_t i = 0; (i < n) && (i < COLOR_PALETTE_MAX); i++) {
    memset(&m_entries[i], 0, sizeof(m_entries[i]));
    memcpy(m_entries[i].name, m_scratch[i].name, COLOR_NAME_MAX_LEN);
    m_entries[i].hsv = m_scratch[i].hsv;
    m_count++;
  }

  NRF_LOG_INFO("[PALETTE] Restored %d color(s) from NVM", (int)m_count);
}

size_t color_palette_count(void) { return m_count; }

bool color_palette_get(size_t idx, named_color_t *p_out) {
  if ((idx >= m_count) || (p_out == NULL)) {
    return false;
  }
  *p_out = m_entries[idx];
  return true;
}

/* ------------------------- внутренние ---------------------------- */

static int palette_find_idx(char const *p_name) {
  for (size_t i = 0; i < m_count; i++) {
    if (strncmp(m_entries[i].name, p_name, COLOR_NAME_MAX_LEN) == 0) {
      return (int)i;
    }
  }
  return -1;
}

bool color_palette_has(char const *p_name) {
  return (p_name != NULL) && (palette_find_idx(p_name) >= 0);
}

static bool name_valid(char const *p_name) {
  return (p_name != NULL) && (p_name[0] != '\0') &&
         (strlen(p_name) < COLOR_NAME_MAX_LEN);
}

/* ------------------------- изменение палитры --------------------- */

ret_code_t color_palette_set(char const *p_name, hsv_color_t const *p_color) {
  if (!name_valid(p_name) || (p_color == NULL)) {
    return NRF_ERROR_INVALID_PARAM;
  }

  int idx = palette_find_idx(p_name);

  if (idx < 0) {
    if (m_count >= COLOR_PALETTE_MAX) {
      return NRF_ERROR_NO_MEM;
    }
    idx = (int)m_count++;
  }

  memset(&m_entries[idx], 0, sizeof(m_entries[idx]));
  strncpy(m_entries[idx].name, p_name, COLOR_NAME_MAX_LEN - 1);
  m_entries[idx].hsv = *p_color;

  palette_persist();
  return NRF_SUCCESS;
}

ret_code_t color_palette_remove(char const *p_name) {
  if (p_name == NULL) {
    return NRF_ERROR_INVALID_PARAM;
  }

  int idx = palette_find_idx(p_name);
  if (idx < 0) {
    return NRF_ERROR_NOT_FOUND;
  }

  for (size_t i = (size_t)idx + 1; i < m_count; i++) {
    m_entries[i - 1] = m_entries[i];
  }
  m_count--;

  palette_persist();
  return NRF_SUCCESS;
}

ret_code_t color_palette_find(char const *p_name, hsv_color_t *p_out) {
  if ((p_name == NULL) || (p_out == NULL)) {
    return NRF_ERROR_INVALID_PARAM;
  }

  int idx = palette_find_idx(p_name);
  if (idx < 0) {
    return NRF_ERROR_NOT_FOUND;
  }
  *p_out = m_entries[idx].hsv;
  return NRF_SUCCESS;
}
