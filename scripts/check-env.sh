#!/usr/bin/env bash
# Verify the toolchain matches the versions pinned in docs/ENVIRONMENT.md.
#
# Versions are checked exactly, not as minimums: a result in docs/RESULTS.md
# is only reproducible with the tools that produced it. If you deliberately
# move to a new version, update the pin here and in docs/ENVIRONMENT.md in
# the same commit.
set -u

cd "$(dirname "$0")/.." || exit 1

# ---- pins (keep in sync with docs/ENVIRONMENT.md) ---------------------------
PIN_RV_GCC="13.2.0"
PIN_QEMU="8.2.2"
PIN_VERILATOR="5.020"
PIN_IVERILOG="12.0"
MIN_PYTHON_MINOR=10          # Python 3.10 or newer
VENV=.venv
RV_MARCH="rv32imac_zicsr"
RV_MABI="ilp32"
# -----------------------------------------------------------------------------

fails=0
ok()   { printf '  ok    %-26s %s\n' "$1" "$2"; }
bad()  { printf '  FAIL  %-26s %s\n' "$1" "$2"; fails=$((fails + 1)); }

need() {  # need <name> <expected> <actual>
    if [ "$3" = "$2" ]; then ok "$1" "$3"; else bad "$1" "expected $2, found ${3:-nothing}"; fi
}

have() { command -v "$1" >/dev/null 2>&1; }

echo "Tools:"
if have riscv64-unknown-elf-gcc; then
    need riscv64-unknown-elf-gcc "$PIN_RV_GCC" "$(riscv64-unknown-elf-gcc -dumpversion)"
else
    bad riscv64-unknown-elf-gcc "not installed (apt: gcc-riscv64-unknown-elf)"
fi

if have qemu-system-riscv32; then
    need qemu-system-riscv32 "$PIN_QEMU" "$(qemu-system-riscv32 --version | head -1 | awk '{print $4}')"
else
    bad qemu-system-riscv32 "not installed (apt: qemu-system-misc)"
fi

if have verilator; then
    need verilator "$PIN_VERILATOR" "$(verilator --version | awk '{print $2}')"
else
    bad verilator "not installed (apt: verilator)"
fi

if have iverilog; then
    # iverilog -V with no input prints its banner then complains; keep line 1.
    need iverilog "$PIN_IVERILOG" "$(iverilog -V 2>&1 | head -1 | awk '{print $4}')"
else
    bad iverilog "not installed (apt: iverilog)"
fi

for t in make git g++; do
    if have "$t"; then ok "$t" "$("$t" --version | head -1)"; else bad "$t" "not installed"; fi
done

if have python3; then
    pyv=$(python3 -c 'import sys; print("%d.%d" % sys.version_info[:2])')
    if [ "${pyv#3.}" -ge "$MIN_PYTHON_MINOR" ]; then ok python3 "$pyv"; else bad python3 "need >= 3.$MIN_PYTHON_MINOR, found $pyv"; fi
else
    bad python3 "not installed"
fi

echo "Python venv ($VENV):"
if [ -x "$VENV/bin/python" ]; then
    # Pins come from requirements.txt so there is one list, not two.
    while IFS='=' read -r pkg _ ver; do
        [ -z "$pkg" ] && continue
        got=$("$VENV/bin/python" -c "import importlib.metadata as m; print(m.version('$pkg'))" 2>/dev/null)
        need "$pkg" "$ver" "$got"
    done < <(grep -E '^[A-Za-z0-9_.-]+==' requirements.txt)
else
    bad "$VENV" "missing; run: make venv"
fi

echo "Capabilities:"
# rv32 multilib: a 64-bit divide forces a call into libgcc (__udivdi3). If the
# compiler picked the wrong multilib (e.g. rv64), this link fails.
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/t.c" <<'EOF'
unsigned long long div64(unsigned long long a, unsigned long long b) { return a / b; }
void _start(void) { volatile unsigned long long x = div64(100, 7); (void)x; for (;;) {} }
EOF
if have riscv64-unknown-elf-gcc &&
   riscv64-unknown-elf-gcc -march=$RV_MARCH -mabi=$RV_MABI -nostdlib -ffreestanding -O2 \
       "$tmp/t.c" -lgcc -o "$tmp/t.elf" 2>"$tmp/err" &&
   file "$tmp/t.elf" | grep -q 'ELF 32-bit.*RISC-V'; then
    ok "rv32 libgcc link" "$(riscv64-unknown-elf-gcc -march=$RV_MARCH -mabi=$RV_MABI -print-multi-directory)"
else
    bad "rv32 libgcc link" "$(head -1 "$tmp/err" 2>/dev/null)"
fi

if have qemu-system-riscv32 && qemu-system-riscv32 -machine help | grep -q '^virt '; then
    ok "qemu machine 'virt'" "present"
else
    bad "qemu machine 'virt'" "missing"
fi

echo
if [ "$fails" -eq 0 ]; then
    echo "check-env: all checks passed"
else
    echo "check-env: $fails check(s) failed"
    exit 1
fi
