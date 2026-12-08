"""Gate: PROJECT_STATE's artifact table against `dist/` and `dist/SHA256SUMS`.

The records are the handoff, so a stale size/hash row or a claim that a build is
installed must fail loudly instead of being copied into a report. This gate only
**reads** the records: it never edits them, and a drift is reported for the
coordinator or the owner to correct.

Run as a gate:  python tools/tests/test_records_artifacts.py
Exit 0 when the table agrees with the files, 1 on any drift (the drift lines are
printed with the differing field named). A tree with no `dist/SHA256SUMS` or no
`PROJECT_STATE.md` (a fresh clone has no build products) prints a named skip and
exits 0: never a green pass, and never a failure on a tree that has nothing to
check.
"""

from __future__ import annotations

import hashlib
import os
import re
import sys
import tempfile
import unittest

ROW = re.compile(
    r"^\|\s*`(?P<name>[^`]+)`\s*\|\s*(?P<size>[0-9][0-9,]*) B\s*\|(?P<rest>.*)$"
)
SHA = re.compile(r"sha256\s+`(?P<sha>[0-9a-f]{64})`")
SUM = re.compile(r"^(?P<sha>[0-9a-f]{64})\s+\*?(?P<name>.+)$")

# A row may disagree with its file only when it says so itself, and the
# mark must sit at the row's start (right after the size). "the card state
# is unknown" later in the prose does not excuse a stale size or hash - that
# hole is how a whole build slipped past this gate once.
MARKED = ("stale", "superseded", "unknown", "not claimed", "not reported")
MARKED_LEAD = 48


def parse_sums(text: str) -> dict[str, str]:
    """`dist/SHA256SUMS`: sha256 followed by `*name`."""
    sums: dict[str, str] = {}
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        match = SUM.match(line)
        if match:
            sums[match.group("name")] = match.group("sha")
    return sums


def parse_rows(text: str) -> list[dict[str, object]]:
    """The artifact table: one row per package, a name, a size and a sha."""
    rows: list[dict[str, object]] = []
    for line in text.splitlines():
        match = ROW.match(line)
        if not match:
            continue
        rest = match.group("rest")
        sha = SHA.search(rest)
        rows.append(
            {
                "name": match.group("name"),
                "size": int(match.group("size").replace(",", "")),
                "sha256": sha.group("sha") if sha else None,
                "marked": any(
                    word in rest.lower()[:MARKED_LEAD] for word in MARKED
                ),
                "claims_card": bool(re.search(r"\bon the card\b", rest))
                and not any(
                    word in rest.lower()[:MARKED_LEAD] for word in MARKED
                ),
                "text": rest,
            }
        )
    return rows


def sha256_file(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 16), b""):
            digest.update(chunk)
    return digest.hexdigest()


def resolve(root: str, name: str) -> str:
    """A row names `dist/x`, a project-root `x`, or a bare `x` in dist/."""
    if name.startswith("dist/"):
        return os.path.join(root, name)
    at_root = os.path.join(root, name)
    if os.path.exists(at_root):
        return at_root
    return os.path.join(root, "dist", name)


def missing_inputs(root: str) -> list[str]:
    """The files a full check reads; a fresh clone has none of them."""
    return [
        os.path.join(root, "dist", "SHA256SUMS"),
        os.path.join(root, "PROJECT_STATE.md"),
    ]


def check(root: str) -> list[str]:
    """Every drift between the table, `dist/` and `dist/SHA256SUMS`."""
    issues: list[str] = []
    for required in missing_inputs(root):
        if not os.path.exists(required):
            return [f"missing {required}"]
    sums_path = os.path.join(root, "dist", "SHA256SUMS")
    state_path = os.path.join(root, "PROJECT_STATE.md")
    with open(sums_path, encoding="utf-8", errors="replace") as handle:
        sums = parse_sums(handle.read())
    with open(state_path, encoding="utf-8", errors="replace") as handle:
        rows = parse_rows(handle.read())

    for name, recorded in sorted(sums.items()):
        # `build_cia.sh` writes SHA256SUMS from inside `dist/` (`cd dist;
        # sha256sum *.3dsx *.cia`), so every name in it is dist-relative even
        # when a same-named file also exists at the project root.
        path = os.path.join(root, "dist", os.path.basename(name))
        if not os.path.exists(path):
            issues.append(f"SHA256SUMS names a missing file: {name}")
            continue
        actual = sha256_file(path)
        if actual != recorded:
            issues.append(
                f"SHA256SUMS is stale for {name}: recorded {recorded[:12]} "
                f"actual {actual[:12]}"
            )

    tracked: set[str] = set()
    for row in rows:
        name = str(row["name"])
        tracked.add(os.path.basename(name))
        path = resolve(root, name)
        if not os.path.exists(path):
            issues.append(f"table names a missing file: {name}")
            continue
        size = os.path.getsize(path)
        actual = sha256_file(path)
        if row["claims_card"]:
            issues.append(
                f"table claims {name} is on the card, but no current upload "
                "is recorded (every recent upload timed out)"
            )
        if size == row["size"] and (row["sha256"] is None or actual == row["sha256"]):
            continue
        if row["marked"]:
            continue
        wanted = str(row["size"])
        issues.append(
                            f"table is stale for {name}: size {wanted} vs {size}, "
                f"sha256 {(row['sha256'] or 'none')[:12]} vs {actual[:12]}"
        )

    for name in sorted(sums):
        if os.path.basename(name) not in tracked:
            issues.append(
                f"package in SHA256SUMS has no table row: {name} "
                "(the records do not describe it)"
            )
    return issues


