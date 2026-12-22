#!/usr/bin/env python3
"""Bootstrap generator for the console schematic (KiCad 10).

Writes console.kicad_sch (root) and its sub-sheets from the netlist below. The parts come from
KiCad's own libraries (embedded in the schematic, as KiCad does) and lib/mcdebugin.kicad_sym. Each
pin gets a short wire and a net label (or a power symbol or a no-connect flag), so the sheets are
netlist-style: correct and ERC-checked, but not laid out for reading. Tidy them in the editor.

Once the schematic has been edited in KiCad, the .kicad_sch files are the source, and this script
must not be rerun over them (it would discard the edits). It stays as a record of how the first
version was made.

    KICAD_SYMBOL_DIR=<kicad>/share/kicad/symbols python3 tools/gen_schematic.py
"""
import math
import os
import sys
import uuid

from kisexpr import Q, SymbolLib, dump, find, find1

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, '..'))
PROJECT = 'console'
NS = uuid.UUID('6d2a4c1e-9b0f-4f6e-8a51-3c7d2e9f0b14')
G = 2.54
STUB = 2.54
POWER_NETS = {'GND', '+3V3', '+5V'}


def uid(key):
    return str(uuid.uuid5(NS, key))


ROOT_UUID = uid('root')


def snap(v):
    return round(v / 1.27) * 1.27


def font(justify=None, hide=False, size=1.27):
    e = ['effects', ['font', ['size', size, size]]]
    if justify:
        e.append(['justify'] + justify.split())
    if hide:
        e.append(['hide', 'yes'])
    return e


class Refs:
    def __init__(self):
        self.n = {}

    def next(self, prefix):
        self.n[prefix] = self.n.get(prefix, 0) + 1
        return f'{prefix}{self.n[prefix]}'


REFS = Refs()
PWR = Refs()


