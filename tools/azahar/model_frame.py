#!/usr/bin/env python3
"""Capture one model-view frame from Azahar and report a digest.

The PICA200 draw path (`src/ctr/model_view.c`) is host-unverifiable: the mesh and
texel bytes are proven by the headless tool, but whether PICA200 turns them into
pixels needs a GPU. Azahar runs the same `.3dsx` the console runs, so its
composited frame is `verified-emulator` evidence — never `verified-hardware`,
and its frame pacing is the emulator's, so nothing here is a timing claim.

The app draws the model before anything else when `model.nsbmd` is staged, so a
capture a few seconds after launch lands on the model view.

    python3 tools/azahar/model_frame.py --artifact build/ctr-bank/dqix3ds-bank.3dsx \
        --stage build/tmp/extract-usa/files/data/enemy/z077a_e2.chr \
        --out build/azahar/model-frame.png

Nothing ROM-derived is written into the repository: `--out` is expected to point
into the ignored `build/` tree, and the staged copy is removed unless
`--keep-stage` is given.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))

import smoke  # noqa: E402

MODEL_REL = Path("3ds") / "dqix3ds" / "model.nsbmd"
NOTE_REL = Path("3ds") / "dqix3ds" / "model-view.txt"
MESH_REL = Path("3ds") / "dqix3ds" / "model-mesh.txt"
DISTANCE_REL = Path("3ds") / "dqix3ds" / "model-distance.txt"
BG = (0x20, 0x20, 0x30)  # the view's clear colour, model_view.c


def top_screen(width, height, color, rows):
    """Azahar composites both screens; the top one is the upper half."""
    half = height // 2
    return width, half, color, rows[:half]


def fraction_black(rows):
    """Share of near-black pixels: the view's console before the 3D screen."""
    black = total = 0
    for row in rows:
        for x in range(0, len(row) - 2, 3):
            total += 1
            if row[x] < 12 and row[x + 1] < 12 and row[x + 2] < 12:
                black += 1
    return (black / float(total)) if total else 0.0


def fraction_white(rows):
    """Share of pixels that are near-white: the frame before the GPU presents."""
    white = total = 0
    for row in rows:
        for x in range(0, len(row) - 2, 3):
            total += 1
            if row[x] >= 250 and row[x + 1] >= 250 and row[x + 2] >= 250:
                white += 1
    return (white / float(total)) if total else 0.0


def fraction_off(width, rows, colour):
    """Share of pixels that differ from `colour` (RGB rows, 3 bytes a pixel)."""
    off = total = 0
    for row in rows:
        for x in range(0, len(row) - 2, 3):
            total += 1
            if (row[x], row[x + 1], row[x + 2]) != colour:
                off += 1
    return (off / float(total)) if total else 0.0


TEXTURE_RE = re.compile(
    r"texture=(\S+) (\d+)x(\d+) format=(\d+) palette=(-?\d+)")


def parse_note(text):
    """Return {mesh: {...digest fields...}} from the view's own note file.

    The texture's size, format and palette sit after its name as a bare group
    (`texture=z028b_02 32x64 format=3 palette=1`), so they are read with one
    pattern instead of pretending each is a `key=value` token.
    """
    draws = {}
    for line in text.splitlines():
        if not line.startswith("draw ") or "mesh=" not in line:
            continue
        fields = {}
        for part in line.split():
            if "=" in part:
                key, value = part.split("=", 1)
                fields[key] = value
        match = TEXTURE_RE.search(line)
        if match is not None:
            fields["texture"] = match.group(1)
            fields["width"] = match.group(2)
            fields["height"] = match.group(3)
            fields["format"] = match.group(4)
            fields["palette"] = match.group(5)
        if "mesh" in fields:
            draws[int(fields["mesh"])] = fields
    return draws


COMPARED = ("shape", "verts", "indices", "vertex_digest", "texture",
            "width", "height", "format", "palette", "texel_digest")


