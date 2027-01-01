#!/usr/bin/env python3
"""Pack what `make` and `make world` built for an Amiga: build/release/amifs.lha is a drawer to unpack
anywhere, with an icon for each processor and the scenery of HOME. Each other part of the country is an
archive of its own, amifs-PART.lha, which adds its files to that drawer when it is unpacked in the same place. LHA is the command of an lha that can pack; if not
given, it is the one in the Docker image of the Amiga compiler.

    tools/release.py [VERSION]          VERSION is said in the guide"""
import os
import re
import shutil
import subprocess
import sys
import textwrap
from pathlib import Path

from icon import DRAWER, PROJECT, TOOL, aircraft, icon, leaf

ROOT = Path(__file__).parent.parent
BUILD, OUT = ROOT / "build", ROOT / "build/release"
STACK = 256 * 1024
HOME = "scotland"
IMAGE = re.search(r"container: (\S+)", (ROOT / ".github/workflows/build.yml").read_text()).group(1)

GUIDE = """\
AmiFS, a flight simulator for accelerated Amigas
================================================
{version}
This is a TEST RELEASE. It has been run on a real Amiga with a 68060, but never
on a real 68030, so please say how it goes:
https://github.com/terriblefire/amiflightsim/issues

You need a 68030 at 50 MHz or better, the AGA chips, a PAL screen, Kickstart
3.0 or later, and 8 MB of fast RAM, better 16. No FPU is needed.

There is nothing to install. Keep the files of this drawer together and
double-click

    AmiFS-030   on a 68030 or 68040
    AmiFS-060   on a 68060, with its 68060.library in place as usual

Esc brings up the menu, and QUIT there ends it. It writes nothing to your disk
but the flights you save, in the drawer "flights" beside it. To get rid of it,
delete the drawer.

THE SCENERY is in the drawer "scenery", with a drawer for each part of the country,
and AmiFS uses those that are there. This archive has Scotland. To add another part,
unpack its archive in the same place as this one:

    amifs-england-wales.lha     England, Wales and the Isle of Man
    amifs-ireland.lha           so far Northern Ireland

To take a part away, delete its drawer; keep the others. Where there is none it
is open sea, and flights cannot start there. All of them take 115 MB of disk.

THE VOICE of the radio is AmiFS-voice, which AmiFS starts by itself. It takes 3 MB of
memory. Delete it if you would rather read, or if memory is short.
It speaks with Flite by Carnegie Mellon University: Flite.txt is its licence.

There is no engine sound yet. The scenery is from real data that is simplified and goes out of date. NEVER USE IT FOR REAL
NAVIGATION. Credits.txt there says where it comes from, and COPYING is the licence
of the programs, GPL version 2 or later. Their source is at
https://github.com/terriblefire/amiflightsim


"""


def plain(markdown):
    """The README's words for a screen of 77 characters: tables in columns, no marks."""
    out = []
    for block in re.sub(r"[`*]", "", markdown).strip().split("\n\n"):
        lines = block.splitlines()
        if lines[0].startswith("|"):
            rows = [[c.strip() for c in re.split(r"(?<!\\)\|", l)[1:-1]] for l in lines if not l.startswith("|-")]
            wide = max(len(r[0]) for r in rows)
            for key, does in rows:
                if does or key != "Control":
                    out += textwrap.wrap(does, 77, initial_indent=f"  {key:{wide}}  ", subsequent_indent=" " * (wide + 4))
        else:
            out += textwrap.wrap(" ".join(lines), 77)
        out.append("")
    return "\n".join(out)


def main():
    version = f"\nVersion {sys.argv[1]}\n" if len(sys.argv) > 1 else ""
    flying = re.search(r"^## Flying it\n(.*?)^## ", (ROOT / "README.md").read_text(), re.S | re.M).group(1)
    guide = GUIDE.format(version=version) + "FLYING IT\n\n" + plain(flying)
    shutil.rmtree(OUT, ignore_errors=True)
    drawer = OUT / "AmiFS"
    drawer.mkdir(parents=True)
    (OUT / "AmiFS.info").write_bytes(icon(DRAWER, aircraft(), window=(60, 40, 330, 130)))
    for number, x in (("030", 20), ("060", 110)):
        shutil.copyfile(BUILD / f"amifs.{number}", drawer / f"AmiFS-{number}")
        (drawer / f"AmiFS-{number}").chmod(0o755)
        (drawer / f"AmiFS-{number}.info").write_bytes(icon(TOOL, aircraft(number), x, 12, STACK))
    (drawer / "ReadMe.txt").write_text(guide, encoding="latin-1")
    (drawer / "ReadMe.txt.info").write_bytes(icon(PROJECT, leaf(), 215, 22, 8192, "SYS:Utilities/MultiView"))
    shutil.copyfile(ROOT / "COPYING", drawer / "COPYING")
    shutil.copyfile(BUILD / "AmiFS-voice", drawer / "AmiFS-voice")
    (drawer / "AmiFS-voice").chmod(0o755)
    (drawer / "Flite.txt").write_text("AmiFS-voice contains Flite, changed for AmiFS: tools/flite.py in its source has the changes.\n\n"
                                      + (BUILD / "flite/COPYING").read_text(encoding="latin-1"), encoding="latin-1")
    scenery = drawer / "scenery"
    scenery.mkdir()
    for part in (BUILD / "world").glob("*/"):
        shutil.copytree(part, scenery / part.name)
    for kind in ("nav", "plans"):
        shutil.copyfile(BUILD / f"world/uk.{kind}", scenery / f"uk.{kind}")
    # it has to go with every part
    (scenery / "Credits.txt").write_text((BUILD / "world/uk.credits.txt").read_text(), encoding="latin-1")
    lha = os.environ["LHA"].split() if "LHA" in os.environ else [
        "docker", "run", "--rm", "--platform", "linux/amd64", "-u", f"{os.getuid()}:{os.getgid()}",
        "-v", f"{OUT}:/w", "-w", "/w", IMAGE, "/opt/amiga/bin/lha"]
    credits = "AmiFS/scenery/Credits.txt"
    parts = {p.name: [str(f.relative_to(OUT)) for f in sorted(p.iterdir())] for p in sorted(scenery.iterdir()) if p.is_dir()}
    others = {part: [*files, credits] for part, files in parts.items() if part != HOME}
    first = ["AmiFS.info", *(f"AmiFS/{p.name}" for p in sorted(drawer.iterdir()) if p != scenery),
             *(f"AmiFS/scenery/{name}" for name in ("uk.nav", "uk.plans")), *parts[HOME], credits]
    for name, files in {"amifs": first, **{f"amifs-{part}": files for part, files in others.items()}}.items():
        subprocess.run([*lha, "aq1", f"{name}.lha", *files], cwd=OUT, check=True)
        print(f"{OUT / name}.lha: {(OUT / f'{name}.lha').stat().st_size / 1e6:.1f} MB")


main()
