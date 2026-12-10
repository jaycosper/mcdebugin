#!/bin/sh
# Export the case STLs and the preview images. Run from console/mech/.
#   ./build.sh            tiles (100 x 100 mm bed) + one-piece shells + images
#   ./build.sh images     images only
# Needs OpenSCAD (tested with 2021.01). Output: stl/, img/ (both git-ignored apart from img/).
set -e
cd "$(dirname "$0")"
SCAD=console_case.scad
mkdir -p stl img

img() {  # name part camera [extra -D ...]
    name=$1; part=$2; cam=$3; shift 3
    openscad -q -o "img/$name.png" --imgsize=1600,1200 --colorscheme=Tomorrow \
        --camera="$cam" -D "part=\"$part\"" "$@" $SCAD
}

if [ "$1" != "images" ]; then
    for n in 0 1 2 3 4 5; do
        openscad -q -o "stl/top_tile$n.stl" -D 'part="top_tile"' -D TILE=$n $SCAD &
        openscad -q -o "stl/bottom_tile$n.stl" -D 'part="bottom_tile"' -D TILE=$n $SCAD &
        wait
    done
    openscad -q -o stl/top_onepiece.stl -D 'part="top"' $SCAD &
    openscad -q -o stl/bottom_onepiece.stl -D 'part="bottom"' $SCAD &
    wait
fi

img case_front    assembly "61,118,5,55,0,25,520"
img case_top      assembly "61,118,0,0,0,0,560"
img case_connectors assembly "61,236,6,70,0,160,260"
img case_left     assembly "0,140,4,75,0,-75,330"
img case_exploded exploded "61,118,15,60,0,30,700"
img case_tiles    tiles    "160,118,0,35,0,15,640"
img case_bottom   assembly "61,118,-5,235,0,30,520"
