SDK ?= ../../tools/x360-sdk
TOOLCHAIN ?= $(HOME)/xsdk-gcc/bin/powerpc-xsdk-elf-
CC := $(TOOLCHAIN)gcc
PYTHON ?= python3
# Resident system-DLL band, clear of the 17559 module map; checked after every DLL build.
DLL_BASE := 0x91D00000
DLL_PACK = $(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --dll --image-base $(DLL_BASE) --stack-size 65536
DLL_CHECK = $(PYTHON) tools/x360_layout.py check $@ --expect-base $(DLL_BASE)
BUILD := build
export TMPDIR := $(abspath $(BUILD)/tmp)
IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list imports.txt)
PROBE_IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list probe-imports.txt)
OBJECTS := $(BUILD)/plugin.o $(IMPORTS:%=$(BUILD)/imports/%.o)
CFLAGS := -mcpu=cell -std=gnu17 -O2 -g -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-pic -I$(SDK)/include -DOPENPAK_DLL_BASE=$(DLL_BASE)u -MMD -MP

.PHONY: all check setup
all: $(BUILD)/openpak.xex

.PHONY: smoke
smoke: $(BUILD)/openpak-smoke.xex

.PHONY: worker-smoke
worker-smoke: $(BUILD)/openpak-worker-smoke.xex

# V20 is an explicit experiment; default and V19 outputs retain their packaging.
.PHONY: transition-control
transition-control: $(BUILD)/openpak-transition-worker.xex $(BUILD)/openpak-transition-loader.xex

.PHONY: inspect-control
inspect-control: $(BUILD)/openpak-inspect.xex

$(BUILD)/inspect_probe.o: src/inspect_probe.c src/plugin.c src/worker_status.h | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/openpak-inspect.elf: $(BUILD)/inspect_probe.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o) src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-inspect.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-inspect.xex: $(BUILD)/openpak-inspect.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

$(BUILD)/transition_worker.o: src/worker_smoke.c src/worker_status.h | $(BUILD)/tmp
	$(CC) $(CFLAGS) -DOPENPAK_TRANSITION_CONTROL -c $< -o $@

$(BUILD)/openpak-transition-worker.elf: $(BUILD)/transition_worker.o $(BUILD)/imports/ExCreateThread.o $(BUILD)/imports/ExTerminateThread.o $(BUILD)/imports/NtClose.o $(BUILD)/imports/NtCreateFile.o $(BUILD)/imports/NtWriteFile.o $(BUILD)/imports/KeDelayExecutionThread.o $(BUILD)/imports/KeGetCurrentProcessType.o $(BUILD)/imports/NtQueryVirtualMemory.o src/plugin.ld
	$(CC) -nostdlib -static -Wl,--defsym=OPENPAK_DLL_BASE=$(DLL_BASE),-T,src/plugin.ld,-Map,$(BUILD)/openpak-transition-worker.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-transition-worker.xex: $(BUILD)/openpak-transition-worker.elf $(SDK)/tools/elf2xex.py tools/x360_layout.py
	$(DLL_PACK) --omit-dll-system-flags
	$(DLL_CHECK)

$(BUILD)/transition_probe.o: src/transition_probe.c src/plugin.c src/worker_status.h | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/openpak-transition-loader.elf: $(BUILD)/transition_probe.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o) src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-transition-loader.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-transition-loader.xex: $(BUILD)/openpak-transition-loader.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

$(BUILD)/openpak-worker-smoke.elf: $(BUILD)/imports/KeGetCurrentProcessType.o
$(BUILD)/openpak-worker-smoke.elf: $(BUILD)/imports/NtQueryVirtualMemory.o

$(BUILD)/worker_smoke.o: src/worker_smoke.c src/worker_status.h | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/openpak-worker-smoke.elf: $(BUILD)/worker_smoke.o $(BUILD)/imports/ExCreateThread.o $(BUILD)/imports/ExTerminateThread.o $(BUILD)/imports/NtClose.o $(BUILD)/imports/NtCreateFile.o $(BUILD)/imports/NtWriteFile.o $(BUILD)/imports/XamGetCurrentTitleId.o $(BUILD)/imports/KeDelayExecutionThread.o src/plugin.ld
	$(CC) -nostdlib -static -Wl,--defsym=OPENPAK_DLL_BASE=$(DLL_BASE),-T,src/plugin.ld,-Map,$(BUILD)/openpak-worker-smoke.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-worker-smoke.xex: $(BUILD)/openpak-worker-smoke.elf $(SDK)/tools/elf2xex.py tools/x360_layout.py
	$(DLL_PACK)
	$(DLL_CHECK)

$(BUILD)/smoke.o: src/smoke.c | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/openpak-smoke.elf: $(BUILD)/smoke.o src/plugin.ld
	$(CC) -nostdlib -static -Wl,--defsym=OPENPAK_DLL_BASE=$(DLL_BASE),-T,src/plugin.ld,-Map,$(BUILD)/openpak-smoke.map -o $@ $<

