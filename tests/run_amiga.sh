#!/bin/sh
# run_amiga.sh <68030|68060> <exe> <frames|shot>
# Runs an Amiga build headless in FS-UAE, on an A1200 with that CPU.
#   frames  render the test views there and compare them with build/frames.host
#   shot    capture the display itself, showing test view 2
set -e
cpu=$1
exe=$2
what=$3
AIMATIC=${AIMATIC:-$HOME/git/aimatic}
dir=build/$what/$cpu
rm -rf "$dir"
mkdir -p "$dir"
cp "$exe" "$dir/amifs"
[ "$what" = shot ] || cp build/world/egpk.world build/world/egpk.nav "$dir/"
export AIMATIC_HEADLESS=1 AMIFS_CPU="$cpu" AIMATIC_FSUAE="$PWD/tests/fsuae.sh"

if [ "$what" = shot ]; then
	AIMATIC_RUN_CAPTURE=300 "$AIMATIC/kit/amiga_run.sh" a1200 "$dir" "failat 21
amifs SHOW 2 >out.txt"
	cp "$dir"/.frames/*.png "$dir/display.png"
	echo "$cpu: $dir/display.png"
	exit 0
fi

# the BENCH after it shows that the display works too, and which CPU it ran on; its
# timings are the emulator's, so they say nothing about a real Amiga
AIMATIC_RUN_FRAMES=${AIMATIC_RUN_FRAMES:-6000} \
	"$AIMATIC/kit/amiga_run.sh" a1200 "$dir" "failat 21
amifs TEST frames.raw >out.txt
amifs TEST world.raw egpk.world >>out.txt
amifs BENCH >>out.txt"
cat "$dir/out.txt"
# Kickstart 3.1 takes a 68060 for a 68040 until its 68060.library is loaded
case $cpu in 68060) seen="680[46]0";; *) seen=$cpu;; esac
grep -q "on a $seen" "$dir/amifs.log" || { echo "$cpu: ran on the wrong CPU, or not at all"; cat "$dir/amifs.log"; exit 1; }
sed -n '3p' "$dir/amifs.log"
bad=0
# what main.c asks for, not the shell's 4096, which closing the screen once overran
if grep -qx "stack: 262144" "$dir/amifs.log"; then echo "$cpu stack: right"; else echo "$cpu: too small a stack"; bad=1; fi
if grep "^amifs:" "$dir/out.txt"; then bad=1; else echo "$cpu converter to bitplanes: right"; fi
for set in frames world; do
	if cmp "build/$set.host" "$dir/$set.raw"; then
		echo "$cpu $set: all views match the Mac's"
	else
		build/amifs-host sheet "$dir/$set.raw" "$dir/$set.png" || true
		echo "$cpu $set: views DIFFER from the Mac's, see $dir/$set.png"
		bad=1
	fi
done
exit $bad
