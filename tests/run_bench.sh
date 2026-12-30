#!/bin/sh
# Relative timings of the 68030 build (see fsuae.sh for what they are worth: the display
# time means nothing).
dir=build/bench
rm -rf "$dir"
mkdir -p "$dir"
cp build/amifs.030 "$dir/amifs"
cp build/world/egpk.world build/world/egpk.nav "$dir/"
export AIMATIC_HEADLESS=1 AIMATIC_RUN_FRAMES=${AIMATIC_RUN_FRAMES:-6000} AMIFS_CPU=68030 AMIFS_TIMED=1
AIMATIC_FSUAE="$PWD/tests/fsuae.sh" "${AIMATIC:-$HOME/git/aimatic}/kit/amiga_run.sh" a1200 "$dir" "failat 21
amifs BENCH 1 >out.txt"
status=$?
cat "$dir/amifs.log" "$dir/out.txt"
exit $status