def main() -> int:
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    absent = [path for path in missing_inputs(root) if not os.path.exists(path)]
    if absent:
        for path in absent:
            print(f"records-artifacts: skip missing={path}")
        print("records-artifacts: result=SKIP (a fresh clone has no build products)")
        return 0
    issues = check(root)
    print(f"records-artifacts: root={root} issues={len(issues)}")
    for issue in issues:
        print(f"records-artifacts: drift {issue}")
    if issues:
        print("records-artifacts: result=FAIL")
        return 1
    print("records-artifacts: result=PASS")
    return 0


class ParseSumsTests(unittest.TestCase):
    def test_parses_sha256_and_star_name(self) -> None:
        text = (
            "3a397645fc027b59e58669323270daf21042801e413b56ef59493f84413c25f9"
            " *dqix3ds.3dsx\n"
            "# a comment\n"
            "\n"
        )
        sums = parse_sums(text)
        self.assertEqual(list(sums), ["dqix3ds.3dsx"])
        self.assertEqual(
            sums["dqix3ds.3dsx"],
            "3a397645fc027b59e58669323270daf21042801e413b56ef59493f84413c25f9",
        )


class ParseRowsTests(unittest.TestCase):
    def test_reads_size_sha_and_marks(self) -> None:
        text = (
            "| `dqix3ds.cia` | 171,456 B | **card state unknown**; sha256 "
            f"`{'a' * 64}` |\n"
            "| `dqix3ds.elf` | 1,544,664 B | sha256 "
            f"`{'b' * 64}` |\n"
            "| a prose line |\n"
        )
        rows = parse_rows(text)
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[0]["size"], 171456)
        self.assertEqual(rows[0]["sha256"], "a" * 64)
        self.assertTrue(rows[0]["marked"])
        self.assertFalse(rows[0]["claims_card"])
        self.assertEqual(rows[1]["size"], 1544664)
        self.assertFalse(rows[1]["marked"])

    def test_a_card_claim_must_not_hide_behind_unknown(self) -> None:
        text = (
            "| `dqix3ds.cia` | 1 B | the package is on the card |\n"
            "| `dqix3ds.3dsx` | 1 B | **not claimed**; the package is "
            "**not on the card**; card state unknown |\n"
        )
        rows = parse_rows(text)
        self.assertTrue(rows[0]["claims_card"])
        self.assertFalse(rows[1]["claims_card"])


