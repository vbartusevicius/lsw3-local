#!/bin/bash
# Reproducible build of OpenBeken for the RDA5981 (LSW-3).
# Usage: build.sh baseline | lsw3
#
# baseline: build unmodified upstream at OBK_COMMIT.
# lsw3:     add the board folder lsw3/ and apply patches/ before building.
#
# Bash 3.2 compatible (macOS default). Run on the host; the actual compile is in Docker.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
BUILD="$REPO/build"
SRC="$BUILD/openbeken-src"
OUT="$BUILD/out"
REFERENCE="$BUILD/reference"

# shellcheck source=upstream.env
. "$HERE/upstream.env"

OBK_SUBMODULES="sdk/OpenRDA5981 libraries/berry"

IMAGE_TAG="openbeken-rda5981"

ensure_src() {
	if [ ! -d "$SRC/.git" ]; then
		echo "== cloning OpenBeken at $OBK_COMMIT"
		git clone --no-checkout "$OBK_REPO" "$SRC"
	fi
	cd "$SRC"
	# Fetch only if OBK_COMMIT is missing locally.
	if ! git cat-file -e "$OBK_COMMIT" 2>/dev/null; then
		echo "== fetching (OBK_COMMIT not present locally)"
		git fetch --tags origin
	fi
	# Verify OBK_TAG resolves to OBK_COMMIT.
	tag_commit="$(git rev-list -n1 "$OBK_TAG" 2>/dev/null || true)"
	if [ "$tag_commit" != "$OBK_COMMIT" ]; then
		echo "FATAL: OBK_TAG $OBK_TAG resolves to ${tag_commit:-<missing>}, expected $OBK_COMMIT" >&2
		exit 1
	fi
	git checkout "$OBK_COMMIT"
	HEAD="$(git rev-parse HEAD)"
	if [ "$HEAD" != "$OBK_COMMIT" ]; then
		echo "FATAL: checkout HEAD $HEAD != OBK_COMMIT $OBK_COMMIT" >&2
		exit 1
	fi
	echo "== initializing submodules: $OBK_SUBMODULES"
	for sub in $OBK_SUBMODULES; do
		sub_args=(update --init --recursive --depth=1)
		git submodule "${sub_args[@]}" "$sub"
	done
}

export_tree() {
	MODE="$1"
	EXPORT="$BUILD/openbeken-$MODE"
	echo "== exporting clean tree to $EXPORT" >&2
	rm -rf "$EXPORT"
	mkdir -p "$EXPORT"
	cd "$SRC"
	# Include .git so the Makefile's `git submodule update` calls are no-ops
	# (the submodule content is already checked out in the source tree).
	tar -cf - . | tar -C "$EXPORT" -xf -
	# Verify the working tree is clean (no uncommitted changes in the source).
	if ! git diff --quiet HEAD; then
		echo "FATAL: source tree has uncommitted changes" >&2
		exit 1
	fi
	echo "$EXPORT"
}

