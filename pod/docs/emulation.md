# Emulation (RUN) mode

Design note (2026-12-06; open questions decided 2026-12-07, section 12). **Implemented (v1,
2026-12-07):** `tgt_sample`, `cpu_z80`, `run_ctl`, the pin mux in `pod_core`, `SET_MODE` RUN,
`GET_RUN_STATUS` and `GET_CPU_REGS` (command spec: `protocol/pod-commands.md` §4a, firmware 0.4.0).
Section 13 lists what the implementation does differently from the text below and what is still
open. Tests: `sim-pod_core` tests 21–23.

Requirements: `docs/requirements.md` §3.2 (emulation), §5.1 (clock and bus timing), §8 (Run mode on the
handheld). Clocking and input sampling: `clocking.md`. Board: `pod-hardware.md`.

## 1. Goal

The handheld sends RUN. The pod resets and runs the board's own code at the target clock,
T-state for T-state, so the game works as if a real Z80 were in the socket. The handheld then
polls status, clock and live pins, and Stop returns the pod to TEST mode.

The same structure must carry a 650x or 6809 pod later: a hardware CPU core behind a common
wrapper, the same command set, and the same clocking. Section 10 covers those CPUs.

**Why hardware:** a read at the falling edge of T3 can decide the address the next cycle puts out
about half a T-state later (80–130 ns at 6–10 MHz, `JP nn`, `POP`, `LD A,(nn)`). Software
emulation on a microcontroller can't meet that reliably, and a real Z80 on the pod doesn't fit
the size requirement. Decided 2026-12-06.

## 2. Block diagram

```
                       ce_rise / ce_fall (Target source only in RUN)
 tgt_clock ──────────────────────────────┬──────────────────────────┐
                                         ▼                          ▼
 target inputs ─► tgt_sample ─► edge-tapped {D, /WAIT, /INT, /NMI, /BUSREQ, /RESET}
 (I/O-cell reg)   (history,          │                              │
                   shared)           ▼                              ▼
                                  z80_bus (TEST)              cpu_z80 (RUN): T80pa + bus glue
                                     │                              │
                                     └────────► pin mux ◄───────────┘
                                                   │   (pod_core, by mode)
                                                   ▼
                                    tgt_xlat groups / I/O-cell output regs ─► target
 run_ctl: start/stop, reset, clock-loss handling, counters, trace ◄── pod_cmd (SET_MODE, 0x40-0x4F)
```

New or changed blocks:

- **`tgt_sample` (new, factored out of `z80_bus`):** the per-input sample history and the tap of
  the last sample before the target edge (`clocking.md` §8, `pSAMPLE_TAP`). Today it lives inside
  `z80_bus` for D and `/WAIT` only. Both bus masters need the same edge-accurate inputs, so it
  moves to `pod_core` and covers D, `/WAIT`, `/INT`, `/NMI`, `/BUSREQ` and `/RESET`. There is
  one history, so test mode and RUN sample identically.
- **`cpu_z80` (new):** wraps T80pa (`Mode = 0`), drives its enables, maps its pins to the pod's
  bus outputs, and works out the data-bus direction (section 4).
- **Pin mux (`pod_core`):** selects `z80_bus` or `cpu_z80` outputs by mode. It switches only while
  the bus is idle (section 5), so it never cuts a cycle.
- **`run_ctl` (new):** the RUN state machine, counters and status, and the optional trace buffer
  (sections 5–7).
- **`pod_cmd`:** accepts `SET_MODE` RUN and the new status commands. Bus commands, tests and the pin
  test answer `WRONG_MODE` in RUN, as they do in STOP now.

## 3. Clock and inputs

- **Enables:** T80pa's `CEN_p` = `ce_rise` (start of a T-state) and `CEN_n` = `ce_fall` (middle).
  T80pa then changes `/MREQ`, `/RD`, `/WR` and `/IORQ` on the right clock edges, as a real Z80
  does. Its outputs change on the `sys_clk` after the enable, the same latency as `z80_bus`
  (`clocking.md` §7: ~45–60 ns from the target edge to the pod pin).
