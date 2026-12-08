#!/usr/bin/env python3
"""Writes lib/z80pod.kicad_sym: project symbols that are not in the KiCad 10 libraries.

Bootstrap tooling: once the library has been edited in KiCad's symbol editor, edit it there.

T20F169: Efinix Trion T20 in the 169-ball FBGA (9 x 9 mm, 0.65 mm). The ball map is
lib/T20F169_balls.csv, extracted from Efinity 2026.2
(pt/db/package/oph_159x242_b17_d3_b169.xml). One unit: configuration and bank 1 (GPIOL) on the
left, with MIPI 0 below; banks 3 (GPIOR) and 4 (GPIOB, LVDS) on the right; supplies on top; ground,
REF_RES and MIPI 1 at the bottom.
"""
import csv
import os
import re
import sys

from kisexpr import Q, dump

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = ['effects', ['font', ['size', 1.27, 1.27]]]
P = 2.54


def prop(name, value, x, y, hide=False, justify=None):
    eff = ['effects', ['font', ['size', 1.27, 1.27]]]
    if justify:
        eff.append(['justify', justify])
    if hide:
        eff.append(['hide', 'yes'])
    return ['property', Q(name), Q(value), ['at', x, y, 0], eff]


def pin(kind, x, y, a, name, num):
    return ['pin', kind, 'line', ['at', x, y, a], ['length', P],
            ['name', Q(name), FONT], ['number', Q(num), FONT]]


def kind(pad):
    if pad.startswith(('VCC',)):
        return 'power_in'
    if pad.startswith('GND'):
        return 'power_in'
    if pad in ('CRESET_N', 'TCK', 'TMS', 'TDI'):
        return 'input'
    if pad == 'TDO':
        return 'tri_state'
    if pad == 'CDONE':
        return 'open_collector'
    if pad.startswith('MIPI') or pad == 'REF_RES':
        return 'passive'
    return 'bidirectional'


def num_key(pad):
    m = re.search(r'_(\d+)', pad)
    return int(m.group(1)) if m else 0


def t20f169():
    balls = list(csv.DictReader(open(os.path.join(HERE, '..', 'lib', 'T20F169_balls.csv'))))
    by = {}
    for b in balls:
        by.setdefault(b['pad'], []).append(b['ball'])
    pads = [(b['pad'], b['ball']) for b in balls]

    def sel(pred, key=None):
        r = [(p, n) for p, n in pads if pred(p)]
        return sorted(r, key=key or (lambda t: (t[0], t[1])))

    config = [(p, by[p][0]) for p in ('CRESET_N', 'CDONE', 'TCK', 'TMS', 'TDI', 'TDO')]
    gpiol = sel(lambda p: p.startswith('GPIOL_'), key=lambda t: num_key(t[0]))
    gpior = sel(lambda p: p.startswith('GPIOR_'), key=lambda t: num_key(t[0]))
    gpiob = sel(lambda p: p.startswith('GPIOB_'))
    mipi0 = sel(lambda p: p.startswith('MIPI0_'))
    mipi1 = sel(lambda p: p.startswith('MIPI1_'))
    # supplies grouped by the net they go to on the pod: +1V2 (core + unused MIPI), VCCA, VCCIO
    vcc = sel(lambda p: p == 'VCC')
    mipi_sup = sel(lambda p: p.startswith(('VCC12A_MIPI', 'VCC25A_MIPI')))
    vcca = sel(lambda p: p.startswith('VCCA_'))
    vccio = sel(lambda p: p.startswith('VCCIO'))
    gnd = sel(lambda p: p == 'GND') + sel(lambda p: p == 'GNDA_MIPI')
    ref = sel(lambda p: p == 'REF_RES')

    left = config + [None] + gpiol + [None] + mipi0
    right = gpior + [None] + gpiob
    top = vcc + mipi_sup + [None] + vcca + [None] + vccio
    bottom = gnd + [None] + ref + [None] + mipi1
    used = [t for t in left + right + top + bottom if t]
    assert len(used) == len(pads) == 169, (len(used), len(pads))

    rows = max(len(left), len(right)) + 1
    cols = max(len(top), len(bottom)) + 1
    hw = P * ((cols + 1) // 2)
    hh = P * ((rows + 1) // 2)
    pins = []
    for i, t in enumerate(left):
        if t:
            pins.append(pin(kind(t[0]), -hw - P, hh - P * (i + 1), 0, t[0], t[1]))
    for i, t in enumerate(right):
        if t:
            pins.append(pin(kind(t[0]), hw + P, hh - P * (i + 1), 180, t[0], t[1]))
    for i, t in enumerate(top):
        if t:
            pins.append(pin(kind(t[0]), -hw + P * (i + 1), hh + P, 270, t[0], t[1]))
    for i, t in enumerate(bottom):
        if t:
            pins.append(pin(kind(t[0]), -hw + P * (i + 1), -hh - P, 90, t[0], t[1]))
    name = 'T20F169'
    body = ['symbol', Q(name + '_0_1'),
            ['rectangle', ['start', -hw, hh], ['end', hw, -hh],
             ['stroke', ['width', 0.254], ['type', 'default']], ['fill', ['type', 'background']]]]
    return ['symbol', Q(name), ['pin_names', ['offset', 1.016]], ['exclude_from_sim', 'no'],
            ['in_bom', 'yes'], ['on_board', 'yes'],
            prop('Reference', 'U', -hw, hh + 1.27, justify='left'),
            prop('Value', 'T20F169I4', -hw, -hh - 1.27, justify='left'),
            prop('Footprint', 'Package_BGA:TFBGA-169_9x9mm_Layout13x13_P0.65mm', 0, -hh - 5.08,
                 hide=True),
            prop('Datasheet', 'https://www.efinixinc.com/docs/trion20-ds-v6.0.pdf', 0, 0, hide=True),
            prop('Description', 'Efinix Trion T20 FPGA, 19,728 LEs, 169-ball FBGA 9 x 9 mm 0.65 mm '
                 '(ball map from Efinity 2026.2)', 0, 0, hide=True),
            prop('ki_keywords', 'FPGA Efinix Trion T20', 0, 0, hide=True),
            body, ['symbol', Q(name + '_1_1')] + pins]


def main(out):
    lib = ['kicad_symbol_lib', ['version', 20241209], ['generator', Q('mcdebugin_make_lib')],
           ['generator_version', Q('10.0')], t20f169()]
    with open(out, 'w') as f:
        f.write(dump(lib) + '\n')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', 'lib', 'z80pod.kicad_sym'))
