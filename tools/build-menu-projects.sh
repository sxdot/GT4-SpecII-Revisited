#!/bin/sh
# Compiles our own menu projects' scripts (src/gt4r/menu/projects/*/*.ad) to the .adc files kept beside them, which the game embeds.
#
#   tools/build-menu-projects.sh <adhoc>
#
# <adhoc>: the command-line program of Nenkai's GTAdhocToolchain 1.4.0 (MIT; https://github.com/Nenkai/GTAdhocToolchain). The
# game's build does not need it. The .sha256 beside an .adc is its source's: tests/test_leaderboard_page.cpp tells when a script was
# changed and not compiled.
set -e
adhoc=$(realpath "${1:?the adhoc program}")
cd "$(dirname "$0")/../src/gt4r/menu/projects"
for source in */*.ad; do
    name=$(basename "$source" .ad)
    # (from its own folder: the path given is kept in the .adc)
    (cd "$(dirname "$source")" && "$adhoc" build -i "$name.ad" -o "$name.adc" -v 7 && sha256sum "$name.ad" | cut -c1-64 > "$name.sha256")
done
