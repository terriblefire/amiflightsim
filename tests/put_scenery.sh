#!/bin/sh
# put_scenery.sh DRAWER [PART...]
# Puts the scenery beside a program, in DRAWER/scenery: all of it, or only the parts named. On a Mac's own disk the copies
# take no room.
to=$1/scenery
shift
mkdir -p "$to"
cp -c build/world/*.nav build/world/*.plans "$to/"
[ $# != 0 ] || set -- $(cd build/world && ls -d */)
for part; do cp -cR "build/world/${part%/}" "$to/"; done
