#!/bin/bash
# Writes the page as the firmware has it, build/web/solar.html and .gz. Needs Docker.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$(cd "$HERE/../../.." && pwd)/build/web"
mkdir -p "$OUT"
docker build -q -t lsw3-minify "$HERE/minify" >/dev/null
# Names of functions stay: the checks call some of them
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$HERE:/in:ro" -v "$OUT:/out" lsw3-minify bash -euc '
	html-minifier-terser --collapse-whitespace --conservative-collapse --remove-comments --minify-css true \
		--minify-js "{\"mangle\":true}" -o /out/solar.html /in/solar.html
	zopfli --i50 /out/solar.html'
echo "web page: $(wc -c <"$HERE/solar.html") bytes, $(wc -c <"$OUT/solar.html") minified, $(wc -c <"$OUT/solar.html.gz") compressed"
