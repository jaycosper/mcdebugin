#!/usr/bin/env python3
"""Write the Interface Designer file <name>.peri.xml for top_efx (efinix/README.md).

Run with Efinity's Python (source <efinity>/bin/setup.sh; run.sh does this):
    make_peri.py [--board pod|t20dk] [--design app|golden] [--link lvds|uart] [--device ...]
                 [--name ...] [--pins pins.csv]

Designs (pod/docs/fw-update.md):
  app     top_efx, the pod application (default).
  golden  top_golden, the updater at flash address 0 (<name>_golden.peri.xml): the same clock and
          link, the configuration flash pins (SS_N, CCK, CDI0, CDI1) as user I/O, the translator
          controls (held off) and the LED on the application's balls. No target pins.
Both enable the internal reconfiguration block (remote update) on i_rc_clk (62.5 MHz).

Boards:
  pod    the pod board: T20F169 (pod_t20, pins_t20f169.csv). Pin plan below, from pools of balls.
         The T13F169 has the same package and die map (--device T13F169).
  t20dk  the Trion T20 BGA256 Development Kit: T20F256 (pod_t20dk, pins_t20f256_dk.csv), wired
         as in pod/docs/bench-bom.md: Z80 bus on header H4, translator controls and CPU inputs on
         H2, LVDS on CON3/CON4, status on user LEDs. Header pins from the kit user guide
         (T20F256-DK-UG v1.9, tables 2-7).
         --link uart (kit only): the link as a plain 3.3 V UART instead of LVDS, for a direct
         connection to the Nucleo's UART (bench-bom.md step 1): link RX on GPIOR_110 (H3.11, weak
         pull-up), link TX on GPIOR_111 (H3.12); neither is shared with a kit LED (guide table 14).
         Probe and the second TX stay LVDS (unconnected). Pins go to pins_t20f256_dk_uart.csv.

What it sets up (both boards):
  - 50 MHz board oscillator on a PLL_CLKIN ball -> PLL -> 125 MHz i_sys_clk (+ i_pll_locked) and
    62.5 MHz i_rc_clk for the reconfiguration block (AN 010 Table 3: its CLK <= 100 MHz).
  - True LVDS: link RX (RX12), probe RX (RX10), both with on-chip 100 ohm termination, link TX
    (TX09); no (de)serializer, so the core sees one bit each, as on MAX 10.
  - Every target pin bidirectional (Trion has no core tri-states): <bus>_in / _out / _oe core ports
    with the I/O-cell input, output and OE registers on sys_clk (top_pod's FAST_*_REGISTER).
  - Translator DIR/OE_n (five, unregistered pads from fabric registers), the I2C pair to the I/O
    expander and ADC (open drain: inout, output tied low, OE pulls the line), and the LED.

Interface Designer's design check must pass (for the F169 it enforces the LVTTL-to-LVDS spacing
rule in bank 4). The ball list is written to --pins.
"""
import argparse
import csv
import os
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

EFX = pathlib.Path(os.environ["EFINITY_HOME"])
sys.path.append(str(EFX / "pt" / "bin"))
from api_service.design import DesignAPI  # noqa: E402

here = pathlib.Path(__file__).resolve().parent
BOARDS = {
    "pod": ("T20F169", "pod_t20", "pins_t20f169.csv"),
    "t20dk": ("T20F256", "pod_t20dk", "pins_t20f256_dk.csv"),
}
ap = argparse.ArgumentParser()
ap.add_argument("--board", choices=BOARDS, default="pod")
ap.add_argument("--device")
ap.add_argument("--name")
ap.add_argument("--pins")
ap.add_argument("--design", choices=("app", "golden"), default="app")
ap.add_argument("--link", choices=("lvds", "uart"), default="lvds",
                help="t20dk: uart = the link as a 3.3 V UART on H3.11 (RX) / H3.12 (TX)")
