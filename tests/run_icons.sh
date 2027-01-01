#!/bin/sh
# Starts what `make release` packed on an emulated A1200 as Workbench would, from the icon:
# each version on its processor, in a drawer that is not the current one. Its menu ends it.
AIMATIC=${AIMATIC:-$HOME/git/aimatic}
export AIMATIC_HEADLESS=1 AIMATIC_RUN_FRAMES=3000 AIMATIC_FSUAE="$PWD/tests/fsuae.sh"

try() { # processor, what to leave out, steps
	dir=build/icons-test/$1$(basename "$2")
	rm -rf "$dir"
	mkdir -p "$dir"
	cp -R build/release/AmiFS build/release/AmiFS.info build/icons build/sendkeys "$dir/"
	[ -z "$2" ] || rm "$dir/AmiFS/$2"
	AMIFS_CPU=68$1 "$AIMATIC/kit/amiga_run.sh" a1200 "$dir" "failat 21
icons CHECK AmiFS AmiFS/AmiFS-030 AmiFS/AmiFS-060 AmiFS/ReadMe.txt >out.txt
run >NIL: sendkeys wait:200 shot:screen.raw $3
icons RUN AmiFS AmiFS-$1 >>out.txt"
	if grep -q BAD "$dir/out.txt" || ! grep -q 'and ended' "$dir/out.txt" || [ ! -s "$dir/screen.raw" ]; then
		echo "icon $1 $2: WRONG, see $dir"
		cat "$dir/out.txt"
		return 1
	fi
	echo "icon $1 $2: started and ended"
}

# Esc, and up from the top of the menu to its last line
quit="down:45 up:45 wait:50 down:4c up:4c wait:15 down:44 up:44"
try 030 "" "$quit" & a=$!
try 060 "" "$quit" & b=$!
# a requester says so; left Amiga and V presses its button
try 030 scenery/uk.nav "down:66 down:34 up:34 up:66" & c=$!
bad=0
for p in $a $b $c; do wait "$p" || bad=1; done
exit $bad
