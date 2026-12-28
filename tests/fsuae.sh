#!/bin/sh
# FS-UAE with the CPU in AMIFS_CPU. It takes the first of two equal options, so ours go
# in front of those from aimatic's run.sh (68060).
# AMIFS_PLAY=1: somebody is going to fly it, so bring the window to the front: started from a script it may not get the keyboard otherwise.
if [ "$AMIFS_PLAY" = 1 ]; then
	# exec below keeps this process id
	(for _ in 1 2 3 4 5 6; do
		sleep 1
		osascript -l JavaScript -e "ObjC.import('AppKit');
			const a = $.NSRunningApplication.runningApplicationWithProcessIdentifier($$);
			a.isNil() ? false : a.activateWithOptions(3) && a.active" 2>/dev/null | grep -q true && break
	done) >/dev/null 2>&1 &
fi
# AMIFS_TIMED=1: count cycles rather than run flat out. Measured with simple loops, the
# clock is about a third of 50MHz whatever the settings say, and chip RAM is as fast as
# fast RAM, so it only serves to compare one version of some code with another.
timing=
[ "$AMIFS_TIMED" = 1 ] && timing="--accuracy=1 --uae_cpu_speed=real --uae_cpu_cycle_exact=true"
# shellcheck disable=SC2086
exec "${AIMATIC:-$HOME/git/aimatic}/emulator/fs-uae/fs-uae" --cpu="$AMIFS_CPU" $timing "$@"
