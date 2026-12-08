# Quartus: Generate Tcl File for Project
# File: top.tcl

# Load Quartus Tcl Project package
package require ::quartus::project

# process arguments passed to the script
proc get_opt {optname default} {
    global argv
    set idx [lsearch -exact $argv $optname]
    if {$idx >= 0 && $idx+1 < [llength $argv]} {
        return [lindex $argv [expr {$idx+1}]]
    }
    return $default
}

# Then use it:
set proj_name [get_opt "--project" "dut"]
set src_file_list [get_opt "--src_files" "src.f"]
set ip_file_list [get_opt "--ip_files" "ip.f"]
# board: devkit (EK-10M08E144, top.sv) or pod (pod board, top_pod.sv)
set board [get_opt "--board" "devkit"]
set prj_dir [file dirname [file normalize [info script]]]
switch -- $board {
    devkit {
        set device 10M08SAE144C8GES
        set top_entity top
        set sdc_file $prj_dir/top.sdc
    }
    pod {
        set device 10M16SAU169C8G
        set top_entity top_pod
        set sdc_file $prj_dir/top_pod.sdc
    }
    default {
        post_message -type error "unknown --board $board (devkit or pod)"
        exit 1
    }
}
puts "Board: $board, device $device, top level $top_entity"

set need_to_close_project 0
set make_assignments 1

set SYNTHESIS 1

set rev_name $proj_name
set proj_files [list $proj_name.qpf $proj_name.qsf]
set proj_dirs [list db incremental_db]

# Check that no project is open
if {[is_project_open]} {
    project_close
}

# Remove project files so we can rebuild them
foreach i $proj_files {
    if {[file exists $i]} {
        if { [catch {file delete $i} fid] } {
            post_message -type error $fid
            exit 1
        }
    }
}

# Remove project database folders
foreach i $proj_dirs {
    if {[file isdirectory $i]} {
        if { [catch {file delete -force $i} fid] } {
            post_message -type error $fid
            exit 1
        }
    }
}

# Check that the right project is open
if {[is_project_open]} {
    project_close
    if {[string compare $quartus(project) $proj_name]} {
        puts "Target project is not open"
        set make_assignments 0
    }
} else {
    # Only open if not already open
    if {[project_exists $proj_name]} {
        project_open -revision $rev_name $proj_name
    } else {
        project_new -revision $rev_name $proj_name
    }
    set need_to_close_project 0
}