class CheckTests(unittest.TestCase):
    def fixture(self, contents: dict[str, bytes]) -> str:
        root = tempfile.mkdtemp(prefix="records-artifacts-")
        self.addCleanup(lambda: None)
        os.makedirs(os.path.join(root, "dist"), exist_ok=True)
        for name, data in contents.items():
            path = os.path.join(root, "dist", name)
            with open(path, "wb") as handle:
                handle.write(data)
        return root

    def test_size_drift_is_reported(self) -> None:
        root = self.fixture({"dqix3ds.cia": b"cia"})
        with open(os.path.join(root, "dist", "SHA256SUMS"), "w") as handle:
            handle.write(f"{sha256_file(os.path.join(root, 'dist', 'dqix3ds.cia'))} *dqix3ds.cia\n")
        with open(os.path.join(root, "PROJECT_STATE.md"), "w") as handle:
            handle.write("| `dqix3ds.cia` | 99 B | current build |\n")
        issues = check(root)
        self.assertEqual(len(issues), 1, issues)
        self.assertIn("table is stale for dqix3ds.cia", issues[0])

    def test_hash_drift_and_missing_file_are_reported(self) -> None:
        root = self.fixture({"dqix3ds.cia": b"cia"})
        with open(os.path.join(root, "dist", "SHA256SUMS"), "w") as handle:
            handle.write(f"{'0' * 64} *dqix3ds.cia\n")
        with open(os.path.join(root, "PROJECT_STATE.md"), "w") as handle:
            handle.write(
                "| `dqix3ds.cia` | 3 B | sha256 "
                f"`{'0' * 64}` |\n"
                "| `dqix3ds.elf` | 5 B | sha256 "
                f"`{'1' * 64}` |\n"
            )
        issues = check(root)
        joined = "\n".join(issues)
        self.assertIn("SHA256SUMS is stale for dqix3ds.cia", joined)
        self.assertIn("table is stale for dqix3ds.cia", joined)
        self.assertIn("table names a missing file: dqix3ds.elf", joined)

    def test_a_marked_stale_row_may_differ(self) -> None:
        root = self.fixture({"dqix3ds.cia": b"cia"})
        with open(os.path.join(root, "dist", "SHA256SUMS"), "w") as handle:
            handle.write(f"{sha256_file(os.path.join(root, 'dist', 'dqix3ds.cia'))} *dqix3ds.cia\n")
        with open(os.path.join(root, "PROJECT_STATE.md"), "w") as handle:
            handle.write("| `dqix3ds.cia` | 99 B | **stale** (predates M2-128) |\n")
        self.assertEqual(check(root), [])

    def test_an_untracked_package_is_reported(self) -> None:
        root = self.fixture({"dqix3ds.cia": b"cia", "dqix3ds-smoke.3dsx": b"smoke"})
        with open(os.path.join(root, "dist", "SHA256SUMS"), "w") as handle:
            for name in ("dqix3ds.cia", "dqix3ds-smoke.3dsx"):
                path = os.path.join(root, "dist", name)
                handle.write(f"{sha256_file(path)} *{name}\n")
        with open(os.path.join(root, "PROJECT_STATE.md"), "w") as handle:
            path = os.path.join(root, "dist", "dqix3ds.cia")
            handle.write(
                f"| `dqix3ds.cia` | {len(b'cia')} B | sha256 "
                f"`{sha256_file(path)}` |\n"
            )
        issues = check(root)
        self.assertEqual(len(issues), 1, issues)
        self.assertIn("has no table row: dqix3ds-smoke.3dsx", issues[0])

    def test_a_card_claim_fails_until_an_upload_is_recorded(self) -> None:
        root = self.fixture({"dqix3ds.cia": b"cia"})
        path = os.path.join(root, "dist", "dqix3ds.cia")
        with open(os.path.join(root, "dist", "SHA256SUMS"), "w") as handle:
            handle.write(f"{sha256_file(path)} *dqix3ds.cia\n")
        with open(os.path.join(root, "PROJECT_STATE.md"), "w") as handle:
            handle.write(
                f"| `dqix3ds.cia` | {len(b'cia')} B | sha256 "
                f"`{sha256_file(path)}`; the package is on the card |\n"
            )
        issues = check(root)
        self.assertTrue(any("on the card" in issue for issue in issues), issues)

    def test_later_unknown_prose_does_not_excuse_a_stale_row(self) -> None:
        root = self.fixture({"dqix3ds.cia": b"cia"})
        path = os.path.join(root, "dist", "dqix3ds.cia")
        with open(os.path.join(root, "dist", "SHA256SUMS"), "w") as handle:
            handle.write(f"{sha256_file(path)} *dqix3ds.cia\n")
        with open(os.path.join(root, "PROJECT_STATE.md"), "w") as handle:
            handle.write(
                "| `dqix3ds.cia` | 99 B | current link built 2026-12-06 "
                "with CTR-1…CTR-2; **card state unknown**; sha256 "
                f"`{'0' * 64}` |\n"
            )
        issues = check(root)
        self.assertTrue(
            any("table is stale for dqix3ds.cia" in issue for issue in issues),
            issues,
        )

    def test_a_tree_without_dist_is_a_named_skip_not_a_failure(self) -> None:
        with tempfile.TemporaryDirectory() as root:
            absent = [p for p in missing_inputs(root) if not os.path.exists(p)]
            self.assertEqual(len(absent), 2, absent)

    def test_a_tree_with_dist_and_records_checks_clean(self) -> None:
        with tempfile.TemporaryDirectory() as root:
            for path in missing_inputs(root):
                self.assertFalse(os.path.exists(path))
            os.makedirs(os.path.join(root, "dist"))
            with open(os.path.join(root, "dist", "SHA256SUMS"), "w") as handle:
                handle.write("")
            with open(os.path.join(root, "PROJECT_STATE.md"), "w") as handle:
                handle.write("")
            self.assertEqual(
                [p for p in missing_inputs(root) if not os.path.exists(p)], []
            )
            self.assertEqual(check(root), [])

    def test_the_live_gate_is_deterministic(self) -> None:
        root = os.path.dirname(
            os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        )
        if not os.path.exists(os.path.join(root, "dist", "SHA256SUMS")):
            self.skipTest("no dist/SHA256SUMS in this tree")
        self.assertEqual(check(root), check(root))


if __name__ == "__main__":
    sys.exit(main())