$(BUILD)/openpak-smoke.xex: $(BUILD)/openpak-smoke.elf $(SDK)/tools/elf2xex.py tools/x360_layout.py
	$(DLL_PACK)
	$(DLL_CHECK)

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
	$(CC) -nostdlib -static -Wl,--defsym=OPENPAK_DLL_BASE=$(DLL_BASE),-T,src/plugin.ld,-Map,$(BUILD)/openpak.map -o $@ $(OBJECTS)

$(BUILD)/openpak.xex: $(BUILD)/openpak.elf $(SDK)/tools/elf2xex.py tools/x360_layout.py
	$(DLL_PACK)
	$(DLL_CHECK)

check: | $(BUILD)/tmp
	$(PYTHON) -m unittest discover -s tests -v

-include $(BUILD)/plugin.d

# Explicitly launched diagnostic title; never a DashLaunch plugin slot.
PROBE_OBJECTS := $(BUILD)/probe.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o)
.PHONY: probe
probe: $(BUILD)/openpak-loader.xex
$(PROBE_OBJECTS): | $(BUILD)/tmp

$(BUILD)/probe.o: src/probe.c src/plugin.c src/worker_status.h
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

# Manually launched enrol-request title (src/enroll.c); not a plugin.
ENROLL_IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list enroll-imports.txt)
.PHONY: enroll
enroll: $(BUILD)/openpak-enroll.xex

$(BUILD)/enroll.o: src/enroll.c | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/enroll-imports.stamp: enroll-imports.txt $(SDK)/tools/gen_imports.py
	$(PYTHON) $(SDK)/tools/gen_imports.py $< $(BUILD)/enroll-imports
	@touch $@

$(BUILD)/enroll-imports/%.o: $(BUILD)/enroll-imports.stamp
	$(CC) -mcpu=cell -Wa,-mregnames -c $(BUILD)/enroll-imports/$*.S -o $@

$(BUILD)/openpak-enroll.elf: $(BUILD)/enroll.o $(ENROLL_IMPORTS:%=$(BUILD)/enroll-imports/%.o) src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-enroll.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-enroll.xex: $(BUILD)/openpak-enroll.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

-include $(BUILD)/enroll.d

# Track command-line base overrides as well as Makefile edits. Preserve the
# stamp's timestamp on no-op builds; changing the base rebuilds both sides of
# the fixed mailbox contract before relinking/repacking.
.PHONY: FORCE_BASE
FORCE_BASE:
$(BUILD)/dll-base.config: FORCE_BASE | $(BUILD)/tmp
	@$(PYTHON) -c 'from pathlib import Path; p=Path("$@"); v="$(DLL_BASE)\n"; p.write_text(v) if not p.exists() or p.read_text()!=v else None'

$(BUILD)/plugin.o $(BUILD)/worker_smoke.o $(BUILD)/transition_worker.o $(BUILD)/smoke.o $(BUILD)/probe.o $(BUILD)/transition_probe.o $(BUILD)/inspect_probe.o: $(BUILD)/dll-base.config Makefile

$(BUILD)/openpak.xex $(BUILD)/openpak-worker-smoke.xex $(BUILD)/openpak-transition-worker.xex $(BUILD)/openpak-smoke.xex: tools/pins/x360-17559-modules.json

.DELETE_ON_ERROR:

# Read-only firmware import capture; never loads a resident DLL.
.PHONY: signin-preflight
signin-preflight: $(BUILD)/openpak-signin-preflight.xex

$(BUILD)/signin_preflight.o: src/signin_preflight.c src/plugin.c src/signin_thunk.h Makefile | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/signin-imports.stamp: signin-imports.txt $(SDK)/tools/gen_imports.py
	$(PYTHON) $(SDK)/tools/gen_imports.py $< $(BUILD)/signin-imports
	@touch $@

$(BUILD)/signin-imports/%.o: $(BUILD)/signin-imports.stamp
	$(CC) -mcpu=cell -Wa,-mregnames -c $(BUILD)/signin-imports/$*.S -o $@

$(BUILD)/openpak-signin-preflight.elf: $(BUILD)/signin_preflight.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o) $(BUILD)/signin-imports/XexGetProcedureAddress.o src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-signin-preflight.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-signin-preflight.xex: $(BUILD)/openpak-signin-preflight.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

-include $(BUILD)/signin_preflight.d

.PHONY: signin-selftest
signin-selftest: $(BUILD)/openpak-signin-selftest.xex
SELFTEST_IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list selftest-imports.txt)

$(BUILD)/signin_hooks.o: src/signin_hooks.c src/signin_hooks.h Makefile | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/signin_selftest.o: src/signin_selftest.c src/plugin.c src/signin_hooks.h $(BUILD)/signin-public.h Makefile | $(BUILD)/tmp
	$(CC) $(CFLAGS) -I$(BUILD) -Isrc -c $< -o $@