apply_lsw3() {
	EXPORT="$1"
	cd "$EXPORT"
	for p in "$HERE"/patches/*.patch; do
		echo "== applying $(basename "$p")"
		git apply --check "$p"
		git apply "$p"
	done
	mkdir -p platforms/RDA5981/boards
	cp -R "$HERE/lsw3" platforms/RDA5981/boards/lsw3
	cp "$HERE"/driver/* src/driver/
	python3 "$HERE/web/embed.py" "$HERE/web/solar.html" src/driver/solar_page.h
	mkdir -p src/driver/inverter/profiles src/driver/inverter/definitions src/driver/inverter/gateway src/driver/inverter/control
	cp "$REPO"/firmware/inverter/definitions/* src/driver/inverter/definitions/
	cp "$REPO"/firmware/inverter/*.cpp "$REPO"/firmware/inverter/*.h src/driver/inverter/
	cp "$REPO"/firmware/inverter/profiles/* src/driver/inverter/profiles/
	cp "$REPO"/firmware/inverter/gateway/* src/driver/inverter/gateway/
	cp "$REPO"/firmware/inverter/control/* src/driver/inverter/control/
}

build_in_docker() {
	MODE="$1"
	EXPORT="$BUILD/openbeken-$MODE"
	echo "== building in Docker (mode: $MODE)"
	docker build --platform linux/amd64 -t "$IMAGE_TAG" -f "$HERE/Dockerfile" "$REPO" >/dev/null

	# Clean output dir first; missing outputs must fail.
	rm -rf "$OUT/$MODE"
	mkdir -p "$OUT/$MODE"

	APP_VERSION="$OBK_TAG"
	MAKE_ARGS=(APP_VERSION="$APP_VERSION" APP_NAME=OpenRDA5981 VARIANT=default)
	if [ "$MODE" = "lsw3" ]; then
		MAKE_ARGS+=(RDA5981_BOARD=lsw3)
	fi

	docker run --rm --platform linux/amd64 \
		-v "$REPO:/repo" \
		-w "/repo/build/openbeken-$MODE" \
		-e APP_VERSION="$APP_VERSION" \
		-e ARM_NONE_EABI_GCC_PATH=/opt/gcc-arm-none-eabi-6-2017-q2-update \
		"$IMAGE_TAG" \
		bash -c '
			set -euo pipefail
			export PATH="/opt/gcc-arm-none-eabi-6-2017-q2-update/bin:$PATH"
			make '"${MAKE_ARGS[*]}"' OpenRDA5981 2>&1
		' | tee "$OUT/$MODE/build.log"

	# Collect outputs. Missing outputs must fail (no || true).
	echo "== collecting outputs"
	ELF="$EXPORT/sdk/OpenRDA5981/.build/OpenBeken.elf"
	cp "$ELF" "$OUT/$MODE/"

	# Only the lsw3 variant produces a map file.
	MAP="$EXPORT/sdk/OpenRDA5981/.build/OpenBeken.map"
	if [ -f "$MAP" ]; then
		cp "$MAP" "$OUT/$MODE/"
	fi

	if [ "$MODE" = "baseline" ]; then
		cp "$EXPORT/output/$APP_VERSION/OpenRDA5981_$APP_VERSION.bin" "$OUT/$MODE/"
		cp "$EXPORT/output/$APP_VERSION/OpenRDA5981_${APP_VERSION}_ota.img" "$OUT/$MODE/"
	else
		# lsw3: copy the raw app bin, remove upstream's own .bin/_ota.img (unsafe on this board).
		cp "$EXPORT/sdk/OpenRDA5981/.build/OpenBeken.bin" "$OUT/$MODE/app.bin"
		rm -f "$EXPORT/output/$APP_VERSION/OpenRDA5981_$APP_VERSION.bin" \
		      "$EXPORT/output/$APP_VERSION/OpenRDA5981_${APP_VERSION}_ota.img"
	fi

	cd "$OUT/$MODE"
	# Collect all output artifacts that exist; missing globs are skipped.
	artifacts=()
	for f in *.bin *.img *.elf *.map; do
		[ -f "$f" ] && artifacts+=("$f")
	done
	sha256sum "${artifacts[@]}" > SHA256SUMS
	echo "== outputs in $OUT/$MODE"
	ls -la "$OUT/$MODE"
}

download_reference() {
	MODE="$1"
	if [ "$MODE" != "baseline" ]; then
		return
	fi
	mkdir -p "$REFERENCE"
	for ext in bin img; do
		if [ "$ext" = "bin" ]; then
			f="OpenRDA5981_${OBK_TAG}.bin"
		else
			f="OpenRDA5981_${OBK_TAG}_ota.img"
		fi
		if [ ! -f "$REFERENCE/$f" ]; then
			echo "== downloading reference $f"
			curl -fL -o "$REFERENCE/$f" \
				"https://github.com/openshwprojects/OpenBK7231T_App/releases/download/$OBK_TAG/$f"
		fi
	done
}

compare_reference() {
	MODE="$1"
	if [ "$MODE" != "baseline" ]; then
		return
	fi
	echo "== comparing $MODE to reference"
	for f in "OpenRDA5981_${OBK_TAG}.bin" "OpenRDA5981_${OBK_TAG}_ota.img"; do
		built="$OUT/$MODE/$f"
		ref="$REFERENCE/$f"
		if [ ! -f "$built" ] || [ ! -f "$ref" ]; then
			echo "  $f: missing (built=$([ -f "$built" ] && echo yes || echo no) ref=$([ -f "$ref" ] && echo yes || echo no))"
			continue
		fi
		bsize=$(wc -c < "$built" | tr -d ' ')
		rsize=$(wc -c < "$ref" | tr -d ' ')
		bhash=$(sha256sum "$built" | cut -d' ' -f1)
		rhash=$(sha256sum "$ref" | cut -d' ' -f1)
		echo "  $f: built=$bsize ref=$rsize"
		if [ "$bhash" = "$rhash" ]; then
			echo "    SHA-256: IDENTICAL"
		else
			echo "    SHA-256: built=$bhash"
			echo "    SHA-256: ref=$rhash"
			if [ "$bsize" = "$rsize" ]; then
				echo "    Same size; $(cmp "$built" "$ref" 2>&1 | head -1)"
			fi
		fi
	done
}

pack_lsw3() {
	MODE="$1"
	if [ "$MODE" != "lsw3" ]; then
		return
	fi
	TESTER="$REPO/firmware/tester/test_firmware.py"
	APP_BIN="$OUT/$MODE/app.bin"
	OUT_BIN="$OUT/$MODE/OpenRDA5981_LSW3_${OBK_TAG}.bin"
	echo "== packing lsw3 image"
	python3 "$TESTER" pack "$APP_BIN" "$OUT_BIN"
	# Update SHA256SUMS with the packed output.
	cd "$OUT/$MODE"
	artifacts=()
	for f in app.bin OpenRDA5981_LSW3_${OBK_TAG}.bin *.elf *.map; do
		[ -f "$f" ] && artifacts+=("$f")
	done
	sha256sum "${artifacts[@]}" > SHA256SUMS
	echo "== packed outputs in $OUT/$MODE"
	ls -la "$OUT/$MODE"
}

MODE="${1:-baseline}"
case "$MODE" in
	baseline|lsw3) ;;
	*)
		echo "usage: $0 baseline|lsw3" >&2
		exit 1
		;;
esac

ensure_src
EXPORT="$(export_tree "$MODE")"

if [ "$MODE" = "lsw3" ]; then
	apply_lsw3 "$EXPORT"
fi

build_in_docker "$MODE"
download_reference "$MODE"
compare_reference "$MODE"
pack_lsw3 "$MODE"