ap.add_argument("--dump-pools", metavar="JSON", help="pod: write the ball pools and exit (assign_pins.py)")
args, _ = ap.parse_known_args()
dev, nm, pins_csv = BOARDS[args.board]
golden = args.design == "golden"
args.device = args.device or dev
args.name = args.name or (nm + ("_golden" if golden else ""))
args.pins = args.pins or str(here / pins_csv)
kit = args.board == "t20dk"
uart = args.link == "uart"
if uart and not kit:
    raise SystemExit("--link uart is for --board t20dk (the pod board's link is LVDS)")
if uart and args.pins == str(here / pins_csv):
    args.pins = args.pins.replace(".csv", "_uart.csv")

# ── Ball map from Efinity's package file (devicemap.csv: device -> package) ─────────────
pkg_name = next(
    row[1] for row in csv.reader((EFX / "pt/db/devicemap.csv").open()) if row and row[0] == args.device
)
pkg = EFX / "pt/db/package" / f"{pkg_name}.xml"
pad2ball = {}
for e in ET.parse(pkg).getroot():
    if e.get("pad_name"):
        pad2ball[e.get("pad_name")] = e.get("package_pin")


def ball(prefix):
    """Ball of the unique pad whose name starts with prefix (e.g. GPIOL_74)."""
    hits = [b for p, b in pad2ball.items() if p == prefix or p.startswith(prefix + "_")]
    assert len(hits) == 1, (prefix, hits)
    return hits[0]


SYS_CLK = "i_sys_clk"
RC_CLK = "i_rc_clk"
if kit:
    # 50 MHz oscillator (jumper J3 at its default, 1-2) -> GPIOR_157_PLLIN -> PLL_BR0 CLKIN 3
    OSC_PIN, PLL_RES, EXT_CLK = "GPIOR_157", "PLL_BR0", "EXT_CLK1"
else:
    OSC_PIN, PLL_RES, EXT_CLK = "GPIOL_74", "PLL_TL0", "EXT_CLK0"  # GPIOL_74_PLLIN0

# LVDS pairs at the row ends, so the F169's spacing rule costs as few balls as possible:
# link RX on RX12, probe on RX10 (the CLK0 pair can only be an LVDS PLL reference),
# link TX on TX09. Kit: CON3 pins 9/7 (RX12 P/N), 19/17 (RX10), CON4 pins 23/21 (TX09).
LVDS_RX = {"link_rx": ("GPIOB_RX12", "i_link_rx", "CON3.9/7"), "probe": ("GPIOB_RX10", "i_probe", "CON3.19/17")}
LVDS_TX = {"link_tx": ("GPIOB_TX09", "o_link_tx", "CON4.23/21")}
# Second link TX (USB-C TX2, same data as TX09) so the handheld hears the pod with the plug either
# way round (pod/hw/z80). Pod: TX08 (N6/M6). Kit: TX08 on CON4 pins 29/27 (kit guide v1.9).
LVDS_TX["link_tx2"] = ("GPIOB_TX08", "o_link_tx2", "CON4.29/27")


def lvds_balls(res):
    """'P/N' balls of an LVDS resource, e.g. GPIOB_RX12 -> J13/K13."""
    m = re.match(r"GPIOB_(RX|TX|CLK)(\d+)", res)
    kind, idx = m.group(1), m.group(2)
    pads = [f"GPIOB_{kind}{pol}{idx}" for pol in "PN"]
    return "/".join(next(b for p, b in pad2ball.items() if p == q or p.startswith(q + "_")) for q in pads)


