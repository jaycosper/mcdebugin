# Display architecture

The console's screen code is split so that the panel can change (bench: 3.5" ST7796S TFT; product:
not chosen yet) without touching the screens that draw on it. Wiring of the bench
panel: `hw-spec.md` §2.4. (A Nokia 5110 driver, `pcd8544`, was used until 2026-12-06 and removed;
it is in git history.)

## Layers

```
 src/main.c                    application: polls, decides when to redraw
   │  uses screen.h, ui_status.h, ui_screens.h only
   ▼
 modules/ui_screens            screens: home, z80 monitor                    ─┐
   │  reads the model, draws through display_t                               │
 modules/ui_status             model: polls the pod; compact status screen   │ portable C,
   ▼                                                                         │ host unit tests
 modules/display               display_t interface, text (5x7 font),        │
   ▲                           1-bit framebuffer, display_bus_t type        ─┘
   │  implements display_t
 modules/st7796                panel driver: ST7796S TFT
   │  talks over display_bus_t
   ▼
 bsp/<board>/src/lcd_spi.c     board: SPI1 + CS, D/C, RESET pins           register level
   ▲
 src/screen_<panel>.c          glue, chosen at build time: brings up the bus and driver,
                               returns the display_t, handles panel options of "lcd"
```

| Piece | File(s) | Knows about |
|-------|---------|-------------|
| Application | `src/main.c` | `screen.h`, `ui_status.h`; nothing about the panel |
| Screen glue | `src/screen.h`, `src/screen_st7796.c`, `src/screen_none.c` | one panel driver and the board bus |
| Model | `modules/ui_status` | `pod_cmd` (GET_STATUS, GET_CLOCK, GET_PINS, GET_TEST_STATUS, GET_IDLE) |
| Screens | `modules/ui_screens` (and the compact screen in `ui_status`) | `display_t`, the model |
| Display interface | `modules/display` | nothing (no hardware, no allocation) |
| Panel drivers | `modules/st7796` | `display_t`, `display_bus_t`, the controller's command set |
| Bus | `bsp/nucleo_f429zi/src/lcd_spi.c` | SPI1 and GPIO registers, `display_bus_t` |

The panel is chosen at build time with `MCD_DISPLAY` (`make build DISPLAY_PANEL=none`, cached
in `_build/target`): `src/app.cmake` compiles `src/screen_${MCD_DISPLAY}.c` and links the
driver module listed in `MCD_DISPLAY_LIBS_<name>`.

| `MCD_DISPLAY` | Panel |
|---------------|-------|
| `st7796` (default) | 3.5" 480 × 320 ST7796S TFT, same SPI bus (`hw-spec.md` §2.4) |
| `none` | no panel; draws into an 84 × 48 framebuffer in RAM |

## The interfaces

### `display_t` (`modules/display/inc/display.h`)

A driver gives its size and three operations:

| Operation | Meaning |
|-----------|---------|
| `fill_rect(x, y, w, h, colour)` | solid rectangle |
| `blit_mono(x, y, w, h, bits, fg, bg)` | 1-bit bitmap, rows MSB first, 1 → fg, 0 → bg (text glyphs) |
| `flush()` | send what changed to the panel; may do nothing |

- Callers use the `display_*` functions, which clip, so a driver only gets rectangles that lie
  inside the screen.
- **Colours are RGB565** everywhere. A monochrome driver shows `DISPLAY_WHITE` as paper and every
  other colour as ink, so screens are written once, in colour. The title bar is green, red or
  yellow on a TFT and comes out inverted on a mono panel.
- **Two driver styles fit:** buffered (draw into RAM, `flush` sends the frame; any
  page-layout mono controller via `display_mono_t`) and direct (each operation goes straight to
  the panel's RAM; `flush` does nothing; the usual way for a TFT, whose full frame would not fit
  in RAM at 16 bits).
- **Screens redraw without clearing first, and only what changed.** `ui_status_draw()` writes
  every pixel once on a full redraw (text cells with their background, then the margins), so a
  direct-drawing panel does not flicker. It remembers the rows on the screen and later sends
  only rows whose text or colour changed: on the 480 × 320 TFT a full redraw takes 228 ms, a row
  ~15 ms. `ui_status_invalidate()` forces a full redraw (new display, rotation, something else
  drew on the screen). New screens should do the same.
- Text uses the built-in 5x7 font in 6 × 8 cells, scaled 1-4×. `ui_status` is laid out as
  14 × 6 characters and picks the largest scale that fits, so 84 × 48 gets scale 1 and
  480 × 320 gets scale 4 (336 × 192, top left).