class Sheet:
    def __init__(self, name, file, page, paper, title, comments=()):
        self.name, self.file, self.page, self.paper = name, file, page, paper
        self.title, self.comments = title, comments
        self.block_uuid = uid('block:' + name)
        self.file_uuid = uid('file:' + name)
        self.path = f'/{ROOT_UUID}/{self.block_uuid}'
        self.items = []
        self.libsyms = {}
        self.labels = []  # (net, x, y, angle)
        self.k = 0

    def u(self):
        self.k += 1
        return uid(f'{self.name}:{self.k}')

    # ---- primitives ----
    def wire(self, x1, y1, x2, y2):
        self.items.append(['wire', ['pts', ['xy', x1, y1], ['xy', x2, y2]],
                           ['stroke', ['width', 0], ['type', 'default']], ['uuid', Q(self.u())]])

    def no_connect(self, x, y):
        self.items.append(['no_connect', ['at', x, y], ['uuid', Q(self.u())]])

    def text(self, s, x, y, size=1.27):
        self.items.append(['text', Q(s), ['exclude_from_sim', 'no'], ['at', x, y, 0],
                           font('left top', size=size), ['uuid', Q(self.u())]])

    def label(self, net, x, y, ang):
        self.labels.append((net, x, y, ang))

    def _libsym(self, lib, name):
        lib_id = f'{lib}:{name}'
        if lib_id not in self.libsyms:
            self.libsyms[lib_id] = LIBS.embed(lib, name)
        return lib_id

    def _instance(self, lib, name, x, y, rot, ref, value, fp, props, pins, in_bom=True,
                  ref_at=None, val_at=None, hide_ref=False, hide_val=False, dnp=False,
                  val_angle=0):
        lib_id = self._libsym(lib, name)
        node = ['symbol', ['lib_id', Q(lib_id)], ['at', x, y, rot], ['unit', 1],
                ['exclude_from_sim', 'no'], ['in_bom', 'yes' if in_bom else 'no'],
                ['on_board', 'yes'], ['dnp', 'yes' if dnp else 'no'], ['uuid', Q(self.u())]]
        rx, ry, rj = ref_at
        vx, vy, vj = val_at
        node.append(['property', Q('Reference'), Q(ref), ['at', rx, ry, 0], font(rj, hide_ref)])
        node.append(['property', Q('Value'), Q(value), ['at', vx, vy, val_angle], font(vj, hide_val)])
        node.append(['property', Q('Footprint'), Q(fp or ''), ['at', x, y, 0], font(hide=True)])
        allp = {'Datasheet': '', 'Description': ''}
        allp.update(props)
        for k, v in allp.items():
            node.append(['property', Q(k), Q(v), ['at', x, y, 0], font(hide=True)])
        for p in pins:
            node.append(['pin', Q(p['num']), ['uuid', Q(self.u())]])
        node.append(['instances', ['project', Q(PROJECT),
                                   ['path', Q(self.path), ['reference', Q(ref)], ['unit', 1]]]])
        self.items.append(node)

    def power(self, net, x, y, outward):
        """Power symbol (or PWR_FLAG) whose pin is at (x, y), body pointing along `outward`."""
        body = 270 if net == 'GND' else 90
        rot = (outward - body) % 360
        sym = LIBS.get('power', net)
        flag = net == 'PWR_FLAG'
        ref = '#FLG' + PWR.next('F')[1:].zfill(2) if flag else '#PWR' + PWR.next('P')[1:].zfill(3)
        dx, dy = math.cos(math.radians(outward)), -math.sin(math.radians(outward))
        off = 6.35 if abs(dx) > 0.5 else 5.08
        vx, vy = snap(x + dx * off), snap(y + dy * off)
        just = None
        if abs(dx) > 0.5:
            just = 'left' if dx > 0 else 'right'
        self._instance('power', net, x, y, rot, ref, net, '', {}, sym['pins'], in_bom=False,
                       ref_at=(x, y, None), val_at=(vx, vy, just), hide_ref=True,
                       val_angle=90 if rot % 180 == 90 else 0)

    # ---- parts ----
    def part(self, lib, name, x, y, conns, value=None, fp=None, ref=None, props=None,
             default=None, rot=0, dnp=False, fields=None, in_bom=True):
        """Place a part; conns maps pin number (or pin name) -> net, 'NC', or a power net."""
        x, y = snap(x), snap(y)
        sym = LIBS.get(lib, name)
        pins = sym['pins']
        prefix = sym['props'].get('Reference', 'U')
        ref = ref or REFS.next(prefix)
        value = value or sym['props'].get('Value', name)
        fp = fp if fp is not None else sym['props'].get('Footprint', '')
        # group pins by position (stacked pins share one connection)
        groups = {}
        for p in pins:
            r = math.radians(rot)
            px = p['x'] * math.cos(r) - p['y'] * math.sin(r)
            py = p['x'] * math.sin(r) + p['y'] * math.cos(r)
            key = (round(x + px, 2), round(y - py, 2))
            groups.setdefault(key, []).append(p)
        used = set()
        xs, ys = [], []
        power_stubs = {}
        for (px, py), ps in groups.items():
            xs.append(px)
            ys.append(py)
            specs = set()
            for p in ps:
                for k in (p['num'], p['name']):
                    if k in conns:
                        specs.add(conns[k])
                        used.add(k)
            if not specs:
                if default is None:
                    raise SystemExit(f'{ref} {name}: pin {ps[0]["num"]} ({ps[0]["name"]}) unconnected')
                specs = {default}
            if len(specs) != 1:
                raise SystemExit(f'{ref}: stacked pins {[p["num"] for p in ps]} disagree: {specs}')
            net = specs.pop()
            vis = [p for p in ps if not p['hide']] or ps
            outward = (vis[0]['a'] + rot + 180) % 360
            if net in POWER_NETS:
                power_stubs.setdefault((net, outward), []).append((px, py))
            else:
                self.connect(net, px, py, outward)
        for (net, outward), pts in power_stubs.items():
            self.power_run(net, outward, pts)
        extra = set(conns) - used
        if extra:
            raise SystemExit(f'{ref} {name}: unknown pins {sorted(extra)}')
        # field placement
        two_pin_vertical = len(pins) == 2 and abs(pins[0]['x'] - pins[1]['x']) < 0.01 and rot == 0
        hide_val = False
        if fields == 'below':  # reference under the part, value hidden
            ref_at = (snap((min(xs) + max(xs)) / 2), snap(max(ys) + 2.54), None)
            val_at = (ref_at[0], ref_at[1] + 2.54, None)
            hide_val = True
        elif two_pin_vertical:
            ref_at = (x + 2.54, y - 1.27, 'left')
            val_at = (x + 2.54, y + 1.27, 'left')
        else:
            body = body_box(sym, x, y, rot) or (min(xs), min(ys), max(xs), max(ys))
            ref_at = (body[0], snap(body[1] - 1.27), 'left bottom')
            down = any((p['a'] + rot) % 360 == 90 for p in pins)  # pins on the bottom edge
            val_at = (body[0], snap(body[3] + (11.43 if down else 1.27)), 'left top')
        self._instance(lib, name, x, y, rot, ref, value, fp, props or {}, pins,
                       ref_at=ref_at, val_at=val_at, dnp=dnp, hide_val=hide_val,
                       in_bom=in_bom)
        return ref

    def connect(self, net, px, py, outward):
        if net == '=':  # the caller places another pin on this one
            return
        if net == 'NC':
            self.no_connect(px, py)
            return
        dx, dy = math.cos(math.radians(outward)), -math.sin(math.radians(outward))
        ex, ey = round(px + dx * STUB, 2), round(py + dy * STUB, 2)
        self.wire(px, py, ex, ey)
        if net in POWER_NETS or net == 'PWR_FLAG':
            self.power(net, ex, ey, outward)
        else:
            self.label(net, ex, ey, outward)

    def power_run(self, net, outward, pts):
        """Power pins on one edge: adjacent pins (2.54 apart) share one bar and one symbol."""
        horiz = outward in (0, 180)  # stubs run horizontally; pins stacked along y
        lines = {}
        for px, py in pts:
            lines.setdefault(px if horiz else py, []).append(py if horiz else px)
        dx, dy = round(math.cos(math.radians(outward))), -round(math.sin(math.radians(outward)))
        for line, coords in lines.items():
            coords.sort()
            runs = [[coords[0]]]
            for c in coords[1:]:
                if c - runs[-1][-1] <= G + 0.01:
                    runs[-1].append(c)
                else:
                    runs.append([c])
            for run in runs:
                if len(run) == 1:
                    px, py = (line, run[0]) if horiz else (run[0], line)
                    self.connect(net, px, py, outward)
                    continue
                ends = []
                for c in run:
                    px, py = (line, c) if horiz else (c, line)
                    ex, ey = round(px + dx * STUB, 2), round(py + dy * STUB, 2)
                    self.wire(px, py, ex, ey)
                    ends.append((ex, ey))
                for (x1, y1), (x2, y2) in zip(ends, ends[1:]):
                    self.wire(x1, y1, x2, y2)
                for ex, ey in ends[1:-1]:
                    self.items.append(['junction', ['at', ex, ey], ['diameter', 0],
                                       ['color', 0, 0, 0, 0], ['uuid', Q(self.u())]])
                # symbol on the first end, one more stub out
                ex, ey = ends[0]
                fx, fy = round(ex + dx * STUB, 2), round(ey + dy * STUB, 2)
                self.wire(ex, ey, fx, fy)
                self.items.append(['junction', ['at', ex, ey], ['diameter', 0],
                                   ['color', 0, 0, 0, 0], ['uuid', Q(self.u())]])
                self.power(net, fx, fy, outward)

    # passives: vertical, pin 1 on top
    def R(self, x, y, top, bottom, value, fp='Resistor_SMD:R_0603_1608Metric', **kw):
        return self.part('Device', 'R', x, y, {'1': top, '2': bottom}, value, fp, **kw)

    def C(self, x, y, top, bottom, value, fp='Capacitor_SMD:C_0603_1608Metric', **kw):
        return self.part('Device', 'C', x, y, {'1': top, '2': bottom}, value, fp, **kw)

    def flag(self, x, y, net):
        """PWR_FLAG on a net: a flag whose pin carries a label/power symbol below it."""
        x, y = snap(x), snap(y)
        sym = LIBS.get('power', 'PWR_FLAG')
        ref = '#FLG' + PWR.next('F')[1:].zfill(2)
        self._instance('power', 'PWR_FLAG', x, y, 0, ref, 'PWR_FLAG', '', {}, sym['pins'],
                       in_bom=False, ref_at=(x, y, None), val_at=(x, y - 5.08, None),
                       hide_ref=True)
        self.connect(net, x, y, 270)


