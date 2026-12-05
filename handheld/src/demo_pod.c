#include "demo_pod.h"

#include <string.h>

#define DEMO_ROM_END   0x2000u
#define DEMO_RAM_START 0x8000u
#define DEMO_RAM_SIZE  0x0800u
#define DEMO_BANNER_AT 0x0010u

// Bus cycles per simulated microsecond: much faster than a real 4 MHz Z80 bus, so tests over
// the whole 64 KB finish in a moment of simulated time.
#define DEMO_CYCLES_PER_US 20u

void demo_pod_init(fake_pod_t *p) {
    fake_pod_init(p);
    p->test_cycles_per_us = DEMO_CYCLES_PER_US;

    uint32_t x = 0x2545F491u;
    for (unsigned a = 0; a < DEMO_ROM_END; a++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        p->mem[a] = (uint8_t)x;
    }
    static const uint8_t reset_stub[] = {0xF3, 0x31, 0x00, 0x88, 0xC3, 0x00, 0x01};
    memcpy(&p->mem[0], reset_stub, sizeof reset_stub);
    static const char banner[] = "McDebugin demo ROM v1.0";
    memcpy(&p->mem[DEMO_BANNER_AT], banner, sizeof banner);

    memset(&p->mem[DEMO_RAM_START], 0x00, DEMO_RAM_SIZE);

    static const uint8_t ports[] = {0x12, 0x34, 0x56, 0x78};
    memcpy(&p->io[0x10], ports, sizeof ports);

    p->tgt_power = true;
    p->tgt_mv = 5020;
    p->probe_src = FAKE_PROBE_DATA;
    p->probe_bit = 0;
}

static void print_pins(cli_t *cli, uint32_t mask) {
    for (unsigned b = 0; b < 32u; b++) {
        if (mask & (1u << b)) {
            cli_printf(cli, " %s", cli_pin_name(b));
        }
    }
}

static void show_faults(cli_t *cli, const fake_pod_t *p) {
    cli_printf(cli, "fake target faults: stuck0 %02x stuck1 %02x addrmask %04x flaky ", p->stuck0,
               p->stuck1, p->addr_mask);
    if (p->flaky) {
        cli_printf(cli, "%04x\r\n", p->flaky_addr);
    } else {
        cli_printf(cli, "none\r\n");
    }
    if (p->pin_stuck0 | p->pin_stuck1 || p->pin_short) {
        cli_printf(cli, "pins: low");
        print_pins(cli, p->pin_stuck0);
        cli_printf(cli, ", high");
        print_pins(cli, p->pin_stuck1);
        if (p->pin_short) {
            cli_printf(cli, ", short %s-%s", cli_pin_name(p->short_a), cli_pin_name(p->short_b));
        }
        cli_printf(cli, "\r\n");
    }
}

static void show_power_probe(cli_t *cli, const fake_pod_t *p) {
    static const char *const kSrc[] = {"low", "high", "D", "A"};
    cli_printf(cli, "fake target power %s (%u mV), probe ", p->tgt_power ? "on" : "off", p->tgt_mv);
    if (p->probe_src >= FAKE_PROBE_DATA) {
        cli_printf(cli, "on %s%u\r\n", kSrc[p->probe_src & 3u], p->probe_bit);
    } else {
        cli_printf(cli, "%s\r\n", kSrc[p->probe_src & 3u]);
    }
}

static void clear_faults(fake_pod_t *p) {
    p->stuck0 = 0;
    p->stuck1 = 0;
    p->addr_mask = 0xFFFFu;
    p->flaky = false;
    p->pin_stuck0 = 0;
    p->pin_stuck1 = 0;
    p->pin_short = false;
}

