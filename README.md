# McDebugin

A hand-held, stand-alone alternative to the Fluke 9010A Micro-System Troubleshooter: a console with
keypad and display, and a pod that plugs into the target board's CPU socket. Requirements:
`docs/requirements.md`.

| Directory | Contents |
|-----------|----------|
| `console/` | Hand-held unit: `fw/` (STM32 firmware), `hw/` (KiCad), `docs/` |
| `pod/` | Target pod: `fw/` (FPGA firmware, CPU-generic), `hw/z80/` (Z80 pod board, KiCad), `docs/` |
| `protocol/` | Console ↔ pod link and command set (`pod-link-protocol.md`, `pod-commands.md`, `pod_link.h`) |
| `docs/` | System-level documents (`requirements.md`) |
