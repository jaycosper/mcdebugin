`timescale 1ns / 1ps
`default_nettype none

// Firmware identity, reported by GET_STATUS (protocol/pod-commands.md §3).
//
// This file is the template: scripts/version.tcl (make version) copies it to auto_version_pkg.sv
// with lpGIT_HASH set to the 7-digit git short hash of HEAD and lpGIT_STATE to 0 for a clean
// tree. The build uses auto_version_pkg.sv only.
// verilog_lint: waive package-filename (built from the generated copy auto_version_pkg.sv)
package version_pkg;

    localparam logic [7:0] lpVERSION_MAJOR = 8'd0;
    localparam logic [7:0] lpVERSION_MINOR = 8'd4;
    localparam logic [7:0] lpVERSION_PATCH = 8'd0;

    localparam logic [27:0] lpGIT_HASH = 28'h0000000;  // version.tcl: git short hash
    localparam logic [3:0] lpGIT_STATE = 4'hF;  // version.tcl: 0 = clean, F = dirty

    // GET_STATUS words: {major, minor, patch} and {hash, state}
    localparam logic [23:0] lpFW_VERSION = {lpVERSION_MAJOR, lpVERSION_MINOR, lpVERSION_PATCH};
    localparam logic [31:0] lpGIT_ID = {lpGIT_HASH, lpGIT_STATE};

endpackage

`default_nettype wire
