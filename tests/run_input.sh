#!/bin/sh
# Flies the 68030 build with played-in keys, four emulators side by side, and
# checks how each flight ended. The limits are wide: key timing depends on the emulator.
AIMATIC=${AIMATIC:-$HOME/git/aimatic}
export AIMATIC_HEADLESS=1 AIMATIC_RUN_FRAMES=3000 AMIFS_CPU=68030 AIMATIC_FSUAE="$PWD/tests/fsuae.sh"

fly() { # name, awk condition on h(eading) p(itch) z (feet) s(peed, knots) and the line, steps
	dir=build/input/$1
	rm -rf "$dir"
	mkdir -p "$dir"
	cp build/amifs.030 "$dir/amifs"
	cp build/sendkeys "$dir/"
	"$AIMATIC/kit/amiga_run.sh" a1200 "$dir" "failat 21
run >NIL: sendkeys wait:150 $3 wait:25 down:45 up:45
amifs >out.txt" || return 1
	end=$(grep '^ended' "$dir/out.txt")
	echo "$1: $end"
	echo "$end" | tr -d , | awk "{ h=\$4; p=\$6; z=\$7; s=\$9; ok = $2 } END { exit !ok }" || {
		echo "$1: WRONG, expected $2"
		return 1
	}
}

# 20: A, 4d: cursor down, 4f: cursor left, 24: G
fly take-off 's > 50 && z > 60 && /flying/ && (h < 10 || h > 350)' "down:20 wait:900 down:4d wait:70 up:4d wait:600 up:20" & a=$!
fly left-turn 's > 50 && z > 60 && /flying/ && h > 180 && h < 352' "down:20 wait:900 down:4d wait:70 up:4d wait:500 down:4f wait:45 up:4f wait:200 up:20" & b=$!
fly mouse 'h == 0 && s == 0 && /on the ground/' "mouse:20,-10 wait:5 mouse:20,-10 wait:5 down:4d wait:50 up:4d mouse:90,90 wait:50" & c=$!
# trimmed nose up it leaves the runway by itself
fly trim-up 's > 50 && z > 60 && /flying/' "down:20 down:24 wait:50 up:24 wait:1400 up:20" & d=$!
bad=0
for p in $a $b $c $d; do wait "$p" || bad=1; done
[ $bad = 0 ] && echo "keys: passed (and the mouse does nothing)"
exit $bad
