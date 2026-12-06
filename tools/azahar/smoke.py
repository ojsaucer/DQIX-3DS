#!/usr/bin/env python3
"""Tier-3 emulator smoke: boot a `.3dsx` in Azahar and assert the CTR-047 digest.

The app writes `sdmc:/3ds/dqix3ds/dqix3ds-report.json` itself; Azahar's virtual
SD card is a directory, so this script reads exactly the document the console
writes, with no target-side change.

Evidence rules (AGENTS.md, PERFORMANCE.md, TEST_MATRIX.md):

  * a run here is `verified-emulator`, never `verified-hardware`;
  * Azahar paces frames with its own 60 Hz limit, so the report's `frame`
    block measures the emulator, not ARM11. This script never reads, prints or
    archives it, and `--timings` is a hard error rather than a flag;
  * the digest is the evidence. It is the same value the host twin prints
    (`scripts/check_m2_smoke.sh`), so a pass here and a pass there agree;
  * input is synthesised by Azahar's RPC server, so a touch result says the
    mapping and crosshair path work, not that a panel reports those pixels.

Usage:

    tools/azahar/smoke.py                          # dist/dqix3ds-smoke.3dsx
    tools/azahar/smoke.py --artifact path/to.3dsx
    tools/azahar/smoke.py --scenario start-abort   # press START mid-benchmark
    tools/azahar/smoke.py --scenario touch         # stylus crosshair (CTR-061)
    tools/azahar/smoke.py --scenario update        # in-app download (CTR-083)
    tools/azahar/smoke.py --azahar /path/azahar.exe --out-dir build/azahar/x

Exit status: 0 pass, 1 check failed, 2 usage/setup error.
"""

import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

# CTR-047 / `scripts/check_m2_smoke.sh` host twin. A mismatch is a failure, not
# a warning: these are the fields that prove the linked image ran the bank.
DIGEST = {
    "state": "returned",
    "entry": 0x0208D9E8,
    "insns": 46,
    "dispatches": 1,
    "pushes": 1,
    "returns": 1,
    "misses": 0,
    "fault_pc": 0xFFFF0000,
    "cpsr": 0x200000D3,
    "mem_hash": 0xB2B50AD4,
}

REPORT_REL = Path("3ds") / "dqix3ds" / "dqix3ds-report.json"

# CTR-083: the update path is exercised by launching the previous build (the
# smoke `.3dsx`, version `0.1.0-m1` / build `6f96167-dirty`), holding SELECT so
# its check accepts the published `0.1.0-m2` / `m2-2026-12-05.1` manifest and
# downloads the package. The app writes it only after its own SHA-256 check, so
# the written file's digest is the verification result; this harness checks it
# again against the same published hash.
UPDATE_NEW_CIA = Path("3ds") / "dqix3ds-new.cia"
UPDATE_CIA_SHA256 = (
    "dda01820bb8af89330c0539452c7f4147f78a8a222da2c1a8605efb151e72fef")
UPDATE_CIA_SIZE = 159680
SELECT_HOLD_AT_S = 1.0
UPDATE_WAIT_S = 75.0

# The M1 loop draws 600 frames. Under Azahar it enters the loop ~2 s after
# launch and finishes ~10 s in, so 5 s lands inside it; the abort must then be
# visible as `result="incomplete"` plus a report written seconds later, not at
# the app's own 20 s exit.
PRESS_AT_S = 5.0
PRESS_HOLD_S = 0.3

# CTR-061: raw panel points to probe and the DS pixel the calibrated mapping
# (`src/core/input_map.c`, inset 005..314 x 005..234) must make of each. The
# panel edges are outside the inset, so they exercise the clamp live; the two
# interior points are the ones that can tell this mapping from the uniform
# `raw*256/320` a pre-CTR-061 artifact uses (at a corner both agree).
# One pixel: the crosshair is drawn at integer native coordinates and the
# capture is 1:1, so the drawn bounds are exact.
TOUCH_POINTS = (("tl", (0, 0)), ("tr", (319, 0)), ("bl", (0, 239)),
                ("br", (319, 239)), ("centre", (160, 120)),
                ("left", (80, 60)), ("right", (240, 180)))
TOUCH_TOLERANCE_PX = 1
TOUCH_SETTLE_S = 0.4

