#!/usr/bin/env python3
"""Write a QR code PNG for an FBI install URL.

FBI's QR install only encodes a URL: it fetches that URL and installs the
`.cia` it returns. The QR therefore has to point at a reachable HTTPS
location that serves the package, not at a local file.

    python3 scripts/make_qr.py <https url> <out.png>

Requires segno (pure Python, no native parts):

    python3 -m pip install segno

The output is a static image; nothing is uploaded by this script.
"""
import sys

try:
    import segno
except ImportError:
    sys.exit("error: segno is not installed; run: python3 -m pip install segno")


def main(argv):
    if len(argv) != 3:
        sys.exit("usage: make_qr.py https://.../file.cia out.png")
    url, out = argv[1], argv[2]
    if not url.startswith("https://"):
        sys.exit(f"error: FBI fetches over HTTPS; refused: {url}")
    if not url.lower().endswith(".cia"):
        sys.exit(f"error: an install QR must point at a .cia file: {url}")
    qr = segno.make(url, error="m")
    qr.save(out, scale=6, border=2)
    print(f"{out}: QR version {qr.version}, error correction M, {len(url)} chars")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
