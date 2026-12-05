#!/usr/bin/env python3
"""Identify a target, create its workspace outside the toolkit, and install the agent skill."""
import hashlib
import re
import shutil
import struct
import sys
from pathlib import Path
from pe_image import Image

ROOT = Path(__file__).resolve().parent.parent
PARTS = ("static_shock.py", "build.py", "build_wasm.py", "requirements.txt", "project.toml", "pipeline", "runtime", "web", "schemas")


def inspect(path):
    path = Path(path).resolve()
    data = path.read_bytes()
    info = {"path": str(path), "size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "kind": "unknown", "route": "unsupported", "next": []}
    if data[:3] in (b"FWS", b"CWS", b"ZWS"):
        info.update(kind="swf", version=data[3], route="flash", next=["init", "flash <swf> 300 --png <file>", "native <swf> --dir <workspace>"])
    elif data[:2] == b"MZ":
        try:
            im = Image(path)
        except (ValueError, struct.error) as error:
            info["error"] = str(error)
            return info
        managed = struct.unpack_from("<I", data, im.opt + (224 if im.is_64 else 208))[0] != 0
        info.update(kind="pe", arch=im.arch, image_base=hex(im.base), entry=hex(im.entry), image_end=hex(im.base + im.image_size), managed=managed, sections=[s[0] for s in im.secs], code=[[hex(va), hex(va + vsize)] for name, vsize, va, _, _ in im.secs if im._chars[name] & 0x20000000])
        if im.arch == "x86" and not managed:
            info.update(route="x86", next=["init", "doctor", "discover | ida | analyze", "all", "run"])
    return info


def init(target, dest):
    info, dest = inspect(target), Path(dest).resolve()
    if info["route"] == "unsupported":
        sys.exit("unsupported target: %s" % info["path"])
    if dest == ROOT or ROOT in dest.parents:
        sys.exit("the workspace must be outside the toolkit")
    if (dest / "static_shock.py").exists():
        sys.exit("workspace already initialised: %s" % dest)
    dest.mkdir(parents=True, exist_ok=True)
    skip = shutil.ignore_patterns("__pycache__", "*.pyc", "api_gen.c")
    for name in PARTS:
        src = ROOT / name
        shutil.copytree(src, dest / name, ignore=skip, dirs_exist_ok=True) if src.is_dir() else shutil.copy2(src, dest / name)
    source = Path(info["path"])
    shutil.copy2(source, dest / source.name)
    stem = re.sub(r"[^A-Za-z0-9_-]", "", source.stem) or "Target"
    values = {"name": '"%s"' % stem}
    if info["route"] == "x86":
        base, end = int(info["image_base"], 16), int(info["image_end"], 16)
        values.update(exe='"%s"' % source.name, host_exe='"%sHost.exe"' % stem, host_name='"%s"' % stem, image_base=hex(base), entry=info["entry"], code_lo=min((c[0] for c in info["code"]), key=lambda v: int(v, 16)), code_hi=max((c[1] for c in info["code"]), key=lambda v: int(v, 16)), image_end=hex(end))
    else:
        values.update(swf='"%s"' % source.name)
    toml = dest / "project.toml"
    text = toml.read_text(encoding="utf-8")
    for key, value in values.items():
        text = re.sub(r"(?m)^(%s\s*=\s*)[^\r\n]*" % key, lambda m: m.group(1) + value, text, count=1)
    toml.write_text(text, encoding="utf-8")
    return dict(info, workspace=str(dest), target=str(dest / source.name))


def install_skill(dest):
    out = Path(dest).resolve() / "static-shock"
    shutil.copytree(ROOT / "skills" / "static-shock", out, dirs_exist_ok=True)
    skill = out / "SKILL.md"
    skill.write_text(skill.read_text(encoding="utf-8").replace("{{TOOLKIT}}", ROOT.as_posix()), encoding="utf-8")
    return str(out)