# ── Pin plan ────────────────────────────────────────────────────────────────────────────
# place(category, signal) -> (ball, connector)
if kit:
    # Kit header pin -> FPGA pad (user guide tables 5 and 7)
    H4 = dict(zip(range(3, 34), [43, 11, 42, 12, 41, 13, 40, 14, 39, 15, 37, 16, 36, 18, 35, 19,
                                 34, 20, 33, 21, 32, 22, 31, 23, 30, 24, 29, 25, 28, 26, 27]))
    H2 = dict(zip([4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 18, 19, 20, 21, 22, 23, 24],
                  [73, 72, 70, 69, 68, 67, 66, 65, 64, 63, 62, 60, 61, 58, 59, 56, 57, 54, 55]))
    # H2.3 GPIOL_74 (PLL input) and H2.6 GPIOL_71 (NSTATUS) are left free; H2.25-34 are spare.
    # GPIOL_70/69 (H2.7/8) are the CBSEL straps: inputs through a translator only.
    kit_map = {}
    for i in range(16):
        kit_map[f"tgt_a[{i}]"] = ("H4", 3 + i)
    for i in range(8):
        kit_map[f"tgt_d[{i}]"] = ("H4", 19 + i)
    for i in range(7):  # /M1 /MREQ /IORQ /RD /WR /RFSH /HALT
        kit_map[f"tgt_c[{i}]"] = ("H4", 27 + i)
    kit_map["tgt_c[7]"] = ("H2", 4)  # /BUSACK
    for sig, pin in (("i_tgt_clk_in", 5), ("i_tgt_wait_n_in", 7), ("i_tgt_int_n_in", 8),
                     ("i_tgt_nmi_n_in", 9), ("i_tgt_busreq_n_in", 10), ("i_tgt_reset_n_in", 11),
                     ("i2c_scl", 12), ("i2c_sda", 13), ("o_xlat_dir_d", 14), ("o_xlat_oe_n_d", 15),
                     ("o_xlat_dir_bus", 17), ("o_xlat_oe_n_bus", 18), ("o_xlat_oe_n_ctl", 19)):
        kit_map[sig] = ("H2", pin)
    # H2.20-24 are free since the expander took the slow signals; /MR goes to H2.20 (no
    # supervisor on the kit: FW_BOOT falls back to the reconfiguration block)
    kit_map["o_mr_n"] = ("H2", 20)
    LEDS = {"o_led_n": ("GPIOR_104", "LED D3")}

    def place(_category, sig):
        if sig in LEDS:
            pad, conn = LEDS[sig]
            return ball(pad), conn
        hdr, pin = kit_map[sig]
        pad = (H4 if hdr == "H4" else H2)[pin]
        return ball(f"GPIOL_{pad:02d}"), f"{hdr}.{pin}"

else:
    # Bank 4 (3.3 V only) as LVTTL. Interface Designer rules:
    #  - lvds_rule_rx/tx_distance: no LVTTL within 2 pair numbers of an LVDS pair in the same row;
    #  - gpio_rule_transmit_toggling: at most 16 LVTTL outputs/inouts per sub-bank (4A = RX row,
    #    4B = TX row), for simultaneous switching noise. Extra 4A balls take input-only signals.
    # Pools are built with the LVDS pairs of the original plan (LATE_LVDS left out), so adding a
    # pair later keeps every other assignment; balls the late pair blocks are skipped at placement
    # and their signals move to the last side-bank balls.
    LATE_LVDS = ("link_tx2",)

    def lvds_used(names):
        used = {}
        for res, *_ in [v for k, v in list(LVDS_RX.items()) + list(LVDS_TX.items()) if k in names]:
            m = re.match(r"GPIOB_(RX|TX|CLK)(\d+)", res)
            used.setdefault("TX" if m.group(1) == "TX" else "RX", []).append((m.group(1), int(m.group(2))))
        return used

    def b4_free(used):
        rows = {"4A": [], "4B": []}
        for pad, b in sorted(pad2ball.items()):
            m = re.match(r"GPIOB_(RX|TX|CLK)[PN](\d+)", pad)
            if not m:
                continue
            kind, idx = m.group(1), int(m.group(2))
            row = "TX" if kind == "TX" else "RX"
            if (kind, idx) in used.get(row, []):
                continue  # the LVDS pair itself
            if kind != "CLK" and any(k != "CLK" and abs(idx - u) <= 2 for k, u in used.get(row, [])):
                continue
            rows["4B" if row == "TX" else "4A"].append((idx, pad, b))
        return rows

    all_lvds = list(LVDS_RX) + list(LVDS_TX)
    b4_rows = b4_free(lvds_used([n for n in all_lvds if n not in LATE_LVDS]))
    allowed = {b for r in b4_free(lvds_used(all_lvds)).values() for *_, b in r}
    late_blocked = {b for r in b4_rows.values() for *_, b in r} - allowed
    MAX_OUT = 16
    b4_out = [b for *_, b in sorted(b4_rows["4B"])][:MAX_OUT] + [b for *_, b in sorted(b4_rows["4A"])][:MAX_OUT]
    b4_in = [b for *_, b in sorted(b4_rows["4A"])][MAX_OUT:]

    # Side banks. SS_N/CCK/CDI0 (SPI flash), NSTATUS and TEST_N stay configuration-only. CBSEL0/1
    # and CBUS0/1 are sampled as straps during configuration: use them only for target inputs that
    # come through a translator (Hi-Z while OE_n is pulled up), with a strap resistor on the board.
    def side_key(t):
        return int(t[0].split("_")[1])

    side_pads = sorted(((p, b) for p, b in pad2ball.items() if re.match(r"GPIO[LR]_\d+", p)), key=side_key)
    config_only = ("SS_N", "CCK", "CDI0", "NSTATUS", "TEST_N")
    straps = ("CBSEL", "CBUS")

    def has(p, names):
        return any(re.search(rf"_{n}(\d|_|$)", p) for n in names)

    strap_balls = [b for p, b in side_pads if has(p, straps)]
    side_balls = [b for p, b in side_pads if not has(p, config_only + straps) and not p.startswith(OSC_PIN)]
    pools = {"b4_out": list(b4_out), "b4_in": list(b4_in), "strap": list(strap_balls), "side": list(side_balls)}
    ORDER = {
        "bus": ("b4_out", "side"),
        "tgt_in": ("b4_in", "strap", "side"),
        "clk": ("side",),  # output-capable, in case the pod ever drives the target CLK
        "out": ("side",),
        "io": ("side",),
    }

    def place(category, _sig):
        for name in ORDER[category]:
            if pools[name]:
                b = pools[name].pop(0)
                if b in late_blocked:
                    return pools["side"].pop(), ""
                return b, ""
        raise SystemExit(f"out of balls ({ORDER[category]})")


