#!/usr/bin/env python3
"""Write the in-app update manifest published beside the install page.

The app (src/ctr/update.c) fetches this file, compares its version/build id
with the running binary, and downloads an artifact only when the manifest's
SHA-256 matches the bytes it streams. The manifest itself is generated from
the packages that were just built, so it never names a file that does not
exist next to it.

Usage: scripts/make_update_manifest.py OUT VERSION BUILD_ID BASE_URL FILE...
"""

import hashlib
import json
import sys
from pathlib import Path


def main(argv):
    if len(argv) < 5:
        print("usage: make_update_manifest.py OUT VERSION BUILD_ID "
              "BASE_URL FILE...", file=sys.stderr)
        return 2
    out = Path(argv[1])
    version = argv[2]
    build_id = argv[3]
    base_url = argv[4].rstrip("/")
    if not version or not build_id:
        print("error: version and build_id must not be empty", file=sys.stderr)
        return 2

    files = []
    for name in argv[5:]:
        path = Path(name)
        data = path.read_bytes()
        files.append({
            "name": path.name,
            "sha256": hashlib.sha256(data).hexdigest(),
            "size": len(data),
            "url": f"{base_url}/{path.name}",
        })
    if not files:
        print("error: no packages named", file=sys.stderr)
        return 2

    payload = {"version": version, "build_id": build_id, "files": files}
    out.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
    print(f"manifest {out} ({len(files)} files, v{version})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
