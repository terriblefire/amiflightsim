#!/usr/bin/env python3.11
"""Run AmiFS in an emulator and fly it from the command line.

  drive.py start [--cpu 68060] [--window] [--silent] [--at X,Y,FEET,HEADING]
                             hidden, and at the holding point, unless told otherwise; X and Y in
                             metres from the middle of the main runway. It has its voice,
                             if that is built, but not when --silent
  drive.py keys STEP...      M  a tap; G:25  held for 25/50 s; +A  held down until -A; wait:50
  drive.py shot FILE.png     what is on the Amiga's screen
  drive.py state             numbers: height, speed, needles...
  drive.py stop

shot and state can go in a call of keys: M wait:20 shot:map.png state (always as it is at the end)
It stops only the emulator that it started."""
import os
import shutil
import signal
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HD = ROOT / "build/drive"
ENV = ROOT / "build/drive.env"            # the Amiga's global variables
PID = ROOT / "build/drive.pid"
KEYS = dict(zip("1234567890-=", range(0x01, 0x0d))) | dict(zip("QWERTYUIOP[]", range(0x10, 0x1c)))
KEYS |= dict(zip("ASDFGHJKL", range(0x20, 0x29))) | dict(zip("ZXCVBNM,.", range(0x31, 0x3a)))
KEYS |= {f"F{i + 1}": 0x50 + i for i in range(10)}
KEYS |= {"RETURN": 0x44, "ESC": 0x45, "UP": 0x4c, "DOWN": 0x4d, "RIGHT": 0x4e, "LEFT": 0x4f, "SPACE": 0x40,
         "DEL": 0x46, "SHIFT": 0x60}


def running():
    """The process id of our emulator, or None. Another program may have the number by now."""
    if not PID.exists():
        return None
    pid = int(PID.read_text())
    seen = subprocess.run(["ps", "-o", "command=", "-p", str(pid)], capture_output=True, text=True).stdout
    return pid if str(HD) in seen else None


def start(args):
    if running():
        raise SystemExit("it is running already: drive.py stop")
    cpu = args[args.index("--cpu") + 1] if "--cpu" in args else "68030"
    for d in (HD, ENV):
        shutil.rmtree(d, ignore_errors=True)
    ENV.mkdir(parents=True)
    (HD / "s").mkdir(parents=True)
    at = args[args.index("--at") + 1].replace(",", " ") if "--at" in args else ""
    shutil.copy(ROOT / f"build/amifs.{cpu[2:]}", HD / "amifs")
    shutil.copy(ROOT / "build/sendkeys", HD)
    if (ROOT / "build/AmiFS-voice").exists() and "--silent" not in args:
        shutil.copy(ROOT / "build/AmiFS-voice", HD)
    subprocess.run([ROOT / "tests/put_scenery.sh", HD], cwd=ROOT, check=True)
    (HD / "s/startup-sequence").write_text(f"run >NIL: sendkeys FOLLOW\namifs >out.txt REPORT {at}\n")
    aimatic = Path(os.environ.get("AIMATIC", Path.home() / "git/aimatic"))
    env = os.environ | {"AMIFS_CPU": cpu, "AIMATIC_FSUAE": str(ROOT / "tests/fsuae.sh"),
                        "AIMATIC_HEADLESS": "0" if "--window" in args else "1"}
    with open(ROOT / "build/drive.log", "w") as log:
        p = subprocess.Popen([aimatic / "kit/run.sh", "a1200", HD, f"--base_dir={ROOT}/build/drive.fsuae",
                              f"--hard_drive_1={ENV}", "--hard_drive_1_label=ENV"], env=env, stdout=log, stderr=log,
                             stdin=subprocess.DEVNULL, start_new_session=True)
    PID.write_text(str(p.pid))
    do(["wait:100"], 60)
    print(do(["state"], 60))


def picture(raw, out):
    import numpy as np
    from PIL import Image

    data = raw.read_bytes()
    w, h, _, depth = struct.unpack(">4I", data[:16])
    palette = (np.frombuffer(data[16:16 + 3072], ">u4").reshape(256, 3) >> 24).astype(np.uint8)
    planes = np.frombuffer(data[16 + 3072:], np.uint8).reshape(depth, h, -1)
    pixels = sum(np.unpackbits(planes[i], axis=1)[:, :w].astype(np.uint8) << i for i in range(depth))
    Image.fromarray(palette[pixels]).resize((w * 2, h * 2), 0).save(out)


def do(steps, patience=20):
    """Do the steps; returns the last state asked for."""
    if not running():
        raise SystemExit("it is not running: drive.py start")
    out, shots, ticks = [], [], 0
    for s in steps:
        name, _, arg = s.partition(":")
        if name == "wait":
            out.append(s)
            ticks += int(arg)
        elif name == "shot":
            shots.append((f"shot{len(shots)}", arg))
            out.append(f"shot:shot{len(shots) - 1}")
        elif name == "state":
            continue
        elif len(s) > 1 and s[0] in "+-":
            out.append(("down" if s[0] == "+" else "up") + f":{KEYS[s[1:].upper()]:x}")
        else:
            code, held = KEYS[name.upper()], int(arg or 3)
            out += [f"down:{code:x}", f"wait:{held}", f"up:{code:x}", "wait:3"]
            ticks += held + 3
    (HD / "done").unlink(missing_ok=True)
    (HD / "steps.new").write_text(" ".join(out))
    (HD / "steps.new").rename(HD / "steps")
    end = time.monotonic() + ticks / 50 * 2 + patience
    while not (HD / "done").exists():
        if time.monotonic() > end or not running():
            raise SystemExit("no answer from the Amiga; see build/drive.log")
        time.sleep(0.02)
    for raw, file in shots:
        picture(HD / raw, file)
    if "state" not in steps:
        return ""
    while time.monotonic() < end + patience:        # it may be just being written
        text = (ENV / "amifs").read_text() if (ENV / "amifs").exists() else ""
        if "want=" in text:
            return text
        time.sleep(0.05)
    raise SystemExit("AmiFS does not say how it is; see build/drive.log")


def stop():
    pid = running()
    if pid:
        os.killpg(pid, signal.SIGTERM)
    PID.unlink(missing_ok=True)


if __name__ == "__main__":
    what, *rest = sys.argv[1:] or ["help"]
    if what == "start":
        start(rest)
    elif what == "keys":
        print(do(rest))
    elif what == "shot":
        do([f"shot:{rest[0]}"])
    elif what == "state":
        print(do(["state"]))
    elif what == "stop":
        stop()
    else:
        print(__doc__)
