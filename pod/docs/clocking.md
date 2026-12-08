# Pod clocking and target bus timing

Design note for the pod FPGA. It covers how the Z80 core and the test-mode bus engine follow the target board's clock, how the pod meets Z80 bus timing, and how the pod keeps working when the target clock is missing.

Requirements: `docs/requirements.md` §3 (modes) and §5.1 (target clock and bus timing).

## 1. Goals

1. The Z80 runs at the target board's clock rate, T-state for T-state.
2. Bus signals change and inputs are sampled in the right relation to the target clock edges, so that the board's memory, I/O and clocked logic see Z80-compatible timing.
3. Test mode works with no target clock, or with a broken one.
4. Clock loss, glitches, or an out-of-spec clock never put the FPGA logic into an undefined state.

## 2. Decision: one fabric clock, edges become clock enables

All pod logic runs on the single 125 MHz `sys_clk` from the PLL. The target clock is **never used as an FPGA clock**. It is sampled as data, and each of its edges becomes a one-cycle enable pulse:

- `ce_rise`: one `sys_clk` cycle wide, on a target CLK rising edge
- `ce_fall`: one `sys_clk` cycle wide, on a target CLK falling edge

The Z80 core and the test-mode bus engine advance only on these pulses. Each pulse is one half T-state.

### Alternatives rejected

| Alternative | Why not |
|-------------|---------|
| Clock the core directly from the target CLK pin | Second, uncontrolled clock domain, plus domain crossings into `sys_clk`. A stopped or glitching clock stalls or corrupts the core. Running without a target clock needs a glitch-free switch between two asynchronous clocks, one possibly dead. |
| Lock a PLL to the target clock | MAX 10 PLL input starts at about 5 MHz, and many Z80 boards run at 2.5–4 MHz. A PLL loses lock on exactly the clocks we debug (stopped, glitching). Needs a dedicated clock pin. |

### Why sampling is aligned enough

A real Z80 is not phase-aligned to its clock either. Its outputs change tens of nanoseconds after each edge, and target boards are designed around the datasheet maxima. Per-grade figures, roughly 80 ns for the Z80H, are from memory and still to be verified against the Zilog AC tables (`docs/requirements.md` §9 item 13). The pod only has to land inside those limits, with low jitter.

## 3. Block diagram

```
 target CLK ──► IOE reg ─► sync ─► edge detect ─► ce_tgt_rise/fall ─┐
                                   + min-pulse check                 │
                                   + glitch flag                     ├─► ce source ─► ce_rise ─► Z80 core (T80pa)
                                                                     │    mux          ce_fall     │       │
 internal NCO (programmable) ────────────────► ce_int_rise/fall ────┘    (T-state                 │       │
                                                                          boundary)    test-mode bus engine
 clock monitor: period, high/low time, loss time-out, glitch count                     │       │
                                                                                        ▼       ▼
                                                                              pin mux (core / test engine)
                                                                                        │
 target inputs ─► IOE reg ─► sample history (last N sys_clk samples) ◄─ pick by edge age
                                                                                        ▼
                                                                         IOE output regs ─► level translators ─► target
```

## 4. Edge detection

1. **Input register:** the target CLK goes through the level translator into an I/O-cell input register.
2. **Synchronizer:** a second register makes metastability negligible. Together these are the 2-flop synchronizer.
3. **Edge detect with lockout:** the first change of the synchronized level produces `ce_*` immediately, with no multi-sample voting, which would add latency. After an edge, further changes are ignored for a lockout of `pMIN_HALF_CYCLES` `sys_clk` cycles. That is the minimum accepted clock high or low time.
4. **Glitch flag:** if the raw level changes again within the lockout, the clock is out of spec (glitch, ringing, double edge). The pod counts it and reports it to the handheld as a clock fault. A healthy clock never triggers it.
5. **Runt pulses are stretched, not dropped:** the first edge of a pulse shorter than the lockout has already produced its `ce_*`, so the opposite edge is still issued when the lockout ends (the pulse becomes `pMIN_HALF_CYCLES` long). This keeps `ce_rise`/`ce_fall` strictly alternating, which the core's state relies on. Ringing that settles back to the new level inside the lockout produces no extra edge.

`pMIN_HALF_CYCLES` = 5 (40 ns at 125 MHz) accepts any duty cycle that a ≤ 10 MHz Z80 clock is allowed to have, up to about 12.5 MHz at 50% duty. The same value sets the multicycle timing constraint (§8).

