# Display architecture

The handheld's screen code is split so that the panel can change (bench: Nokia 5110; product:
a 3.5" TFT, not chosen yet) without touching the screens that draw on it. Wiring of the bench
panel: `hw-spec.md` §2.2.

## Layers

```
 src/main.c                    application: polls, decides when to redraw
   │  uses screen.h + ui_status.h only
   ▼
 modules/ui_status             status screen (connection state, pod status) ─┐
   │  draws through display_t                                                │ portable C,
   ▼                                                                         │ host unit tests
 modules/display               display_t interface, text (5x7 font),        │
   ▲                           1-bit framebuffer, display_bus_t type        ─┘
   │  implements display_t
 modules/pcd8544               panel driver: Nokia 5110 (PCD8544)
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
| Screen glue | `src/screen.h`, `src/screen_pcd8544.c`, `src/screen_none.c` | one panel driver and the board bus |
| Screens | `modules/ui_status` | `display_t`, pod status types |
| Display interface | `modules/display` | nothing (no hardware, no allocation) |
| Panel driver | `modules/pcd8544` | `display_t`, `display_bus_t`, the controller's command set |
| Bus | `bsp/nucleo_f429zi/src/lcd_spi.c` | SPI1 and GPIO registers, `display_bus_t` |

The panel is chosen at build time with `MCD_DISPLAY` (`make build DISPLAY_PANEL=none`, cached
in `_build/target`): `src/app.cmake` compiles `src/screen_${MCD_DISPLAY}.c` and links the
driver module listed in `MCD_DISPLAY_LIBS_<name>`.

| `MCD_DISPLAY` | Panel |
|---------------|-------|
| `pcd8544` (default) | Nokia 5110, 84 × 48 mono, SPI1 on CN7 |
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
  yellow on a TFT and comes out inverted on the 5110.
- **Two driver styles fit:** buffered (draw into RAM, `flush` sends the frame; the 5110, and any
  page-layout mono controller via `display_mono_t`) and direct (each operation goes straight to
  the panel's RAM; `flush` does nothing; the usual way for a TFT, whose full frame would not fit
  in RAM at 16 bits).
- **Screens redraw without clearing first.** `ui_status_draw()` writes every pixel once (text
  cells with their background, then the margins), so a direct-drawing panel does not flicker.
  New screens should do the same.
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
| `screen_help[]` | usage text, printed by `lcd help` |

## Adding a panel

Example: an ST7796 3.5" 480 × 320 TFT on the same SPI bus.

1. **Driver module** `modules/st7796/` (copy `modules/pcd8544`): `st7796_init(dev, bus)` sends
   the controller's init sequence over the `display_bus_t`; `st7796_display(dev)` returns a
   `display_t` whose `fill_rect` sets the column/row window and streams the colour,
   `blit_mono` sets the window and streams fg/bg pixels, `flush` does nothing. Unit-test it
   with a fake bus that records bytes, like `test_pcd8544.c`. Add it to `prj/sources.cmake`.
2. **Glue** `src/screen_st7796.c` (copy `src/screen_pcd8544.c`): `screen_init()` calls
   `lcd_spi_init(<controller max SPI clock>)` and the driver's init; `screen_command()` handles
   any panel options (e.g. backlight, rotation).
3. **Build option**: in `src/app.cmake`, add `set(MCD_DISPLAY_LIBS_st7796 st7796)` and `st7796`
   to the `STRINGS` list. Build with `make build DISPLAY_PANEL=st7796`.
4. **Wiring**: if the panel needs pins the bus does not have (backlight PWM, touch controller),
   add them to the board (`bsp/<board>/`), not to the driver.

Nothing in `main.c`, `ui_status` or `display` changes.

### Expected limits for a TFT

- Speed: a full 480 × 320 RGB565 redraw is 307 KB, about 60 ms at 40 MHz SPI. The status screen
  writes only its text area plus margins once per change. For faster screens, add DMA in
  `lcd_spi.c` behind the same `write()`.
- Many 3.5" panels (ILI9488) take 18-bit colour over SPI; the driver converts from RGB565.
- If a TFT with a parallel (8080) bus is chosen, it gets its own bus type and board code; the
  `display_t` side stays the same.
- Not in the interface yet: bitmaps in colour, lines, fonts other than 5x7, partial updates by
  dirty rectangle. Add them to `display_ops_t` (with a fallback built from `fill_rect`) when a
  screen needs them.

## Testing

- `make test`: `test_display` (framebuffer layout, clipping, glyphs, scaling, flush),
  `test_pcd8544` (init sequence, frame transfer, contrast), `test_ui_status` (screen text for each
  connection state against `fake_pod`, inverted title bar, scaling, margins).
- `make sim`, then `lcd`: the status screen drawn in the terminal as the 5110 would show it.
- On the board: `lcd` prints the panel, its settings and the poll counts.
