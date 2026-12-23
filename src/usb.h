#ifndef USB_H
#define USB_H

#include <stddef.h>
#include <stdint.h>
#include "sdk_errors.h"

ret_code_t usb_cli_cdc_write(uint8_t const * p_data, size_t length);

void usb_log_cdc_init(void);
void usb_log_cdc_process(void);

#endif // !USB_H
