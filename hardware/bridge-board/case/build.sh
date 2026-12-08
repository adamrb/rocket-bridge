#!/bin/bash
# Render the case: STL files for printing and PNG pictures for checking. Needs Docker.
cd "$(dirname "$0")" || exit 1
run() { docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD":/w -w /w openscad/openscad:latest "$@"; }
for p in base lid cap; do
  run openscad -D "part=\"$p\"" -o "$p.stl" case.scad 2>&1 | grep -E 'Simple|Vertices|Facets|ERROR|WARNING|Volumes' | sed "s/^/$p: /"
done
# xvfb-run needs root for its socket directory, so start the virtual display by hand.
shot() { docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD":/w -w /w --entrypoint sh openscad/openscad:latest -c \
  "Xvfb :99 -screen 0 1600x1100x24 >/dev/null 2>&1 & sleep 2; DISPLAY=:99 timeout 120 openscad -D 'part=\"$1\"' --imgsize=1600,1100 --camera=$2 --projection=p --colorscheme=Tomorrow -o $3 case.scad 2>&1 | grep -E 'ERROR|WARNING'"; }
# Fit check: the case must not share any volume with the board or its parts.
run openscad -D 'part="clash"' -o /tmp/clash.stl case.scad 2>&1 | grep -E 'empty|Volumes|ERROR' | sed 's/^/clash (Volumes 1 = touching faces only, no shared solid): /'
shot open     "50,27,5,55,0,25,330"   view-open.png
shot closed   "50,27,8,60,0,25,330"   view-closed.png
shot closed   "50,27,8,75,0,205,330"  view-closed-back.png
shot assembly "50,27,8,0,0,0,300"     view-top.png
shot section  "50,45,8,75,0,180,240"    view-section.png
ls -la *.stl *.png
