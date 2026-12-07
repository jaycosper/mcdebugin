#include "pod_power.h"

#include <string.h>

pod_cc_t pod_cc_classify(uint16_t mv) {
    if (mv < POD_CC_RA_MAX_MV) {
        return POD_CC_RA;
    }
    return mv < POD_CC_RD_MAX_MV ? POD_CC_RD : POD_CC_OPEN;
}

const char *pod_cc_str(pod_cc_t cc) {
    switch (cc) {
        case POD_CC_RA: return "Ra";
        case POD_CC_RD: return "Rd (pod)";
        case POD_CC_OPEN: break;
    }
    return "open";
}

const char *pod_power_mode_str(pod_power_mode_t mode) {
    switch (mode) {
        case POD_POWER_MODE_ON: return "on";
        case POD_POWER_MODE_AUTO: return "auto";
        case POD_POWER_MODE_OFF: break;
    }
    return "off";
}

bool pod_power_mode_parse(const char *s, pod_power_mode_t *mode) {
    static const pod_power_mode_t kModes[] = {POD_POWER_MODE_OFF, POD_POWER_MODE_ON,
                                              POD_POWER_MODE_AUTO};
    for (unsigned i = 0; i < sizeof kModes / sizeof kModes[0]; i++) {
        if (strcmp(s, pod_power_mode_str(kModes[i])) == 0) {
            *mode = kModes[i];
            return true;
        }
    }
    return false;
}

// Read both CC lines; returns the raw (undebounced) detection.
static bool sample_cc(pod_power_t *p) {
    p->hw->read_cc(p->hw->ctx, p->cc_mv);
    bool rd = false;
    for (int i = 0; i < 2; i++) {
        p->cc[i] = pod_cc_classify(p->cc_mv[i]);
        rd = rd || p->cc[i] == POD_CC_RD;
    }
    return rd;
}

static void power_on(pod_power_t *p) {
    if (p->on) {
        return;
    }
    p->hw->set_link(p->hw->ctx, true);  // driver idles high before the pod has power
    p->hw->set_switch(p->hw->ctx, true);
    p->hw->delay_us(p->hw->ctx, POD_POWER_CONFIG_WAIT_US);
    p->on = true;
    p->power_ons++;
}

static void power_off(pod_power_t *p) {
    p->hw->set_switch(p->hw->ctx, false);
    if (p->on) {
        p->hw->delay_us(p->hw->ctx, POD_POWER_DECAY_WAIT_US);
    }
    p->hw->set_link(p->hw->ctx, false);  // only once the pod is unpowered
    p->on = false;
}

static bool wanted(const pod_power_t *p) {
    if (p->fault) {
        return false;
    }
    switch (p->mode) {
        case POD_POWER_MODE_ON: return true;
        case POD_POWER_MODE_AUTO: return p->detected;
        case POD_POWER_MODE_OFF: break;
    }
    return false;
}

static void apply(pod_power_t *p) {
    if (wanted(p)) {
        power_on(p);
    } else if (p->on) {
        power_off(p);
    }
}

void pod_power_init(pod_power_t *p, const pod_power_hw_t *hw) {
    memset(p, 0, sizeof *p);
    p->hw = hw;
    p->mode = POD_POWER_MODE_OFF;
    power_off(p);
}

void pod_power_set_mode(pod_power_t *p, pod_power_mode_t mode) {
    p->mode = mode;
    p->fault = false;
    p->detected = sample_cc(p);
    p->debounce = 0;
    apply(p);
}

bool pod_power_update(pod_power_t *p) {
    const bool was_on = p->on;
    const bool was_fault = p->fault;
    bool rd = sample_cc(p);
    if (rd != p->detected) {
        if (++p->debounce >= POD_POWER_DEBOUNCE) {
            p->detected = rd;
            p->debounce = 0;
        }
    } else {
        p->debounce = 0;
    }
    if (p->on && p->hw->switch_fault(p->hw->ctx)) {
        p->fault = true;
        p->faults++;
    }
    apply(p);
    return p->on != was_on || p->fault != was_fault;
}
