# Nikasha top-level Makefile.
# The single entry point: CI runs exactly these targets, so "green in CI"
# and "green on my machine" mean the same thing.

SHELL         := /bin/bash
.DEFAULT_GOAL := help

PLATFORM ?= qemu
PLATFORMS := qemu model rtl ibex
BUILD    := build
VENV     := .venv
PY       := $(VENV)/bin/python
RUNNER   := pariksha/runner/nikasha_run.py

# ---- RISC-V cross toolchain --------------------------------------------------
CROSS    := riscv64-unknown-elf-
RV_CC    := $(CROSS)gcc
RV_OBJDUMP := $(CROSS)objdump
# rv32imac = base integer ISA + multiply/divide + atomics + compressed.
# zicsr must be named explicitly: newer ISA specs split CSR instructions out
# of the base ISA, and GCC 12+ follows that. ilp32 = int/long/pointer are 32-bit.
RV_ARCH  := -march=rv32imac_zicsr -mabi=ilp32
# -ffreestanding: no hosted libc assumptions (GCC still supplies stdint.h etc).
# -mcmodel=medany: PC-relative addressing, so code at 0x8000_0000 links cleanly.
RV_CFLAGS := $(RV_ARCH) -mcmodel=medany -ffreestanding -std=gnu11 -O2 -g \
             -Wall -Wextra -Werror -Imula/include -Isetu/include -Ipariksha -Ivahini/include
# --no-warn-rwx-segments: one RAM region holds code and data, so a single
# RWX segment is expected on bare metal (there is no loader to enforce W^X).
RV_LDFLAGS := $(RV_ARCH) -nostdlib -nostartfiles -T mula/link.ld -Wl,--no-warn-rwx-segments

# ---- QEMU platform image -----------------------------------------------------
# NEGATIVE_CONTROL=1 builds a separate image that includes a test designed
# to fail, proving the whole chain turns a failure into a red run.
QEMU_DIR := $(BUILD)/qemu$(if $(NEGATIVE_CONTROL),-negative)
QEMU_ELF := $(QEMU_DIR)/nikasha.elf

MULA_SRCS := mula/start.S mula/trap_entry.S mula/trap.c mula/exit.c mula/libc_min.c \
             mula/uart_ns16550.c mula/clint.c mula/plic.c mula/mmu_sv32.c