def body_box(sym, x, y, rot):
    """Bounding box (sheet coords) of the symbol's rectangles, rot 0 only."""
    if rot:
        return None
    bx = []
    for unit in find(sym['node'], 'symbol'):
        for r in find(unit, 'rectangle'):
            s, e = find1(r, 'start'), find1(r, 'end')
            bx.append((float(s[1]), float(s[2]), float(e[1]), float(e[2])))
    if not bx:
        return None
    x0 = min(min(b[0], b[2]) for b in bx)
    x1 = max(max(b[0], b[2]) for b in bx)
    y0 = min(min(b[1], b[3]) for b in bx)
    y1 = max(max(b[1], b[3]) for b in bx)
    return (snap(x + x0), y - y1, snap(x + x1), y - y0)


# ---------------------------------------------------------------------------------------------
# Netlist
# ---------------------------------------------------------------------------------------------

N_HOLES = 10


def power_sheet(s):
    s.text('Power input and 3.3 V\n\n'
           '5 V DC in (requirements: DC input < 10 W, power switch, indicator; battery optional).\n'
           'Power switch -> 2 A polyfuse -> reverse-polarity P-FET -> +5V.\n'
           'SMAJ5.0CA: 5 V TVS. +5V feeds the pod load switch (pod link sheet) and the display module.\n'
           'AP2112K-3.3 (600 mA): MCU, LVDS parts, microSD. Budget to be checked (SD peaks).',
           G * 6, G * 6)
    y = G * 24
    s.part('Connector', 'Barrel_Jack', G * 12, y, {'1': 'VIN_RAW', '2': 'GND'}, '5V DC',
           'Connector_BarrelJack:BarrelJack_Horizontal')
    s.part('Switch', 'SW_SPDT', G * 24, y, {'2': 'VIN_RAW', '1': 'VIN_SW', '3': 'NC'}, 'POWER',
           'Button_Switch_THT:SW_E-Switch_EG1224_SPDT_Angled')
    s.part('Device', 'Polyfuse', G * 34, y, {'1': 'VIN_SW', '2': 'VIN_FUSED'}, '2A hold',
           'Fuse:Fuse_1206_3216Metric')
    s.part('Transistor_FET', 'AO3401A', G * 44, y, {'3': 'VIN_FUSED', '2': '+5V', '1': 'Q1_G'})
    s.R(G * 38, y + G * 12, 'Q1_G', 'GND', '10k')
    s.part('Diode', 'SMAJ5.0CA', G * 54, y + G * 2, {'2': '+5V', '1': 'GND'})
    s.C(G * 58, y, '+5V', 'GND', '47u', 'Capacitor_SMD:C_1206_3216Metric')
    s.flag(G * 64, y - G * 6, '+5V')
    s.flag(G * 70, y - G * 6, 'GND')
    s.part('Regulator_Linear', 'AP2112K-3.3', G * 84, y,
           {'1': '+5V', '3': '+5V', '2': 'GND', '4': 'NC', '5': '+3V3'})
    s.C(G * 76, y + G * 10, '+5V', 'GND', '1u')
    s.C(G * 94, y + G * 10, '+3V3', 'GND', '10u', 'Capacitor_SMD:C_0805_2012Metric')
    s.R(G * 102, y, '+3V3', 'PWR_LED_A', '1k')
    s.part('Device', 'LED', G * 110, y + G * 8, {'2': 'PWR_LED_A', '1': 'GND'}, 'green',
           'LED_SMD:LED_0603_1608Metric')

    # Mounting holes (board placement in tools/gen_pcb.py): plated, tied to GND
    s.text('Mounting holes: M3, plated, on GND. 4 corners, 2 beside the keypad and 4 between keys\n'
           '(where four keys meet) so the keypad area is supported.', G * 10, G * 52)
    for i in range(N_HOLES):
        s.part('Mechanical', 'MountingHole_Pad', G * (12 + 10 * i), G * 62, {'1': 'GND'}, 'M3',
               'MountingHole:MountingHole_3.2mm_M3_Pad_Via', fields='below', in_bom=False)


MCU_PINS = {
    # Same pins as the WeAct RP2350B bench port (console/fw/bsp/weact_rp2350b/inc/bsp_pins.h,
    # hw-spec.md section 5), so that BSP carries over. GPIO23 (button) and GPIO25 (link LED) are
    # the WeAct board's KEY and LED pins.
    # pod link: PIO0 UART at 10 Mbit/s; DE/RE as GPIO
    'GPIO2': 'LINK_TXD', 'GPIO3': 'LINK_RXD', 'GPIO4': 'LINK_DE', 'GPIO5': 'LINK_RE_N',
    'GPIO6': 'POD_PWR_EN', 'GPIO7': 'POD_PWR_FLT_N',
    'GPIO40/ADC0': 'POD_CC1', 'GPIO41/ADC1': 'POD_CC2',
    # display: SPI1 (GPIO10 SCK, GPIO11 TX); DC, CS, RST as GPIO
    'GPIO8': 'LCD_DC', 'GPIO9': 'LCD_CS_N', 'GPIO10': 'LCD_SCK', 'GPIO11': 'LCD_MOSI',
    'GPIO14': 'LCD_RST_N',
    # console: UART0
    'GPIO12': 'CON_TX', 'GPIO13': 'CON_RX',
    # microSD in SPI mode: SPI0 (GPIO16 RX, GPIO18 SCK, GPIO19 TX), CS as GPIO; card detect
    'GPIO16': 'SD_MISO', 'GPIO17': 'SD_CS_N', 'GPIO18': 'SD_SCK', 'GPIO19': 'SD_MOSI',
    'GPIO15': 'SD_DET_N',
    # status LEDs (bench: GPIO25 green, GPIO20 blue, GPIO21 red), user button (active low)
    'GPIO25': 'LED_LINK', 'GPIO20': 'LED_CLK', 'GPIO21': 'LED_TGT_PWR', 'GPIO22': 'LED_SD',
    'GPIO23': 'BTN_USER',
    # keypad 5 rows x 6 columns
    'GPIO26': 'KP_ROW0', 'GPIO27': 'KP_ROW1', 'GPIO28': 'KP_ROW2', 'GPIO29': 'KP_ROW3',
    'GPIO30': 'KP_ROW4', 'GPIO31': 'KP_COL0', 'GPIO32': 'KP_COL1', 'GPIO33': 'KP_COL2',
    'GPIO34': 'KP_COL3', 'GPIO35': 'KP_COL4', 'GPIO36': 'KP_COL5',
    # probe comparators: PWM B inputs (edge counting) of slices 10 and 11, also PIO
    'GPIO37': 'PROBE_HI', 'GPIO39': 'PROBE_LO',
    # debug, clock, USB, flash
    'SWDIO': 'SWDIO', 'SWCLK': 'SWCLK', 'RUN': 'RUN', 'XIN': 'XIN', 'XOUT': 'XOUT',
    'USB_DP': 'USB_DP', 'USB_DM': 'USB_DM',
    'QSPI_SD0': 'QSPI_SD0', 'QSPI_SD1': 'QSPI_SD1', 'QSPI_SD2': 'QSPI_SD2',
    'QSPI_SD3': 'QSPI_SD3', 'QSPI_SCLK': 'QSPI_SCLK', '~{QSPI_SS}': 'QSPI_SS_N',
}

