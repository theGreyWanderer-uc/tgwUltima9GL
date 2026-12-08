"""Check that the reshaped interface's code measures in grid units, not pixels.

Run by u9gl/build.sh before compiling; exits 1 on any error.

The engine lays its interface out on a 640x480 grid whatever the screen size, so a size,
distance or allowance written in grid units means the same at 1920, 2560 and 5120 wide. A
bare pixel count does not: an 8-pixel allowance for the cursor was 2 grid units at 2560 wide
and 1 at 5120, where it never matched, and the interface went wrong again (2026-12-01).

Inside each stretch marked "ui-units: begin" ... "ui-units: end", every decimal literal must
be either scale-free (ALLOWED below: 0, 0.5, 1, the grid's 640 and 480, the 4:3 ratio,
percentages, float tolerances), or stand on a line that says it is in grid units: the word
"grid", a gw / gh variable, run_gw( / run_gh(, or a UI_*_GW / UI_*_GH name. A pixel number
that is meant goes on a line marked "px-ok" with the reason.

Not caught: a pixel offset written with an allowed number (a 1.0f step past an edge); review
those by eye.

Usage: python tools/check_ui_units.py   (from anywhere)
"""

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = [
    os.path.join(ROOT, "u9gl", "src", "gl", "glraster.c"),
    os.path.join(ROOT, "u9gl", "src", "gl", "glmousemap.c"),
]

ALLOWED = {
    "0.0", "0.5", "1.0", "0.25", "0.9",
    "640.0", "480.0", "639.9", "479.9",
    "4.0", "3.0",
    "100.0",
    "1e30", "1e-6", "0.001",
}

LITERAL = re.compile(r"(?<![\w.])(\d+\.\d*|\d+(?:\.\d*)?e-?\d+)f\b")
GRID_LINE = re.compile(r"grid|\bg[wh]\b|run_g[wh]\(|\bUI_\w*_G[WH]\b|px-ok", re.IGNORECASE)


def check(path):
    errors, regions, inside = [], 0, False
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            if "ui-units: begin" in line:
                inside, regions = True, regions + 1
                continue
            if "ui-units: end" in line:
                inside = False
                continue
            if not inside or GRID_LINE.search(line):
                continue
            code = line.split("/*")[0].split("//")[0]
            for m in LITERAL.finditer(code):
                value = m.group(1).rstrip(".")
                if "." not in value and "e" not in value:
                    value += ".0"
                if value not in ALLOWED:
                    errors.append(f"{os.path.relpath(path, ROOT)}:{n}: {m.group(0)} is neither scale-free nor"
                                  f" marked as grid units - a pixel count changes meaning with the resolution;"
                                  f" write it in grid units, or mark the line px-ok with the reason")
    if inside:
        errors.append(f"{os.path.relpath(path, ROOT)}: a ui-units region is not closed")
    if regions == 0:
        errors.append(f"{os.path.relpath(path, ROOT)}: no ui-units region found - markers removed?")
    return errors


def main():
    errors = []
    for path in FILES:
        errors += check(path)
    for e in errors:
        print("ui units: ERROR " + e)
    if errors:
        print(f"ui units: {len(errors)} error(s)")
        return 1
    print("ui units: interface sizes in grid units - consistent")
    return 0


if __name__ == "__main__":
    sys.exit(main())
