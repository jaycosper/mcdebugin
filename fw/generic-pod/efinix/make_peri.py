#!/usr/bin/env python3
"""Write the Interface Designer file <name>.peri.xml for top_efx on a Trion T13F169 (efinix/README.md).

Run with Efinity's Python (source <efinity>/bin/setup.sh; run.sh does this):
    make_peri.py [--device T13F169] [--name pod_t13] [--pins pins.csv]

What it sets up:
  - 50 MHz board oscillator on a PLL_CLKIN ball -> PLL -> 125 MHz i_sys_clk (+ i_pll_locked).
  - True LVDS: link RX, probe RX (on-chip 100 ohm termination), link TX; no (de)serializer, so the
    core sees one bit each, as on MAX 10.
  - Every target pin bidirectional (Trion has no core tri-states): <bus>_in / _out / _oe core ports
    with the I/O-cell input, output and OE registers on sys_clk (top_pod's FAST_*_REGISTER).
  - Translator DIR/OE_n (unregistered pads, fabric registers) and the status pins on the side banks.

Pin plan: the Z80 bus goes on bank 4 (the LVDS bank, 3.3 V only) as LVTTL, the rest on the side
banks, avoiding the configuration pins. Interface Designer's design check must pass (it enforces the
LVTTL-to-LVDS-receiver spacing rule). The ball list is written to --pins.
"""
import argparse
import csv
import os
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

sys.path.append(os.path.join(os.environ["EFINITY_HOME"], "pt", "bin"))
from api_service.design import DesignAPI  # noqa: E402

here = pathlib.Path(__file__).resolve().parent
ap = argparse.ArgumentParser()
ap.add_argument("--device", default="T13F169")
ap.add_argument("--name", default="pod_t13")
ap.add_argument("--pins", default=str(here / "pins_t13f169.csv"))
args, _ = ap.parse_known_args()

# ── Ball map from Efinity's package file ────────────────────────────────────────────────
pkg = pathlib.Path(os.environ["EFINITY_HOME"]) / "pt/db/package/oph_159x242_b17_d3_b169.xml"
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
OSC_PIN = "GPIOL_74"  # GPIOL_74_PLLIN0 -> PLL_TL0 EXT_CLK0
PLL_RES = "PLL_TL0"

# LVDS pairs at the row ends, so the spacing rule below costs as few balls as possible:
# link RX on RX12, probe on RX10 (the CLK0 pair can only be an LVDS PLL reference),
# link TX on TX09.
LVDS_RX = {"link_rx": ("GPIOB_RX12", "i_link_rx"), "probe": ("GPIOB_RX10", "i_probe")}
LVDS_TX = {"link_tx": ("GPIOB_TX09", "o_link_tx")}


def lvds_balls(res):
    """'P/N' balls of an LVDS resource, e.g. GPIOB_RX12 -> J13/K13."""
    m = re.match(r"GPIOB_(RX|TX|CLK)(\d+)", res)
    kind, idx = m.group(1), m.group(2)
    pads = [f"GPIOB_{kind}{pol}{idx}" for pol in "PN"]
    return "/".join(next(b for p, b in pad2ball.items() if p == q or p.startswith(q + "_")) for q in pads)


# Bank 4 (3.3 V only) as LVTTL. Interface Designer rules:
#  - lvds_rule_rx/tx_distance: no LVTTL within 2 pair numbers of an LVDS pair in the same row;
#  - gpio_rule_transmit_toggling: at most 16 LVTTL outputs/inouts per sub-bank (4A = RX row,
#    4B = TX row), for simultaneous switching noise. Extra 4A balls take input-only signals.
used = {}
for res, _ in list(LVDS_RX.values()) + list(LVDS_TX.values()):
    m = re.match(r"GPIOB_(RX|TX|CLK)(\d+)", res)
    used.setdefault("TX" if m.group(1) == "TX" else "RX", []).append((m.group(1), int(m.group(2))))
b4_rows = {"4A": [], "4B": []}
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
    b4_rows["4B" if row == "TX" else "4A"].append((idx, pad, b))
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
side_balls = [
    b for p, b in side_pads if not has(p, config_only + straps) and not p.startswith(OSC_PIN)
]

# ── Design ──────────────────────────────────────────────────────────────────────────────
d = DesignAPI(False)
d.create(args.name, args.device, str(here), overwrite=True)
pins = []  # (signal, ball, kind)

# Oscillator -> PLL
osc = d.create_pll_input_clock_gpio("osc_clk")
d.assign_pkg_pin(osc, ball(OSC_PIN))
pins.append(("osc_clk (50 MHz)", ball(OSC_PIN), "PLL_CLKIN"))
pll = d.create_block("pll_sys", "PLL")
d.assign_resource(pll, PLL_RES, "PLL")
d.set_property(
    pll,
    {
        "REFCLK_SOURCE": "EXTERNAL",
        "EXT_CLK": "EXT_CLK0",
        "REFCLK_FREQ": "50.0",
        "N": "1",
        "M": "20",  # VCO 1000 MHz
        "O": "1",
        "CLKOUT0_EN": "1",
        "CLKOUT0_DIV": "8",  # 125 MHz
        "CLKOUT0_PIN": SYS_CLK,
        "LOCKED_PIN": "i_pll_locked",
    },
    block_type="PLL",
)