C0402 = 'Capacitor_SMD:C_0402_1005Metric'


def mcu_sheet(s):
    s.text('RP2350B (QFN-80, 150 MHz Cortex-M33, 48 GPIO) with 2 MB QSPI flash\n\n'
           'Pin assignment = the WeAct RP2350B bench port (console/fw/bsp/weact_rp2350b), so the BSP\n'
           'carries over. Pod link on a PIO UART (10 Mbit/s: the hardware UARTs stop at 9.4 Mbit/s),\n'
           'display SPI1, microSD in SPI mode on SPI0, console UART0, CC1/CC2 on ADC0/ADC1.\n'
           'Free: GPIO0, 1, 24, 38, 42-47 (GPIO42-47 = ADC2-7).\n'
           'Power, crystal, flash and USB follow Raspberry Pi "Hardware design with RP2350" (minimal\n'
           'board): core regulator L1 3.3 uH AOTA-B201610S3R3-101-T (polarity dot: copy the Pico 2 /\n'
           'minimal-board layout and orientation exactly), 4.7 uF on VREG_VIN and DVDD, VREG_AVDD\n'
           'filtered 33 R / 4.7 uF, VREG_PGND to GND as in that layout. 100 nF at every IOVDD,\n'
           'QSPI_IOVDD, USB_OTP_VDD, ADC_AVDD and DVDD pin.\n'
           '12 MHz ABM8-272-T3 (the part Pico 2 is tuned for), 15 pF, 1 k in XOUT.\n'
           'RP2354B (2 MB flash inside, same footprint): leave out U11 and R(0R); BOOTSEL still works.\n'
           'GPIOs default to pull-downs at power-up: LINK_DE (pull-down) and LINK_RE_N (pull-up) are\n'
           'held on the pod link sheet; POD_PWR_EN has its own pull-down.',
           G * 6, G * 6)
    conns = dict(MCU_PINS)
    conns.update({'IOVDD': '+3V3', 'QSPI_IOVDD': '+3V3', 'USB_OTP_VDD': '+3V3',
                  'ADC_AVDD': '+3V3', 'VREG_VIN': '+3V3', 'VREG_AVDD': 'VREG_AVDD',
                  'VREG_LX': 'VREG_LX', 'VREG_FB': 'DVDD', 'DVDD': 'DVDD', 'VREG_PGND': 'GND',
                  'GND': 'GND'})
    s.part('MCU_RaspberryPi', 'RP2350B', G * 120, G * 85, conns, 'RP2350B', default='NC')
    # decoupling: 8 x IOVDD, QSPI_IOVDD, USB_OTP_VDD, ADC_AVDD; 3 x DVDD
    y = G * 40
    for i in range(11):
        s.C(G * (10 + 5 * i), y, '+3V3', 'GND', '100n')
    for i in range(3):
        s.C(G * (66 + 5 * i), y, 'DVDD', 'GND', '100n')
    s.text('11 x 100 nF on +3V3: one at each IOVDD pin (8), QSPI_IOVDD, USB_OTP_VDD, ADC_AVDD.\n'
           '3 x 100 nF: one at each DVDD pin.', G * 10, y + G * 6)
    # core regulator
    y = G * 56
    s.C(G * 10, y, '+3V3', 'GND', '4.7u', C0402, props={'Description': 'VREG_VIN, at the pin'})
    s.R(G * 18, y, '+3V3', 'VREG_AVDD', '33', 'Resistor_SMD:R_0402_1005Metric')
    s.C(G * 24, y, 'VREG_AVDD', 'GND', '4.7u', C0402)
    s.part('Device', 'L', G * 34, y, {'1': 'VREG_LX', '2': 'DVDD'}, '3.3u',
           'Inductor_SMD:L_Changjiang_FTC201610S',
           props={'MPN': 'AOTA-B201610S3R3-101-T',
                  'Description': '3.3 uH 2016, polarity dot; orientation as Pico 2'}, ref='L1')
    s.C(G * 42, y, 'DVDD', 'GND', '4.7u', C0402, props={'Description': 'DVDD output'})
    s.flag(G * 48, y - G * 4, 'DVDD')
    s.flag(G * 28, y - G * 4, 'VREG_AVDD')
    s.text('Core regulator: VREG_LX -> L1 -> DVDD (1.1 V); VREG_FB senses DVDD.',
           G * 10, y + G * 6)
    # crystal
    y = G * 72
    s.part('Device', 'Crystal_GND24', G * 20, y, {'1': 'XIN', '3': 'XTAL_OUT', '2': 'GND',
                                                 '4': 'GND'}, '12MHz',
           'Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm',
           props={'MPN': 'ABM8-272-T3', 'Description': '12 MHz, CL 10 pF, ESR 50 R max'})
    s.C(G * 10, y + G * 8, 'XIN', 'GND', '15p')
    s.C(G * 30, y + G * 8, 'XTAL_OUT', 'GND', '15p')
    s.R(G * 36, y, 'XOUT', 'XTAL_OUT', '1k')
    # flash and BOOTSEL
    y = G * 90
    s.part('Memory_Flash', 'W25Q16JVSS', G * 60, y,
           {'1': 'FLASH_CS_N', '2': 'QSPI_SD1', '3': 'QSPI_SD2', '4': 'GND', '5': 'QSPI_SD0',
            '6': 'QSPI_SCLK', '7': 'QSPI_SD3', '8': '+3V3'}, 'W25Q16JVSSIQ', ref='U11',
           props={'Description': '2 MB QSPI flash; not fitted with an RP2354B'})
    s.C(G * 74, y, '+3V3', 'GND', '100n')
    s.R(G * 44, y - G * 8, 'QSPI_SS_N', 'FLASH_CS_N', '0',
        props={'Description': 'RP2350B: fit. RP2354B: leave out'})
    s.R(G * 44, y + G * 8, '+3V3', 'QSPI_SS_N', '10k', dnp=True,
        props={'Description': 'DNF (W25Q needs none), as the minimal board'})
    s.R(G * 36, y + G * 8, 'QSPI_SS_N', 'USB_BOOT', '1k')
    s.part('Switch', 'SW_Push', G * 30, y + G * 18, {'1': 'USB_BOOT', '2': 'GND'}, 'BOOTSEL',
           'Button_Switch_SMD:SW_SPST_TL3342', ref='SW30')
    s.text('BOOTSEL: hold, then RESET -> USB mass-storage boot (UF2) on the USB header.',
           G * 10, y + G * 22)
    # reset
    y = G * 116
    s.part('Switch', 'SW_Push', G * 14, y, {'1': 'RUN', '2': 'GND'}, 'RESET',
           'Button_Switch_SMD:SW_SPST_TL3342')
    # user button (active low, as the WeAct board's KEY on GPIO23)
    s.part('Switch', 'SW_Push', G * 34, y, {'1': 'BTN_USER', '2': 'GND'}, 'USER',
           'Button_Switch_SMD:SW_SPST_TL3342')
    s.R(G * 46, y - G * 2, '+3V3', 'BTN_USER', '10k')
    # LEDs
    y = G * 130
    s.text('Status LEDs (requirements 4.2): pod link, target clock lock, target power, SD access.\n'
           'Unit power LED: power sheet.', G * 10, y - G * 6)
    for i, (net, col) in enumerate((('LED_LINK', 'green'), ('LED_CLK', 'green'),
                                    ('LED_TGT_PWR', 'green'), ('LED_SD', 'yellow'))):
        x = G * (10 + 14 * i)
        s.R(x, y, net, net + '_A', '1k')
        s.part('Device', 'LED', x + G * 6, y + G * 8, {'2': net + '_A', '1': 'GND'}, col,
               'LED_SMD:LED_0603_1608Metric')
    # SWD
    y = G * 147
    s.part('Connector', 'Conn_ARM_JTAG_SWD_10', G * 20, y,
           {'1': '+3V3', '2': 'SWDIO', '4': 'SWCLK', '6': 'NC', '8': 'NC', '7': 'NC', '3': 'GND',
            '5': 'GND', '9': 'GND', '10': 'RUN'}, 'SWD',
           'Connector_PinHeader_1.27mm:PinHeader_2x05_P1.27mm_Vertical_SMD')
    # console
    s.part('Connector_Generic', 'Conn_01x03', G * 50, y,
           {'1': 'GND', '2': 'CON_TX', '3': 'CON_RX'}, 'CONSOLE',
           'Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical')
    s.text('Console header: 3.3 V UART, 115200 8N1 (USB-serial cable).\n'
           'Pin 2 = MCU TX (CON_TX), pin 3 = MCU RX.', G * 44, y + G * 6)
    # USB (bench / recovery: UF2 boot and USB serial console; not on the case edge)
    s.part('Connector_Generic', 'Conn_01x04', G * 80, y,
           {'1': 'NC', '2': 'USB_HDR_DM', '3': 'USB_HDR_DP', '4': 'GND'}, 'USB',
           'Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical', ref='J8',
           props={'Description': 'USB FS device: 1 VBUS (not used), 2 D-, 3 D+, 4 GND'})
    s.R(G * 92, y - G * 4, 'USB_DM', 'USB_HDR_DM', '27')
    s.R(G * 98, y - G * 4, 'USB_DP', 'USB_HDR_DP', '27')
    s.text('USB header (inside the case): BOOTSEL UF2 loading and the USB serial console.\n'
           'Pin 1 (VBUS) not connected: the console powers itself. 27 R at the MCU.',
           G * 74, y + G * 8)