### `display_bus_t` (`modules/display/inc/display.h`)

The serial bus that SPI panel controllers share: `write(data_or_command, bytes, n)` with chip
select framed per call, `reset(active)`, `delay_us()`. The board provides it
(`lcd_spi_bus()`); drivers use it and never touch registers. `lcd_spi_init(max_hz)` picks the
fastest SPI1 clock at or below the driver's limit (PCLK2 90 MHz / 2^n, so 45 MHz at most).

### `screen.h` (`src/screen.h`)

What `main.c` calls:

| Function | Does |
|----------|------|
| `display_t *screen_init(void)` | bring up bus and panel, return the display |
| `bool screen_command(cli, argc, argv)` | the panel's own `lcd` options (contrast, invert, ...) and its info line |
| `screen_help[]` | the panel's option lines, printed by `lcd help` |

After every successful `lcd` command `main.c` calls `ui_status_invalidate()` and redraws, since a
setting (rotation) or a test pattern may have changed the whole screen.

## Screens

`ui_status_poll()` refreshes the model every 0.5 s: GET_STATUS decides the connection state;
while the pod answers, GET_CLOCK, GET_PINS, GET_TEST_STATUS and GET_IDLE follow (~0.3 ms in
all). GET_PINS (command set v0.3) gives each line's level and its *activity*: set if the pod saw
the line change since the previous GET_PINS (within about the last second), which the screens
show as *toggling*. Polled every 0.5 s, every change is reported exactly once; a line that
changed once and stayed reads toggling for one poll. The pod's own bus cycles count too.

The console starts on `menu`. The function keys F1-F4 sit right under the display; on the TFT a
bar along the bottom edge (`UI_SOFTKEY_BAR_H`, 26 px) shows what each does on the current screen,
under the key it belongs to (four equal slots):

| Screen | F1 | F2 | F3 | F4 |
|--------|----|----|----|----|
| `menu` | STATUS | MP | | |
| `status` | | | | BACK (to menu) |
| `mp` | | | | BACK (to menu) |

`ui_screens_fkey()` acts on a key, `ui_screens_softkey()` gives the labels. The keypad matrix is
scanned every millisecond (`modules/keypad`, bsp `keypad_hw.c`, debounced 20 ms; F1-F4 are
column 4 of the matrix, `hw-spec.md` §4 has the bench wiring). From the command line, `key F1`
presses a key and `screen menu|status|mp` selects a screen (`home` and `z80` still work for status
and mp). On the Nucleo, the user button B1 also steps through them: menu → status → mp → menu.

| Screen | TFT (≥ 240 px wide) | Small display (e.g. 84 × 48) |
|--------|---------------------|----------------------|
| `menu` | title bar with link badge, the logo (a hamburger whose patty is a 40-pin DIP, isometric, "McDebugin" in script on the bun, 360 × 250, `tools/make_logo.py` → `ui_logo.c`, drawn as colour runs), console and pod version | McDebugin, F1 STATUS, F2 MP (no logo) |
| `status` | title bar with link badge; POD (type, firmware, mode, pod link errors since the last bring-up run), TARGET (power, clock source and frequency, losses/glitches, bus A/D and probe, CPU inputs), TEST (kind, state, passes, errors, CRC or first error), IDLE (kick, refresh), LINK (console counters, polls), CONSOLE (firmware, uptime) | the compact `ui_status` screen |
| `mp` | the sketch of 2026-12-06: CLK frequency top left, link badge top right (LINKED OK / FAKE POD / NO POD / LINK ERR / LINK OFF), a 40-pin DIP (notch left, pin 1 bottom left, pin numbers between the state boxes and the 76 px body, names inside with overbars for active-low pins) with a state box per pin, VCC / MODE / bus / test bottom left, connected board (name, HW, FW) bottom right | title, clock, A/D, M1 MREQ IORQ RD WR states, VCC and mode |

Pin states: **H** red (high, no activity), **L** green (low, no activity), **↕** yellow
(toggling: activity since the last poll), **?** light grey (no data, or the pod is not answering: stale data is not shown);
+5V and GND are grey (+5V is H when the pod reports target power good). The pod reports no
hardware version yet, so HW shows n/a.

Drawing is incremental: static parts (labels, chip outline) on the first draw after
`ui_screens_select()` / `ui_screens_invalidate()` / a size change; afterwards a text field is sent
only if its text or colours changed, a pin box only if its state changed. Text fields are padded
to a fixed width, so the old text is always covered.