# Ball for every signal, in the order the pools are used (the golden design reuses the
# application's balls for the translator controls and the LED)
TGT_IN = ("clk", "nmi_n", "busreq_n", "wait_n", "int_n", "reset_n")
OUTS = ("o_xlat_dir_d", "o_xlat_oe_n_d", "o_xlat_dir_bus", "o_xlat_oe_n_bus", "o_xlat_oe_n_ctl", "o_led_n")
PLAN = {}
for bus, width in (("tgt_a", 16), ("tgt_d", 8), ("tgt_c", 8)):
    for bit in range(width):
        PLAN[f"{bus}[{bit}]"] = place("bus", f"{bus}[{bit}]")
for sig in TGT_IN:
    port = f"i_tgt_{sig}_in"
    PLAN[port] = place("clk" if sig == "clk" else "tgt_in", port)
for name in OUTS:
    PLAN[name] = place("out", name)
for name in ("i2c_scl", "i2c_sda"):
    PLAN[name] = place("io", name)
# Board supervisor /MR (TPS3808), golden design only: FW_BOOT restarts the pod with a real CRESET
# (pod/docs/fw-update.md 5.4). The application leaves the ball unassigned (weak pull-up).
PLAN["o_mr_n"] = place("out", "o_mr_n")

# ── Pin plan from the board (pod) ───────────────────────────────────────────────────────
# pin_plan_t20f169.json (written by pod/hw/z80/tools/assign_pins.py) overrides the balls of the
# signals it lists, chosen for routing. It must keep to the same rules as the pools:
#   bus (tgt_a/d/c), translator controls, LED, I2C: an output-capable ball of bank 4 or a side
#   bank, at most MAX_OUT outputs per bank-4 sub-bank;
#   target inputs: also the strap balls (and bank-4 balls beyond the output budget);
#   target CLK: a side-bank ball.
# Interface Designer's design check runs on the result too.
PLAN_FILE = here / "pin_plan_t20f169.json"
if not kit:
    b4_sub = {b: row for row, r in b4_free(lvds_used(all_lvds)).items() for *_, b in r}
    CATS = {f"{bus}[{bit}]": "bus" for bus, width in (("tgt_a", 16), ("tgt_d", 8), ("tgt_c", 8))
            for bit in range(width)}
    CATS.update({f"i_tgt_{sig}_in": ("clk" if sig == "clk" else "tgt_in") for sig in TGT_IN})
    CATS.update({n: "out" for n in OUTS})
    CATS.update({n: "io" for n in ("i2c_scl", "i2c_sda")})
    CATS["o_mr_n"] = "out"
    OUTPUT_CATS = ("bus", "out", "io")

    def eligible(cat):
        side = set(side_balls)
        if cat == "clk":
            return side
        if cat == "tgt_in":
            return side | set(b4_sub) | set(strap_balls)
        return side | set(b4_sub)

    if args.dump_pools:
        import json

        with open(args.dump_pools, "w") as f:
            json.dump({"max_out": MAX_OUT, "subbank": b4_sub,
                       "eligible": {c: sorted(eligible(c)) for c in set(CATS.values())},
                       "category": CATS, "output_categories": OUTPUT_CATS,
                       "current": {k: v[0] for k, v in PLAN.items()}}, f, indent=1)
        print(f"wrote {args.dump_pools}")
        sys.exit(0)

    if PLAN_FILE.exists():
        import json

        override = json.load(PLAN_FILE.open())["balls"]
        for sig, b in override.items():
            assert sig in CATS, f"{PLAN_FILE.name}: unknown signal {sig}"
            assert b in eligible(CATS[sig]), f"{PLAN_FILE.name}: {sig} cannot use ball {b}"
            PLAN[sig] = (b, "")
        taken = [v[0] for v in PLAN.values()]
        dup = {b for b in taken if taken.count(b) > 1}
        assert not dup, f"{PLAN_FILE.name}: balls used twice: {sorted(dup)}"
        for row in ("4A", "4B"):
            n = sum(1 for k, v in PLAN.items() if CATS[k] in OUTPUT_CATS and b4_sub.get(v[0]) == row)
            assert n <= MAX_OUT, f"{PLAN_FILE.name}: {n} outputs in sub-bank {row} (max {MAX_OUT})"
        print(f"pin plan: {PLAN_FILE.name} ({len(override)} signals)")