# LVDS
for name, (res, port) in LVDS_RX.items():
    i = d.create_block(name, "LVDS_RX")
    d.assign_resource(i, res, "LVDS_RX")
    d.set_property(i, {"RX_EN_DESER": "0", "RX_IN_PIN": port, "RX_TERM": "ON"}, block_type="LVDS_RX")
    pins.append((port, lvds_balls(res), "LVDS RX, 100 ohm on-chip termination"))
for name, (res, port) in LVDS_TX.items():
    i = d.create_block(name, "LVDS_TX")
    d.assign_resource(i, res, "LVDS_TX")
    d.set_property(i, {"TX_EN_SER": "0", "TX_OUT_PIN": port}, block_type="LVDS_TX")
    pins.append((port, lvds_balls(res), "LVDS TX"))

pools = {"b4_out": list(b4_out), "b4_in": list(b4_in), "strap": list(strap_balls), "side": list(side_balls)}


def take(*order):
    for name in order:
        if pools[name]:
            return pools[name].pop(0)
    raise SystemExit(f"out of balls ({order})")


def regs(inst, out_reg="REG"):
    d.set_property(
        inst,
        {
            "IN_REG": "REG",
            "OUT_REG": out_reg,
            "OE_REG": "REG",
            "IN_CLK_PIN": SYS_CLK,
            "OUT_CLK_PIN": SYS_CLK,
        },
    )


# Target buses: bidirectional, all three I/O registers
for bus, width in (("tgt_a", 16), ("tgt_d", 8), ("tgt_c", 8)):
    g = d.create_inout_gpio(bus, width - 1, 0)
    d.set_property(g, {"IN_PIN": f"i_{bus}_in", "OUT_PIN": f"o_{bus}_out", "OE_PIN": f"o_{bus}_oe"})
    regs(g)
    for bit, m in enumerate(d.get_bus_gpio(g)):
        bl = take("b4_out", "side")
        d.assign_pkg_pin(m, bl)
        pins.append((f"{bus}[{bit}]", bl, "inout, I/O regs"))

# Target inputs (CLK and the Z80 inputs): input register only. CLK first, so it gets a bank-4 ball.
for sig in ("clk", "nmi_n", "busreq_n", "wait_n", "int_n", "reset_n"):
    g = d.create_input_gpio(f"tgt_{sig}")
    d.set_property(g, {"IN_PIN": f"i_tgt_{sig}_in", "IN_REG": "REG", "IN_CLK_PIN": SYS_CLK})
    bl = take("b4_in", "strap", "side")
    d.assign_pkg_pin(g, bl)
    pins.append((f"i_tgt_{sig}_in", bl, "input, I/O reg"))

# Translator control: unregistered pads, driven by top_efx's fabric registers, whose power-up
# value is "translators off" (OE_n high). The GPIO output registers power up at 0, which would
# enable the translators until sys_clk runs.
for bus, port in (("xlat_dir", "o_xlat_dir"), ("xlat_oe_n", "o_xlat_oe_n")):
    g = d.create_output_gpio(bus, 4, 0)
    d.set_property(g, {"OUT_PIN": port})
    for bit, m in enumerate(d.get_bus_gpio(g)):
        bl = take("side")
        d.assign_pkg_pin(m, bl)
        pins.append((f"{port}[{bit}]", bl, "output"))

# Unregistered single pins
for name, mode in (
    ("i_tgt_pwr_comp", "in"),
    ("o_clk_dir", "out"),
    ("o_led_n", "out"),
    ("o_t80_obs", "out"),
):
    g = d.create_output_gpio(name) if mode == "out" else d.create_input_gpio(name)
    d.set_property(g, {"OUT_PIN": name} if mode == "out" else {"IN_PIN": name})
    bl = take("side") if mode == "out" else take("b4_in", "side")
    d.assign_pkg_pin(g, bl)
    pins.append((name, bl, "output" if mode == "out" else "input"))

ok = d.check_design()
d.save()
# Interface timing (set_input/output_delay for the I/O-cell registers, create_clock i_sys_clk):
# interface/<name>.pt.sdc, listed in the project before pod_t13.sdc (make_project.py)
if ok:
    d.generate(False, outdir=str(here / "interface"))
with open(args.pins, "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(["signal", "ball", "type"])
    w.writerows(pins)
spare = {k: len(v) for k, v in pools.items()}
print(f"wrote {here / (args.name + '.peri.xml')}, {args.pins}: {len(pins)} signals; spare balls {spare}")
if not ok:
    raise SystemExit("Interface Designer design check failed")