def podlink_sheet(s):
    s.text('Pod link: USB-C cable (on trial; pod/docs/bench-bom.md B2)\n\n'
           'Console -> pod link on D+/D- (SN65LVDS180 driver Y/Z). Pod -> console on RX1 (its receiver A/B,\n'
           '100 R across); 100 R across RX2 (a flipped plug moves the pod TX there; the pod drives TX1 and TX2).\n'
           'Probe level (PROBE_HI, probe sheet) -> pod on TX1 and TX2 (SN65LVDS047, both driven, so plug orientation does not matter).\n'
           'Rule (hw-spec 1.8): LVDS drivers on whenever cable +5 V is on. The SN65LVDS047 is enabled by LINK_DE\n'
           'with the link driver, so the firmware order (DE on, then EN; EN off, then DE off) covers both.\n'
           'Pod detect: Rp 56k on CC1/CC2 to 3.3 V, read by ADC (pod Rd 5.1k -> ~275 mV).\n'
           'TPS2553 load switch: ILIM 24.9k = 1.0 A typ (pod budget open). 10k bleeds VBUS when off.',
           G * 6, G * 6)
    # connector
    y = G * 50
    s.part('Connector', 'USB_C_Receptacle', G * 14, y,
           {'GND': 'GND', 'SH': 'GND', 'VBUS': 'VBUS_POD', 'CC1': 'POD_CC1', 'CC2': 'POD_CC2',
            'A6': 'LINK_D_P', 'B6': 'LINK_D_P', 'A7': 'LINK_D_N', 'B7': 'LINK_D_N',
            'SBU1': 'NC', 'SBU2': 'NC',
            'TX1+': 'PROBE1_P', 'TX1-': 'PROBE1_N', 'TX2+': 'PROBE2_P', 'TX2-': 'PROBE2_N',
            'RX1+': 'LINK_RX1_P', 'RX1-': 'LINK_RX1_N', 'RX2+': 'LINK_RX2_P', 'RX2-': 'LINK_RX2_N'},
           'USB-C (full-featured)', 'Connector_USB:USB_C_Receptacle_Amphenol_12401610E4-2A')
    # link transceiver
    y = G * 36
    s.part('mcdebugin', 'SN65LVDS180D', G * 60, y,
           {'D': 'LINK_TXD', 'DE': 'LINK_DE', '~{RE}': 'LINK_RE_N', 'R': 'LINK_RXD',
            'Y': 'LINK_D_P', 'Z': 'LINK_D_N', 'A': 'LINK_RX1_P', 'B': 'LINK_RX1_N',
            '13': '+3V3', '6': 'GND', '1': 'GND', '8': 'GND'})
    s.C(G * 76, y, '+3V3', 'GND', '100n')
    s.C(G * 81, y, '+3V3', 'GND', '1u')
    s.R(G * 48, y + G * 14, '+3V3', 'LINK_RE_N', '10k')
    s.R(G * 54, y + G * 14, 'LINK_DE', 'GND', '10k')
    s.R(G * 66, y + G * 14, 'LINK_RX1_P', 'LINK_RX1_N', '100')
    s.R(G * 72, y + G * 14, 'LINK_RX2_P', 'LINK_RX2_N', '100')
    # probe drivers
    y = G * 36
    s.part('Interface', 'SN65LVDS047PW', G * 110, y,
           {'EN': 'LINK_DE', '~{EN}': 'GND', 'DIN1': 'PROBE_HI', 'DIN2': 'PROBE_HI',
            'DIN3': 'GND', 'DIN4': 'GND', 'VCC': '+3V3', 'GND': 'GND',
            'DOUT1+': 'PROBE1_P', 'DOUT1-': 'PROBE1_N', 'DOUT2+': 'PROBE2_P',
            'DOUT2-': 'PROBE2_N', 'DOUT3+': 'NC', 'DOUT3-': 'NC', 'DOUT4+': 'NC', 'DOUT4-': 'NC'})
    s.C(G * 126, y, '+3V3', 'GND', '100n')
    # pod power
    y = G * 72
    s.part('mcdebugin', 'TPS2553DBV', G * 60, y,
           {'IN': '+5V', 'EN': 'POD_PWR_EN', 'ILIM': 'ILIM', 'OUT': 'VBUS_POD',
            '~{FAULT}': 'POD_PWR_FLT_N', 'GND': 'GND'})
    s.C(G * 44, y + G * 10, '+5V', 'GND', '100n')
    s.C(G * 49, y + G * 10, '+5V', 'GND', '10u', 'Capacitor_SMD:C_0805_2012Metric')
    s.R(G * 56, y + G * 14, 'ILIM', 'GND', '24.9k')
    s.R(G * 62, y + G * 14, 'POD_PWR_EN', 'GND', '10k')
    s.R(G * 68, y + G * 14, '+3V3', 'POD_PWR_FLT_N', '10k')
    s.C(G * 76, y + G * 2, 'VBUS_POD', 'GND', '22u', 'Capacitor_SMD:C_1206_3216Metric')
    s.R(G * 82, y + G * 2, 'VBUS_POD', 'GND', '10k')
    # CC
    s.R(G * 94, y, '+3V3', 'POD_CC1', '56k', props={'Description': 'Rp, 1%'})
    s.R(G * 100, y, '+3V3', 'POD_CC2', '56k', props={'Description': 'Rp, 1%'})
    # ESD
    y = G * 106
    for i, (a, b, c, d) in enumerate((
            ('LINK_D_P', 'LINK_D_N', 'LINK_RX1_P', 'LINK_RX1_N'),
            ('PROBE1_P', 'PROBE1_N', 'PROBE2_P', 'PROBE2_N'),
            ('LINK_RX2_P', 'LINK_RX2_N', 'POD_CC1', 'POD_CC2'))):
        s.part('Power_Protection', 'TPD4E05U06DQA', G * (30 + 32 * i), y,
               {'1': a, '2': b, '4': c, '5': d, '3': 'GND', '8': 'GND', '6': 'NC', '7': 'NC',
                '9': 'NC', '10': 'NC'})


