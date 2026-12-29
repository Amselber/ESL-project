#ifndef COLOR_PALETTE_H
#define COLOR_PALETTE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdk_errors.h"

#include "nvm_storage.h"

#define COLOR_PALETTE_MAX   NVM_PALETTE_MAX    /* 10 */
#define COLOR_NAME_MAX_LEN  NVM_COLOR_NAME_LEN /* 16, включая '\0' */

typedef struct {
  char name[COLOR_NAME_MAX_LEN];
  hsv_color_t hsv;
} named_color_t;

void color_palette_init(void);

/* Кол-во записей и доступ к ним по индексу (для list_colors). */
size_t color_palette_count(void);
bool color_palette_get(size_t idx, named_color_t *p_out);

/* Возвращает true, если имя уже используется. */
bool color_palette_has(char const *p_name);

/* Добавляет или перезаписывает запись с таким именем.
 * NRF_ERROR_NO_MEM — палитра полна и имя новое;
 * NRF_ERROR_INVALID_PARAM — имя пустое/слишком длинное. */
ret_code_t color_palette_set(char const *p_name, hsv_color_t const *p_color);

/* NRF_ERROR_NOT_FOUND — нет такого имени. */
ret_code_t color_palette_remove(char const *p_name);

/* NRF_ERROR_NOT_FOUND — нет такого имени. */
ret_code_t color_palette_find(char const *p_name, hsv_color_t *p_out);

#endif /* COLOR_PALETTE_H */
