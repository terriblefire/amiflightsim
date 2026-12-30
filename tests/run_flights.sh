#!/bin/sh
# run_flights.sh <68030|68060> <exe>
# Flies at random (tests/flights.c) on the Mac and headless in FS-UAE, all at the same time, and
# compares them. This finds what only goes wrong on an Amiga, such as code the compiler got wrong.
cpu=$1
exe=$2
AIMATIC=${AIMATIC:-$HOME/git/aimatic}
export AIMATIC_HEADLESS=1 AMIFS_CPU="$cpu" AIMATIC_FSUAE="$PWD/tests/fsuae.sh"
all=build/flights/$cpu
rm -rf "$all"

# a seed, and perhaps an airport
fly()
{
	dir=$all/$1$2
	mkdir -p "$dir"
	cp "$exe" "$dir/flights"
	cp build/world/egpk.world build/world/egpk.nav "$dir/"
	build/flights-host build/world/egpk.world "$1" 24000 $2 >"$dir/host.txt" 2>&1
	# this many of its frames at most: three times what it takes
	AIMATIC_RUN_FRAMES=6000 "$AIMATIC/kit/amiga_run.sh" a1200 "$dir" "failat 21
flights egpk.world $1 24000 $2 >out.txt" >"$dir/log" 2>&1
	if grep -q '^end:' "$dir/host.txt" && cmp -s "$dir/host.txt" "$dir/out.txt"; then
		echo "$cpu flights $1 $2: the same as on the Mac, $(sed -n 's/^end: //p' "$dir/out.txt")"
	else
		echo "$cpu flights $1 $2: DIFFERENT from the Mac, see $dir; it ended with"
		tail -n 2 "$dir/out.txt"
		: >"$all/failed"
	fi
}

fly 2 &
fly 3 &
fly 1 EGPF &
fly 4 EGPF &
wait
[ ! -e "$all/failed" ]