PARIKSHA_SRCS := pariksha/pariksha.c pariksha/pk_printf.c pariksha/pariksha_main.c
SETU_QEMU_SRCS := setu/qemu/setu_qemu.c
# The DMA tests are built into the QEMU image too: it has no CAP_DMA, so
# they report SKIP with the reason, which is what the capability matrix shows.
TESTS_DMA := $(sort $(wildcard tests/dma/*.c))
TESTS_QEMU := $(sort $(wildcard tests/platform/*.c)) $(TESTS_DMA) \
              $(if $(NEGATIVE_CONTROL),tests/pariksha/negative_control.c)

QEMU_SRCS := $(MULA_SRCS) mula/board_virt.c $(SETU_QEMU_SRCS) $(PARIKSHA_SRCS) $(TESTS_QEMU)
QEMU_OBJS := $(patsubst %,$(QEMU_DIR)/obj/%.o,$(QEMU_SRCS))

# ---- host platforms: model and rtl -------------------------------------------
HOST_CC     := gcc
HOST_CFLAGS := -std=gnu11 -O2 -g -Wall -Wextra -Werror \
               -Isetu/include -Ipariksha -Ivahini/include -Ipratibimba

# Pratibimba, built two ways from one source: a static library for the
# model platform and a shared library for the cocotb scoreboard (ctypes).
PRAT_DIR := $(BUILD)/pratibimba
PRAT_A   := $(PRAT_DIR)/libpratibimba.a
PRAT_SO  := $(PRAT_DIR)/libpratibimba.so

MODEL_DIR  := $(BUILD)/model
MODEL_BIN  := $(MODEL_DIR)/nikasha_model
MODEL_SRCS := $(TESTS_DMA) $(PARIKSHA_SRCS) setu/model/setu_model.c
MODEL_OBJS := $(patsubst %,$(MODEL_DIR)/obj/%.o,$(MODEL_SRCS))

# rtl: the same C test objects, linked into a Verilator-built executable
# whose Setu implementation (harness/verilator) drives the Vahini RTL.
# RTL_MUTANT=NAME builds a separate executable with NIKASHA_MUT_NAME defined.
RTL_DIR    := $(BUILD)/rtl$(if $(RTL_MUTANT),-mut-$(RTL_MUTANT))
RTL_DEFS   := $(if $(RTL_MUTANT),-DNIKASHA_MUT_$(RTL_MUTANT))
RTL_BIN    := $(RTL_DIR)/obj/nikasha_rtl
RTL_CSRCS  := $(TESTS_DMA) $(PARIKSHA_SRCS)
RTL_COBJS  := $(patsubst %,$(RTL_DIR)/c/%.o,$(RTL_CSRCS))
HARNESS    := harness/verilator/setu_rtl.cpp
HARNESS_H  := harness/verilator/mem_model.h

# ---- ibex: the same tests as firmware on the lowRISC Ibex RTL core (Phase 4) ---
# Ibex is RV32IMC (no A extension) without PMP, and only has vectored mtvec.
IBEX_DIR    := $(BUILD)/ibex
# Firmware goes in its own directory so NEGATIVE_CONTROL=1 can build a second
# image; the simulator itself is shared.
IBEX_FWDIR  := $(BUILD)/ibex$(if $(NEGATIVE_CONTROL),-negative)/fw
IBEX_ARCH   := -march=rv32imc_zicsr -mabi=ilp32
IBEX_CFLAGS := $(IBEX_ARCH) -mcmodel=medany -ffreestanding -std=gnu11 -O2 -g                -Wall -Wextra -Werror -Imula/include -Isetu/include -Ipariksha -Ivahini/include                -DMULA_BOARD_IBEX -DMULA_NO_PMP -DMULA_MTVEC_VECTORED                $(if $(NEGATIVE_CONTROL),-DPARIKSHA_NEGATIVE_CONTROL)
IBEX_LDFLAGS := $(IBEX_ARCH) -nostdlib -nostartfiles -T harness/ibex/link_ibex.ld                 -Wl,--no-warn-rwx-segments
IBEX_FW_SRCS := $(MULA_SRCS) mula/board_ibex.c mula/vectors_ibex.S setu/ibex/setu_ibex.c                 $(PARIKSHA_SRCS) $(sort $(wildcard tests/platform/*.c)) $(TESTS_DMA)                 $(if $(NEGATIVE_CONTROL),tests/pariksha/negative_control.c)
IBEX_FW_OBJS := $(patsubst %,$(IBEX_FWDIR)/%.o,$(IBEX_FW_SRCS))
IBEX_ELF    := $(IBEX_FWDIR)/nikasha_ibex.elf
IBEX_HEX    := $(IBEX_FWDIR)/nikasha_ibex.hex
IBEX_SIM    := $(IBEX_DIR)/obj/nikasha_ibex_sim
IBEX_FLIST  := $(IBEX_DIR)/ibex_top.f
IBEX_TOP    := harness/ibex/rtl/nikasha_ibex_system.sv
IBEX_MAIN   := harness/ibex/ibex_main.cpp

# ---- sources for lint --------------------------------------------------------
SH_SRCS  := $(wildcard scripts/*.sh)
PY_SRCS  := $(shell find . -name '*.py' -not -path './.venv/*' -not -path './build/*' -not -path './third_party/*' 2>/dev/null)
RTL_SRCS := $(wildcard vahini/rtl/*.v)

.PHONY: help venv check-env lint test test-qemu test-model test-rtl test-negative \
        test-runner mutants-mula pratibimba sakshi regress regress-ci mutants-rtl test-ibex test-ibex-negative clean

help:
	@echo "Nikasha targets:"
	@echo "  make venv                    create .venv and install requirements.txt"
	@echo "  make check-env               verify pinned tool versions"
	@echo "  make lint                    shell, Python and RTL lint"
	@echo "  make test PLATFORM=qemu      run tests on a platform ($(PLATFORMS))"
	@echo "  make test-negative           negative control: a planted failure must turn the run red"
	@echo "  make test-runner             unit tests for the host runner"
	@echo "  make mutants-mula            planted bugs in Mula must each fail the qemu tests"
	@echo "  make sakshi [SEED=n|SEEDS=a-b] constrained-random regression (cocotb, Icarus)"
	@echo "  make regress                 200 seeds, coverage plan must close"
	@echo "  make regress-ci              24 seeds (CI)"
	@echo "  make mutants-rtl             the 7 planted RTL bugs must each be caught"
	@echo "  make test PLATFORM=ibex      the same tests as firmware on the Ibex RTL core"
	@echo "  make test-ibex-negative      negative control on Ibex"
	@echo "  make clean                   remove build/"

# ---- Python venv -------------------------------------------------------------
# A stamp file, not .venv/bin/python, marks the install: that path is a
# symlink to the system python, and touching it would touch the system file.
venv: $(VENV)/.installed
$(VENV)/.installed: requirements.txt
	python3 -m venv $(VENV)
	$(PY) -m pip install -q --upgrade pip
	$(PY) -m pip install -q -r requirements.txt
	touch $@

check-env:
	@bash scripts/check-env.sh

# ---- lint --------------------------------------------------------------------
lint:
	@echo "lint: shell"
	@for f in $(SH_SRCS); do bash -n "$$f" || exit 1; done
	@if command -v shellcheck >/dev/null; then shellcheck $(SH_SRCS) && echo "  shellcheck ok"; \
	 else echo "  shellcheck not installed: skipped (CI runs it)"; fi
	@echo "lint: python"
	@if [ -n "$(PY_SRCS)" ]; then $(PY) -m py_compile $(PY_SRCS) && echo "  ok"; \
	 else echo "  no Python sources yet"; fi
	@echo "lint: rtl"
	@verilator --lint-only -Wall --top-module vahini $(RTL_SRCS) && echo "  verilator -Wall clean"

# ---- tests -------------------------------------------------------------------
test:
	@case " $(PLATFORMS) " in *" $(PLATFORM) "*) ;; \
	 *) echo "unknown PLATFORM=$(PLATFORM); choose one of: $(PLATFORMS)"; exit 2;; esac
	@$(MAKE) --no-print-directory test-$(PLATFORM)

QEMU_TIMEOUT ?= 60

test-qemu: $(QEMU_ELF)
	$(PY) $(RUNNER) --platform qemu --image $< --timeout $(QEMU_TIMEOUT) \
	    --junit $(QEMU_DIR)/junit.xml --log $(QEMU_DIR)/console.log

# The negative-control image must fail, and only because of the planted test.
test-negative:
	@$(MAKE) --no-print-directory NEGATIVE_CONTROL=1 $(BUILD)/qemu-negative/nikasha.elf
	$(PY) $(RUNNER) --platform qemu --image $(BUILD)/qemu-negative/nikasha.elf --timeout 60 \
	    --expect-fail negative_control --log $(BUILD)/qemu-negative/console.log

test-runner:
	$(PY) -m pytest -q pariksha/runner

# Planted bugs in Mula: every one must make `make test PLATFORM=qemu` fail.
mutants-mula:
	$(PY) scripts/run_mula_mutants.py

# ---- Sakshi: constrained-random cocotb regression (Icarus) ---------------------
SAKSHI_JOBS  ?= $(shell nproc)
SEEDS        ?= 1-5
MUTANT_SEEDS ?= 1-200

# Any seed range, or one seed exactly: make sakshi SEED=17
sakshi: $(PRAT_SO)
	$(PY) sakshi/run_sakshi.py $(if $(SEED),--seed $(SEED),--seeds $(SEEDS)) --jobs $(SAKSHI_JOBS)

# Full regression: 200 seeds, and every coverage-plan bin must be hit.
regress: $(PRAT_SO)
	$(PY) sakshi/run_sakshi.py --seeds 1-200 --jobs $(SAKSHI_JOBS) --require-coverage \
	    --report $(BUILD)/sakshi/regress.md

# Smaller seed set for CI on every push.
regress-ci: $(PRAT_SO)
	$(PY) sakshi/run_sakshi.py --seeds 1-24 --jobs $(SAKSHI_JOBS) --report $(BUILD)/sakshi/regress-ci.md

# The 7 planted RTL bugs: each must be caught by Sakshi (and the table
# also lists which directed rtl tests catch it).
mutants-rtl: $(PRAT_SO)
	$(PY) scripts/run_rtl_mutants.py --seeds $(MUTANT_SEEDS) --jobs $(SAKSHI_JOBS)

test-model: $(MODEL_BIN)
	$(PY) $(RUNNER) --platform model --image $< --timeout 120 \
	    --junit $(MODEL_DIR)/junit.xml --log $(MODEL_DIR)/console.log

test-rtl: $(RTL_BIN)
	$(PY) $(RUNNER) --platform rtl --image $< --timeout 300 \
	    --junit $(RTL_DIR)/junit.xml --log $(RTL_DIR)/console.log

# ---- host builds ---------------------------------------------------------------
$(PRAT_A): pratibimba/pratibimba.c pratibimba/pratibimba.h vahini/include/vahini_regs.h
	@mkdir -p $(PRAT_DIR)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $(PRAT_DIR)/pratibimba.o
	ar rcs $@ $(PRAT_DIR)/pratibimba.o

$(PRAT_SO): pratibimba/pratibimba.c pratibimba/pratibimba.h vahini/include/vahini_regs.h
	@mkdir -p $(PRAT_DIR)
	$(HOST_CC) $(HOST_CFLAGS) -fPIC -shared $< -o $@

pratibimba: $(PRAT_A) $(PRAT_SO)

$(MODEL_DIR)/obj/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -MMD -MP -c $< -o $@

$(MODEL_BIN): $(MODEL_OBJS) $(PRAT_A)
	$(HOST_CC) $(MODEL_OBJS) $(PRAT_A) -o $@

$(RTL_DIR)/c/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -MMD -MP -c $< -o $@

# Test objects are passed to the linker as objects, not an archive: nothing
# references a test by name, so an archive member would be dropped and its
# TEST() registration with it.
$(RTL_BIN): $(RTL_SRCS) $(HARNESS) $(HARNESS_H) $(RTL_COBJS) setu/include/setu.h
	verilator --cc --exe --build -j 0 --top-module vahini --trace $(RTL_DEFS) \
	    -Mdir $(RTL_DIR)/obj -o nikasha_rtl \
	    -CFLAGS "-std=c++17 -O2 -I$(CURDIR)/setu/include" \
	    -LDFLAGS "$(abspath $(RTL_COBJS))" \
	    $(RTL_SRCS) $(abspath $(HARNESS)) > $(RTL_DIR)/verilator_build.log 2>&1 \
	    || { tail -30 $(RTL_DIR)/verilator_build.log; exit 1; }

-include $(MODEL_OBJS:.o=.d) $(RTL_COBJS:.o=.d)

# ---- ibex build -----------------------------------------------------------------
test-ibex: $(IBEX_SIM) $(IBEX_HEX)
	$(PY) $(RUNNER) --platform ibex --image $(IBEX_SIM) --arg +RAMHEX=$(IBEX_HEX) --timeout 600 	    --junit $(IBEX_DIR)/junit.xml --log $(IBEX_DIR)/console.log

# Negative control on Ibex: the failure must travel firmware -> finisher ->
# simulator exit code -> runner, exactly as on QEMU.
test-ibex-negative: $(IBEX_SIM)
	@$(MAKE) --no-print-directory NEGATIVE_CONTROL=1 $(BUILD)/ibex-negative/fw/nikasha_ibex.hex
	$(PY) $(RUNNER) --platform ibex --image $(IBEX_SIM) 	    --arg +RAMHEX=$(BUILD)/ibex-negative/fw/nikasha_ibex.hex --timeout 600 	    --expect-fail negative_control --log $(BUILD)/ibex-negative/console.log

# Ibex's file list comes from FuseSoC, run over the pinned submodule.
$(IBEX_FLIST): third_party/ibex/ibex_top.core scripts/ibex-filelist.sh
	@mkdir -p $(IBEX_DIR)
	bash scripts/ibex-filelist.sh $@

$(IBEX_SIM): $(IBEX_FLIST) $(IBEX_TOP) $(IBEX_MAIN) $(RTL_SRCS)
	verilator --cc --exe --build -j 0 --top-module nikasha_ibex_system --unroll-count 72 -Wno-fatal 	    -Mdir $(IBEX_DIR)/obj -o nikasha_ibex_sim -CFLAGS "-std=c++17 -O2" 	    -f $(IBEX_FLIST) $(IBEX_TOP) $(RTL_SRCS) $(abspath $(IBEX_MAIN)) 	    > $(IBEX_DIR)/verilator_build.log 2>&1 || { tail -30 $(IBEX_DIR)/verilator_build.log; exit 1; }

$(IBEX_FWDIR)/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(RV_CC) $(IBEX_CFLAGS) -MMD -MP -c $< -o $@

$(IBEX_FWDIR)/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(RV_CC) $(IBEX_CFLAGS) -MMD -MP -c $< -o $@

$(IBEX_ELF): $(IBEX_FW_OBJS) harness/ibex/link_ibex.ld
	$(RV_CC) $(IBEX_LDFLAGS) -Wl,-Map=$(IBEX_FWDIR)/nikasha_ibex.map $(IBEX_FW_OBJS) -lgcc -o $@
	$(RV_OBJDUMP) -d -S $@ > $(IBEX_FWDIR)/nikasha_ibex.lst

$(IBEX_HEX): $(IBEX_ELF) scripts/elf2hex.py
	$(CROSS)objcopy -O binary $< $(IBEX_FWDIR)/nikasha_ibex.bin
	$(PY) scripts/elf2hex.py $(IBEX_FWDIR)/nikasha_ibex.bin $@

-include $(IBEX_FW_OBJS:.o=.d)

$(QEMU_ELF): $(QEMU_OBJS) mula/link.ld
	$(RV_CC) $(RV_LDFLAGS) -Wl,-Map=$(QEMU_DIR)/nikasha.map $(QEMU_OBJS) -lgcc -o $@
	$(RV_OBJDUMP) -d -S $@ > $(QEMU_DIR)/nikasha.lst

$(QEMU_DIR)/obj/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(RV_CC) $(RV_CFLAGS) $(if $(NEGATIVE_CONTROL),-DPARIKSHA_NEGATIVE_CONTROL) -MMD -MP -c $< -o $@

$(QEMU_DIR)/obj/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(RV_CC) $(RV_CFLAGS) -MMD -MP -c $< -o $@

-include $(QEMU_OBJS:.o=.d)

clean:
	rm -rf $(BUILD)
