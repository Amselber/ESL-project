#ifndef NVM_STORAGE_H
#define NVM_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Ёмкость палитры и длина имени — единый источник истины */
#define NVM_PALETTE_MAX      10
#define NVM_COLOR_NAME_LEN   16   /* включая '\0' */

typedef struct {
  uint16_t h; // 0..359
  uint8_t s;  // 0..100
  uint8_t v;  // 0..100
} hsv_color_t;

/* Запись палитры для сохранения/загрузки.
 * ВАЖНО: p_name[i].name должен быть буфером ровно NVM_COLOR_NAME_LEN байт. */
typedef struct {
  char name[NVM_COLOR_NAME_LEN];
  hsv_color_t hsv;
} nvm_palette_entry_t;

/**
 * @brief Читает сохранённый цвет из Flash.
 */
bool nvm_load_hsv(hsv_color_t *p_color);

/**
 * @brief Пишет новый цвет в журнал Flash.
 */
void nvm_save_hsv(const hsv_color_t *p_color);

/**
 * @brief Сохраняет снимок палитры целиком (0..NVM_PALETTE_MAX записей).
 * @return true при успехе (в т.ч. если снимок уже был записан).
 */
bool nvm_palette_save(const nvm_palette_entry_t *p_entries, size_t count);

/**
 * @brief Загружает последний валидный снимок палитры.
 * @return количество записей (0 — палитры во Flash нет или она повреждена).
 */
size_t nvm_palette_load(nvm_palette_entry_t *p_entries, size_t max_count);

#endif // !NVM_STORAGE_H
