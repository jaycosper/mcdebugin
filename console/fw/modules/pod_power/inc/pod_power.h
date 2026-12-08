// Pod power: the cable +5 V load switch, USB-C pod detection on CC, and the power-up order
// (console/docs/hw-spec.md §1.8).
//
// The pod has no supply of its own and no LVDS fail-safe bias, so:
//   power on  = link transceiver on (receiver, then driver; TX idles high), then the load switch
//               on, then wait for the pod FPGA to configure;
//   power off = load switch off, wait for the cable +5 V to decay, then the transceiver off.
// An undriven pod input is then never powered.
//
// Pod detection (USB-C cable): the handheld pulls CC1 and CC2 up with Rp (56 kΩ to 3.3 V, USB
// "default power"); the pod pulls both down with Rd (5.1 kΩ). Through a cable only one CC line
// arrives; the other is open, or Ra (~1 kΩ) from an e-marked cable. Each line reads as
//   < 150 mV  Ra     150-1600 mV  Rd (a pod)     > 1600 mV  open
// and a pod is present while either line reads Rd. A charger or a laptop shows no Rd, so the
// handheld never drives +5 V into one. A phone or other USB sink does show Rd; 56 kΩ advertises
// default USB power, which is safe for those.
//
// Modes:
//   off   switch and transceiver off
//   on    on regardless of CC (bench: no CC wiring, or a dev kit with its own supply)
//   auto  on while a pod is detected (debounced), off otherwise
// A load-switch fault (FLT: overcurrent or short) while on turns the power off and latches until
// the mode is set again.
//
// Hardware is injected (pod_power_hw_t); this module has no register access.
#ifndef POD_POWER_H
#define POD_POWER_H

#include <stdbool.h>
#include <stdint.h>

#define POD_CC_RA_MAX_MV         150u     // below: Ra (e-marked cable), or a short
#define POD_CC_RD_MAX_MV         1600u    // below (and >= Ra max): Rd, a pod; above: open
#define POD_POWER_CONFIG_WAIT_US 200000u  // after switch on: pod FPGA configuration
#define POD_POWER_DECAY_WAIT_US  50000u   // after switch off: cable +5 V decay
#define POD_POWER_DEBOUNCE       2u       // updates in a row before a CC change counts

typedef enum { POD_CC_OPEN, POD_CC_RA, POD_CC_RD } pod_cc_t;

typedef enum { POD_POWER_MODE_OFF, POD_POWER_MODE_ON, POD_POWER_MODE_AUTO } pod_power_mode_t;

typedef struct {
    void *ctx;
    void (*set_link)(void *ctx, bool on);    // LVDS transceiver, in its own safe order
    void (*set_switch)(void *ctx, bool on);  // load switch EN
    bool (*switch_fault)(void *ctx);         // load switch FLT asserted
    void (*read_cc)(void *ctx, uint16_t mv[2]);
    void (*delay_us)(void *ctx, uint32_t us);
} pod_power_hw_t;

typedef struct {
    const pod_power_hw_t *hw;
    pod_power_mode_t mode;
    bool on;     // switch (and transceiver) on
    bool fault;  // latched load-switch fault; power stays off until the mode is set again
    uint16_t cc_mv[2];
    pod_cc_t cc[2];
    bool detected;     // debounced: a pod (Rd) on CC1 or CC2
    uint8_t debounce;  // updates the raw detection has differed from `detected`
    uint32_t power_ons;
    uint32_t faults;
} pod_power_t;

// Everything off (switch first, then the transceiver), mode off.
void pod_power_init(pod_power_t *p, const pod_power_hw_t *hw);
// Set the mode and apply it now (auto: on if a pod is on CC right now, no debounce). Clears a
// latched fault.
void pod_power_set_mode(pod_power_t *p, pod_power_mode_t mode);
// Call periodically (every ~100 ms): reads CC and FLT, handles faults and, in auto, attach and
// detach. Returns true if `on` or `fault` changed.
bool pod_power_update(pod_power_t *p);

pod_cc_t pod_cc_classify(uint16_t mv);
const char *pod_cc_str(pod_cc_t cc);
const char *pod_power_mode_str(pod_power_mode_t mode);
bool pod_power_mode_parse(const char *s, pod_power_mode_t *mode);

#endif  // POD_POWER_H
