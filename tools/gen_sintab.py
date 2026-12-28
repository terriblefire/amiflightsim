#!/usr/bin/env python3.11
"""Write the quarter-wave Q14 sine table as C, so every build uses the same values."""
import math
import sys

STEPS = 1024  # per quarter turn

values = [round(math.sin(math.pi / 2 * i / STEPS) * 16384) for i in range(STEPS + 1)]
with open(sys.argv[1], "w") as out:
    out.write('#include "core/fixed.h"\n\nconst int16_t fx_sintab[%d] = {\n' % len(values))
    for i in range(0, len(values), 12):
        out.write("\t" + ", ".join(map(str, values[i:i + 12])) + ",\n")
    out.write("};\n")
