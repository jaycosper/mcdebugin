// Pod power hardware for modules/pod_power (console/docs/hw-spec.md §1.8; pins in bsp_pins.h):
//   GP6  -> load switch EN, active high (driven low before it becomes an output)
//   GP7  <- load switch FLT, open drain, active low (internal pull-up)
//   GP40 <- CC1 (ADC0), GP41 <- CC2 (ADC1), each with Rp 56 kOhm to 3.3 V on the board
// Without a load switch or Rp (bench), use "power on".
#ifndef POD_POWER_HW_H
#define POD_POWER_HW_H

#include <stdbool.h>

#include "pod_power.h"

// Pins and the ADC. Call after pod_uart_init().
void pod_power_hw_init(void);
const pod_power_hw_t *pod_power_hw(void);
bool pod_power_hw_switch_on(void);  // EN as driven

#endif  // POD_POWER_HW_H
