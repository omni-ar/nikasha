#!/usr/bin/env bash
# Sakshi constrained-random regression. Thin wrapper over sakshi/run_sakshi.py.
#
#   scripts/run-regression.sh             200 seeds, coverage plan must close
#   scripts/run-regression.sh 1-24        a seed range (no coverage requirement)
#   SEED=17 scripts/run-regression.sh     reproduce one seed exactly
set -euo pipefail
cd "$(dirname "$0")/.."
make -s pratibimba
if [ -n "${SEED:-}" ]; then
    exec .venv/bin/python sakshi/run_sakshi.py --seed "$SEED"
elif [ $# -ge 1 ]; then
    exec .venv/bin/python sakshi/run_sakshi.py --seeds "$1" --jobs "$(nproc)"
else
    exec make -s regress
fi
