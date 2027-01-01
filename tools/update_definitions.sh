#!/bin/bash
# Generate firmware/inverter/definitions from a pinned ha-solarman, then check with ha-solarman's own code that both read the
# same values, and that it can read through the logger's network server.
# To move to a newer version, change COMMIT and read the reported differences.
set -euo pipefail
COMMIT=d27ed49
REPO="$(cd "$(dirname "$0")/.." && pwd)"
docker build -q -t lsw3-tester "$REPO/firmware/tester" >/dev/null
docker run --rm -v "$REPO:/r" lsw3-tester bash -euc "
  git clone -q https://github.com/davidrapan/ha-solarman /h && git -C /h checkout -q $COMMIT
  python -B /r/tools/gen_definitions.py /h
  cd /r/firmware/inverter
  g++ -std=gnu++14 -O1 *.cpp profiles/*/*.cpp definitions/*.cpp control/*.cpp tests/print_values.cpp -o /tmp/print_values
  python -B tests/compare_definitions.py /h /tmp/print_values
  python -B /r/tools/check_solarman.py /h"
