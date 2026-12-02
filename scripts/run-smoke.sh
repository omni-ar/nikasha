#!/usr/bin/env bash
# Phase 0 smoke run: boot the pass and fail ELFs on QEMU and check that the
# exit codes come out as expected. Replaced by the Pariksha runner in Phase 1.
#
# usage: run-smoke.sh <pass.elf> <fail.elf>
set -u

PASS_ELF=$1
FAIL_ELF=$2
TIMEOUT_S=${QEMU_TIMEOUT:-10}

run_qemu() {
    # -bios none: no OpenSBI, so our code is the first thing to run, in M-mode.
    # timeout: a hung guest must turn into a failure, never a stuck CI job.
    timeout "${TIMEOUT_S}s" qemu-system-riscv32 -machine virt -nographic \
        -bios none -kernel "$1" </dev/null
}

status=0

run_qemu "$PASS_ELF"; rc=$?
if [ "$rc" -eq 0 ]; then
    echo "SMOKE PASS smoke_pass exit=0"
else
    echo "SMOKE FAIL smoke_pass expected exit=0 got exit=$rc"
    status=1
fi

# Negative control: this ELF reports failure code 1 on purpose.
run_qemu "$FAIL_ELF"; rc=$?
if [ "$rc" -eq 1 ]; then
    echo "SMOKE PASS smoke_fail (negative control) exit=1 as expected"
else
    echo "SMOKE FAIL smoke_fail (negative control) expected exit=1 got exit=$rc"
    status=1
fi

exit "$status"