- **Clock source:** RUN always uses **Target**. Auto and Internal are ignored while RUN is active
  (`clocking.md` §5). The configured source comes back on return to TEST.
- **Multicycle:** T80pa only advances on enables that are at least `pMIN_HALF_CYCLES` apart, so the
  existing multicycle constraint (setup 5, hold 4) stays valid.
- **Inputs:** every T80pa input comes from `tgt_sample`'s edge tap, never straight from a pad:
  - `DI`: T80pa uses it two ways. For an opcode fetch (M1) it takes `DInst` on `CEN_p` at the start
    of T3, the Z80's rising edge of T3. For other reads it latches `DI_Reg` on `CEN_n` in T3, the
    Z80's falling edge of T3. With the tap, both see the last sample before the matching edge.
  - `/WAIT`: T80pa samples it on `CEN_n` of T2 and each Tw, as the Z80 does. `IOWait = 1` adds the
    automatic I/O wait state.
  - `/INT`, `/NMI`, `/BUSREQ`, `/RESET`: T80pa samples them on its own enables, also through the tap.
- **`OUT0`:** what `OUT (C),0` puts on the bus (NMOS Z80 `0x00`, CMOS Z84C00 `0xFF`). It becomes a
  RUN option (section 8); default NMOS.

### Clock loss and glitches

- With the Target source, a stopped clock stops the enables, and the core freezes at its current
  half T-state, as a static CMOS Z80 would. Outputs hold. When the clock returns, the core continues.
  `run_ctl` counts the loss and flags "clock stopped" in the run status.
- A glitch is stretched by `tgt_clock`'s lockout and counted (`clocking.md` §4). The core always
  sees alternating `ce_rise`/`ce_fall`, so it can't get into an undefined state. A real NMOS Z80
  might crash on the same glitch: the pod's behaviour on a bad clock is better than the real CPU's,
  and the glitch count tells the user why the board would fail with a real one.

## 4. Outputs and the data bus

| Pod output | From T80pa | Notes |
|------------|-----------|-------|
| A0–A15 | `A` | T80pa holds the last address between cycles, as the Z80 does |
| `/M1` `/MREQ` `/IORQ` `/RD` `/WR` `/RFSH` | same names | T80pa runs refresh cycles itself (R in A0–A6, I in A8–A15) |
| `/HALT` | `HALT_n` | Driven inactive in TEST mode now. In RUN it shows the core's state |
| `/BUSACK` | `BUSAK_n` | See "Bus requests" below |
| D0–D7 out | `DO` | Only during write cycles |

**Data direction (implemented as proposed, `fetch_t80.sh` patch 4 brings out `WRITE_o`).** T80pa doesn't say when the Z80 would drive the data bus. A real Z80 drives
D0–D7 from the falling edge of T1 to the end of T3, for memory and I/O writes alike (as `z80_bus`
does). `/WR` starts later (T2), so it can't be used as the enable. **Proposal:** patch
T80pa in `fetch_t80.sh` (it already patches two VHDL constructs) to bring out the internal `Write`
together with `MCycle`/`TState` (`SS_MC_o`/`SS_TS_o` already exist). `cpu_z80` then drives the data
group for `Write = 1` from the falling edge of T1 to the end of T3. The `tgt_xlat` turnaround adds
24 ns before the data appears, as in test mode (`clocking.md` §7). The fallback, without the
patch, is to decode it from `/WR`, `/MREQ` and `/IORQ` with T-state tracking in `cpu_z80`, which
duplicates the core's state.

**Bus requests (`/BUSREQ`, `/BUSACK`).** A real Z80 that grants the bus floats A0–A15, D0–D7,
`/MREQ`, `/IORQ`, `/RD` and `/WR`, and keeps driving `/M1`, `/RFSH`, `/HALT` and `/BUSACK`.
T80pa handles the request and asserts `BUSAK_n`, but the pod board can't float only part of a
group: U5 carries all eight control outputs under one OE_n (`pod-hardware.md` decision 2). Options:

