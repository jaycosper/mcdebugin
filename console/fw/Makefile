# Console firmware. Wraps CMake + Ninja build trees:
#   _build/host    native gcc: unit tests (with address/UB sanitizers)
#   _build/target  arm-none-eabi-gcc: Nucleo-F429ZI firmware (scripts/toolchain-arm-none-eabi.cmake)
#   _build/weact_rp2350b  BOARD=weact_rp2350b: WeAct RP2350B core board, Pico SDK (bench port)
#
# BOARD=nucleo_f429zi|weact_rp2350b  board for build/flash (default nucleo_f429zi); each board has
#                            its own build tree, so both can be built side by side
#
# Options (cached in the build tree until 'make clean'):
#   GENERATOR=Ninja            CMake generator ("Unix Makefiles" works too)
#   ARM_TOOLCHAIN_DIR=<bin>    where arm-none-eabi-gcc lives, if not on PATH
#   SANITIZE=OFF               host build without sanitizers
#   PROBE=jlink|stlink         on-board probe firmware for flash targets (default jlink)
#   JLINK_SERIAL=<sn>          pick one J-Link when several are connected
#   DISPLAY_PANEL=st7796|none  display panel in the firmware (default st7796, console/docs/display.md)
#   POD_POWER=on|auto          pod power mode at boot (default on; auto = USB-C pod detect on CC)
#   SD_BUS=sdio|spi           microSD bus (default sdio; spi = bench SPI-only module on SPI2)
#   POD_IMAGE=<app.bin>        'make package': pod application image (default: the pod's T20 build)

BOARD      ?= nucleo_f429zi
HOST_DIR   := _build/host
TARGET_DIR := $(if $(filter nucleo_f429zi,$(BOARD)),_build/target,_build/$(BOARD))
GENERATOR  ?= Ninja

HOST_ARGS   := $(if $(SANITIZE),-DMCD_SANITIZE=$(SANITIZE))
PROBE_ARGS  := $(if $(PROBE),-DMCD_PROBE=$(PROBE)) \
               $(if $(JLINK_SERIAL),-DMCD_JLINK_SERIAL=$(JLINK_SERIAL)) \
               $(if $(DISPLAY_PANEL),-DMCD_DISPLAY=$(DISPLAY_PANEL)) \
               $(if $(POD_POWER),-DMCD_POD_POWER=$(POD_POWER)) \
               $(if $(SD_BUS),-DMCD_SD_BUS=$(SD_BUS))
ifeq ($(BOARD),nucleo_f429zi)
TARGET_ARGS := -DCMAKE_TOOLCHAIN_FILE=$(CURDIR)/scripts/toolchain-arm-none-eabi.cmake \
               $(if $(ARM_TOOLCHAIN_DIR),-DARM_TOOLCHAIN_DIR=$(ARM_TOOLCHAIN_DIR)) $(PROBE_ARGS)
else
TARGET_ARGS := -DMCD_PLATFORM=$(BOARD) $(PROBE_ARGS)
endif

.PHONY: all init-host init-target test sim build flash package format format-check lint precheck clean distclean help

all: test build

# Configure once (a failed configure is removed so it is retried); afterwards the generated build reruns CMake itself when a .cmake file changes.
init-host:
	@test -f $(HOST_DIR)/CMakeCache.txt || cmake -S . -B $(HOST_DIR) -G "$(GENERATOR)" $(HOST_ARGS) \
		|| { rm -rf $(HOST_DIR); exit 1; }

init-target:
	@test -f $(TARGET_DIR)/CMakeCache.txt || cmake -S . -B $(TARGET_DIR) -G "$(GENERATOR)" $(TARGET_ARGS) \
		|| { rm -rf $(TARGET_DIR); exit 1; }

# Field update package for the microSD card (pod/docs/fw-update.md §4): this build's console.bin
# plus the pod application image (its .json manifest beside it), if present.
POD_IMAGE ?= ../../pod/fw/efinix/outflow/pod_t20_app.bin
package: build
	@tools/make_update_pkg.py -o $(TARGET_DIR)/MCDEBUG.UPD --console $(TARGET_DIR)/console.bin \
		$(if $(wildcard $(POD_IMAGE)),--pod $(POD_IMAGE))

# Build and run every module's unit tests
test: init-host
	@cmake --build $(HOST_DIR) --target unit-tests
	@ctest --test-dir $(HOST_DIR) --output-on-failure

# One module's unit tests, e.g. make test-pod_client
test-%: init-host
	@cmake --build $(HOST_DIR) --target test-$*

# Command line against a fake pod with demo data, in this terminal (no board needed)
sim: init-host
	@cmake --build $(HOST_DIR) --target pod_sim
	@$(HOST_DIR)/pod_sim

# Firmware: _build/target/{console,blinky}.elf/.bin/.hex
build: init-target
	@$(if $(strip $(PROBE_ARGS)),cmake -S . -B $(TARGET_DIR) $(PROBE_ARGS) >/dev/null &&) \
		cmake --build $(TARGET_DIR)

# Program through the Nucleo's on-board probe (J-Link OB by default, PROBE=stlink for OpenOCD):
# flash = console, flash-blinky = hello world. PROBE/JLINK_SERIAL/DISPLAY_PANEL given here (or to
# build) update the cache.
flash: init-target
	@$(if $(strip $(PROBE_ARGS)),cmake -S . -B $(TARGET_DIR) $(PROBE_ARGS) >/dev/null &&) \
		cmake --build $(TARGET_DIR) --target flash

flash-%: init-target
	@$(if $(strip $(PROBE_ARGS)),cmake -S . -B $(TARGET_DIR) $(PROBE_ARGS) >/dev/null &&) \
		cmake --build $(TARGET_DIR) --target flash-$*

format: init-host
	@cmake --build $(HOST_DIR) --target format

format-check: init-host
	@cmake --build $(HOST_DIR) --target format-check

lint: init-host
	@cmake --build $(HOST_DIR) --target lint

precheck: format-check lint test

clean:
	rm -rf _build

# also drop the fetched CMSIS sources and the Pico SDK (.deps)
distclean: clean
	rm -rf .deps

help:
	@echo "make test           build + run all unit tests (host)"
	@echo "make test-<module>  one module's unit tests, e.g. make test-pod_client"
	@echo "make sim            command line against a fake pod, in this terminal (host)"
	@echo "make build          firmware -> _build/target/{console,blinky}.elf (arm-none-eabi-gcc)"
	@echo "make flash          build and program the link bring-up image (J-Link; PROBE=stlink: openocd)"
	@echo "make flash-blinky   build and program the LED/console hello world"
	@echo "make build BOARD=weact_rp2350b   RP2350B bench port -> _build/weact_rp2350b/{console,blinky}.uf2"
	@echo "make package        microSD update file _build/target/MCDEBUG.UPD (POD_IMAGE=<app.bin>)"
	@echo "make format         clang-format in place;  make format-check  to only check"
	@echo "make lint           cppcheck"
	@echo "make precheck       format-check + lint + test"
	@echo "make clean          remove _build;  make distclean  also removes .deps (CMSIS, Pico SDK)"
	@echo "Options: GENERATOR=Ninja|\"Unix Makefiles\"  ARM_TOOLCHAIN_DIR=<bin>  SANITIZE=OFF"