Preview without hardware: `make sim`, then `screen mp` (or `key F2` from the menu) and
`lcd ppm /tmp/mp.ppm` (480 × 320);
`lcd` alone draws the 84 × 48 version in the terminal. The screens are laid out for landscape
480 × 320 only (`lcd rotate 1` or 3 on the ST7796); portrait is not supported.

## Adding a panel

Worked example, now in the tree: the ST7796S 3.5" 480 × 320 TFT on the same SPI bus
(`modules/st7796`, `src/screen_st7796.c`; an LTDC panel works differently, see below).

1. **Driver module** `modules/st7796/`: `st7796_init(dev, bus, cfg)` sends the controller's
   init sequence over the `display_bus_t`; `st7796_display(dev)` returns a `display_t` whose
   `fill_rect` sets the column/row window and streams the colour in 64-pixel chunks,
   `blit_mono` sets the window and streams fg/bg pixels, `flush` does nothing. Panel-dependent
   settings (rotation, BGR, inversion) are in `st7796_config_t` and can change at run time.
   `test_st7796.c` checks it against a model of the controller that decodes CASET/RASET/RAMWR
   into a frame RAM. Listed in `prj/sources.cmake`.
2. **Glue** `src/screen_st7796.c`: `screen_init()` calls `lcd_spi_init(ST7796_MAX_HZ)` and the
   driver's init; `screen_command()` handles `lcd rotate|bgr|invert|test`.
3. **Build option**: `src/app.cmake` has `set(MCD_DISPLAY_LIBS_st7796 st7796)` and `st7796` in
   the `STRINGS` list. Build with `make build DISPLAY_PANEL=st7796`.
4. **Wiring**: if the panel needs pins the bus does not have (backlight PWM, touch controller),
   add them to the board (`bsp/<board>/`), not to the driver.

Nothing in `main.c`, `ui_status` or `display` changes.

### Expected limits for a TFT

The product display is still open (`hw-spec.md` §2.3); 8-bit colour is enough for it.

- **SPI controller panels (ST7796S, ILI9488):** a full 480 × 320 RGB565 redraw is 307 KB. The
  ST7796S serial write cycle is about 66 ns (~15 MHz), so a full redraw takes ~165 ms at the rated
  speed; SPI1 can only do 11.25 MHz below that, measured 228 ms. A text screen like `ui_status` sends only its text cells and margins, which is fine.
  Redraw only what changed; DMA in `lcd_spi.c` behind the same `write()` frees the CPU but does
  not make the bus faster. 8-bit colour does not help here: the ST7796S takes 16 or 18 bits per
  pixel over SPI, the ILI9488 18 bits only (its driver converts RGB565 to 3 bytes per pixel).
- **LTDC panel with an 8-bit (L8) frame buffer:** the driver implements `display_t` as writes into
  a 150 KB buffer in internal SRAM and maps each RGB565 colour to a palette index (screens use a
  handful of named colours, so a fixed 256-entry palette such as RGB332 or a short list of UI
  colours covers them). `flush` does nothing; LTDC shows the buffer continuously. DMA2D can do
  `fill_rect`. Not a `display_bus_t` panel: its board code sets up LTDC instead of `lcd_spi`.
- **8080 parallel bus (FMC):** its own bus type and board code; the `display_t` side stays the
  same.
- Not in the interface yet: bitmaps in colour, lines, fonts other than 5x7, partial updates by
  dirty rectangle. Add them to `display_ops_t` (with a fallback built from `fill_rect`) when a
  screen needs them. Screens keep using RGB565 colour names; drivers reduce them to what the panel
  shows (1 bit, 8 bit, 16 bit).

## Testing

- `make test`: `test_display` (framebuffer layout, clipping, glyphs, scaling, flush),
  `test_st7796` (init sequence, fills, text, settings, status screen), `test_ui_status` (screen text for each
  connection state against `fake_pod`, inverted title bar, scaling, margins).
- `make test`: `test_ui_screens` (Z80 pin-out and states, both screens on 480 × 320, the 84 × 48
  fallbacks, nothing sent when nothing changed).
- `make sim`, then `lcd`: the selected screen drawn in the terminal at 84 × 48;
  `lcd ppm <file>` writes the TFT version as an image.
- On the board: `lcd` prints the panel, its settings and the poll counts; `lcd help` its options.
  The ST7796 build runs on the Nucleo with the 3.5" module (`lcd test` colours correct,
  2026-12-06).
