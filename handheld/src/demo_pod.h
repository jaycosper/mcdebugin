// Demo pod: fake_pod (test/support/fake_pod.h) preloaded with recognisable data, so every command
// line command can be tried without a pod. Used by the handheld image ("pod fake") and by the
// host simulator (src/pod_sim.c, "make sim").
//
// Contents after demo_pod_init():
//   memory 0000-1FFF  "ROM": a Z80 reset stub (DI; LD SP,8800h; JP 0100h), an ASCII banner at
//                     0010h, pseudo-random bytes elsewhere
//   memory 8000-87FF  "RAM": 00
//   I/O    10-13      12 34 56 78
//   everything else   FF (empty bus)
//   target power on (5.02 V), so the pin short test runs; the probe touches D0
#ifndef DEMO_POD_H
#define DEMO_POD_H

#include "cli.h"
#include "fake_pod.h"

void demo_pod_init(fake_pod_t *p);

// "pod" sub-commands for the fake pod; argv[0] is the sub-command:
//   reset                    reload the demo contents, clear faults
//   fault                    show the injected target faults
//   fault stuck0|stuck1 m    data bits in m read as 0 / as 1
//   fault addrmask m         address bits not in m are ignored (aliasing, broken address line)
//   fault flaky a            address a reads a different value every time
//   fault low|high line      pin line (A0-A15, D0-D7, /M1 ... /BUSACK) stuck low / high
//   fault short line line    two pin lines shorted together
//   fault clear              remove all faults
//   power [on|off|mV]        target supply
//   probe [low|high|dN|aN]   what the probe touches: a level, or a data / address bit
// Returns false if argv[0] is not one of these.
bool demo_pod_command(cli_t *cli, fake_pod_t *p, int argc, char **argv);

#define DEMO_POD_HELP                                                                           \
    "  pod reset                      reload the fake pod's demo data, clear faults\r\n"        \
    "  pod fault [clear | stuck0 m | stuck1 m | addrmask m | flaky a]   fake target faults\r\n" \
    "  pod fault low|high line | pod fault short line line   fake pin faults (pst)\r\n"         \
    "  pod power [on|off|mV] | pod probe [low|high|dN|aN]   fake target power / probe\r\n"

#endif  // DEMO_POD_H
