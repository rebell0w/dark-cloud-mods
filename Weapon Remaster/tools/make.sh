#!/bin/bash
# make.sh [-p] id.. : draws, builds and paints weapons; -p also makes a picture beside the original (out/cmp).
# PYTHON and BLENDER name the programs when they are not the usual ones.
cd "$(dirname "$0")/.." || exit 1
P=${PYTHON:-py}; B=${BLENDER:-/c/Program Files/Blender Foundation/Blender 5.3/blender.exe}
pic=; [ "$1" = -p ] && { pic=1; shift; }
$P tools/a.py "$@" && "$B" -b --python-exit-code 1 -P tools/bl_build.py -- "$@" && $P tools/compose.py "$@" || exit 1
[ -z "$pic" ] || { "$B" -b --python-exit-code 1 -P tools/bl_show.py -- "$@" && $P tools/cmp.py "$@"; }
