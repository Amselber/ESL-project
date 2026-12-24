#ifndef NVM_STORAGE_H
#define NVM_STORAGE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef struct {
  uint16_t h; // 0..359
  uint8_t s;  // 0..100
  uint8_t v;  // 0..100
} hsv_color_t;

/* --- текущий цвет (как было) --- */
bool nvm_load_hsv(hsv_color_t *p_color);
void nvm_save_hsv(const hsv_color_t *p_color);

/* --- именованная палитра (новая) --- */
#define NVM_COLOR_NAME_MAX 16

typedef struct {
  char name[NVM_COLOR_NAME_MAX];
  hsv_color_t hsv;
} nvm_named_color_t;

/* Загружает все валидные записи в out[] (не больше max). Возвращает число. */
size_t nvm_palette_load(nvm_named_color_t *out, size_t max);

/* Upsert: пишет запись с именем и цветом (создаёт или перезаписывает). */
bool nvm_palette_save(char const *p_name, const hsv_color_t *p_color);

/* Удаляет имя (пишет надгробие). */
bool nvm_palette_delete(char const *p_name);

/* true, если имя уже сохранено (не удалено). */
bool nvm_palette_exists(char const *p_name);

/**
 * @brief Читает сохранённый цвет из Flash.
 * @return true, если найдены валидные данные; false при первом запуске.
 */
bool nvm_load_hsv(hsv_color_t *p_color);

/**
 * @brief Стирает страницу Flash и записывает новый цвет через NRF_NVMC.
 */
void nvm_save_hsv(const hsv_color_t *p_color);

#endif // !NVM_STORAGE_H