def ui_sheet(s):
    s.text('Display and microSD\n\n'
           'Display: AITRIP 3.5" 480 x 320 TFT, ST7796S, SPI (requirements 4.1), on its 9-pin 0.1" header:\n'
           '1 GND, 2 VCC (+5 V: the module has a 3.3 V LDO), 3 SCL (SPI clock), 4 SDA (MOSI), 5 RST,\n'
           '6 DC, 7 CS, 8 BL (backlight, on 3.3 V = always on), 9 SDA-0 (MISO, unused).\n'
           'The module\'s touch controller is not used (no touch control required).\n'
           'microSD in SPI mode (the RP2350 has no SD bus): DAT0 = MISO, CMD = MOSI, CLK = SCK,\n'
           'DAT3 = CS. 47k pull-ups on MISO, MOSI, CS and the unused DAT1/DAT2; card detect GPIO15.',
           G * 6, G * 6)
    y = G * 40
    s.part('Connector_Generic', 'Conn_01x09', G * 20, y,
           {'1': 'GND', '2': '+5V', '3': 'LCD_SCK', '4': 'LCD_MOSI', '5': 'LCD_RST_N',
            '6': 'LCD_DC', '7': 'LCD_CS_N', '8': '+3V3', '9': 'NC'}, 'AITRIP 3.5in ST7796S',
           'Connector_PinHeader_2.54mm:PinHeader_1x09_P2.54mm_Vertical',
           props={'Description': 'Display header: GND, VCC(+5V), SCL, SDA, RST, DC, CS, BL, SDA-0'})
    s.part('Connector', 'Micro_SD_Card_Det1', G * 70, y,
           {'DAT2': 'SD_DAT2', 'DAT3/CD': 'SD_CS_N', 'CMD': 'SD_MOSI', 'VDD': '+3V3',
            'CLK': 'SD_SCK', 'VSS': 'GND', 'DAT0': 'SD_MISO', 'DAT1': 'SD_DAT1', 'DET': 'SD_DET_N',
            'SH': 'GND'},
           'microSD', 'Connector_Card:microSD_HC_Hirose_DM3AT-SF-PEJM5')
    for i, net in enumerate(('SD_MISO', 'SD_DAT1', 'SD_DAT2', 'SD_CS_N', 'SD_MOSI', 'SD_DET_N')):
        s.R(G * (50 + 5 * i), y + G * 26, '+3V3', net, '47k')
    s.C(G * 84, y + G * 26, '+3V3', 'GND', '100n')
    s.C(G * 89, y + G * 26, '+3V3', 'GND', '10u', 'Capacitor_SMD:C_0805_2012Metric')