static bool fault_command(cli_t *cli, fake_pod_t *p, int argc, char **argv) {
    unsigned a;
    unsigned b;
    if (argc == 2 && strcmp(argv[1], "clear") == 0) {
        clear_faults(p);
    } else if (argc == 3 && strcmp(argv[1], "low") == 0 && cli_parse_pin(argv[2], &a)) {
        p->pin_stuck0 |= 1u << a;
    } else if (argc == 3 && strcmp(argv[1], "high") == 0 && cli_parse_pin(argv[2], &a)) {
        p->pin_stuck1 |= 1u << a;
    } else if (argc == 4 && strcmp(argv[1], "short") == 0 && cli_parse_pin(argv[2], &a) &&
               cli_parse_pin(argv[3], &b) && a != b) {
        p->pin_short = true;
        p->short_a = (uint8_t)a;
        p->short_b = (uint8_t)b;
    } else if (argc == 3) {
        uint32_t v;
        if (!cli_parse_num(argv[2], &v)) {
            return false;
        }
        if (strcmp(argv[1], "stuck0") == 0 && v <= 0xFFu) {
            p->stuck0 = (uint8_t)v;
        } else if (strcmp(argv[1], "stuck1") == 0 && v <= 0xFFu) {
            p->stuck1 = (uint8_t)v;
        } else if (strcmp(argv[1], "addrmask") == 0 && v <= 0xFFFFu) {
            p->addr_mask = (uint16_t)v;
        } else if (strcmp(argv[1], "flaky") == 0 && v <= 0xFFFFu) {
            p->flaky = true;
            p->flaky_addr = (uint16_t)v;
        } else {
            return false;
        }
    } else if (argc != 1) {
        return false;
    }
    show_faults(cli, p);
    return true;
}

static bool power_probe_command(fake_pod_t *p, int argc, char **argv) {
    if (argc == 1) {
        return true;
    }
    if (argc != 2) {
        return false;
    }
    const char *v = argv[1];
    uint32_t n;
    if (strcmp(argv[0], "power") == 0) {
        if (strcmp(v, "on") == 0) {
            p->tgt_power = true;
            p->tgt_mv = 5020;
        } else if (strcmp(v, "off") == 0) {
            p->tgt_power = false;
            p->tgt_mv = 0;
        } else if (v[0] >= '0' && v[0] <= '9' && cli_parse_freq(v, &n) && n <= 0xFFFFu) {
            p->tgt_mv = (uint16_t)n;  // decimal mV; power good as the pod judges it (>= 4.5 V)
            p->tgt_power = n >= 4500u;
        } else {
            return false;
        }
        return true;
    }
    if (strcmp(v, "low") == 0 || strcmp(v, "high") == 0) {
        p->probe_src = v[0] == 'l' ? FAKE_PROBE_LOW : FAKE_PROBE_HIGH;
        return true;
    }
    bool data = v[0] == 'd' || v[0] == 'D';
    bool addr = v[0] == 'a' || v[0] == 'A';
    if ((data || addr) && cli_parse_freq(v + 1, &n) && n < (data ? 8u : 16u)) {
        p->probe_src = data ? FAKE_PROBE_DATA : FAKE_PROBE_ADDR;
        p->probe_bit = (uint8_t)n;
        return true;
    }
    return false;
}

bool demo_pod_command(cli_t *cli, fake_pod_t *p, int argc, char **argv) {
    if (argc < 1) {
        return false;
    }
    if (strcmp(argv[0], "reset") == 0 && argc == 1) {
        demo_pod_init(p);
        cli_printf(cli, "fake pod reset: demo data loaded, no faults\r\n");
        return true;
    }
    if (strcmp(argv[0], "fault") == 0) {
        if (!fault_command(cli, p, argc, argv)) {
            cli_printf(cli,
                       "usage: pod fault [clear | stuck0 m | stuck1 m | addrmask m | flaky a |\r\n"
                       "                  low line | high line | short line line]\r\n");
            cli->errors++;
        }
        return true;
    }
    if (strcmp(argv[0], "power") == 0 || strcmp(argv[0], "probe") == 0) {
        if (!power_probe_command(p, argc, argv)) {
            cli_printf(cli, "usage: pod power [on|off|mV] | pod probe [low|high|dN|aN]\r\n");
            cli->errors++;
            return true;
        }
        show_power_probe(cli, p);
        return true;
    }
    return false;
}