$(BUILD)/selftest-imports.stamp: selftest-imports.txt $(SDK)/tools/gen_imports.py
	$(PYTHON) $(SDK)/tools/gen_imports.py $< $(BUILD)/selftest-imports
	@touch $@

$(BUILD)/selftest-imports/%.o: $(BUILD)/selftest-imports.stamp
	$(CC) -mcpu=cell -Wa,-mregnames -c $(BUILD)/selftest-imports/$*.S -o $@

$(BUILD)/openpak-signin-selftest.elf: $(BUILD)/signin_selftest.o $(BUILD)/signin_hooks.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o) $(SELFTEST_IMPORTS:%=$(BUILD)/selftest-imports/%.o) src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-signin-selftest.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-signin-selftest.xex: $(BUILD)/openpak-signin-selftest.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

-include $(BUILD)/signin_hooks.d $(BUILD)/signin_selftest.d

.PHONY: signin-resident
signin-resident: $(BUILD)/openpak-signin-resident.xex $(BUILD)/openpak-signin-resident-loader.xex

$(BUILD)/signin_resident.o: src/signin_resident.c src/signin_resident_patch.h src/signin_dns.h src/signin_dns_config.h src/signin_publication.h src/signin_patch.h src/signin_selftest.c src/signin_resident.h src/signin_hooks.h $(BUILD)/signin-public.h $(BUILD)/dll-base.config Makefile | $(BUILD)/tmp
	$(CC) $(CFLAGS) -I$(BUILD) -Isrc -c $< -o $@

$(BUILD)/signin_resident_loader.o: src/signin_resident_loader.c src/plugin.c src/signin_resident.h $(BUILD)/dll-base.config Makefile | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/openpak-signin-resident.elf: $(BUILD)/signin_resident.o $(BUILD)/signin_hooks.o $(BUILD)/patch-test-imports/KeSweepIcacheRange.o $(BUILD)/patch-test-imports/KeIpiGenericCall.o $(BUILD)/patch-test-imports/XexGetProcedureAddress.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o) $(SELFTEST_IMPORTS:%=$(BUILD)/selftest-imports/%.o) src/plugin.ld
	$(CC) -nostdlib -static -Wl,--defsym=OPENPAK_DLL_BASE=$(DLL_BASE),-T,src/plugin.ld,-Map,$(BUILD)/openpak-signin-resident.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-signin-resident.xex: $(BUILD)/openpak-signin-resident.elf $(SDK)/tools/elf2xex.py tools/x360_layout.py tools/pins/x360-17559-modules.json
	$(DLL_PACK) --omit-dll-system-flags
	$(DLL_CHECK)

$(BUILD)/openpak-signin-resident-loader.elf: $(BUILD)/signin_resident_loader.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o) src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-signin-resident-loader.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-signin-resident-loader.xex: $(BUILD)/openpak-signin-resident-loader.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

-include $(BUILD)/signin_resident.d $(BUILD)/signin_resident_loader.d

.PHONY: signin-patch-test
signin-patch-test: $(BUILD)/openpak-signin-patch-test.xex
PATCH_TEST_IMPORTS := $(shell $(PYTHON) $(SDK)/tools/gen_imports.py --list patch-test-imports.txt)

$(BUILD)/signin_patch_test.o: src/signin_patch_test.c src/plugin.c src/signin_patch.h Makefile | $(BUILD)/tmp
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/signin_patch_probe.o: src/signin_patch_probe.S | $(BUILD)/tmp
	$(CC) -mcpu=cell -Wa,-mregnames -c $< -o $@

$(BUILD)/patch-test-imports.stamp: patch-test-imports.txt $(SDK)/tools/gen_imports.py
	$(PYTHON) $(SDK)/tools/gen_imports.py $< $(BUILD)/patch-test-imports
	@touch $@

$(BUILD)/patch-test-imports/%.o: $(BUILD)/patch-test-imports.stamp
	$(CC) -mcpu=cell -Wa,-mregnames -c $(BUILD)/patch-test-imports/$*.S -o $@

$(BUILD)/openpak-signin-patch-test.elf: $(BUILD)/signin_patch_test.o $(BUILD)/signin_patch_probe.o $(PROBE_IMPORTS:%=$(BUILD)/probe-imports/%.o) $(PATCH_TEST_IMPORTS:%=$(BUILD)/patch-test-imports/%.o) src/probe.ld
	$(CC) -nostdlib -static -Wl,-T,src/probe.ld,-Map,$(BUILD)/openpak-signin-patch-test.map -o $@ $(filter %.o,$^)

$(BUILD)/openpak-signin-patch-test.xex: $(BUILD)/openpak-signin-patch-test.elf $(SDK)/tools/elf2xex.py
	$(PYTHON) $(SDK)/tools/elf2xex.py $< $@ --stack-size 65536

-include $(BUILD)/signin_patch_test.d
