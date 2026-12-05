#!/usr/bin/env python3
"""Run a SWF twice in the headless Flash player with the same scripted input and require the same frame hash and PNG bytes."""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent


def run(exe, swf, ticks, inputs, png):
    env = dict(os.environ, FLASH_INPUT=inputs)
    out = subprocess.run([str(Path(exe).resolve()), str(Path(swf).resolve()), str(ticks), "--png", str(Path(png).resolve())], capture_output=True, text=True, env=env, timeout=1800).stderr
    m = re.search(r"fnv1a=([0-9a-f]+)", out)
    return m.group(1) if m else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "bin" / "flashrun.exe"))
    ap.add_argument("--swf", default=os.environ.get("SS_SWF", ""))
    ap.add_argument("--ticks", type=int, default=3200)
    ap.add_argument("--input", default=os.environ.get("FLASH_INPUT", ""))
    ap.add_argument("--out", default=str(ROOT / "build"))
    a = ap.parse_args()
    if not a.swf or not Path(a.swf).is_file():
        print("skipped: no SWF (set --swf or SS_SWF)")
        return 0
    if not Path(a.exe).is_file():
        sys.exit("flashrun not found: %s" % a.exe)
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    runs = [(run(a.exe, a.swf, a.ticks, a.input, out / ("determinism%d.png" % i)), out / ("determinism%d.png" % i)) for i in (1, 2)]
    hashes = [h for h, _ in runs]
    same_png = runs[0][1].read_bytes() == runs[1][1].read_bytes()
    print("hashes: %s %s png_identical=%s" % (hashes[0], hashes[1], same_png))
    return 0 if hashes[0] and hashes[0] == hashes[1] and same_png else 1


if __name__ == "__main__":
    sys.exit(main())
