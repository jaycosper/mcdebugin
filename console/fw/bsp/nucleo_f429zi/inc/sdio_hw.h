// microSD on the STM32F429's SDIO peripheral, as sd_card's host (modules/sd_card).
//
// Pins (console schematic and Nucleo CN8): PC8-PC11 D0-D3, PC12 CK, PD2 CMD (AF12, internal
// pull-ups on CMD and D0-D3), PD3 card detect (low = card in, pull-up; optional: a breakout without
// one reads "no card" but still works). SDIOCLK = PLLQ = 45 MHz; the card clock is 45 MHz / (div +
// 2). Data is read by polling the FIFO with interrupts off for each burst (<= 16 blocks).
#ifndef SDIO_HW_H
#define SDIO_HW_H

#include <stdbool.h>

#include "sd_card.h"

#define SDIO_HW_DATA_HZ 11250000u  // div 2: conservative for a wired breakout

void sdio_hw_init(void);
const sd_host_t *sdio_hw_host(void);
bool sdio_hw_card_detect(void);  // card-detect switch closed

#endif  // SDIO_HW_H
