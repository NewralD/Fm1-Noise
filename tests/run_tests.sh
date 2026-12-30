#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Brusverk's tests, after ./build.sh: the instrument on the host, then Dinghy's tests of the update path (FM-1)
set -e
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
cd "$(dirname "$0")/.."
OUT=build/host
mkdir -p "$OUT"
CC="${CC:-cc} -O1 -Wall -Wno-unused-function"
[ -f build/brusverk.fwsc ] || { echo "run ./build.sh first"; exit 1; }
sh tests/run_host.sh tests/scripts/kick.txt
sh tests/run_host.sh tests/scripts/brusverk.txt
$CC -o "$OUT/ota_test" tests/ota_test.c
"$OUT/ota_test" build/brusverk.fwsc
head -c 60000 build/brusverk.bin > "$OUT/old_app.bin"
python3 tools/fm1pkg_make.py "$OUT/old_app.bin" build/loader/ota.bin "$OUT/old.fwsc" >/dev/null
$CC -o "$OUT/ldr_test" tests/ldr_test.c
"$OUT/ldr_test" "$OUT/old.fwsc" build/brusverk.fwsc
echo "ALL TESTS PASSED"
