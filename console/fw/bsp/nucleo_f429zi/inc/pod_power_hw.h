// Pod power hardware for modules/pod_power (console/docs/hw-spec.md §1.8):
//   PE13 (Zio D3, CN10-10) -> load switch EN, active high (10 kΩ pull-down: off from reset)
//   PE11 (Zio D5, CN10-6)  <- load switch FLT, open drain, active low (internal pull-up)
//   PA3  (Zio A0, CN9-1)   <- CC1, ADC1_IN3, with Rp 56 kΩ to 3.3 V on the board
//   PC0  (Zio A1, CN9-3)   <- CC2, ADC1_IN10, with Rp 56 kΩ to 3.3 V on the board
// The link transceiver is switched through pod_uart_link_enable(). Without a load switch or Rp
// fitted (bench), EN and FLT do nothing and CC reads whatever the floating pins give: use
// "power on" there.
#ifndef POD_POWER_HW_H
#define POD_POWER_HW_H

#include <stdbool.h>

#include "pod_power.h"

// Pins and ADC1; EN is driven low before it becomes an output. Call after pod_uart_init().
void pod_power_hw_init(void);
const pod_power_hw_t *pod_power_hw(void);
bool pod_power_hw_switch_on(void);  // EN as driven

#endif  // POD_POWER_HW_H