**Possible later improvement:** sample CLK with the I/O cell's DDR input register (two samples per `sys_clk`), halving the 8 ns quantization.

## 5. Clock-enable source

| Source | Behavior |
|--------|----------|
| **Target** | `ce_*` come only from the target edge detector. If the clock stops, everything stops at its current half T-state, as a real CPU would. |
| **Internal** | `ce_*` come from an NCO: a phase accumulator on `sys_clk` with a programmable step, giving fine frequency steps with at most 8 ns jitter. Rise and fall alternate at 50% duty. The step is clamped so ticks are ≥ `pMIN_HALF_CYCLES` apart (≤ 12.5 MHz). |
| **Auto** (default) | Use the target clock. If no target edge arrives within `loss_timeout` (default 10 µs, settable from the handheld), switch to internal and report it. Switch back when the target clock has been stable for N cycles **and** the bus is idle. |

**Rules:**
- The mux switches only at a half-T-state boundary, right after a `ce_*` pulse. Because the source changes only which pulses feed the logic, a switch can never glitch.
- Switching to Internal restarts the NCO phase, so its first tick is ≥ `pMIN_HALF_CYCLES` after the last target enable. Switching back to Target waits for a target edge of the polarity due next.
- If the clock is lost mid-bus-cycle in Auto, the cycle completes on the internal clock and the response flags "clock lost during cycle".
- **Emulation mode ignores Auto** and always uses Target, so the emulated CPU stops when the board's clock stops (`docs/requirements.md` §3.2).
- A board that is deliberately clocked very slowly or single-stepped needs **Target** forced, so the time-out doesn't switch away.

## 6. Clock monitor

The monitor runs on `sys_clk` from the synchronized CLK. It measures:
- period, high time and low time, in `sys_clk` cycles (8 ns resolution), averaged over a window
- min and max period over the window (variation)
- glitch count and loss events

It answers `GetClock` and `GetPodStatus`, and drives the clock-lock LED.

## 7. Output path and latency

The core and test engine update their outputs on the `sys_clk` cycle after `ce_*`. The pin values are then registered in the I/O cells, which gives a fixed and small pin-to-pin skew.

| Step | Cycles | Time |
|------|--------|------|
| Sampling uncertainty of the CLK edge | 0–1 | 0–8 ns |
| IOE input register + synchronizer | 2 | 16 ns |
| Edge detect → `ce_*` registered | 1 | 8 ns |
| Core / test engine output register | 1 | 8 ns |
| IOE output register | 1 | 8 ns |
| Level translator (SN74LVC245A, 33 Ω series) | - | ~5–10 ns |
| **Target CLK edge → pod output pin** | | **~45–60 ns, ±4 ns jitter** |

Data written by the pod starts 3 clocks (24 ns) later than this, because the data translator first turns around break-before-make (`tgt_xlat`: OE_n off, DIR, OE_n on).

This is expected to beat a real Z80 at every grade up to the 10 MHz spec. It must still be checked against the datasheet per signal: address, `/MREQ`, `/IORQ`, `/RD`, `/WR`, `/M1`, `/RFSH` and data out each have their own delay and edge in the datasheet (`docs/requirements.md` §9 item 13).

**Faster than a real Z80:** a board might depend on a real Z80's *minimum* delays or hold times. If that turns up, add a per-signal programmable output delay in `sys_clk` steps. It is not planned for v1.

## 8. Input path: sampling at the true edge time

The Z80 latches inputs on specific edges:
- read data on the falling edge of T3 (rising edge of T3 for an `/M1` opcode fetch)
- `/WAIT` on the falling edge of T2 (and of each Tw)
- `/INT` on the rising edge of the last T-state of an instruction
- `/NMI` on the rising edge of the last T-state of an instruction
- `/BUSREQ` on the rising edge of the last T-state of a machine cycle

The pod learns of an edge about 3 cycles after it happened. Sampling the input pins at that moment would effectively shorten the board's setup window and move it late.

So every target input is registered in its I/O cell each `sys_clk` and pushed into a short **sample history**: a shift register of depth ≥ edge-detect latency + 2, about 6. When `ce_*` fires, the logic reads the entry for the actual edge time. A small, fixed offset can center the pod's effective sampling window on the Z80's setup/hold window.