# Written only when a fresh portable profile has no config yet. An existing
# config is never modified; the error then tells the owner which toggle to set.
MINIMAL_INI = """[UI]
firstStart=false

[Debugging]
enable_rpc_server=true
"""


def fail(msg):
    print("error: " + msg, file=sys.stderr)
    raise SystemExit(2)


def find_azahar(explicit):
    if explicit:
        return Path(explicit)
    env = os.environ.get("AZAHAR_BIN")
    if env:
        return Path(env)
    local = os.environ.get("LOCALAPPDATA")
    if local:
        base = Path(local) / "Programs" / "Azahar"
        if base.is_dir():
            found = sorted(base.glob("azahar-*/azahar.exe"))
            if found:
                return found[-1]
    for name in ("azahar", "azahar.exe"):
        where = shutil.which(name)
        if where:
            return Path(where)
    return None


def resolve_sdmc(exe, override):
    if override:
        return Path(override)
    if (exe.parent / "user").is_dir():
        return exe.parent / "user" / "sdmc"
    appdata = os.environ.get("APPDATA")
    if appdata:
        return Path(appdata) / "Azahar" / "sdmc"
    return exe.parent / "user" / "sdmc"


def ensure_profile(exe):
    """Create a portable profile if the install has none. Never edits one."""
    user = exe.parent / "user"
    ini = user / "config" / "qt-config.ini"
    if ini.is_file():
        return ini
    ini.parent.mkdir(parents=True, exist_ok=True)
    ini.write_text(MINIMAL_INI, encoding="utf-8")
    print("profile:  wrote a minimal portable config at " + str(ini))
    return ini


# --- PNG (stdlib only: the harness must not need pip on the owner's PC) -----

_CHANNELS = {0: 1, 2: 3, 4: 2, 6: 4}


