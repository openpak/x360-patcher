SDK ?= ../../tools/x360-sdk
TOOLCHAIN ?= $(HOME)/xsdk-gcc/bin/powerpc-xsdk-elf-
CC := $(TOOLCHAIN)gcc
PYTHON ?= python3
BUILD := build
export TMPDIR := $(abspath $(BUILD)/tmp)
IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list imports.txt)
OBJECTS := $(BUILD)/plugin.o $(IMPORTS:%=$(BUILD)/imports/%.o)
CFLAGS := -mcpu=cell -std=gnu17 -O2 -g -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-pic -I$(SDK)/include -MMD -MP

.PHONY: all check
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
