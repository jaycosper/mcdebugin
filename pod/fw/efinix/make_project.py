#!/usr/bin/env python3
"""Write the Efinity project file (pod_t20.xml for the pod) for top_efx (efinix/README.md).

Usage: make_project.py [--board pod|t20dk] [--design app|golden] [--device T20F169] [--grade I4]
                       [--name pod_t20]

--board picks the defaults: pod = the pod board (T20F169, I4, pod_t20); t20dk = the Trion T20 BGA256
Development Kit (T20F256, C4, pod_t20dk). --design golden writes the updater image's project
instead (top_golden, files_golden.f, golden.sdc; name <name>_golden; pod/docs/fw-update.md).

The project format is Efinity's XML (efx:project); checked against the schema shipped with
Efinity 2026.2 (bin/enf_proj.xsd).

The bitstream options are spelled out as in Efinix's T20F256 kit example. oscillator_clock_divider
must be explicit: without it Efinity 2026.2 configures the active-mode clock (CCK) to ~83 MHz after
the header (measured on the T20 kit), not the documented default DIV8 (~11 MHz), and the FPGA reads
corrupt data from the flash, raises NSTATUS and never reaches CDONE. With DIV8 a T20 image
(678,650 bytes, x1) loads in ~0.5 s.
spi_low_power_mode must be off (the example and the tool default have it on): with it on, the
configuration logic sends the flash to deep power-down (0xB9) right after loading, and the updater,
which reads the flash as user logic, then gets all 0xFF (JEDEC ID, commit record) and never boots
the application. Every configuration starts with a release (0xAB), so the application may keep it
either way; it is off in both for one setting.
"""
import argparse
import pathlib
from xml.sax.saxutils import quoteattr

here = pathlib.Path(__file__).resolve().parent
root = here.parent  # pod/fw

ap = argparse.ArgumentParser()
BOARDS = {"pod": ("T20F169", "I4", "pod_t20"), "t20dk": ("T20F256", "C4", "pod_t20dk")}
ap.add_argument("--board", choices=BOARDS, default="pod")
ap.add_argument("--device")
ap.add_argument("--grade")
ap.add_argument("--name")
ap.add_argument("--design", choices=("app", "golden"), default="app")
ap.add_argument("--link", choices=("lvds", "uart"), default="lvds", help="make_peri.py only (run.sh passes it)")
ap.add_argument("--sw-version", default="2026.2.305", help="Efinity release that writes the project")
args = ap.parse_args()
dev, grade, name = BOARDS[args.board]
args.device = args.device or dev
args.grade = args.grade or grade
golden = args.design == "golden"
args.name = args.name or (name + ("_golden" if golden else ""))
top = "top_golden" if golden else "top_efx"
flist = "files_golden.f" if golden else "files.f"
sdc = "golden.sdc" if golden else "pod_trion.sdc"

files = []
for line in (here / flist).read_text().splitlines():
    line = line.strip()
    if not line or line.startswith("#"):
        continue
    p = root / line
    if not p.exists():
        raise SystemExit(f"missing {p} (run make version / fetch_t80.sh first)")
    files.append(p)

design = "\n".join(
    f'        <efx:design_file name={quoteattr(str(p))} version="default" library="default"/>'
    for p in files
)

xml = f"""<?xml version="1.0" encoding="UTF-8"?>
<efx:project name="{args.name}" description="McDebugin pod ({top})" last_change_date="" location={quoteattr(str(here))} sw_version="{args.sw_version}" xmlns:efx="http://www.efinixinc.com/enf_proj" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:schemaLocation="http://www.efinixinc.com/enf_proj enf_proj.xsd">
    <efx:device_info>
        <efx:family name="Trion"/>
        <efx:device name="{args.device}"/>
        <efx:timing_model name="{args.grade}"/>
    </efx:device_info>
    <efx:design_info def_veri_version="sv_09" def_vhdl_version="vhdl_2008">
        <efx:top_module name="{top}"/>
{design}
        <efx:top_vhdl_arch name=""/>
    </efx:design_info>
    <efx:constraint_info>
        <efx:sdc_file name={quoteattr(str(here / "interface" / (args.name + ".pt.sdc")))}/>
        <efx:sdc_file name={quoteattr(str(here / sdc))}/>
        <efx:inter_file name=""/>
    </efx:constraint_info>
    <efx:sim_info/>
    <efx:misc_info/>
    <efx:ip_info/>
    <efx:synthesis tool_name="efx_map">
        <efx:param name="work_dir" value="work_syn" value_type="e_string"/>
        <efx:param name="write_efx_verilog" value="on" value_type="e_bool"/>
        <efx:param name="mode" value="speed" value_type="e_option"/>
        <efx:param name="max_ram" value="-1" value_type="e_integer"/>
        <efx:param name="max_mult" value="-1" value_type="e_integer"/>
        <efx:param name="infer-clk-enable" value="3" value_type="e_option"/>
        <efx:param name="infer-sync-set-reset" value="1" value_type="e_option"/>
        <efx:param name="fanout-limit" value="0" value_type="e_integer"/>
        <efx:param name="seq_opt" value="1" value_type="e_option"/>
    </efx:synthesis>
    <efx:place_and_route tool_name="efx_pnr">
        <efx:param name="work_dir" value="work_pnr" value_type="e_string"/>
        <efx:param name="verbose" value="off" value_type="e_bool"/>
        <efx:param name="load_delaym" value="on" value_type="e_bool"/>
        <efx:param name="optimization_level" value="TIMING_1" value_type="e_option"/>
        <efx:param name="seed" value="1" value_type="e_integer"/>
        <efx:param name="placer_effort_level" value="2" value_type="e_option"/>
        <efx:param name="max_threads" value="-1" value_type="e_integer"/>
    </efx:place_and_route>
    <efx:bitstream_generation tool_name="efx_pgm">
        <efx:param name="mode" value="active" value_type="e_option"/>
        <efx:param name="width" value="1" value_type="e_option"/>
        <efx:param name="cold_boot" value="off" value_type="e_bool"/>
        <efx:param name="cascade" value="off" value_type="e_option"/>
        <efx:param name="enable_roms" value="smart" value_type="e_option"/>
        <efx:param name="spi_low_power_mode" value="off" value_type="e_bool"/>
        <efx:param name="io_weak_pullup" value="on" value_type="e_bool"/>
        <efx:param name="oscillator_clock_divider" value="DIV8" value_type="e_option"/>
        <efx:param name="enable_crc_check" value="on" value_type="e_bool"/>
    </efx:bitstream_generation>
    <efx:debugger/>
</efx:project>
"""
out = here / f"{args.name}.xml"
out.write_text(xml)
print(f"wrote {out} ({len(files)} design files, {args.device} {args.grade})")
