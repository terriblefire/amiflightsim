#!/usr/bin/env python3
"""gen_spoken.py FILE: how to read names, from data/*/spoken.txt."""
import sys
from pathlib import Path

words = {}
for path in sorted((Path(__file__).parent.parent / "data").glob("*/spoken.txt")):
    for line in path.read_text().splitlines():
        if line and not line.startswith("#"):
            name, read = line.split(" ", 1)
            words[name] = read
lines = [f'\t{{ "{name}", "{words[name]}" }},\n' for name in sorted(words)]
Path(sys.argv[1]).write_text("/* made by tools/gen_spoken.py */\nextern const char *const spoken_names[][2];\n"
                             "const char *const spoken_names[][2] = {\n" + "".join(lines) + "\t{ 0, 0 }\n};\n")
