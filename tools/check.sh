#!/bin/bash
# Runs the checks at the same time and shows only what matters. Full output: build/reports/check/.
#
#   check.sh            tests and page: enough for a change that does not go on a logger
#   check.sh tests      unit tests of the library, the driver, the board code and the tools
#   check.sh page       the web page in every situation and width, and the guard against other websites, in real browsers
#   check.sh install    installs the newest build with the logger's own bootloader in an emulator. Needs build/out/lsw3 and
#                       your private backup, backups/lsw3-flash-*.bin; or give both: check.sh install FILE.bin DUMP.bin
#   check.sh rescue     sends that build's app over USB to the logger's own bootloader, in the emulator. Takes the same files
set -uo pipefail
cd "$(dirname "$0")/.." || exit 1
LOGS=build/reports/check
mkdir -p "$LOGS"
NAMES=() PIDS=()

fail() { echo "FAIL  $*" >&2; exit 1; }

image() {
	docker build -q -t "$1" -f "$2" "$(dirname "$2")" >/dev/null || fail "image $1 could not be built"
}

start() {	# name, command
	local name="$1"
	shift
	"$@" >"$LOGS/$name.log" 2>&1 &
	NAMES+=("$name") PIDS+=($!)
}

finish() {
	local bad=0 i
	for i in "${!PIDS[@]}"; do
		if wait "${PIDS[$i]}"; then
			echo "ok    ${NAMES[$i]}  $(grep -E '^(Ran [0-9]+ tests|OK|PASSED)' "$LOGS/${NAMES[$i]}.log" | tr '\n' ' ')"
		else
			bad=1
			echo "FAIL  ${NAMES[$i]}: $LOGS/${NAMES[$i]}.log"
			{ grep -E 'FAIL|ERROR|Error|error:' "$LOGS/${NAMES[$i]}.log" || tail -n 20 "$LOGS/${NAMES[$i]}.log"; } | head -n 20 | sed 's/^/      /'
		fi
	done
	NAMES=() PIDS=()
	[ "$bad" = 0 ] || exit 1
}

tests() {
	image lsw3-tester firmware/tester/Dockerfile
	# The flash-writing tests are skipped without this helper. It is downloaded once, and its hash is checked.
	python3 -B -c 'import sys; sys.path.insert(0, "tools"); import lsw3; lsw3.load_stub()' || fail "no RAM helper"
	local file part
	for file in tests/test_*.py; do
		file="$(basename "$file" .py)"
		case "$file" in
			# The slowest one, in two halves: the same tests with two sanitizers
			test_gateway_host) part="$file.NetworkServerTest $file.NetworkServerThreadsTest" ;;
			*) part="$file" ;;
		esac
		for part in $part; do
			start "$part" docker run --rm --network none -v "$PWD:/r:ro" -w /r/tests lsw3-tester python -B -m unittest -v "$part"
		done
	done
	finish
}

page() {
	image lsw3-tester firmware/tester/Dockerfile
	image lsw3-webshots tools/web_shots.Dockerfile
	firmware/openbeken/web/minify.sh || fail "the page could not be minified"
	local parts=$(($(getconf _NPROCESSORS_ONLN) / 2)) n
	[ "$parts" -le 4 ] || parts=4
	[ "$parts" -ge 1 ] || parts=1
	for ((n = 1; n <= parts; n++)); do
		start "page-$n-of-$parts" python3 tools/web_shots.py --page build/web/solar.html --part "$n/$parts" --out "build/reports/web/$n"
	done
	start browser_guard python3 tests/browser_guard.py
	finish
}

emulate() {	# install or rescue, file, backup
	local what="$1" file="${2:-}" dump="${3:-}"
	[ -n "$file" ] || file="$(ls -t build/out/lsw3/OpenRDA5981_LSW3_*.bin 2>/dev/null | head -n 1)"
	[ -n "$dump" ] || dump="$(ls -t backups/lsw3-flash-*.bin 2>/dev/null | head -n 1)"
	[ -f "$file" ] || fail "no firmware file: run firmware/openbeken/build.sh lsw3"
	[ -f "$dump" ] || fail "no backup of a logger in backups/"
	image lsw3-tester firmware/tester/Dockerfile
	shasum -a 256 "$file"
	start "$what" docker run --rm --network none -v "$PWD:/r:ro" \
		-v "$(cd "$(dirname "$file")" && pwd):/file:ro" -v "$(cd "$(dirname "$dump")" && pwd):/dump:ro" lsw3-tester \
		python -B /r/firmware/tester/test_firmware.py "$what" "/file/$(basename "$file")" --flash "/dump/$(basename "$dump")"
	finish
}

case "${1:-all}" in
	all) tests; page ;;
	tests) tests ;;
	page) page ;;
	install|rescue) emulate "$1" "${2:-}" "${3:-}" ;;
	*) sed -n '2,10s/^# \{0,1\}//p' "$0"; exit 1 ;;
esac