1. **Hardware (decided 2026-12-06: `/BUSREQ` must work):** split U5. `/MREQ` `/IORQ` `/RD` `/WR` switch together with the address
   translators. `/M1` `/RFSH` `/HALT` `/BUSACK` get their own always-on output stage. This costs one
   small part. Done in the T20F169 pin plan (`pod-hardware.md`, "T20F169 pod board"): bus and
   control groups have separate OE_n lines.
2. *Rejected:* no hardware change; on a bus grant the pod turns off U2–U5 entirely. There is no contention,
   but `/BUSACK` floats high (pull-up), so the requesting device never sees the grant and the
   board hangs. Acceptable only if no supported board uses `/BUSREQ`.

In test mode the pod ignores `/BUSREQ` (it only reports the pin). That stays as is.

## 5. RUN state machine (`run_ctl`)

```
TEST ──SET_MODE RUN──► R_ENTER ──bus idle, xlat ready──► R_RESET ──► R_RUN ──SET_MODE TEST/STOP──► R_LEAVE ──► TEST/STOP
                       (refuse if busy, no power)        (core reset,  (core runs on
                                                          opt. board    target enables)
                                                          /RESET pulse)
```

- **Enter:** `SET_MODE` RUN is checked like any mode change: `BUSY` while a test runs, and a new
  `ERR_NO_POWER` check (target supply not good). A missing target clock is **not** an error: the
  core waits for edges, as a real CPU would, and the run status shows "no clock". `pod_idle` stops.
  The pin mux switches only when `z80_bus` is idle.
- **Reset:** the core is held in reset for at least 3 target clocks (the Z80 minimum), then released
  on a `ce_rise`. While the target's `/RESET` is low, the core stays in reset too, so the board's
  own reset button and watchdog work as with a real CPU.
- **Resetting the board (option):** a real power-on reset also resets the board's other logic
  (sound CPU, latches, watchdog). The pod can only do that by pulling the target's `/RESET` low.
  **The pod can't drive `/RESET` today:** it is an input-only line through U6, and U6 can only
  turn around as a whole, which would also drive `/WAIT`, `/INT`, `/NMI` and `/BUSREQ` against the
  board. **Proposal:** add an open-drain driver (for example a 74LVC1G07 or a small N-MOSFET) on
  `/RESET`. **Decided:** a 74LVC1G07 driven from I/O expander pin P2 (`pod-hardware.md`). RUN then
  optionally pulses it (default 100 ms) before releasing the core.
- **Run:** the core runs until the mode changes. Nothing on the link affects bus timing: status
  commands only read registers.
- **Leave (Stop):** the core is frozen (enables gated) at the **end of the current machine cycle**,
  so no bus cycle is cut short; with `/WAIT` held low forever, it is cut after the `max_waits`
  limit instead, as in test mode. Then all outputs go to the TEST idle state (controls inactive,
  data bus released), and the mode becomes TEST or STOP. The frozen register file stays readable
  (section 6) until the next RUN.
- **No resume (v1):** a later RUN always resets. A resume would need the board's state to be
  unchanged by the test-mode cycles in between, which the pod can't guarantee.

## 6. Status while running

The handheld polls at ≥ 10 Hz (`docs/requirements.md` §6). Existing commands keep working in RUN:
`GET_STATUS` (mode = RUN, clock, supply, link counters), `GET_CLOCK`, and `GET_PINS`. `GET_PINS`
already samples the pads and keeps per-line activity, so it shows a running board unchanged (for
example `/INT` toggling, `/HALT` low).

New command (proposal), code **`0x40` `GET_RUN_STATUS`**, CPU-generic layout:

| Word | Field |
|------|-------|
| w0 | Flags: running, in reset (core), target `/RESET` low, halted, bus granted, waiting (`/WAIT`), clock stopped, stopped by Stop |
| w1 | Last opcode-fetch address (Z80: PC at the last `/M1`) |
| w2 | Instruction fetches (`/M1` cycles that aren't interrupt acknowledges), wrapping 32-bit |
| w3 | Bus cycles (all M-cycles), wrapping 32-bit |
| w4 | Interrupt acknowledges (15:0), NMIs taken (31:16) |
| w5 | Wait states inserted, wrapping 32-bit |
| w6 | Clock stops (15:0), clock glitches during RUN (31:16) |
| w7 | Time in RUN, ms |

What it is for: a user without source code sees whether the board runs (fetch counter moving,
interrupts being acknowledged) or is stuck (PC frozen, `/HALT`, endless waits, a reset loop where
"in reset" keeps flashing).

Code **`0x41` `GET_CPU_REGS`** (proposal): the register snapshot from T80pa's `REG` output (PC, SP,
AF, BC, DE, HL, IX, IY, the alternate set, I, R, IFF1/2, IM). It is latched by `run_ctl` at Stop,
and on request while running (taken at an instruction boundary). Layout is per CPU, tagged with the
pod's CPU type from `GET_STATUS`. This is a debugging aid, not breakpoints (those stay TBD,
`docs/requirements.md` §9 item 2).

## 7. Trace buffer (phase 2)

A ring of the last N bus cycles, frozen on Stop or on a trigger (address match, `/HALT`, clock
stop, watchdog reset). It answers "what did the board do just before it crashed?" without source
code. Entry: address 16 + data 8 + cycle type 3 + wait flag = 28 bits, 32 with padding.
1,024 entries = 32 kbit: about 7 Trion RAM blocks (6 used now), or four M9K on the MAX 10. Read through `GET_TRACE` (`0x42`), up to the maximum payload per request. Not needed for the
first RUN milestone.

## 8. Command set changes

- `SET_MODE` w0 bits 3:0 = mode as now. New RUN options in w0:
  - bit 8: pulse the target `/RESET` before starting (the driver of section 5)
  - bit 9: `OUT0` = CMOS behaviour (`OUT (C),0` writes `0xFF`)
  - Other bits must be 0 (`BAD_PARAM` 0).
- `SET_MODE` RUN errors: `BUSY` (test running), `NO_POWER` (supply not good). Changing between
  RUN and TEST/STOP is allowed at any time.
- In RUN, bus commands, tests and the pin test answer `WRONG_MODE`.
- `GET_STATUS` w2 bits 3:0 already report the mode. "Running on the internal clock" (bit 9) stays 0
  in RUN.
- New: `0x40` `GET_RUN_STATUS`, `0x41` `GET_CPU_REGS`, `0x42` `GET_TRACE` (phase 2). `0x43`–`0x4F`
  stay reserved (breakpoints). Mirrored in `protocol/pod_link.h` and `protocol_pkg.sv`. The
  handheld's `fake_pod` must model RUN (a fake running board) so the UI can be built before the
  hardware.

## 9. Verification

1. **Instruction correctness:** T80 is widely used (MiSTer arcade cores), but the pod runs it from
   unusual enables. Run ZEXDOC (documented-flag instruction exerciser) in `sim-pod_core` from a ROM
   in the target board model, with a small I/O port for its console output. It is long (billions of
   T-states), so: a quick subset in the normal `make sim`, the full run as a separate target.
2. **Bus timing:** a checker in the target board model asserts the Z80 cycle shapes against the
   target clock (order of address, `/MREQ`/`/IORQ`, `/RD`/`/WR`, data valid windows, refresh), the
   same rules `z80_bus` is tested against. Cross-check: the same memory cycle from `z80_bus` (TEST)
   and from T80pa (RUN) must produce identical pin waveforms.
3. **Board behaviour:** `/WAIT` generator, interrupt modes 0/1/2 with a vector on the bus, NMI,
   `/RESET` during RUN, clock stop and restart mid-cycle, glitches, `/HALT`, and (if the hardware
   option is taken) a DMA device using `/BUSREQ` that checks nothing drives while it owns the bus.