# Keypad (requirements 4.3). Matrix position = (row, column); hex digit n sits at (n / 4, n % 4).
KEYPAD = [
    ['0', '1', '2', '3', 'F1'],
    ['4', '5', '6', '7', 'F2'],
    ['8', '9', 'A', 'B', 'F3'],
    ['C', 'D', 'E', 'F', 'F4'],
    ['A1', 'A2', 'A3', 'A4', 'A5', 'ENTER'],
]
KEY_FP = {'0': 'Button_Switch_Keyboard:SW_Cherry_MX_2.00u_PCB',
          'ENTER': 'Button_Switch_Keyboard:SW_Cherry_MX_2.00u_Vertical_PCB'}


def keypad_sheet(s):
    s.text('Keypad: 26 keys, 5 x 6 matrix (requirements 4.3), not charlieplexed\n\n'
           'Rows KP_ROW0-4 (GPIO26-30): driven low one at a time (output low, else input).\n'
           'Columns KP_COL0-5 (GPIO31-36): inputs with the MCU pull-ups. A pressed key pulls its column\n'
           'low through its diode; one diode per key, so any number of keys can be held without ghosting.\n'
           'Key at (row r, column c): hex digit n at r = n / 4, c = n % 4; F1-F4 in column 4; row 4 =\n'
           'A1-A5, ENTER. A5 = NEXT (tab); A1-A4 from CLEAR, MORE, STATUS, RUN, STOP, LINK (open).\n'
           'Front-panel layout (requirements 4.3):   F1 F2 F3 F4 / D E F A1 / A B C A2 / 7 8 9 A3 /\n'
           '4 5 6 A4 / 1 2 3 ENTER / 0 0 A5 ENTER  (0 double width, ENTER two rows tall).\n'
           'Switches: Cherry MX footprints (mechanical preferred); 0 = 2u, ENTER = 2u vertical.',
           G * 6, G * 6)
    x0, y0 = G * 14, G * 40
    for r, row in enumerate(KEYPAD):
        for c, key in enumerate(row):
            cx, cy = x0 + G * 26 * c, y0 + G * 12 * r
            s.part('Switch', 'SW_Push', cx, cy, {'1': f'KP_COL{c}', '2': '='}, key,
                   KEY_FP.get(key, 'Button_Switch_Keyboard:SW_Cherry_MX_1.00u_PCB'),
                   props={'Description': f'Key {key}: row {r}, column {c}'})
            s.part('Diode', '1N4148WS', cx + 5.08 + 3.81, cy, {'A': '=', 'K': f'KP_ROW{r}'},
                   rot=180, fields='below')


def probe_sheet(s):
    s.text('Probe front end (requirements 4.2, 8.1): BNC, TTL thresholds, floating detection\n\n'
           'Tip -> 1M (with C comp) -> node PROBE_X, biased by 2.37M to 3.3 V and 1.74M to GND:\n'
           '  PROBE_X = 0.50 x Vtip + 0.70 V; open tip -> 1.40 V (= a 1.40 V input, between thresholds).\n'
           '  Input about 2 Mohm (scope probe compatible); 5 V input -> 3.2 V; BAT54S clamps to the rails.\n'
           'Thresholds from a divider: VTH_H 1.71 V (tip 2.03 V, TTL high), VTH_L 1.11 V (tip 0.81 V, TTL low).\n'
           'TLV3501 (4.5 ns, rail-to-rail input, 6 mV hysteresis), on 3.3 V:\n'
           '  PROBE_HI = tip above 2.0 V, PROBE_LO = tip below 0.8 V, both low = floating / invalid.\n'
           'PROBE_HI is the level sent to the pod (signature analysis) and goes to GPIO37 (PWM10 B);\n'
           'PROBE_LO goes to GPIO39 (PWM11 B): logic probe high/low/pulsing/floating, edge counts (PWM B\n'
           'counts input edges; PIO for anything finer).\n'
           'C comp: trim on the bench (square wave, like a scope probe). Pulse injection: not in v1.\n'
           'Option: thresholds from filtered PWM (the RP2350 has no DAC) for CMOS families.',
           G * 6, G * 6)
    y = G * 50
    s.part('Connector', 'Conn_Coaxial', G * 12, y, {'1': 'PROBE_TIP', '2': 'GND'}, 'PROBE (BNC)',
           'Connector_Coaxial:BNC_TEConnectivity_1478035_Horizontal')
    s.R(G * 24, y, 'PROBE_TIP', 'PROBE_X', '1M', props={'Description': '1%'})
    s.C(G * 30, y, 'PROBE_TIP', 'PROBE_X', '22p', props={'Description': 'C0G; trim'})
    s.R(G * 38, y, '+3V3', 'PROBE_X', '2.37M', props={'Description': '1%'})
    s.R(G * 44, y, 'PROBE_X', 'GND', '1.74M', props={'Description': '1%'})
    s.C(G * 50, y, 'PROBE_X', 'GND', '8.2p', props={'Description': 'C0G; with stray, trim'})
    s.part('Diode', 'BAT54S', G * 62, y, {'A': 'GND', 'K': '+3V3', 'COM': 'PROBE_X'})
    # thresholds
    y = G * 72
    s.R(G * 12, y, '+3V3', 'VTH_H', '15.8k', props={'Description': '1%'})
    s.R(G * 18, y, 'VTH_H', 'VTH_L', '6.04k', props={'Description': '1%'})
    s.R(G * 24, y, 'VTH_L', 'GND', '11k', props={'Description': '1%'})
    s.C(G * 30, y, 'VTH_H', 'GND', '100n')
    s.C(G * 36, y, 'VTH_L', 'GND', '100n')
    # comparators
    y = G * 55
    s.part('Comparator', 'TLV3501AIDBV', G * 90, y,
           {'+': 'PROBE_X', '-': 'VTH_H', 'V+': '+3V3', 'V-': 'GND', 'SHDN': 'GND', '5': 'PROBE_HI'})
    s.part('Comparator', 'TLV3501AIDBV', G * 90, y + G * 20,
           {'+': 'VTH_L', '-': 'PROBE_X', 'V+': '+3V3', 'V-': 'GND', 'SHDN': 'GND', '5': 'PROBE_LO'})
    s.C(G * 104, y, '+3V3', 'GND', '100n')
    s.C(G * 104, y + G * 20, '+3V3', 'GND', '100n')