# Make assignments
if {$make_assignments} {
########### PRE Flow TCL Scripts #################################################
    #set_global_assignment -name PRE_FLOW_SCRIPT_FILE quartus_sh:pre-flow-script.tcl
########### Synthesis Options #################################################
    set_global_assignment -name FAMILY "MAX 10"
    set_global_assignment -name DEVICE $device
    set_global_assignment -name TOP_LEVEL_ENTITY $top_entity
    set_global_assignment -name ORIGINAL_QUARTUS_VERSION 14.1.0
    set_global_assignment -name PROJECT_CREATION_TIME_DATE "15:53:13  FEBRUARY 03, 2015"
    set_global_assignment -name LAST_QUARTUS_VERSION "25.1std.0 Lite Edition"
    set_global_assignment -name PROJECT_OUTPUT_DIRECTORY output_files
    set_global_assignment -name MIN_CORE_JUNCTION_TEMP 0
    set_global_assignment -name MAX_CORE_JUNCTION_TEMP 85
    set_global_assignment -name ERROR_CHECK_FREQUENCY_DIVISOR 2
    set_global_assignment -name EDA_SIMULATION_TOOL "Questa Altera FPGA (Verilog)"
    set_global_assignment -name EDA_OUTPUT_DATA_FORMAT "VERILOG HDL" -section_id eda_simulation
    set_global_assignment -name PARTITION_NETLIST_TYPE SOURCE -section_id $proj_name
    set_global_assignment -name PARTITION_FITTER_PRESERVATION_LEVEL PLACEMENT_AND_ROUTING -section_id $proj_name
    set_global_assignment -name PARTITION_COLOR 16764057 -section_id $proj_name

    set_global_assignment -name RESERVE_ALL_UNUSED_PINS_WEAK_PULLUP "AS INPUT TRI-STATED"
    set_global_assignment -name SMART_RECOMPILE ON
    set_global_assignment -name PARALLEL_SYNTHESIS ON
    set_global_assignment -name NUM_PARALLEL_PROCESSORS ALL
    set_global_assignment -name SEARCH_PATH ../inc
    set_global_assignment -name SDC_FILE $sdc_file

    if {$SYNTHESIS} {
       set_global_assignment -name VERILOG_MACRO "SYNTHESIS=true"
    }

    # Source Files
    # TODO: find a way to define files in a different file that can be shared between this file and linter
    # Add RTL files from filelist.f
    if { [file exists $src_file_list] } {
        set fp [open $src_file_list r]
        while {[gets $fp line] >= 0} {
            if {[string match "*.v" $line]} {
                set_global_assignment -name VERILOG_FILE $line
            } elseif {[string match "*.sv" $line]} {
                set_global_assignment -name SYSTEMVERILOG_FILE $line
            } elseif {[string match "*.qip" $line]} {
                set_global_assignment -name QIP_FILE $line
            } else {
                puts "Source file $line not supported!"
                #exit 1
            }
        }
        close $fp
    } else {
        puts "Source file list $src_file_list not found!"
        #exit 1
    }

    if { [file exists $ip_file_list] } {
        set fp [open $ip_file_list r]
        while {[gets $fp line] >= 0} {
            if {[string match "*.qip" $line]} {
                set_global_assignment -name QIP_FILE $line
            } else {
                puts "IP file $line not supported!"
                #exit 1
            }
        }
        close $fp
    } else {
        puts "IP file list $ip_file_list not found!"
        #exit 1
    }

    # QIP is just a list of set_global_assignment commands that are added to the project before synthesis.
    # This is useful for IP cores that have a lot of files and assignments, or modular code.
    # mymodule.qip:
    # set_global_assignment -name SYSTEMVERILOG_FILE <file1>.sv
    # set_global_assignment -name SYSTEMVERILOG_FILE <file2>.sv
    # ...

    # Paritions

    # PIN ASSIGNMENTS
    if {$board eq "pod"} {
        source $prj_dir/pins_pod_u169.tcl
    } else {
        # EK-10M08E144 dev kit
        set_location_assignment PIN_27 -to i_clk
        set_location_assignment PIN_121 -to i_resetn
        #set_instance_assignment -name CURRENT_STRENGTH_NEW 8MA -to LED*
        set_location_assignment PIN_132 -to o_leds[1]
        set_location_assignment PIN_134 -to o_leds[2]
        set_location_assignment PIN_135 -to o_leds[3]
        set_location_assignment PIN_140 -to o_leds[4]
        set_location_assignment PIN_141 -to o_leds[5]

        set_location_assignment PIN_120 -to i_switch[1]
        set_location_assignment PIN_124 -to i_switch[2]
        set_location_assignment PIN_127 -to i_switch[3]
        set_location_assignment PIN_130 -to i_switch[4]
        set_location_assignment PIN_131 -to i_switch[5]

        # Link: 3.3 V UART on the Arduino header. The kit powers every I/O bank from one 3.3 V rail
        # (kit user guide 812857, Power Solution 1), and MAX 10 LVDS needs VCCIO 2.5 V, so the
        # link runs single-ended here: direct to the STM32 for bench tests, or through an external
        # LVDS transceiver (SN65LVDS180) to test the cable. Same convention as the Nucleo:
        # D0 = RX, D1 = TX, so wire Nucleo D1 (PG14, TX) -> kit D0, kit D1 -> Nucleo D0 (PG9, RX).
        set_location_assignment PIN_74 -to i_lvds_rx              ;# J5.8 ARDUINO_IO0 (D0)
        set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to i_lvds_rx
        set_instance_assignment -name WEAK_PULL_UP_RESISTOR ON -to i_lvds_rx

        set_location_assignment PIN_75 -to o_lvds_tx              ;# J5.7 ARDUINO_IO1 (D1)
        set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to o_lvds_tx
    }

    # Commit assignments
    export_assignments

    # Close project
    if {$need_to_close_project} {
        project_close
    }
}