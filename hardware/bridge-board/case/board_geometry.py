#!/usr/bin/env python3
"""Read what the case needs from bridge-board.kicad_pcb and write case/board_geometry.json.

Run inside the kicad/kicad:9.0 image (needs pcbnew). Coordinates are mm from the board's
top-left corner, x to the right, y down, as in the README and the reviews.
"""
import json
import pcbnew

b = pcbnew.LoadBoard("bridge-board.kicad_pcb")
mm = pcbnew.ToMM
edge = b.GetBoardEdgesBoundingBox()
ox, oy = mm(edge.GetX()), mm(edge.GetY())
out = {"board": {"w": round(mm(edge.GetWidth()), 2), "h": round(mm(edge.GetHeight()), 2)}, "parts": {}, "holes": []}
WANT = ("J", "SW", "D", "U6", "H", "FID", "MH")
for fp in b.GetFootprints():
    ref = fp.GetReference()
    if not ref.startswith(WANT):
        continue
    cy = fp.GetCourtyard(pcbnew.F_CrtYd)
    bb = cy.BBox() if cy.OutlineCount() else fp.GetBoundingBox(False)
    pads = [(p.GetNumber(), round(mm(p.GetPosition().x) - ox, 3), round(mm(p.GetPosition().y) - oy, 3),
             round(mm(p.GetDrillSize().x), 2)) for p in fp.Pads()]
    out["parts"][ref] = {
        "value": fp.GetValue(), "footprint": str(fp.GetFPID().GetLibItemName()),
        "at": [round(mm(fp.GetPosition().x) - ox, 3), round(mm(fp.GetPosition().y) - oy, 3)],
        "rot": fp.GetOrientationDegrees(),
        "courtyard": [round(mm(bb.GetX()) - ox, 2), round(mm(bb.GetY()) - oy, 2),
                      round(mm(bb.GetRight()) - ox, 2), round(mm(bb.GetBottom()) - oy, 2)],
        "pads": pads if ref.startswith(("J8", "J9", "H", "MH", "SW")) else len(pads),
    }
    for p in fp.Pads():
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH and mm(p.GetDrillSize().x) > 2.5:
            out["holes"].append([round(mm(p.GetPosition().x) - ox, 3), round(mm(p.GetPosition().y) - oy, 3),
                                 round(mm(p.GetDrillSize().x), 2)])
json.dump(out, open("case/board_geometry.json", "w"), indent=1)
print(json.dumps(out["board"]), "holes", out["holes"])
for r, p in sorted(out["parts"].items()):
    print(r, p["value"][:22], p["at"], p["rot"], "crtyd", p["courtyard"], p["pads"] if isinstance(p["pads"], list) and len(p["pads"]) <= 14 else "")
