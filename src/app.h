#ifndef APP_H
#define APP_H

#include <stdint.h>
#include <stdbool.h>

void app_hsv_get(uint16_t *p_h, uint8_t *p_s, uint8_t *p_v);
void app_hsv_set(uint16_t h, uint8_t s, uint8_t v);
void app_rgb_set(uint8_t r, uint8_t g, uint8_t b);

void app_init(void);
bool app_process(void);

#endif // !APP_H