# ── Design ──────────────────────────────────────────────────────────────────────────────
d = DesignAPI(False)
d.create(args.name, args.device, str(here), overwrite=True)
pins = []  # (signal, ball, kind, connector)

# Oscillator -> PLL
osc = d.create_pll_input_clock_gpio("osc_clk")
d.assign_pkg_pin(osc, ball(OSC_PIN))
pins.append(("osc_clk (50 MHz)", ball(OSC_PIN), "PLL_CLKIN", "on board" if kit else ""))
pll = d.create_block("pll_sys", "PLL")
d.assign_resource(pll, PLL_RES, "PLL")
d.set_property(
    pll,
    {
        "REFCLK_SOURCE": "EXTERNAL",
        "EXT_CLK": EXT_CLK,
        "REFCLK_FREQ": "50.0",
        "N": "1",
        "M": "20",  # VCO 1000 MHz
        "O": "2",  # 500 MHz (must be > 1 with two outputs)
        "CLKOUT0_EN": "1",
        "CLKOUT0_DIV": "4",  # 125 MHz
        "CLKOUT0_PIN": SYS_CLK,
        "CLKOUT1_EN": "1",
        "CLKOUT1_DIV": "8",  # 62.5 MHz: sys_clk / 2, same VCO, phase 0
        "CLKOUT1_PIN": RC_CLK,
        "LOCKED_PIN": "i_pll_locked",
    },
    block_type="PLL",
)

# LVDS
UART = {"link_rx": ("GPIOR_110", "i_link_rx", "H3.11"), "link_tx": ("GPIOR_111", "o_link_tx", "H3.12")}
for name, (res, port, conn) in LVDS_RX.items():
    if (golden and name != "link_rx") or (uart and name in UART):
        continue
    i = d.create_block(name, "LVDS_RX")
    d.assign_resource(i, res, "LVDS_RX")
    d.set_property(i, {"RX_EN_DESER": "0", "RX_IN_PIN": port, "RX_TERM": "ON"}, block_type="LVDS_RX")
    pins.append((port, lvds_balls(res), "LVDS RX, 100 ohm on-chip termination", conn if kit else ""))
