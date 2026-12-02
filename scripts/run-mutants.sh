#!/usr/bin/env bash
# Mutation checks: every planted bug must be caught.
#   RTL (Vahini):  7 mutants vs Sakshi + directed rtl tests  (scripts/run_rtl_mutants.py)
#   Runtime (Mula): 12 mutants vs the qemu tests              (scripts/run_mula_mutants.py)
set -euo pipefail
cd "$(dirname "$0")/.."
make -s mutants-rtl
make -s mutants-mula
