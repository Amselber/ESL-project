#include "color_pallete.h"
#include "nvm_storage.h"
#include <string.h>

#include "sdk_errors.h"

static named_color_t m_entries[COLOR_PALETTE_MAX];
static size_t m_count;

/* Кэш в RAM — для быстрого list_colors/apply_color */
static nvm_named_color_t m_cache[COLOR_PALETTE_MAX];
static size_t m_count;

static void sync_from_flash(void) {
  m_count = nvm_palette_load(m_cache, COLOR_PALETTE_MAX);
}

void color_palette_init(void) { m_count = 0; }

size_t color_palette_count(void) { return m_count; }

bool color_palette_get(size_t idx, named_color_t *p_out) {
  // if ((idx >= m_count) || (p_out == NULL)) {
  //   return false;
  // }
  // *p_out = m_entries[idx];
  // return true;
  if (idx >= m_count || p_out == NULL) {
    return false;
  }
  memset(p_out, 0, sizeof(*p_out));
  strncpy(p_out->name, m_cache[idx].name, COLOR_NAME_MAX_LEN - 1);
  p_out->hsv = m_cache[idx].hsv;
  return true;
}

static int palette_find_idx(char const *p_name) {
  for (size_t i = 0; i < m_count; i++) {
    if (strncmp(m_entries[i].name, p_name, COLOR_NAME_MAX_LEN) == 0) {
      return (int)i;
    }
  }
  return -1;
}

bool color_palette_has(char const *p_name) {
  // return (p_name != NULL) && (palette_find_idx(p_name) >= 0);
  return nvm_palette_exists(p_name);
}

static bool name_valid(char const *p_name) {
  return (p_name != NULL) && (p_name[0] != '\0') &&
         (strlen(p_name) < COLOR_NAME_MAX_LEN);
}

ret_code_t color_palette_set(char const *p_name, hsv_color_t const *p_color) {
  // if (!name_valid(p_name) || (p_color == NULL)) {
  //   return NRF_ERROR_INVALID_PARAM;
  // }

  // int idx = palette_find_idx(p_name);

  // if (idx < 0) {
  //   if (m_count >= COLOR_PALETTE_MAX) {
  //     return NRF_ERROR_NO_MEM;
  //   }
  //   idx = (int)m_count++;
  // }

  // memset(&m_entries[idx], 0, sizeof(m_entries[idx]));
  // strncpy(m_entries[idx].name, p_name, COLOR_NAME_MAX_LEN - 1);
  // m_entries[idx].hsv = *p_color;
  // return NRF_SUCCESS;
  if (p_name == NULL || p_name[0] == '\0' ||
      strlen(p_name) >= COLOR_NAME_MAX_LEN || p_color == NULL) {
    return NRF_ERROR_INVALID_PARAM;
  }

  if (!nvm_palette_save(p_name, p_color)) {
    return NRF_ERROR_INTERNAL;
  }
  sync_from_flash();
  return NRF_SUCCESS;
}

ret_code_t color_palette_remove(char const *p_name) {
  // if (p_name == NULL) {
  //   return NRF_ERROR_INVALID_PARAM;
  // }

  // int idx = palette_find_idx(p_name);
  // if (idx < 0) {
  //   return NRF_ERROR_NOT_FOUND;
  // }

  // for (size_t i = (size_t)idx + 1; i < m_count; i++) {
  //   m_entries[i - 1] = m_entries[i];
  // }
  // m_count--;
  // return NRF_SUCCESS;
  if (p_name == NULL) {
    return NRF_ERROR_INVALID_PARAM;
  }
  if (!nvm_palette_exists(p_name)) {
    return NRF_ERROR_NOT_FOUND;
  }
  nvm_palette_delete(p_name);
  sync_from_flash();
  return NRF_SUCCESS;
}

ret_code_t color_palette_find(char const *p_name, hsv_color_t *p_out) {
  // if ((p_name == NULL) || (p_out == NULL)) {
  //   return NRF_ERROR_INVALID_PARAM;
  // }

  // int idx = palette_find_idx(p_name);
  // if (idx < 0) {
  //   return NRF_ERROR_NOT_FOUND;
  // }
  // *p_out = m_entries[idx].hsv;
  // return NRF_SUCCESS;
  //
  if (p_name == NULL || p_out == NULL) {
    return NRF_ERROR_INVALID_PARAM;
  }
  for (size_t i = 0; i < m_count; i++) {
    if (strncmp(m_cache[i].name, p_name, NVM_COLOR_NAME_MAX) == 0) {
      *p_out = m_cache[i].hsv;
      return NRF_SUCCESS;
    }
  }
  return NRF_ERROR_NOT_FOUND;
}