# ---------------------------------------------------------------------------------------------
# Output
# ---------------------------------------------------------------------------------------------

def emit_labels(s, global_nets):
    for net, x, y, ang in s.labels:
        just = 'right' if ang in (180, 270) else 'left'
        if net in global_nets:
            s.items.append(['global_label', Q(net), ['shape', 'passive'], ['at', x, y, ang],
                            ['fields_autoplaced', 'yes'], font(just), ['uuid', Q(s.u())],
                            ['property', Q('Intersheetrefs'), Q('${INTERSHEET_REFS}'),
                             ['at', x, y, 0], font(just, hide=True)]])
        else:
            s.items.append(['label', Q(net), ['at', x, y, ang], font(just + ' bottom'),
                            ['uuid', Q(s.u())]])


def title_block(title, page_comments):
    tb = ['title_block', ['title', Q(title)], ['date', Q('2026-12-21')], ['rev', Q('0.4')],
          ['company', Q('McDebugin')]]
    for i, c in enumerate(page_comments, 1):
        tb.append(['comment', i, Q(c)])
    return tb


def write_sheet(s, extra=()):
    node = ['kicad_sch', ['version', 20250114], ['generator', Q('eeschema')],
            ['generator_version', Q('10.0')], ['uuid', Q(s.file_uuid)], ['paper', Q(s.paper)],
            title_block(s.title, s.comments), ['lib_symbols'] + list(s.libsyms.values())]
    node += s.items
    node += list(extra)
    node.append(['embedded_fonts', 'no'])
    with open(os.path.join(OUT, s.file), 'w') as f:
        f.write(dump(node) + '\n')


def main():
    global LIBS
    symdir = os.environ.get('KICAD_SYMBOL_DIR')
    if not symdir:
        sys.exit('set KICAD_SYMBOL_DIR to KiCad 10 share/kicad/symbols')
    libs = {n[:-len('.kicad_symdir')]: os.path.join(symdir, n) for n in os.listdir(symdir)
            if n.endswith('.kicad_symdir')}
    libs['mcdebugin'] = os.path.join(OUT, 'lib', 'mcdebugin.kicad_sym')
    LIBS = SymbolLib(libs)

    sheets = [
        Sheet('Power', 'power.kicad_sch', 2, 'A3', 'Console: power'),
        Sheet('MCU', 'mcu.kicad_sch', 3, 'A2', 'Console: MCU'),
        Sheet('Pod link', 'pod_link.kicad_sch', 4, 'A3', 'Console: pod link (USB-C)'),
        Sheet('UI', 'ui.kicad_sch', 5, 'A3', 'Console: display, microSD'),
        Sheet('Keypad', 'keypad.kicad_sch', 6, 'A3', 'Console: keypad'),
        Sheet('Probe', 'probe.kicad_sch', 7, 'A3', 'Console: probe front end'),
    ]
    for s, fn in zip(sheets, (power_sheet, mcu_sheet, podlink_sheet, ui_sheet, keypad_sheet,
                              probe_sheet)):
        fn(s)
    # nets used on more than one sheet become global labels
    seen = {}
    for s in sheets:
        for net, *_ in s.labels:
            seen.setdefault(net, set()).add(s.name)
    global_nets = {n for n, ss in seen.items() if len(ss) > 1}
    for s in sheets:
        emit_labels(s, global_nets)
        write_sheet(s)

    # root sheet
    root = Sheet('root', 'console.kicad_sch', 1, 'A4', 'McDebugin console, bench board')
    root.file_uuid = ROOT_UUID
    root.text('McDebugin console, bench board, rev 0.4 (draft, 2026-12-21)\n\n'
              'Console without the Nucleo: RP2350B (rev 0.3 was an STM32F429ZIT6; changed after\n'
              'the WeAct RP2350B bench port passed) with the pod link on a USB-C cable.\n'
              'Generated by tools/gen_schematic.py; edit in KiCad from here on. Notes: README.md.',
              G * 6, G * 6)
    blocks = []
    for i, s in enumerate(sheets):
        x, y, w, h = G * (8 + 26 * (i % 3)), G * (26 + 22 * (i // 3)), G * 20, G * 14
        blocks.append(['sheet', ['at', x, y], ['size', w, h], ['exclude_from_sim', 'no'],
                       ['in_bom', 'yes'], ['on_board', 'yes'], ['dnp', 'no'],
                       ['fields_autoplaced', 'yes'],
                       ['stroke', ['width', 0.1524], ['type', 'solid']],
                       ['fill', ['color', 0, 0, 0, 0.0]], ['uuid', Q(s.block_uuid)],
                       ['property', Q('Sheetname'), Q(s.name), ['at', x, y - 0.7116, 0],
                        font('left bottom')],
                       ['property', Q('Sheetfile'), Q(s.file), ['at', x, y + h + 0.5846, 0],
                        font('left top')],
                       ['instances', ['project', Q(PROJECT),
                                      ['path', Q('/' + ROOT_UUID), ['page', Q(str(s.page))]]]]])
    write_sheet(root, blocks + [['sheet_instances', ['path', Q('/'), ['page', Q('1')]]]])
    print('nets on several sheets:', ' '.join(sorted(global_nets)))


if __name__ == '__main__':
    main()