4. **Mode changes:** RUN → TEST mid-instruction and with `/WAIT` held low, back to RUN, then test-mode
   commands work.
5. **Hardware:** a scope on CLK vs. `/MREQ` and address at 4 and 6 MHz (`docs/requirements.md` §9 item 13),
   then a real arcade board. The MAX 10 dev kit has no target connector, so the first hardware test
   needs the Trion T20 kit with the bench translators (`bench-bom.md`) or the pod board.

## 10. Other CPUs

The wrapper interface (enables in, edge-tapped inputs in, pin outputs plus data direction out,
status signals for `run_ctl`) is meant to be CPU-independent:

- **6502 (T65, MiSTer, same family as T80):** the board supplies φ0; the pod drives φ1/φ2 (the
  6502 outputs) and runs one bus cycle per clock, reading on the falling edge of φ2. Pins: A0–A15,
  D0–D7, R/W, SYNC, RDY, /IRQ, /NMI, /RES, SO. Fewer signals than the Z80, but a different
  direction pattern (R/W, φ1/φ2 out). NMOS undocumented opcodes matter for some games: check T65's
  coverage before choosing it.
- **6809/6809E:** the 6809E takes E and Q from the board, which fits the edge-to-enable scheme. A
  plain 6809 has a crystal (XTAL/EXTAL) and makes E/Q itself, so the pod would have to oscillate or
  take over the board's clock: an open item. Core candidates to be evaluated.
- The translator grouping is Z80-specific (`pod-hardware.md`). Each CPU needs its own pod board, or
  a generic board with a CPU adapter and per-pin direction control. That decision goes with the FPGA
  and pin review.

## 11. Resources (estimate)

| Block | Estimate |
|-------|----------|
| T80pa | already in the Trion build: ~2,200 LUTs |
| `tgt_sample` | moved, not new; +~30 flip-flops for `/INT`, `/NMI`, `/BUSREQ`, `/RESET` |
| `cpu_z80` glue and pin mux | ~100–200 LUTs |
| `run_ctl` with counters and status | ~400–600 LUTs |
| `GET_RUN_STATUS`/`GET_CPU_REGS` in `pod_cmd` | ~200–400 LUTs (the 212-bit register snapshot is the big part) |
| Trace buffer (phase 2) | ~150 LUTs + RAM |

That is about +1,000 to +1,400 LUTs over today's 9,278 on the T20F169 (47 % → about 55 %).

## 12. Open questions

1. ~~`/RESET` driver and U5 split~~: decided 2026-12-06 (`pod-hardware.md`, "T20F169 pod board").
   The pod floats the bus group before it asserts `/BUSACK`, so that OE_n stays a fast FPGA pin.
2. ~~RUN with no target clock~~: decided 2026-12-07: RUN is accepted and the core waits for target
   clock edges (section 5); run status shows "no clock". No internal-clock fallback in RUN.
3. ~~Default `OUT0`~~: decided: NMOS (`OUT (C),0` writes `0x00`); `SET_MODE` bit 9 selects CMOS.
4. ~~`GET_CPU_REGS` in v1~~: decided: yes, in the first RUN release.
5. ~~Trace buffer in v1~~: decided: later (phase 2, section 7).

## 13. Implementation notes (v1)

- **T80pa source:** `scripts/fetch_t80.sh` fetches T80pa at a pinned commit into `ext/T80`
  (git-ignored), patches it, and converts it with GHDL (`ghdl --synth`) into one Verilog netlist,
  `ext/T80/T80pa.v`, which Verilator and Quartus use; Efinity reads the patched VHDL. CMake runs
  the script at configure time (it is a no-op once done), so GHDL is a required tool. Patches:
  1–2 standard VHDL for Efinity, 3 a net name GHDL's Verilog writer would duplicate, 4 the `WRITE_o`
  port, 5 a reset for `IntCycleD_n` (below).
- **T80pa bug found:** `IntCycleD_n` had no reset. FPGA registers start at 0, so the first M1 cycle
  after configuration drove `/IORQ` low: an interrupt acknowledge as far as the board is concerned.
  Patch 5 resets it to `"11"`.
