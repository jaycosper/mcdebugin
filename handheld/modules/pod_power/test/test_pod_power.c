#include <string.h>

#include "mcd_test.h"
#include "pod_power.h"

// Fake hardware: records the order of link/switch changes and the delays between them.
typedef struct {
    bool link;
    bool sw;
    bool fault;
    uint16_t cc[2];
    char log[256];  // e.g. "L1 S1 D200000 "
    uint32_t delayed_us;
} hw_t;

static hw_t hw;

static void log_event(const char *s) { strncat(hw.log, s, sizeof hw.log - strlen(hw.log) - 1u); }

static void set_link(void *ctx, bool on) {
    (void)ctx;
    hw.link = on;
    log_event(on ? "L1 " : "L0 ");
}

static void set_switch(void *ctx, bool on) {
    (void)ctx;
    // the rule: the pod is never powered while its input is undriven
    TEST_ASSERT(!on || hw.link);
    hw.sw = on;
    log_event(on ? "S1 " : "S0 ");
}

static bool switch_fault(void *ctx) {
    (void)ctx;
    return hw.fault;
}

static void read_cc(void *ctx, uint16_t mv[2]) {
    (void)ctx;
    mv[0] = hw.cc[0];
    mv[1] = hw.cc[1];
}

static void delay_us(void *ctx, uint32_t us) {
    (void)ctx;
    hw.delayed_us += us;
    log_event("D ");
}

static const pod_power_hw_t kHw = {
    .ctx = NULL,
    .set_link = set_link,
    .set_switch = set_switch,
    .switch_fault = switch_fault,
    .read_cc = read_cc,
    .delay_us = delay_us,
};

#define MV_OPEN 3300u
#define MV_RD   275u  // 5.1 kΩ against 56 kΩ to 3.3 V
#define MV_RA   60u   // ~1 kΩ e-marker

static pod_power_t pw;

static void setup(uint16_t cc1, uint16_t cc2) {
    memset(&hw, 0, sizeof hw);
    hw.cc[0] = cc1;
    hw.cc[1] = cc2;
    pod_power_init(&pw, &kHw);
    hw.log[0] = '\0';
    hw.delayed_us = 0;
}

static void test_classify(void) {
    TEST_ASSERT_EQ_INT(POD_CC_RA, pod_cc_classify(0));
    TEST_ASSERT_EQ_INT(POD_CC_RA, pod_cc_classify(90));  // Ra max: 1.2 kΩ, 44.8 kΩ, 3.465 V
    TEST_ASSERT_EQ_INT(POD_CC_RA, pod_cc_classify(POD_CC_RA_MAX_MV - 1u));
    TEST_ASSERT_EQ_INT(POD_CC_RD, pod_cc_classify(POD_CC_RA_MAX_MV));
    TEST_ASSERT_EQ_INT(POD_CC_RD, pod_cc_classify(200));  // Rd min: 4.59 kΩ, 67.2 kΩ, 3.135 V
    TEST_ASSERT_EQ_INT(POD_CC_RD, pod_cc_classify(386));  // Rd max: 5.61 kΩ, 44.8 kΩ, 3.465 V
    TEST_ASSERT_EQ_INT(POD_CC_RD, pod_cc_classify(POD_CC_RD_MAX_MV - 1u));
    TEST_ASSERT_EQ_INT(POD_CC_OPEN, pod_cc_classify(POD_CC_RD_MAX_MV));
    TEST_ASSERT_EQ_INT(POD_CC_OPEN, pod_cc_classify(MV_OPEN));
}

static void test_init_is_off(void) {
    memset(&hw, 0, sizeof hw);
    hw.link = true;
    hw.sw = true;
    pod_power_init(&pw, &kHw);
    TEST_ASSERT(!hw.sw);
    TEST_ASSERT(!hw.link);
    TEST_ASSERT(!pw.on);
    TEST_ASSERT_EQ_INT(POD_POWER_MODE_OFF, pw.mode);
    TEST_ASSERT(strcmp(hw.log, "S0 L0 ") == 0);  // switch off before the transceiver
}

static void test_on_order(void) {
    setup(MV_OPEN, MV_OPEN);
    pod_power_set_mode(&pw, POD_POWER_MODE_ON);
    TEST_ASSERT(pw.on);
    TEST_ASSERT(hw.sw && hw.link);
    TEST_ASSERT(strcmp(hw.log, "L1 S1 D ") == 0);  // transceiver, switch, config wait
    TEST_ASSERT_EQ_U32(POD_POWER_CONFIG_WAIT_US, hw.delayed_us);
    TEST_ASSERT_EQ_U32(1, pw.power_ons);
    // setting the same mode again changes nothing
    hw.log[0] = '\0';
    pod_power_set_mode(&pw, POD_POWER_MODE_ON);
    TEST_ASSERT(strcmp(hw.log, "") == 0);
}

static void test_off_order(void) {
    setup(MV_OPEN, MV_OPEN);
    pod_power_set_mode(&pw, POD_POWER_MODE_ON);
    hw.log[0] = '\0';
    hw.delayed_us = 0;
    pod_power_set_mode(&pw, POD_POWER_MODE_OFF);
    TEST_ASSERT(!pw.on);
    TEST_ASSERT(!hw.sw && !hw.link);
    TEST_ASSERT(strcmp(hw.log, "S0 D L0 ") == 0);  // switch, decay wait, transceiver
    TEST_ASSERT_EQ_U32(POD_POWER_DECAY_WAIT_US, hw.delayed_us);
}