for name, (res, port, conn) in LVDS_TX.items():
    if uart and name in UART:
        continue
    i = d.create_block(name, "LVDS_TX")
    d.assign_resource(i, res, "LVDS_TX")
    d.set_property(i, {"TX_EN_SER": "0", "TX_OUT_PIN": port}, block_type="LVDS_TX")
    pins.append((port, lvds_balls(res), "LVDS TX", conn if kit else ""))
# Kit, --link uart: the link as 3.3 V LVTTL on bank 3 (fixed 3.3 V), no I/O registers (uart_phy
# synchronizes RX itself, as for the LVDS receiver's output)
if uart:
    pad, port, conn = UART["link_rx"]
    g = d.create_input_gpio("link_rx")
    d.set_property(g, {"IN_PIN": port, "PULL_OPTION": "WEAK_PULLUP"})
    d.assign_pkg_pin(g, ball(pad))
    pins.append((port, ball(pad), "input, 3.3 V UART, weak pull-up", conn))
    pad, port, conn = UART["link_tx"]
    g = d.create_output_gpio("link_tx")
    d.set_property(g, {"OUT_PIN": port})
    d.assign_pkg_pin(g, ball(pad))
    pins.append((port, ball(pad), "output, 3.3 V UART", conn))


# Internal reconfiguration (remote update, Efinix AN 010): CBSEL/ENA/CONFIG from the core, latched
# on i_rc_clk (AN 010 Table 3: CLK <= 100 MHz; sys_clk at 125 MHz was over that); ERROR back. The golden image loads the application (CBSEL 1); the application loads
# the golden image (CBSEL 0) for FW_ENTER_UPDATER.
d.set_device_property(
    "RU",
    {
        "RECONFIG_EN": "1",
        "CLK_PIN": RC_CLK,
        "CBSEL_PIN": "o_rc_cbsel",
        "ENA_PIN": "o_rc_ena",
        "CONFIG_PIN": "o_rc_config",
        "ERROR_PIN": "i_rc_error",
    },
    devset_type="RU",
)


def regs(inst):
    d.set_property(
        inst,
        {
            "IN_REG": "REG",
            "OUT_REG": "REG",
            "OE_REG": "REG",
            "IN_CLK_PIN": SYS_CLK,
            "OUT_CLK_PIN": SYS_CLK,
        },
    )


# Kit: weak pull-ups on every target pin. Nothing drives the headers on the bare kit, and floating
# or low inputs read as /WAIT active (each bus cycle runs to the wait limit, READ times out), a
# noisy CLK and data 00; pulled up, the kit answers like the MAX 10 kit (no clock, data FF).
PULL = {"PULL_OPTION": "WEAK_PULLUP"} if kit else {}

# Target buses: bidirectional, all three I/O registers
for bus, width in () if golden else (("tgt_a", 16), ("tgt_d", 8), ("tgt_c", 8)):
    g = d.create_inout_gpio(bus, width - 1, 0)
    d.set_property(g, {"IN_PIN": f"i_{bus}_in", "OUT_PIN": f"o_{bus}_out", "OE_PIN": f"o_{bus}_oe"} | PULL)
    regs(g)
    for bit, m in enumerate(d.get_bus_gpio(g)):
        bl, conn = PLAN[f"{bus}[{bit}]"]
        d.assign_pkg_pin(m, bl)
        pins.append((f"{bus}[{bit}]", bl, "inout, I/O regs" + (", weak pull-up" if kit else ""), conn))

# Target inputs (CLK and the Z80 inputs): input register only. CLK goes on a side-bank ball, which
# can also drive (docs/requirements.md section 9 item 12); bank 4A has no output budget left.
for sig in () if golden else TGT_IN:
    port = f"i_tgt_{sig}_in"
    g = d.create_input_gpio(f"tgt_{sig}")
    d.set_property(g, {"IN_PIN": port, "IN_REG": "REG", "IN_CLK_PIN": SYS_CLK} | PULL)
    bl, conn = PLAN[port]
    d.assign_pkg_pin(g, bl)
    pins.append((port, bl, "input, I/O reg" + (", weak pull-up" if kit else ""), conn))

