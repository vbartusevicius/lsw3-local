#!/bin/bash
# Checks that ha-solarman can read through this logger, with ha-solarman's own code.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
COMMIT="$(sed -n 's/^COMMIT=//p' "$REPO/tools/update_definitions.sh")"
docker build -q -t lsw3-tester "$REPO/firmware/tester" >/dev/null
docker run --rm -v "$REPO:/r:ro" lsw3-tester bash -euc "
  git clone -q https://github.com/davidrapan/ha-solarman /h && git -C /h checkout -q $COMMIT
  python -B /r/tools/check_solarman.py /h"
