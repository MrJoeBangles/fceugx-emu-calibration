#!/bin/bash
# Host-side checks for the Zapper sight calibration and bullet holes (not part of the Wii/GameCube/Wii U builds).
#
#   tests/run_host_tests.sh
#
# Needs g++, Mini-XML 3.x and FreeType headers (Debian/Ubuntu: libmxml-dev libfreetype-dev), and the
# generated headers of one Wii build (make -f Makefile.wii), which preferences.cpp's includes pull in.
set -e
cd "$(dirname "$0")/.."
OUT="${TMPDIR:-/tmp}/fceugx-host-tests"
mkdir -p "$OUT"

echo "== zapperaim (fit, degenerate sets, capture window)"
g++ -std=c++17 -O2 -Wall -Wextra -Isource tests/zapperaim_test.cpp source/zapperaim.cpp -o "$OUT/zapperaim_test"
"$OUT/zapperaim_test"

echo "== zapperholes (bullet hole timing, overlap, angles)"
g++ -std=c++17 -O2 -Wall -Wextra -Isource tests/zapperholes_test.cpp source/zapperholes.cpp -o "$OUT/zapperholes_test"
"$OUT/zapperholes_test"

echo "== settings.xml round trip (the real preferences.cpp)"
if [ ! -f build_wii/font_ttf.h ]; then
	echo "build_wii/ has no generated headers: run make -f Makefile.wii first"
	exit 1
fi
# Only preparePrefsData()/decodePrefsData() run; the storage, menu and platform code they sit beside is
# never called, so it is left unresolved rather than stubbed
g++ -std=c++17 -O1 -w -DFCEUGX -DPATH_MAX=1024 -DHAVE_ASPRINTF -Isource -Isource/fceultra -Ibuild_wii \
	$(pkg-config --cflags freetype2) tests/prefs_roundtrip_test.cpp source/zapperaim.cpp -lmxml \
	-no-pie -Wl,--unresolved-symbols=ignore-all -o "$OUT/prefs_test"
"$OUT/prefs_test"
