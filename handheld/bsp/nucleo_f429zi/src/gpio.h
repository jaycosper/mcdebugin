// Private GPIO helpers for the BSP (register level, CMSIS names).
#ifndef BSP_GPIO_H
#define BSP_GPIO_H

#include "stm32f4xx.h"

enum { GPIO_MODE_IN = 0u, GPIO_MODE_OUT = 1u, GPIO_MODE_AF = 2u, GPIO_MODE_ANALOG = 3u };
enum { GPIO_PULL_NONE = 0u, GPIO_PULL_UP = 1u, GPIO_PULL_DOWN = 2u };
enum {
    GPIO_SPEED_LOW = 0u,
    GPIO_SPEED_MEDIUM = 1u,
    GPIO_SPEED_HIGH = 2u,
    GPIO_SPEED_VERY_HIGH = 3u
};

// Configure one pin; af is ignored unless mode is GPIO_MODE_AF. Push-pull output type.
static inline void gpio_config(GPIO_TypeDef *port, unsigned pin, uint32_t mode, uint32_t af,
                               uint32_t pull, uint32_t speed) {
    unsigned s2 = pin * 2u;
    port->OTYPER &= ~(1u << pin);
    port->OSPEEDR = (port->OSPEEDR & ~(3u << s2)) | (speed << s2);
    port->PUPDR = (port->PUPDR & ~(3u << s2)) | (pull << s2);
    if (mode == GPIO_MODE_AF) {
        unsigned idx = pin >> 3;
        unsigned s4 = (pin & 7u) * 4u;
        port->AFR[idx] = (port->AFR[idx] & ~(0xFu << s4)) | (af << s4);
    }
    port->MODER = (port->MODER & ~(3u << s2)) | (mode << s2);
}

#endif  // BSP_GPIO_H
