#!/bin/bash
# Rebuild the board files. Needs Docker; KiCad itself is not installed here.
#   ./build.sh          schematic, ERC, PDF, netlist; then DRC, gerbers, renders of the board as it is
#   ./build.sh route    the same, but first place the parts again and re-route the board
#                       (Freerouting 1.9.0, a few minutes; needs java and xvfb-run on the host)
cd "$(dirname "$0")" || exit 1
run() { docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD":/w -w /w --entrypoint "$1" kicad/kicad:9.0 "${@:2}"; }

run python3 gen_sch.py || exit 1
run kicad-cli sch erc --severity-all --exit-code-violations -o erc.rpt bridge-board.kicad_sch; echo "erc exit $?"
run kicad-cli sch export pdf -o bridge-board.pdf bridge-board.kicad_sch
run kicad-cli sch export netlist -o bridge-board.net bridge-board.kicad_sch

if [ "$1" = route ]; then
  JAR=${FREEROUTING_JAR:-/tmp/freerouting/fr190.jar}
  if [ ! -s "$JAR" ]; then
    mkdir -p "$(dirname "$JAR")"
    curl -sL -o "$JAR" https://github.com/freerouting/freerouting/releases/download/v1.9.0/freerouting-1.9.0.jar || exit 1
  fi
  run python3 gen_pcb.py place || exit 1
  rm -f route.ses
  # -da: no usage analytics. It still asks GitHub whether a newer version exists.
  xvfb-run -a java -jar "$JAR" -de route.dsn -do route.ses -mp 40 -da 2>&1 | grep -i 'completed\|error'
  rm -rf logs freerouting.json
  [ -s route.ses ] || { echo "routing failed: no route.ses"; exit 1; }
  run python3 gen_pcb.py finish || exit 1
fi

run kicad-cli pcb drc --severity-all --exit-code-violations -o drc.rpt bridge-board.kicad_pcb
rc=$?; echo "drc exit $rc"
# Never export fabrication files from a board that fails its own checks.
[ "$rc" -eq 0 ] || { echo "DRC failed: not exporting gerbers"; exit 1; }
mkdir -p gerbers
run kicad-cli pcb export gerbers -o gerbers/ \
  --layers F.Cu,B.Cu,F.Paste,B.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts bridge-board.kicad_pcb
run kicad-cli pcb export drill -o gerbers/ --format excellon --excellon-separate-th --generate-map --map-format pdf \
  bridge-board.kicad_pcb
run kicad-cli pcb export pos -o gerbers/positions.csv --format csv --units mm --side front bridge-board.kicad_pcb
run kicad-cli pcb export step -o bridge-board.step --subst-models --force bridge-board.kicad_pcb
run kicad-cli pcb render --side top --width 1600 --height 1100 --quality basic -o board-top.png bridge-board.kicad_pcb
run kicad-cli pcb render --side bottom --width 1600 --height 1100 --quality basic -o board-bottom.png bridge-board.kicad_pcb
