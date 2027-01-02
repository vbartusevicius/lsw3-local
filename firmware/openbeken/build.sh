#!/bin/bash
# Builds OpenBeken for the RDA5981 in Docker. Works with macOS' own bash 3.2.
#
#   build.sh lsw3       for the logger: build/out/lsw3/OpenRDA5981_LSW3_VERSION.bin
#   build.sh baseline   unmodified OpenBeken, compared with its official release
#
# VERSION is the time of the build in UTC, such as 2026.12.27.1940, unless the environment has another one.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
SRC="$REPO/build/openbeken-src"
IMAGE="openbeken-rda5981"
GCC="/opt/gcc-arm-none-eabi-6-2017-q2-update"
WRAPS="HAL_Run_WDT HAL_UART_SendByte http_fn_empty_url HTTP_ProcessPacket error mbed_die HAL_RebootModule rtos_create_thread
	rtos_delete_thread LOG_SetCommandHTTPRedirectReply HAL_ConnectToWiFi HAL_DisconnectFromWifi HAL_SetupWiFiOpenAccessPoint"

# shellcheck source=upstream.env
. "$HERE/upstream.env"

fail() { echo "FATAL: $*" >&2; exit 1; }

MODE="${1:-}"
case "$MODE" in
	lsw3) VERSION="${VERSION:-$(date -u +%Y.%m.%d.%H%M)}"; BOARD="RDA5981_BOARD=lsw3" ;;
	baseline) VERSION="$OBK_TAG"; BOARD="" ;;
	*) echo "usage: $0 lsw3|baseline" >&2; exit 1 ;;
esac
case "$VERSION" in *[!A-Za-z0-9._-]*) fail "bad version $VERSION" ;; esac
TREE="$REPO/build/openbeken-$MODE"
OUT="$REPO/build/out/$MODE"

echo "== OpenBeken $OBK_TAG"
[ -d "$SRC/.git" ] || git clone --no-checkout "$OBK_REPO" "$SRC"
cd "$SRC"
git cat-file -e "$OBK_COMMIT" 2>/dev/null || git fetch --tags origin
[ "$(git rev-list -n1 "$OBK_TAG" 2>/dev/null)" = "$OBK_COMMIT" ] || fail "$OBK_TAG is not $OBK_COMMIT"
git checkout -q "$OBK_COMMIT"
for sub in sdk/OpenRDA5981 libraries/berry; do
	git submodule update --init --recursive --depth=1 "$sub"
done
git diff --quiet HEAD || fail "$SRC was changed"

echo "== clean copy in $TREE"
rm -rf "$TREE" "$OUT"
mkdir -p "$TREE" "$OUT"
# With .git, so that the Makefile's own submodule updates find nothing to do
tar -cf - . | tar -C "$TREE" -xf -
cd "$TREE"

if [ "$MODE" = lsw3 ]; then
	for patch in "$HERE"/patches/*.patch; do
		echo "== applying $(basename "$patch")"
		git apply "$patch"
	done
	mkdir -p platforms/RDA5981/boards src/driver/inverter
	cp -R "$HERE/lsw3" platforms/RDA5981/boards/lsw3
	cp "$HERE"/driver/* src/driver/
	cp "$REPO"/firmware/inverter/*.cpp "$REPO"/firmware/inverter/*.h src/driver/inverter/
	for part in definitions profiles gateway control storage; do
		cp -R "$REPO/firmware/inverter/$part" src/driver/inverter/
	done
	"$HERE/web/minify.sh"
	python3 "$HERE/web/embed.py" "$REPO/build/web/solar.html.gz" src/driver/solar_page.h
fi

echo "== compiling $VERSION"
docker build --platform linux/amd64 -t "$IMAGE" -f "$HERE/Dockerfile" "$REPO" >/dev/null
# As the caller: on Linux, files made by root could not be cleaned up afterwards
docker run --rm --platform linux/amd64 --user "$(id -u):$(id -g)" -e HOME=/tmp -e ARM_NONE_EABI_GCC_PATH="$GCC" \
	-v "$REPO:/repo" -w "/repo/build/openbeken-$MODE" "$IMAGE" \
	bash -c "PATH=$GCC/bin:\$PATH make APP_VERSION=$VERSION APP_NAME=OpenRDA5981 VARIANT=default $BOARD OpenRDA5981 2>&1" \
	| tee "$OUT/build.log"

cd "$OUT"
BUILT="$TREE/sdk/OpenRDA5981/.build"
cp "$BUILT/OpenBeken.elf" .
if [ "$MODE" = lsw3 ]; then
	cp "$BUILT/OpenBeken.map" .
	# A wrap for a function that upstream renamed or moved is dropped without a word. The guard and the watchdog depend on them.
	SYMBOLS="$(docker run --rm --platform linux/amd64 -v "$OUT:/out:ro" "$IMAGE" "$GCC/bin/arm-none-eabi-nm" /out/OpenBeken.elf)"
	for name in $WRAPS; do
		case "$SYMBOLS" in *" T __wrap_$name"*) ;; *) fail "__wrap_$name is not in the firmware" ;; esac
	done
	case "$SYMBOLS" in *" t LSW3_TakeBoth"*) ;; *) fail "OpenBeken's MQTT does not use lwIP's lock" ;; esac
	# Upstream's own files would break this board: only the packed one may leave here
	rm -rf "$TREE/output"
	cp "$BUILT/OpenBeken.bin" app.bin
	python3 "$REPO/firmware/tester/test_firmware.py" pack app.bin "OpenRDA5981_LSW3_$VERSION.bin"
	sha256sum OpenRDA5981_LSW3_*.bin
else
	REFERENCE="$REPO/build/reference"
	mkdir -p "$REFERENCE"
	for file in "OpenRDA5981_$VERSION.bin" "OpenRDA5981_${VERSION}_ota.img"; do
		cp "$TREE/output/$VERSION/$file" .
		[ -f "$REFERENCE/$file" ] || curl -fL -o "$REFERENCE/$file" \
			"https://github.com/openshwprojects/OpenBK7231T_App/releases/download/$OBK_TAG/$file"
		echo "== $file: $(wc -c <"$file") bytes here, $(wc -c <"$REFERENCE/$file") in the release," \
			"$(cmp -l "$file" "$REFERENCE/$file" 2>/dev/null | wc -l) bytes differ"
	done
fi
