#!/usr/bin/env python3
"""Pack what `make` and `make world` built as build/release/amifs.lha: a drawer to unpack anywhere
on an Amiga, with an icon for each processor. LHA is the command of an lha that can pack; if not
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

There is no sound yet. The scenery is 104 km square round Glasgow Prestwick,
from real data that is simplified and goes out of date. NEVER USE IT FOR REAL
NAVIGATION. Credits.txt says where it comes from, and COPYING is the licence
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
    for kind in ("world", "nav", "plans"):
        shutil.copyfile(BUILD / f"world/egpk.{kind}", drawer / f"egpk.{kind}")
    credits = (BUILD / "world/egpk.credits.txt").read_text()
    (drawer / "Credits.txt").write_text(credits, encoding="latin-1")
    lha = os.environ["LHA"].split() if "LHA" in os.environ else [
        "docker", "run", "--rm", "--platform", "linux/amd64", "-u", f"{os.getuid()}:{os.getgid()}",
        "-v", f"{OUT}:/w", "-w", "/w", IMAGE, "/opt/amiga/bin/lha"]
    subprocess.run([*lha, "aq1", "amifs.lha", "AmiFS.info", "AmiFS"], cwd=OUT, check=True)
    print(f"{OUT / 'amifs.lha'}: {(OUT / 'amifs.lha').stat().st_size / 1e6:.1f} MB")


main()
