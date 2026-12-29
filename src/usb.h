#ifndef USB_H
#define USB_H
#include <stdbool.h>

void usb_log_cdc_init(void);
bool usb_log_cdc_process(void);

#endif // !USB_H
