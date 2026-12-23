#ifndef CLI_H
#define CLI_H

#include <stddef.h>
#include <stdint.h>

void cli_init(void);
void cli_process(void);

/* События транспорта — вызываются из usb.c (обработчик событий CDC ACM) */
void cli_usb_port_open(void);
void cli_usb_port_close(void);
void cli_usb_tx_done(void);
void cli_usb_rx(uint8_t const * p_data, size_t length);

#endif // CLI_H
