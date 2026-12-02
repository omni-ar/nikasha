# Nikasha top-level Makefile.
# The single entry point: CI runs exactly these targets, so "green in CI"
# and "green on my machine" mean the same thing.

SHELL         := /bin/bash
.DEFAULT_GOAL := help

PLATFORM ?= qemu
PLATFORMS := qemu model rtl
BUILD    := build
VENV     := .venv
PY       := $(VENV)/bin/python

# ---- RISC-V cross toolchain --------------------------------------------------
CROSS    := riscv64-unknown-elf-
RV_CC    := $(CROSS)gcc
# rv32imac = base integer ISA + multiply/divide + atomics + compressed.
# zicsr must be named explicitly: newer ISA specs split CSR instructions out
# of the base ISA, and GCC 12+ follows that. ilp32 = int/long/pointer are 32-bit.
RV_ARCH  := -march=rv32imac_zicsr -mabi=ilp32
# Bare metal: no libc and no host startup files; we provide _start ourselves.
RV_FLAGS := $(RV_ARCH) -nostdlib -nostartfiles -ffreestanding -g -Wall -Wextra -Werror
# Phase 0 only: no linker script yet, so put .text at the start of QEMU virt RAM.
SMOKE_LDFLAGS := -Wl,-Ttext=0x80000000 -Wl,-e,_start

# ---- sources for lint --------------------------------------------------------
SH_SRCS  := $(wildcard scripts/*.sh)
PY_SRCS  := $(shell find . -name '*.py' -not -path './.venv/*' -not -path './build/*' 2>/dev/null)
RTL_SRCS := $(wildcard vahini/rtl/*.v)

.PHONY: help venv check-env lint test test-qemu test-model test-rtl clean

help:
	@echo "Nikasha targets:"
	@echo "  make venv                 create .venv and install requirements.txt"
	@echo "  make check-env            verify pinned tool versions"
	@echo "  make lint                 shell, Python and RTL lint"
	@echo "  make test PLATFORM=qemu   run tests on a platform ($(PLATFORMS))"
	@echo "  make clean                remove build/"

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
	@if [ -n "$(RTL_SRCS)" ]; then verilator --lint-only -Wall $(RTL_SRCS) && echo "  ok"; \
	 else echo "  no RTL yet (Vahini arrives in Phase 2)"; fi

# ---- tests -------------------------------------------------------------------
test:
	@case " $(PLATFORMS) " in *" $(PLATFORM) "*) ;; \
	 *) echo "unknown PLATFORM=$(PLATFORM); choose one of: $(PLATFORMS)"; exit 2;; esac
	@$(MAKE) --no-print-directory test-$(PLATFORM)

# Phase 0: toolchain smoke test plus its negative control.
test-qemu: $(BUILD)/smoke/smoke_pass.elf $(BUILD)/smoke/smoke_fail.elf
	@bash scripts/run-smoke.sh $^

test-model test-rtl:
	@echo "PLATFORM=$(PLATFORM) is not implemented yet (Phase 2)"; exit 1

$(BUILD)/smoke:
	mkdir -p $@

$(BUILD)/smoke/smoke_pass.elf: tests/smoke/smoke.S | $(BUILD)/smoke
	$(RV_CC) $(RV_FLAGS) $(SMOKE_LDFLAGS) $< -o $@

$(BUILD)/smoke/smoke_fail.elf: tests/smoke/smoke.S | $(BUILD)/smoke
	$(RV_CC) $(RV_FLAGS) $(SMOKE_LDFLAGS) -DSMOKE_FAIL $< -o $@

clean:
	rm -rf $(BUILD)
