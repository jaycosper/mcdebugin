#!/usr/bin/env python3
"""Writes lib/mcdebugin.kicad_sym: project symbols not in the KiCad 10 libraries.

Bootstrap tooling: once the library has been edited in KiCad's symbol editor, edit it there.
Pinouts: SN65LVDS180 from TI SLLS301R (D/PW package, also docs: handheld/docs/hw-spec.md §1.5);
TPS2553 from TI SLVS841G Table 5-1 (DBV, SOT-23-6).
"""
import os
import sys

from kisexpr import Q, dump

FONT = ['effects', ['font', ['size', 1.27, 1.27]]]


def prop(name, value, x, y, hide=False, justify=None):
    eff = ['effects', ['font', ['size', 1.27, 1.27]]]
    if justify:
        eff.append(['justify', justify])
    if hide:
        eff.append(['hide', 'yes'])
    return ['property', Q(name), Q(value), ['at', x, y, 0], eff]


def pin(kind, x, y, a, name, num, hide=False):
    p = ['pin', kind, 'line', ['at', x, y, a], ['length', 2.54]]
    if hide:
        p.append(['hide', 'yes'])
    p += [['name', Q(name), FONT], ['number', Q(num), FONT]]
    return p


def ic(name, ref, fp, ds, desc, kw, w, h, left, right, top=(), bottom=(), pitch=2.54):
    """left/right: [(name, num, type)] from the top down; top/bottom: [(name, num, type, x, hidden)]."""
    hw, hh = w / 2, h / 2
    pins = []
    for i, (n, num, t) in enumerate(left):
        pins.append(pin(t, -hw - 2.54, hh - pitch * (i + 1), 0, n, num))
    for i, (n, num, t) in enumerate(right):
        pins.append(pin(t, hw + 2.54, hh - pitch * (i + 1), 180, n, num))
    for n, num, t, x, hid in top:
        pins.append(pin(t, x, hh + 2.54, 270, n, num, hid))
    for n, num, t, x, hid in bottom:
        pins.append(pin(t, x, -hh - 2.54, 90, n, num, hid))
    body = ['symbol', Q(name + '_0_1'),
            ['rectangle', ['start', -hw, hh], ['end', hw, -hh],
             ['stroke', ['width', 0.254], ['type', 'default']], ['fill', ['type', 'background']]]]
    pins_unit = ['symbol', Q(name + '_1_1')] + pins
    return ['symbol', Q(name), ['pin_names', ['offset', 1.016]], ['exclude_from_sim', 'no'],
            ['in_bom', 'yes'], ['on_board', 'yes'],
            prop('Reference', ref, -hw, hh + 1.27, justify='left'),
            prop('Value', name, -hw, -hh - 1.27, justify='left'),
            prop('Footprint', fp, 0, -hh - 5.08, hide=True),
            prop('Datasheet', ds, 0, 0, hide=True),
            prop('Description', desc, 0, 0, hide=True),
            prop('ki_keywords', kw, 0, 0, hide=True),
            body, pins_unit]


def main(out):
    syms = [
        ic('SN65LVDS180D', 'U', 'Package_SO:SOIC-14_3.9x8.7mm_P1.27mm',
           'https://www.ti.com/lit/ds/symlink/sn65lvds180.pdf',
           'LVDS driver + receiver with enables (DE active high, RE active low), 3.3 V, 150 Mbit/s '
           'full duplex, SOIC-14. NC pins 1 and 8: connect to GND (datasheet).',
           'LVDS transceiver TI', 15.24, 17.78,
           left=[('D', '5', 'input'), ('DE', '4', 'input'), ('~{RE}', '3', 'input'),
                 ('R', '2', 'tri_state')],
           right=[('Y', '9', 'output'), ('Z', '10', 'output'), ('A', '12', 'input'),
                  ('B', '11', 'input')],
           top=[('VCC', '13', 'power_in', 0, False), ('VCC', '14', 'passive', 0, True)],
           bottom=[('GND', '6', 'power_in', 0, False), ('GND', '7', 'passive', 0, True),
                   ('NC', '1', 'passive', -5.08, False), ('NC', '8', 'passive', 5.08, False)]),
        ic('TPS2553DBV', 'U', 'Package_TO_SOT_SMD:SOT-23-6',
           'https://www.ti.com/lit/ds/symlink/tps2553.pdf',
           'Current-limited power switch, 2.5-6.5 V, adjustable limit 75-1700 mA (RILIM), '
           'active-high EN, open-drain FAULT, reverse blocking, SOT-23-6',
           'load switch power distribution TI', 12.7, 20.32, pitch=5.08,
           left=[('IN', '1', 'power_in'), ('EN', '3', 'input'), ('ILIM', '5', 'passive')],
           right=[('OUT', '6', 'power_out'), ('~{FAULT}', '4', 'open_collector')],
           bottom=[('GND', '2', 'power_in', 0, False)]),
    ]
    lib = ['kicad_symbol_lib', ['version', 20241209], ['generator', Q('mcdebugin_make_lib')],
           ['generator_version', Q('10.0')]] + syms
    with open(out, 'w') as f:
        f.write(dump(lib) + '\n')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else
         os.path.join(os.path.dirname(__file__), '..', 'lib', 'mcdebugin.kicad_sym'))
