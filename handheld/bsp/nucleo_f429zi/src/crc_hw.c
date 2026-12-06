#include "crc_hw.h"

#include "stm32f4xx.h"

void crc_hw_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN;
    (void)RCC->AHB1ENR;
}

uint32_t crc_hw_words(const uint32_t *words, size_t n) {
    CRC->CR = CRC_CR_RESET;  // DR = 0xFFFFFFFF
    for (size_t i = 0; i < n; i++) {
        CRC->DR = words[i];
    }
    return CRC->DR;
}
