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
}

static void show_faults(cli_t *cli, const fake_pod_t *p) {
    cli_printf(cli, "fake target faults: stuck0 %02x stuck1 %02x addrmask %04x flaky ", p->stuck0,
               p->stuck1, p->addr_mask);
    if (p->flaky) {
        cli_printf(cli, "%04x\r\n", p->flaky_addr);
    } else {
        cli_printf(cli, "none\r\n");
    }
}

static void clear_faults(fake_pod_t *p) {
    p->stuck0 = 0;
    p->stuck1 = 0;
    p->addr_mask = 0xFFFFu;
    p->flaky = false;
}

static bool fault_command(cli_t *cli, fake_pod_t *p, int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "clear") == 0) {
        clear_faults(p);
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
                       "usage: pod fault [clear | stuck0 m | stuck1 m | addrmask m | flaky a]\r\n");
            cli->errors++;
        }
        return true;
    }
    return false;
}
