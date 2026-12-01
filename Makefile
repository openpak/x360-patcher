SDK ?= ../../tools/x360-sdk
TOOLCHAIN ?= $(HOME)/xsdk-gcc/bin/powerpc-xsdk-elf-
CC := $(TOOLCHAIN)gcc
PYTHON ?= python3
BUILD := build
export TMPDIR := $(abspath $(BUILD)/tmp)
IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list imports.txt)
OBJECTS := $(BUILD)/plugin.o $(IMPORTS:%=$(BUILD)/imports/%.o)
CFLAGS := -mcpu=cell -std=gnu17 -O2 -g -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-pic -I$(SDK)/include -MMD -MP

.PHONY: all check setup xeunshackle-autoexit
all: $(BUILD)/openpak.xex

$(BUILD)/tmp:
	@mkdir -p $@

$(OBJECTS): | $(BUILD)/tmp

$(BUILD)/plugin.o: src/plugin.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/imports.stamp: imports.txt $(SDK)/tools/gen_imports.py
	$(PYTHON) $(SDK)/tools/gen_imports.py $< $(BUILD)/imports
	@touch $@

$(BUILD)/imports/%.o: $(BUILD)/imports.stamp
	$(CC) -mcpu=cell -Wa,-mregnames -c $(BUILD)/imports/$*.S -o $@

$(BUILD)/openpak.elf: $(OBJECTS) src/plugin.ld
	$(CC) -nostdlib -static -Wl,-T,src/plugin.ld,-Map,$(BUILD)/openpak.map -o $@ $(OBJECTS)

$(BUILD)/openpak.xex: $(BUILD)/openpak.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --dll --image-base 0x91000000 --stack-size 65536

check: | $(BUILD)/tmp
	$(PYTHON) -m unittest discover -s tests -v

-include $(BUILD)/plugin.d

# Explicitly launched diagnostic title; never a DashLaunch plugin slot.
PROBE_IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list probe-imports.txt)
PROBE_OBJECTS := $(BUILD)/probe.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o)
.PHONY: probe
probe: $(BUILD)/openpak-loader.xex
$(PROBE_OBJECTS): | $(BUILD)/tmp

$(BUILD)/probe.o: src/probe.c src/plugin.c
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/probe-imports.stamp: probe-imports.txt $(SDK)/tools/gen_imports.py
	$(PYTHON) $(SDK)/tools/gen_imports.py $< $(BUILD)/probe-imports
	@touch $@

$(BUILD)/probe-imports/%.o: $(BUILD)/probe-imports.stamp
	$(CC) -mcpu=cell -Wa,-mregnames -c $(BUILD)/probe-imports/$*.S -o $@

$(BUILD)/openpak-loader.elf: $(PROBE_OBJECTS) src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-loader.map -o $@ $(PROBE_OBJECTS)

$(BUILD)/openpak-loader.xex: $(BUILD)/openpak-loader.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

-include $(BUILD)/probe.d

# Standalone setup title; edits launch.ini after the user sets action=install.
SETUP_IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list setup-imports.txt)
SETUP_OBJECTS := $(BUILD)/setup.o $(BUILD)/setup_run.o $(BUILD)/setup_core.o $(SETUP_IMPORTS:%=$(BUILD)/setup-imports/%.o)
setup: $(BUILD)/openpak-setup.xex
$(SETUP_OBJECTS): | $(BUILD)/tmp

$(BUILD)/setup.o: src/setup.c src/setup_run.h
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/setup_run.o: src/setup_run.c src/setup_run.h src/setup_core.h
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/setup_core.o: src/setup_core.c src/setup_core.h
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/setup-imports.stamp: setup-imports.txt $(SDK)/tools/gen_imports.py
	$(PYTHON) $(SDK)/tools/gen_imports.py $< $(BUILD)/setup-imports
	@touch $@

$(BUILD)/setup-imports/%.o: $(BUILD)/setup-imports.stamp
	$(CC) -mcpu=cell -Wa,-mregnames -c $(BUILD)/setup-imports/$*.S -o $@

$(BUILD)/openpak-setup.elf: $(SETUP_OBJECTS) src/setup.ld
	$(CC) -nostdlib -static -Wl,-T,src/setup.ld,-Map,$(BUILD)/openpak-setup.map -o $@ $(SETUP_OBJECTS)

$(BUILD)/openpak-setup.xex: $(BUILD)/openpak-setup.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

-include $(BUILD)/setup.d

# Auto-exiting XeUnshackle BETA v1.03 build derived from a pinned upstream copy.
# Usage: make xeunshackle-autoexit XEUNSHACKLE_ORIG=/path/to/BadUpdatePayload/default.xex
XEUNSHACKLE_DELAY_MS ?= 2000
xeunshackle-autoexit: | $(BUILD)/tmp
	@test -n "$(XEUNSHACKLE_ORIG)" || { echo "Set XEUNSHACKLE_ORIG=/path/to/XeUnshackle-v1.03/default.xex" >&2; exit 2; }
	$(PYTHON) tools/xeunshackle_patch.py build --in "$(XEUNSHACKLE_ORIG)" --out $(BUILD)/xeunshackle-autoexit.xex --delay-ms $(XEUNSHACKLE_DELAY_MS)
	$(PYTHON) tools/xeunshackle_patch.py verify $(BUILD)/xeunshackle-autoexit.xex --expect-delay-ms $(XEUNSHACKLE_DELAY_MS) --expect-skip-video