def compare_note(text, expect_path):
    """Check the note against a committed digest table; return the mismatches.

    A wrong decode, a wrong pairing or a wrong palette has to fail loudly here:
    the frame alone cannot tell two palettes apart at this size.
    """
    expected = json.loads(Path(expect_path).read_text())
    wanted = {int(d["mesh"]): d for d in expected["draws"]}
    got = parse_note(text)
    problems = []
    for mesh in sorted(wanted):
        if mesh not in got:
            problems.append("mesh %d was not drawn" % mesh)
            continue
        for key in COMPARED:
            want = str(wanted[mesh][key])
            have = str(got[mesh].get(key))
            if want != have:
                problems.append("mesh %d %s: expected %s, got %s"
                                % (mesh, key, want, have))
    for mesh in sorted(set(got) - set(wanted)):
        problems.append("mesh %d was drawn but is not in the table" % mesh)
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifact", required=True, help="the .3dsx to run")
    parser.add_argument("--stage", required=True,
                        help="a container holding a BMD0 (copied to model.nsbmd)")
    parser.add_argument("--out", required=True, help="PNG to write (use build/)")
    parser.add_argument("--azahar", default=None)
    parser.add_argument("--wait", type=float, default=8.0,
                        help="seconds between launch and capture")
    parser.add_argument("--mesh", type=int, default=-1,
                        help="draw only this shape index (default: every one)")
    parser.add_argument("--distance", type=float, default=None,
                        help="camera distance; the view's default is 2.2")
    parser.add_argument("--expect", default=None,
                        help="JSON from benchmarks/ to check the note against")
    parser.add_argument("--keep-stage", action="store_true")
    args = parser.parse_args(argv)

    exe = smoke.find_azahar(args.azahar)
    if exe is None:
        print("error: azahar.exe not found", file=sys.stderr)
        return 2
    artifact = Path(args.artifact).resolve()
    if not artifact.is_file():
        print("error: no artifact at " + str(artifact), file=sys.stderr)
        return 2
    stage = Path(args.stage)
    if not stage.is_file():
        print("error: no model container at " + str(stage), file=sys.stderr)
        return 2

    smoke.ensure_profile(exe)
    sdmc = smoke.resolve_sdmc(exe, None)
    target = sdmc / MODEL_REL
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(stage, target)
    print("stage:    %s -> %s" % (stage.name, target))
    selector = sdmc / MESH_REL
    if args.mesh >= 0:
        selector.write_text("%d\n" % args.mesh, encoding="ascii")
        print("mesh:     the view draws only shape %d" % args.mesh)
    distance = sdmc / DISTANCE_REL
    if args.distance is not None:
        distance.write_text("%.3f\n" % args.distance, encoding="ascii")
        print("distance: the view draws at %.3f" % args.distance)

    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    log_path = out.with_suffix(".log")
    proc = None
    try:
        with open(log_path, "wb") as log:
            proc = subprocess.Popen([str(exe), "-w", str(artifact)],
                                    cwd=str(exe.parent), stdout=log,
                                    stderr=subprocess.STDOUT)
        client = None
        frame = None
        problem = "RPC did not answer"
        deadline = time.time() + args.wait + 20.0
        while time.time() < deadline:
            time.sleep(2.0)
            if proc.poll() is not None:
                problem = "the app exited before the capture"
                break
            try:
                if client is None:
                    client = smoke.rpc_client(exe)
                frame = smoke.grab_frame(client)
            except Exception as exc:  # RPC is up only once a title is running
                problem = "%s: %s" % (type(exc).__name__, exc)
                frame = None
                continue
            # A capture taken while the app is still bringing up the display is
            # a real frame of the wrong moment, not evidence: wait for one that
            # shows something other than the clear colour.
            top_rows = frame[3][: frame[1] // 2]
            # A white screen is the frame before the app presents anything, and
            # it passes a plain "differs from the clear colour" test.
            # Before the 3D view replaces it, the top screen is the text console:
            # mostly black with white glyphs, and it also passes the test above.
            if (fraction_white(top_rows) < 0.9
                    and fraction_black(top_rows) < 0.5
                    and fraction_off(frame[0], top_rows, BG) > 0.001):
                break
            if time.time() > deadline:
                break
            frame = None
        if frame is None:
            print("error: no frame (%s); log: %s" % (problem, log_path),
                  file=sys.stderr)
            return 1

        full_w, full_h, color, full_rows = frame
        width, height, color, rows = top_screen(*frame)
        flat = b"".join(bytes(row) for row in rows)
        top = fraction_off(width, rows, BG)
        bottom = fraction_off(full_w, full_rows[full_h // 2:], BG)
        out.write_bytes(smoke.png_encode(width, height, color, rows))
        out.with_name(out.stem + "-full.png").write_bytes(
            smoke.png_encode(full_w, full_h, color, full_rows))
        print("frame:    %dx%d composite, %dx%d top screen"
              % (full_w, full_h, width, height))
        print("digest:   %s (SHA-256 prefix of the top screen's RGB)"
              % hashlib.sha256(flat).hexdigest()[:16])
        print("fraction: top %.4f / bottom %.4f differ from the clear colour"
              % (top, bottom))
        print("png:      " + str(out))
        note = sdmc / NOTE_REL
        problems = []
        if note.is_file():
            text = note.read_text()
            print("note:     " + " | ".join(text.split()))
            if args.expect:
                problems = compare_note(text, Path(args.expect))
            note.unlink()
        else:
            print("note:     the app wrote no %s" % NOTE_REL.as_posix())
            problems = ["no note file"]
        for problem in problems:
            print("mismatch: " + problem)
        if problems:
            return 1
        return 0 if top > 0.001 else 1
    finally:
        if proc is not None and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
        for path in (selector, distance, sdmc / NOTE_REL):
            try:
                path.unlink()
            except OSError:
                pass
        if not args.keep_stage:
            try:
                target.unlink()
                print("stage:    removed " + str(target))
            except OSError:
                pass


if __name__ == "__main__":
    raise SystemExit(main())