- **Write data:** T80 loads `DO` at the rising edge that ends T1, so the pod drives D0–D7 from the
  falling edge of T1 (as a Z80) but the value is valid only from T2. Memory writes are unaffected
  (`/WR` falls at the T2 falling edge). For I/O writes `/IORQ` and `/WR` fall at the T2 rising edge,
  together with the data; a board that latches on the falling edge of `/WR` would see no setup.
  Latches normally take the data on the rising edge. Watch for this on real boards.
- **Address timing:** T80pa's `A` is a mux on decoded state (`A_int` or `A_last` by `NoRead`/
  `Write`), which doesn't fit one `sys_clk` on the MAX 10. `cpu_z80` loads it into `addr_q` two clocks
  after each enable (multicycle 2 in the SDC files), so the address reaches the pins 16 ns after
  the strobes' latency would allow. It still leads `/MREQ` (half a T-state later) by more than 30 ns
  at 10 MHz.
- **Timing closure:** T80 internal paths have the planned 5/4 multicycle; the wait-limit compare in
  `run_ctl` is registered, because it gates the core's enables.
- **Bus grant:** no `tgt_xlat` change: the bus group's request turns to "read" (the translators then
  drive the FPGA side, so `GET_PINS` shows the DMA device's cycles), and `cpu_z80` holds `/BUSACK`
  high at the pin until `tgt_xlat` reports the group turned (3 clocks, 24 ns). On release, `/BUSACK`
  rises and the bus group turns back in the same 24 ns. The MAX 10 pod board (one OE_n for all CPU
  outputs) turns the CPU output group too, so its `/BUSACK` floats: `/BUSREQ` needs the Trion pod.
- **Target `/RESET` while running** is acted on at a CLK rise, as the Z80 samples it, so the strobes
  stay aligned to the target clock.
- **Board `/RESET` pulse:** 100–101 ms (expander P2, updated every 1 ms). The 74LVC1G07 is
  non-inverting, so P2 = 0 pulls `/RESET` low and P2 needs a pull-up (the hardware notes had a
  pull-down, which would hold the board in reset until the expander is configured; corrected in
  `pod-hardware.md` and `bench-bom.md`).
- **NMI count:** `GET_RUN_STATUS` w4 counts `/NMI` falling edges, not NMIs taken (the bus shows no
  NMI acknowledge).
- **Register snapshot:** at every opcode fetch and at Stop, rather than on request at an
  instruction boundary; the handheld just reads the latest.
- **Leaving RUN:** `pod_cmd` changes the mode at once; `run_ctl` finishes the machine cycle. Until it
  has, bus commands, tests and the pin test answer `BUSY`.
- **Verified in simulation** (`sim-pod_core`): a program with loops, I/O, `CALL`/`RET` and `HALT`;
  IM 1 interrupts and NMI with their handlers; `/WAIT`; a target `/RESET` while running; the board
  `/RESET` pulse; `/BUSREQ` with the bus released before `/BUSACK`; Stop at the end of a cycle and
  Stop cut at the wait limit; test-mode commands afterwards. A checker requires every strobe change
  in RUN to follow a target CLK edge by the fixed pod latency (24–32 ns at `pod_core`'s outputs,
  plus the top level's I/O register).
- **Resources and timing (2026-12-07):** T20F169I4 10,417 LEs (53 %, +1,139 over the 47 % before:
  inside the section 11 estimate), 126.0 MHz (+0.061 ns at 125 MHz: thin); T20 kit 130.1 MHz; MAX 10
  pod 62 %, +0.186 ns; MAX 10 dev kit 90 %, +0.023 ns (`efinix/README.md`).
- **Still open:** ZEXDOC in simulation (section 9 item 1), the cross-check of `z80_bus` against
  T80 waveforms, interrupt modes 0 and 2, the trace buffer (phase 2), the handheld's `fake_pod`
  model of RUN, and hardware tests.
