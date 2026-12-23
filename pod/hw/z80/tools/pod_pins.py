"""Signal names shared by gen_schematic.py and assign_pins.py.

The FPGA pin plan lives with the firmware: pod/fw/efinix/pin_plan_t20f169.json maps top_efx ports
to balls for the signals whose balls are chosen by routing (assign_pins.py writes it, make_peri.py
and gen_schematic.py read it). Translator channel order (which '245 channel carries which signal)
is a board matter: tools/xlat_channels.json.
"""
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
PLAN_FILE = os.path.normpath(os.path.join(HERE, '..', '..', '..', 'fw', 'efinix',
                                          'pin_plan_t20f169.json'))
CHANNEL_FILE = os.path.join(HERE, 'xlat_channels.json')

# tgt_c[7:0] = {/BUSACK, /HALT, /RFSH, /WR, /RD, /IORQ, /MREQ, /M1}
C_SIGS = ['M1_N', 'MREQ_N', 'IORQ_N', 'RD_N', 'WR_N', 'RFSH_N', 'HALT_N', 'BUSACK_N']
IN_SIGS = ['WAIT_N', 'INT_N', 'NMI_N', 'BUSREQ_N', 'RESET_N']

# top_efx port -> schematic net (FPGA side)
PORT_NET = {}
for _i in range(16):
    PORT_NET[f'tgt_a[{_i}]'] = f'A{_i}_F'
for _i in range(8):
    PORT_NET[f'tgt_d[{_i}]'] = f'D{_i}_F'
for _i, _s in enumerate(C_SIGS):
    PORT_NET[f'tgt_c[{_i}]'] = _s + '_F'
for _s in IN_SIGS + ['CLK']:
    PORT_NET[f'i_tgt_{_s.lower()}_in'] = _s + '_F'
for _s in ('dir_d', 'oe_n_d', 'dir_bus', 'oe_n_bus', 'oe_n_ctl'):
    PORT_NET[f'o_xlat_{_s}'] = 'XL_' + _s.upper()
PORT_NET.update({'o_led_n': 'LED_N', 'i2c_scl': 'I2C_SCL', 'i2c_sda': 'I2C_SDA',
                 'o_mr_n': 'SUP_MR_N'})  # supervisor /MR, driven by the updater only

# Translator groups, in schematic order (U9...U14 on the board). Each '245 group shares DIR and
# OE_n, so a signal may move between channels of its own translator only.
GROUPS = {
    'data': [f'D{i}' for i in range(8)],
    'addr_lo': [f'A{i}' for i in range(8)],
    'addr_hi': [f'A{i}' for i in range(8, 16)],
    'bus_ctl': ['MREQ_N', 'IORQ_N', 'RD_N', 'WR_N'],
    'ctl': ['M1_N', 'RFSH_N', 'HALT_N', 'BUSACK_N'],
    'cpu_in': IN_SIGS,
}


def load_plan():
    """{port: ball} from the firmware pin plan, or {} without one."""
    if not os.path.exists(PLAN_FILE):
        return {}
    with open(PLAN_FILE) as f:
        return json.load(f)['balls']


def load_channels():
    """{group: [signal or None] * 8}; channel k = '245 pins A(k+1)/B(k+1)."""
    ch = {g: s + [None] * (8 - len(s)) for g, s in GROUPS.items()}
    if os.path.exists(CHANNEL_FILE):
        with open(CHANNEL_FILE) as f:
            ch.update(json.load(f))
    for g, s in ch.items():
        assert sorted(x for x in s if x) == sorted(GROUPS[g]) and len(s) == 8, g
    return ch