static void test_auto_on_attach_now(void) {
    setup(MV_RD, MV_OPEN);
    pod_power_set_mode(&pw, POD_POWER_MODE_AUTO);  // no debounce when the mode is set
    TEST_ASSERT(pw.on);
    TEST_ASSERT(pw.detected);
    TEST_ASSERT_EQ_INT(POD_CC_RD, pw.cc[0]);
    TEST_ASSERT_EQ_INT(POD_CC_OPEN, pw.cc[1]);
}

static void test_auto_no_pod_stays_off(void) {
    setup(MV_OPEN, MV_OPEN);
    pod_power_set_mode(&pw, POD_POWER_MODE_AUTO);
    TEST_ASSERT(!pw.on);
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT(!pod_power_update(&pw));
    }
    TEST_ASSERT(!hw.sw);
    // an e-marked cable alone (Ra) is not a pod
    hw.cc[1] = MV_RA;
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT(!pod_power_update(&pw));
    }
    TEST_ASSERT(!pw.on);
}

static void test_auto_attach_detach_debounced(void) {
    setup(MV_OPEN, MV_OPEN);
    pod_power_set_mode(&pw, POD_POWER_MODE_AUTO);
    // plugged in, flipped cable: Rd on CC2, the e-marker on CC1
    hw.cc[0] = MV_RA;
    hw.cc[1] = MV_RD;
    for (unsigned i = 1; i < POD_POWER_DEBOUNCE; i++) {
        TEST_ASSERT(!pod_power_update(&pw));
    }
    TEST_ASSERT(pod_power_update(&pw));
    TEST_ASSERT(pw.on);
    // a single glitch does not detach
    hw.cc[1] = MV_OPEN;
    TEST_ASSERT(!pod_power_update(&pw));
    hw.cc[1] = MV_RD;
    TEST_ASSERT(!pod_power_update(&pw));
    TEST_ASSERT(pw.on);
    // unplugged
    hw.cc[0] = MV_OPEN;
    hw.cc[1] = MV_OPEN;
    for (unsigned i = 1; i < POD_POWER_DEBOUNCE; i++) {
        TEST_ASSERT(!pod_power_update(&pw));
    }
    TEST_ASSERT(pod_power_update(&pw));
    TEST_ASSERT(!pw.on);
    TEST_ASSERT(!hw.sw && !hw.link);
}

static void test_fault_latches(void) {
    setup(MV_RD, MV_OPEN);
    pod_power_set_mode(&pw, POD_POWER_MODE_AUTO);
    TEST_ASSERT(pw.on);
    hw.log[0] = '\0';
    hw.fault = true;
    TEST_ASSERT(pod_power_update(&pw));
    TEST_ASSERT(pw.fault);
    TEST_ASSERT(!pw.on);
    TEST_ASSERT(strcmp(hw.log, "S0 D L0 ") == 0);
    TEST_ASSERT_EQ_U32(1, pw.faults);
    // stays off while latched, even with the pod still detected and FLT released
    hw.fault = false;
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT(!pod_power_update(&pw));
    }
    TEST_ASSERT(!pw.on);
    // setting the mode again clears it
    pod_power_set_mode(&pw, POD_POWER_MODE_AUTO);
    TEST_ASSERT(!pw.fault);
    TEST_ASSERT(pw.on);
}

static void test_fault_ignored_while_off(void) {
    setup(MV_OPEN, MV_OPEN);
    hw.fault = true;  // FLT is only meaningful with EN on
    TEST_ASSERT(!pod_power_update(&pw));
    TEST_ASSERT(!pw.fault);
}

static void test_on_mode_ignores_cc(void) {
    setup(MV_OPEN, MV_OPEN);
    pod_power_set_mode(&pw, POD_POWER_MODE_ON);
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT(!pod_power_update(&pw));
    }
    TEST_ASSERT(pw.on);
}

static void test_mode_names(void) {
    pod_power_mode_t m = POD_POWER_MODE_OFF;
    TEST_ASSERT(pod_power_mode_parse("auto", &m));
    TEST_ASSERT_EQ_INT(POD_POWER_MODE_AUTO, m);
    TEST_ASSERT(pod_power_mode_parse("on", &m));
    TEST_ASSERT_EQ_INT(POD_POWER_MODE_ON, m);
    TEST_ASSERT(pod_power_mode_parse("off", &m));
    TEST_ASSERT_EQ_INT(POD_POWER_MODE_OFF, m);
    TEST_ASSERT(!pod_power_mode_parse("maybe", &m));
    TEST_ASSERT(strcmp(pod_power_mode_str(POD_POWER_MODE_AUTO), "auto") == 0);
    TEST_ASSERT(strcmp(pod_cc_str(POD_CC_RD), "Rd (pod)") == 0);
}

int main(void) {
    RUN_TEST(test_classify);
    RUN_TEST(test_init_is_off);
    RUN_TEST(test_on_order);
    RUN_TEST(test_off_order);
    RUN_TEST(test_auto_on_attach_now);
    RUN_TEST(test_auto_no_pod_stays_off);
    RUN_TEST(test_auto_attach_detach_debounced);
    RUN_TEST(test_fault_latches);
    RUN_TEST(test_fault_ignored_while_off);
    RUN_TEST(test_on_mode_ignores_cc);
    RUN_TEST(test_mode_names);
    return TEST_REPORT();
}