**Implemented tap (`tgt_sample`, shared by `z80_bus` and the RUN-mode CPU; `pSAMPLE_TAP` = 3):** the entry read is the **last sample taken before the target edge**, i.e. the effective sampling instant lies 0–8 ns *before* the edge. Sampling on or after the edge would rely on hold time: a synchronous `/WAIT` generator clocked by CLK can change within a few ns after the edge, and the Z80 specifies ~0 ns hold. The cost is 8 ns of the board's setup margin, which is far smaller than the Z80's own setup requirements. The testbench checks this with data and `/WAIT` valid only from 10 ns before to 1 ns after each edge.

Cost is about 6 flip-flops per input pin: roughly 8 data, `/WAIT`, `/INT`, `/NMI`, `/RESET`, `/BUSREQ` and the probe level. That's around 100 flip-flops.

## 9. Z80 core integration

- **Core:** T80, the maintained MiSTer version, using the variant with separate rising-edge and falling-edge clock enables (`T80pa`: `CEN_p`/`CEN_n`). It models the Z80's use of both clock edges, e.g. `/MREQ` and `/RD` asserted on falling edges.
- **A-Z80 is not used:** it must be clocked by a real clock, and its gate-level latches form combinational loops (`docs/requirements.md` §9 item 14).
- **Timing closure:** T80 synthesizes to about 64.6 MHz on the 10M08, below the 125 MHz `sys_clk`. All core registers update only on `ce_rise`/`ce_fall`, which are at least `pMIN_HALF_CYCLES` = 5 cycles apart. So core-internal paths get a multicycle constraint in `prj/top.sdc` (setup 5, hold 4), keeping the whole pod in one clock domain. The constraint is valid only because the lockout in §4 enforces that minimum spacing.
- **Test-mode bus engine** (`modules/z80_bus`, implemented): generates Z80 memory read, memory write, I/O read/write and refresh cycles from the same `ce_*` pulses, including `/WAIT` insertion. The pin mux selects the core or the engine by mode. The idle behaviors (watchdog kick, optional refresh) are not in the engine: the command layer will issue them as ordinary write and M1 cycles.
- **Reset:** target `/RESET` goes through the same sampling path. In emulation mode it resets the core exactly as on a real Z80 (sampled on rising edges).

## 10. Verification

Implemented in `modules/tgt_clock` (edge detect, NCO, source mux, monitor; §8 sample history goes with the bus engine). `sim-tgt_clock` covers items 1–5 and 7, plus a randomized source-switching stress test. Testbench (Verilator, `sim/`), with a target clock model:

1. **Frequency sweep:** about 1, 2.5, 4, 6, 8 and 10 MHz at 40/50/60% duty. Check the cycle shapes against the Z80 timing diagrams and the latency budget of §7.
2. **Jitter:** random edge jitter of ±5 ns. Results must not change.
3. **Glitches:** pulses shorter than `pMIN_HALF_CYCLES` raise the glitch flag and are stretched (§4 item 5); ringing on an edge raises the flag and adds no edge. Enables always alternate and are ≥ `pMIN_HALF_CYCLES` apart.
4. **Stop/start:** stop the clock high and low, and mid-cycle in Auto (completes on internal, flagged) and in Target (stalls, resumes cleanly).
5. **Source switching:** Auto fallback and return at T-state boundaries only.
6. **Input sampling:** data and `/WAIT` changing just before and after the sampling edge land on the correct side.
7. **Monitor:** measured frequency, variation and loss match the stimulus.

Hardware: measure the CLK-to-output delay at the pod pins with a scope at 4 and 10 MHz.

## 11. Parameters

| Parameter | Default | Meaning |
|-----------|---------|---------|
| `pMIN_HALF_CYCLES` | 5 | Minimum accepted CLK high/low time in `sys_clk` cycles; also the multicycle constraint |
| `pSAMPLE_HIST_DEPTH` | 6 | Input sample history depth |
| `loss_timeout` | 10 µs | Auto-mode fallback time-out (runtime setting) |
| `nco_step` | - | Internal clock frequency (runtime setting) |

## 12. Open items

- Verify the latency budget against the Zilog Z80 AC tables, per signal (`docs/requirements.md` §9 item 13).
- Optionally drive the target CLK line when the target clock is absent (`docs/requirements.md` §9 item 12).
- DDR sampling of CLK, if the 8 ns quantization proves too coarse.
- Future CPUs: a 6502 pod generates φ1/φ2 from the board's φ0; a 6809E pod follows the board's E/Q clocks. Both fit the same edge-to-enable scheme.
