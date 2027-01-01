#!/bin/sh
# run_voice.sh <68030|68060>: AmiFS-voice in FS-UAE makes the same sound as on the Mac
AIMATIC=${AIMATIC:-$HOME/git/aimatic}
export AIMATIC_HEADLESS=1 AMIFS_CPU="$1" AIMATIC_FSUAE="$PWD/tests/fsuae.sh"
dir=build/voice/test-$1
rm -rf "$dir"
mkdir -p "$dir"
cp build/AmiFS-voice tests/voice.txt "$dir/"
build/voice-host tests/voice.txt "$dir/host.raw" >"$dir/host.txt" || exit 1
AIMATIC_RUN_FRAMES=3000 "$AIMATIC/kit/amiga_run.sh" a1200 "$dir" "AmiFS-voice TEST voice.txt amiga.raw >out.txt" >"$dir/log" 2>&1
if cmp "$dir/host.raw" "$dir/amiga.raw"; then echo "$1 voice: the same as on the Mac, $(($(wc -c <"$dir/host.raw"))) samples"; else cat "$dir/log" "$dir/out.txt"; exit 1; fi