# Translator control: unregistered pads, driven by top_efx's fabric registers, whose power-up
# value is "translators off" (OE_n high). The GPIO output registers power up at 0, which would
# enable the translators until sys_clk runs.
# Groups: data (DIR, OE_n), bus = A0-A15 + /MREQ /IORQ /RD /WR (OE_n), control = /M1 /RFSH /HALT
# /BUSACK (OE_n), one DIR shared by bus and control. U6 (CPU inputs): OE_n on the I/O expander.
for name in OUTS:
    g = d.create_output_gpio(name)
    d.set_property(g, {"OUT_PIN": name})
    bl, conn = PLAN[name]
    d.assign_pkg_pin(g, bl)
    pins.append((name, bl, "output", conn))

# I2C (I/O expander, ADC): open drain with board pull-ups; no I/O registers
for name in () if golden else ("i2c_scl", "i2c_sda"):
    g = d.create_inout_gpio(name)
    d.set_property(g, {"IN_PIN": f"i_{name}_in", "OUT_PIN": f"o_{name}_out", "OE_PIN": f"o_{name}_oe"})
    bl, conn = PLAN[name]
    d.assign_pkg_pin(g, bl)
    pins.append((name, bl, "inout, open drain", conn))

# Golden: the supervisor /MR, open drain (OE register at 0 after power-up: never pulled by a
# starting FPGA), weak pull-up besides the board's 10k and the TPS3808's 90k
if golden:
    g = d.create_inout_gpio("o_mr_n")
    d.set_property(g, {"IN_PIN": "i_mr_n_in", "OUT_PIN": "o_mr_n_out", "OE_PIN": "o_mr_n_oe",
                       "PULL_OPTION": "WEAK_PULLUP"})
    bl, conn = PLAN["o_mr_n"]
    d.assign_pkg_pin(g, bl)
    pins.append(("o_mr_n", bl, "inout, open drain (supervisor /MR)", conn))

# Golden: the configuration flash as user I/O (x1 SPI; the application leaves SS_N/CCK/CDI0 to
# the configuration logic and uses CDI1 as /WR behind a translator, which is off here)
if golden:
    for name, pad, out in (("o_fl_ss_n", "GPIOL_00", True), ("o_fl_sck", "GPIOL_01", True),
                           ("o_fl_mosi", "GPIOL_08", True), ("i_fl_miso", "GPIOL_09", False)):
        g = d.create_output_gpio(name) if out else d.create_input_gpio(name)
        d.set_property(g, {"OUT_PIN": name} if out else {"IN_PIN": name})
        d.assign_pkg_pin(g, ball(pad))
        pins.append((name, ball(pad), "output" if out else "input", "flash"))

ok = d.check_design()
d.save()
# Interface timing (set_input/output_delay for the I/O-cell registers, create_clock i_sys_clk):
# interface/<name>.pt.sdc, listed in the project before pod_t13.sdc (make_project.py)
if ok:
    d.generate(False, outdir=str(here / "interface"))
if golden:
    args.pins = args.pins.replace(".csv", "_golden.csv")
with open(args.pins, "w", newline="") as f:
    w = csv.writer(f)
    if kit:
        w.writerow(["signal", "ball", "type", "kit connector"])
        w.writerows(pins)
    else:
        w.writerow(["signal", "ball", "type"])
        w.writerows(p[:3] for p in pins)
if kit:
    spare = ""
else:
    used = {v[0] for v in PLAN.values()}
    free = {"bank 4": set(b4_sub), "strap": set(strap_balls), "side": set(side_balls)}
    spare = f"; spare balls { {k: len(v - used) for k, v in free.items()} }"
print(f"wrote {here / (args.name + '.peri.xml')}, {args.pins}: {len(pins)} signals{spare}")
if not ok:
    raise SystemExit("Interface Designer design check failed")