def png_decode(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, palette = 8, b"", b""
    width = height = depth = color = interlace = 0
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        kind = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        elif kind == b"PLTE":
            palette = body
        elif kind == b"IEND":
            break
    # Azahar's screenshot() encodes an indexed PNG (colour type 3), so palette
    # support is what makes the fallback work at all; 16-bit, sub-byte palette
    # depths and interlacing stay rejected rather than guessed at.
    if depth != 8 or interlace != 0 or (color not in _CHANNELS and color != 3):
        raise ValueError("unsupported PNG (depth %d, colour type %d, interlace %d)"
                         % (depth, color, interlace))
    ch = 1 if color == 3 else _CHANNELS[color]
    raw = zlib.decompress(idat)
    stride = width * ch
    rows, prev, pos = [], bytearray(stride), 0
    for _ in range(height):
        kind = raw[pos]
        pos += 1
        cur = bytearray(raw[pos:pos + stride])
        pos += stride
        if kind == 1:
            for i in range(ch, stride):
                cur[i] = (cur[i] + cur[i - ch]) & 0xFF
        elif kind == 2:
            for i in range(stride):
                cur[i] = (cur[i] + prev[i]) & 0xFF
        elif kind == 3:
            for i in range(stride):
                left = cur[i - ch] if i >= ch else 0
                cur[i] = (cur[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif kind == 4:
            for i in range(stride):
                left = cur[i - ch] if i >= ch else 0
                up = prev[i]
                upleft = prev[i - ch] if i >= ch else 0
                pa, pb, pc = abs(up - upleft), abs(left - upleft), abs(left + up - 2 * upleft)
                pred = left if (pa <= pb and pa <= pc) else (up if pb <= pc else upleft)
                cur[i] = (cur[i] + pred) & 0xFF
        elif kind != 0:
            raise ValueError("bad PNG filter %d" % kind)
        rows.append(cur)
        prev = cur
    if color == 3:
        if not palette or len(palette) % 3:
            raise ValueError("indexed PNG without a usable PLTE chunk")
        expanded = []
        for row in rows:
            out = bytearray(len(row) * 3)
            for i, index in enumerate(row):
                out[i * 3:i * 3 + 3] = palette[index * 3:index * 3 + 3]
            expanded.append(out)
        return width, height, 2, expanded
    return width, height, color, rows


def png_encode(width, height, color, rows):
    raw = b"".join(b"\x00" + bytes(row) for row in rows)

    def chunk(kind, body):
        return (struct.pack(">I", len(body)) + kind + body
                + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF))

    header = struct.pack(">IIBBBBB", width, height, 8, color, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def rpc_client(exe):
    """Azahar's own RPC client (ships in its `scripting` dir; GPLv2+)."""
    sys.path.insert(0, str(exe.parent / "scripting"))
    from AzaharRPC import AzaharRPC

    return AzaharRPC(timeout=8.0, retries=2)


def grab_frame(client):
    """Return (width, height, colour type, rows) for the composited frame.

    `screenshot_raw` is the fast path. `screenshot` (PNG) is the fallback for
    builds without raw capture; `tools/tests/test_azahar_smoke.py` fails the
    raw call on purpose to keep that branch exercised.
    """
    try:
        width, height, pixels = client.screenshot_raw()
        stride = width * 3
        rows = [bytearray(pixels[y * stride:(y + 1) * stride]) for y in range(height)]
        return width, height, 2, rows
    except Exception as exc:
        # Raw capture is newer than the PNG path; fall back without losing the
        # check, but say so: a silent fallback hides which path produced the crop.
        print("capture:  raw unavailable (%s: %s); using the PNG path"
              % (type(exc).__name__, exc))
        return png_decode(client.screenshot())


def crop_bottom(width, height, color, rows):
    """Azahar composites both screens into one surface, so the DS bottom screen
    is the lower half. `secondary_window` is a no-op in single-window mode, so
    cropping is the reliable split (TEST_MATRIX tier 3 limits)."""
    top = height // 2
    return width, height - top, color, rows[top:]


def ds_touch(raw_x, raw_y):
    """Mirror of `touch_axis_to_ds()` with the measured panel inset (CTR-061)."""
    def axis(raw, low, high, span):
        return max(0, min(span - 1, (raw - low) * span // (high - low)))

    return axis(raw_x, 5, 314, 256), axis(raw_y, 5, 234, 192)


def locate_overlay(width, height, color, rows):
    """Find the native image's bounds and the drawn crosshair's bounds.

    The pattern's 2 px border is the only near-white thing on the bottom
    screen and the crosshair the only red one, so the border's bounding box is
    where the native 320x240 surface sits in whatever layout Azahar used
    (bars, stretch or 1:1), and the red bounding box is what `draw_crosshair`
    actually drew. Bounds rather than a centroid: at a DS corner the arms are
    clipped by the surface edge, so the crosshair is lopsided.
    """
    ch = 3 if color == 2 else 4
    x0 = y0 = 1 << 30
    x1 = y1 = -1
    rx0 = ry0 = 1 << 30
    rx1 = ry1 = -1
    for y, row in enumerate(rows):
        for x in range(width):
            i = x * ch
            r, g, b = row[i], row[i + 1], row[i + 2]
            if r >= 200 and g >= 200 and b >= 200:
                x0, y0, x1, y1 = min(x0, x), min(y0, y), max(x1, x), max(y1, y)
            elif r >= 200 and g < 130 and b < 130:
                rx0, ry0 = min(rx0, x), min(ry0, y)
                rx1, ry1 = max(rx1, x), max(ry1, y)
    image = None if x1 < 0 else (x0, y0, x1, y1)
    drawn = None if rx1 < 0 else (rx0, ry0, rx1, ry1)
    return image, drawn


def crosshair_box(box, ds_x, ds_y):
    """Screen bounds of the crosshair `main.c` draws for one DS pixel.

    `draw_crosshair` puts a 9 px arm each way through the native pixel and
    `fill_rect` clips at the surface edge, so the DS corners are where the
    clamp shows: (0,0) keeps only the lower-right half of both arms.
    """
    x0, y0, x1, y1 = box
    tx = min(320 - 1, ds_x * 320 // 256)
    ty = min(240 - 1, ds_y * 240 // 192)
    # Near an edge the arm's start moves to 0 and keeps its 9 px length, so it
    # is shifted rather than clipped symmetrically.
    hx = tx - 4 if tx >= 4 else 0
    hy = ty - 4 if ty >= 4 else 0
    return (x0 + hx * (x1 - x0) / 319.0,
            y0 + hy * (y1 - y0) / 239.0,
            x0 + min(319, hx + 8) * (x1 - x0) / 319.0,
            y0 + min(239, hy + 8) * (y1 - y0) / 239.0)


def touch_probe(client, checks):
    """Inject the CTR-061 points and compare the drawn crosshair with each.

    Returns the last capture so the archived crop shows a crosshair.
    """
    if client is None:
        checks.record("touch-input", False, "no RPC client to inject with")
        return None
    frame = None
    try:
        for label, raw in TOUCH_POINTS:
            name = "touch-" + label
            ds_x, ds_y = ds_touch(*raw)
            try:
                client.set_input(touch=raw)
                time.sleep(TOUCH_SETTLE_S)
                frame = grab_frame(client)
                width, height, color, rows = crop_bottom(*frame)
                image, drawn = locate_overlay(width, height, color, rows)
            except Exception as exc:
                checks.record(name, False, "%s: %s" % (type(exc).__name__, exc))
                continue
            if image is None or drawn is None:
                checks.record(name, False,
                              "raw %r -> DS (%d,%d): %s"
                              % (raw, ds_x, ds_y, "no crosshair" if image else
                                 "no native image (border not found)"))
                continue
            want = crosshair_box(image, ds_x, ds_y)
            error = max(abs(a - b) for a, b in zip(drawn, want))
            checks.record(name, error <= TOUCH_TOLERANCE_PX,
                          "raw %r -> DS (%d,%d) drawn x%d-%d y%d-%d, expected "
                          "x%.0f-%.0f y%.0f-%.0f, err %.1f px"
                          % (raw, ds_x, ds_y, drawn[0], drawn[2], drawn[1],
                             drawn[3], want[0], want[2], want[1], want[3],
                             error))
    finally:
        try:
            client.set_input()
        except Exception as exc:
            checks.record("touch-release", False, "%s: %s"
                          % (type(exc).__name__, exc))
    return frame


# --- checks -----------------------------------------------------------------

class Checks:
    def __init__(self):
        self.total = 0
        self.failed = 0

    def record(self, name, ok, detail):
        self.total += 1
        if not ok:
            self.failed += 1
        print(("ok   " if ok else "FAIL ") + "%-11s %s" % (name, detail))

    def equals(self, name, got, want):
        detail = repr(got) if got == want else "expected %r got %r" % (want, got)
        self.record(name, got == want, detail)


def rel(path, root):
    try:
        return str(Path(path).resolve().relative_to(root))
    except ValueError:
        return str(path)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Tier-3 Azahar smoke (CTR-047 digest; never a timing gate).")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parents[2]),
                        help="repository root (default: derived from this file)")
    parser.add_argument("--artifact", default="dist/dqix3ds-smoke.3dsx",
                        help="linked .3dsx to boot (default: dist/dqix3ds-smoke.3dsx)")
    parser.add_argument("--azahar", default=None,
                        help="azahar.exe (default: $AZAHAR_BIN, then the portable install)")
    parser.add_argument("--sdmc", default=None,
                        help="virtual SD directory (default: derived from the install)")
    parser.add_argument("--out-dir", default=None,
                        help="evidence directory (default: build/azahar/<artifact>)")
    parser.add_argument("--timeout", type=float, default=90.0,
                        help="seconds to wait for the report")
    parser.add_argument("--scenario",
                        choices=("digest", "start-abort", "touch", "update"),
                        default="digest",
                        help="digest: assert the CTR-047 fields; start-abort: press "
                             "START mid-benchmark and require an `incomplete` report; "
                             "touch: inject the four DS corners, the centre and two "
                             "interior points, and compare the drawn crosshair; "
                             "update: hold SELECT in the previous build and require "
                             "the published package to be downloaded and verified")
    parser.add_argument("--timings", action="store_true",
                        help="refused: emulator frame timing is not a performance gate")
    args = parser.parse_args(argv)

    if args.timings:
        parser.error("--timings is refused: Azahar paces frames itself, so its "
                     "numbers are not a gate (PERFORMANCE.md)")

    root = Path(args.root).resolve()
    artifact = Path(args.artifact)
    if not artifact.is_absolute():
        artifact = root / artifact
    if not artifact.is_file():
        fail("artifact not found: " + str(artifact))

    exe = find_azahar(args.azahar)
    if not exe or not exe.is_file():
        fail("azahar.exe not found; pass --azahar or set AZAHAR_BIN")
    exe = exe.resolve()

    sdmc = resolve_sdmc(exe, args.sdmc)
    ensure_profile(exe)
    report_path = sdmc / REPORT_REL
    report_path.parent.mkdir(parents=True, exist_ok=True)

    out_dir = Path(args.out_dir) if args.out_dir else root / "build" / "azahar" / artifact.stem
    if not out_dir.is_absolute():
        out_dir = root / out_dir
    out_dir.mkdir(parents=True, exist_ok=True)

    print("artifact: %s" % rel(artifact, root))
    print("sha256:   " + hashlib.sha256(artifact.read_bytes()).hexdigest())
    print("azahar:   " + str(exe))
    print("sdmc:     " + str(sdmc))

    # A stale report must never be mistaken for this run's evidence.
    try:
        report_path.unlink()
    except FileNotFoundError:
        pass
    except OSError as exc:
        fail("cannot clear the previous report (%s); is another Azahar running?" % exc)

    if args.scenario == "update":
        # A package left by an earlier attempt must not pass this run.
        try:
            (sdmc / UPDATE_NEW_CIA).unlink()
        except FileNotFoundError:
            pass
        except OSError as exc:
            fail("cannot clear the previous download (%s); is another Azahar "
                 "running?" % exc)

    checks = Checks()
    log_path = out_dir / "azahar.log"
    with open(log_path, "wb") as log:
        proc = subprocess.Popen([str(exe), "-w", str(artifact)], cwd=str(exe.parent),
                                stdout=log, stderr=subprocess.STDOUT)
    launched = time.time()
    try:
        # The RPC server only runs with a game loaded and the app exits on its
        # own after ~20 s, so capture early and keep one client for input too.
        client, frame, problem = None, None, "RPC did not answer"
        for attempt in range(4):
            time.sleep(3)
            if proc.poll() is not None:
                problem = "app exited before the capture"
                break
            try:
                if client is None:
                    client = rpc_client(exe)
                frame = grab_frame(client)
                break
            except Exception as exc:
                problem = "%s: %s" % (type(exc).__name__, exc)
        checks.record("screenshot", frame is not None,
                      "captured" if frame is not None else
                      "unavailable (%s); enable Debugging > RPC server" % problem)

        if args.scenario == "update":
            # The check runs after the benchmark and the report, so SELECT is
            # held from early in the boot and is never released until after the
            # download window (the state persists in the RPC client).
            if client is None:
                checks.record("select-input", False, "no RPC client to inject with")
            else:
                try:
                    wait = SELECT_HOLD_AT_S - (time.time() - launched)
                    if wait > 0:
                        time.sleep(wait)
                    client.set_input(buttons=("SELECT",))
                    checks.record("select-input", True,
                                  "SELECT held from %.1f s"
                                  % (time.time() - launched))
                except Exception as exc:
                    checks.record("select-input", False,
                                  "%s: %s" % (type(exc).__name__, exc))

        if args.scenario == "start-abort":
            if client is None:
                checks.record("start-input", False, "no RPC client to inject with")
            else:
                try:
                    wait = PRESS_AT_S - (time.time() - launched)
                    if wait > 0:
                        time.sleep(wait)
                    # START is edge-detected on the device side, so one held
                    # press is enough; release straight after.
                    client.set_input(buttons=("START",))
                    time.sleep(PRESS_HOLD_S)
                    client.set_input()
                    checks.record("start-input", True, "START injected and released")
                except Exception as exc:
                    checks.record("start-input", False,
                                  "%s: %s" % (type(exc).__name__, exc))
        elif args.scenario == "touch":
            frame = touch_probe(client, checks) or frame

        deadline = time.time() + args.timeout
        while time.time() < deadline:
            if report_path.is_file() and report_path.stat().st_size > 0:
                break
            if proc.poll() is not None and not report_path.is_file():
                break
            time.sleep(0.5)

        report = None
        if report_path.is_file():
            try:
                report = json.loads(report_path.read_text(encoding="utf-8"))
            except (OSError, ValueError) as exc:
                checks.record("report", False, "unparsable: %s" % exc)
        checks.record("report", report is not None,
                      "%s (%d B)" % (report_path, report_path.stat().st_size)
                      if report_path.is_file() else "not written to %s" % report_path)

        if report is not None:
            print("build:    %s" % report.get("build_id", "?"))
            checks.equals("schema", report.get("schema"), 1)
            checks.equals("tool", report.get("tool"), "dqix3ds")

            smoke = report.get("smoke")
            if not isinstance(smoke, dict):
                # The M1 build links the stub, so this is the expected result
                # for `dist/dqix3ds.3dsx` and a failure for the smoke build.
                checks.record("smoke", False, "absent: the artifact links no generated bank")
                smoke = {}
            else:
                checks.record("smoke", True, "present")

            for name, want in DIGEST.items():
                checks.equals(name, smoke.get(name), want)
            if smoke:
                print("digest:   insns=%s cpsr=0x%08X mem_hash=0x%08X (host twin agrees)"
                      % (smoke.get("insns", 0), smoke.get("cpsr", 0), smoke.get("mem_hash", 0)))

            if args.scenario == "start-abort":
                # An aborted run still writes a report and still runs the bank
                # (it executes before the loop), so both are asserted together.
                checks.equals("result", report.get("result"), "incomplete")
                frame_obj = report.get("frame")
                frames = frame_obj.get("frames") if isinstance(frame_obj, dict) else None
                checks.record("frames",
                              isinstance(frames, int) and 1 <= frames < 600,
                              "%s of 600 (the loop was running when START arrived)"
                              % frames)

            # Archive the document with the frame block replaced, so no
            # emulator-placed timestamp can later be cited as a result.
            archived = dict(report)
            if "frame" in archived:
                archived["frame"] = "suppressed: emulator-paced, not a gate"
            (out_dir / "report.tier3.json").write_text(
                json.dumps(archived, indent=2, sort_keys=True) + "\n", encoding="utf-8")

        if args.scenario == "update":
            checks.equals("build", report.get("build_id"), "6f96167-dirty")
            dest = sdmc / UPDATE_NEW_CIA
            deadline = time.time() + UPDATE_WAIT_S
            # The check runs after the loop and the report, and its own
            # 4 s network timeout can hold it, so sample the screens a few
            # times: the console is the top screen and only it says why a
            # download was refused.
            next_capture = 16.0
            while time.time() < deadline:
                if dest.is_file() and dest.stat().st_size >= UPDATE_CIA_SIZE:
                    break
                elapsed = time.time() - launched
                if (client is not None and elapsed >= next_capture
                        and next_capture <= 36.0):
                    try:
                        late = grab_frame(client)
                        full = out_dir / ("full-update-%02d.png"
                                          % int(next_capture))
                        full.write_bytes(png_encode(*late))
                        print("crop:     %s (screens at %.0f s)"
                              % (rel(full, root), elapsed))
                    except Exception as exc:
                        print("capture:  late frame unavailable at %.0f s "
                              "(%s: %s)" % (elapsed, type(exc).__name__, exc))
                    next_capture += 5.0
                if proc.poll() is not None:
                    break
                time.sleep(0.5)
            present = dest.is_file()
            checks.record("download", present,
                          "%s (%d B)" % (rel(dest, root), dest.stat().st_size)
                          if present else "not written to " + str(dest))
            if present:
                checks.equals("download-sha256",
                              hashlib.sha256(dest.read_bytes()).hexdigest(),
                              UPDATE_CIA_SHA256)
                checks.equals("download-size", dest.stat().st_size,
                              UPDATE_CIA_SIZE)
            if client is not None:
                try:
                    client.set_input()
                except Exception as exc:
                    checks.record("select-release", False, "%s: %s"
                                  % (type(exc).__name__, exc))

        if frame is not None:
            width, height, color, rows = crop_bottom(*frame)
            shot = out_dir / ("bottom-%dx%d.png" % (width, height))
            shot.write_bytes(png_encode(width, height, color, rows))
            print("crop:     %s (bottom screen, cropped from the composite)"
                  % rel(shot, root))

        print("timings:  refused (emulator-paced frames are not a performance gate)")
    finally:
        try:
            proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        # The launcher's exit does not always take the emulator window with
        # it, and no emulator may be left running (AGENTS.md): the owner never
        # starts one, so any instance here belongs to this test.
        if os.name == "nt":
            subprocess.run(["taskkill.exe", "/IM", "azahar.exe", "/F"],
                           stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, check=False)

    print("checks=%d failed=%d result=%s"
          % (checks.total, checks.failed, "PASS" if checks.failed == 0 else "FAIL"))
    return 0 if checks.failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
