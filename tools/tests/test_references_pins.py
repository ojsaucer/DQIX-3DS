"""The pinned reference table is one source, and both scripts read it.

A pin change has to go through `scripts/references.pins.tsv`, so a bad edit is
caught here instead of by a manual drift check: the table parses, every row is
well formed, its pins match REFERENCES.md (the authority), and no pinned commit
is duplicated into the scripts that read the table. Host only: no network, no
reference checkout and no game data are read.
"""
from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TABLE = ROOT / "scripts" / "references.pins.tsv"
BOOTSTRAP = ROOT / "scripts" / "bootstrap_references.sh"
SCRIPTS = (BOOTSTRAP, ROOT / "scripts" / "check_arm.sh")
REFERENCES = ROOT / "REFERENCES.md"

COLUMN_COUNT = 7
LANGUAGES = {"c", "cpp", "-"}
COMMIT = re.compile(r"^[0-9a-f]{7,40}$")


def data_rows(text):
    """The table's pin rows as (line number, line), comments and blanks out."""
    rows = []
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        rows.append((number, line))
    return rows


class PinTableTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = TABLE.read_text(encoding="utf-8")
        cls.rows = [line.split("\t") for _number, line in data_rows(cls.text)]

    def test_table_exists_with_the_four_pins(self):
        self.assertTrue(TABLE.is_file(), f"{TABLE} is missing")
        self.assertEqual(len(self.rows), 4)
        self.assertEqual([row[0] for row in self.rows],
                         ["libctru", "citro3d", "citro2d", "picasso"])

    def test_every_row_has_seven_columns(self):
        for number, line in data_rows(self.text):
            with self.subTest(line=number):
                self.assertEqual(line.count("\t"), COLUMN_COUNT - 1,
                                 f"line {number}: {line!r}")

    def test_columns_are_well_formed(self):
        for name, language, url, commit, path, include, header in self.rows:
            with self.subTest(pin=name):
                self.assertTrue(name and url and commit and path and include)
                self.assertTrue(url.startswith("https://github.com/devkitPro/"),
                                url)
                self.assertIn(language, LANGUAGES)
                self.assertRegex(commit, COMMIT)
                # The clone's .git lives at `path`; its headers are inside
                # that clone, so the include dir cannot point somewhere else.
                self.assertFalse(path.startswith("/"), path)
                self.assertTrue(include.startswith(path + "/"),
                                f"{include} is not inside {path}")
                if language == "-":
                    self.assertEqual(header, "-")
                else:
                    self.assertTrue(header.endswith(".h"), header)

    def test_pins_match_references_md(self):
        # REFERENCES.md is the authority: the table may not pin a repository
        # it does not name, or a commit it does not record.
        documented = {}
        for line in REFERENCES.read_text(encoding="utf-8").splitlines():
            match = re.match(r"\|\s*devkitPro/([A-Za-z0-9_.-]+)\s*\|\s*"
                             r"`([0-9a-f]{7,40})`", line)
            if match:
                documented[match.group(1)] = match.group(2)
        self.assertTrue(documented)
        for name, _language, _url, commit, _path, _include, _header in self.rows:
            with self.subTest(pin=name):
                self.assertIn(name, documented)
                self.assertTrue(documented[name].startswith(commit) or
                                commit.startswith(documented[name]),
                                f"{name}: table {commit}, REFERENCES.md "
                                f"{documented[name]}")

    def test_both_scripts_read_the_table(self):
        for script in SCRIPTS:
            with self.subTest(script=script.name):
                self.assertIn("references.pins.tsv",
                              script.read_text(encoding="utf-8"))

    def test_no_script_keeps_its_own_pin(self):
        # A commit literal in a script would be a second pin, and then the two
        # scripts could drift from the table and from each other.
        for name, _language, _url, commit, _path, _include, _header in self.rows:
            for script in SCRIPTS:
                with self.subTest(pin=name, script=script.name):
                    self.assertNotIn(commit,
                                     script.read_text(encoding="utf-8"))


class PinTableFunctionalTests(unittest.TestCase):
    """The bootstrap script really reads the table it is given.

    The text tests above would still pass if a script kept the table's name in
    a comment and stopped reading it, so this runs the script for real in a
    temporary root: the table and the `references/` clones are local fixtures
    (a real `git init` + commit, no network), and every refusal must name the
    row it came from. Nothing outside the temporary root is read or written.
    """

    def setUp(self):
        if shutil.which("bash") is None:
            self.skipTest("bash is unavailable")
        if shutil.which("git") is None:
            self.skipTest("git is unavailable")
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / "scripts").mkdir()
        self.script = self.root / "scripts" / "bootstrap_references.sh"
        shutil.copy2(BOOTSTRAP, self.script)
        self.table = self.root / "scripts" / "references.pins.tsv"
        self.env = os.environ.copy()
        self.env.pop("TMP", None)
        self.env.pop("TEMP", None)
        self.env.pop("TMPDIR", None)

    def tearDown(self):
        self.tmp.cleanup()

    def write_table(self, *rows):
        self.table.write_text("# functional fixture\n" + "".join(rows),
                              encoding="utf-8")

    def check(self):
        return subprocess.run(["bash", str(self.script), "--check"],
                              cwd=str(self.root), capture_output=True,
                              text=True, timeout=120, env=self.env)

    def git(self, *args):
        return subprocess.run(["git", "-C", str(self.root), *args],
                              capture_output=True, text=True, timeout=120,
                              env=self.env)

    def clone(self, path):
        """A real local repository at references/<path> with one commit."""
        repo = self.root / "references" / path
        repo.mkdir(parents=True)
        (repo / "README").write_text("fixture\n", encoding="utf-8")
        self.assertEqual(self.git("init", "-q", str(repo)).returncode, 0)
        self.assertEqual(
            self.git("-C", str(repo), "add", "README").returncode, 0)
        self.assertEqual(
            self.git("-C", str(repo), "-c", "user.name=t", "-c",
                     "user.email=t@example.com", "commit", "-qm",
                     "fixture").returncode, 0)
        head = self.git("-C", str(repo), "rev-parse", "HEAD")
        self.assertEqual(head.returncode, 0, head.stderr)
        return head.stdout.strip()

    def test_a_valid_row_is_reported_ok(self):
        # The full path: read the name, commit, checkout path and include dir
        # of the row, verify the clone and report that row's own pin.
        head = self.clone("good")
        (self.root / "references" / "good" / "include").mkdir()
        self.write_table(f"good\tc\thttps://github.com/devkitPro/good.git\t"
                         f"{head}\tgood\tgood/include\tgood.h\n")
        done = self.check()
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn(f"ok       good {head} (good/include)", done.stdout)

    def test_the_commit_column_is_read(self):
        # A clone whose HEAD is not the table's commit is a refusal, and the
        # refusal quotes the commit the table named.
        self.clone("good")
        (self.root / "references" / "good" / "include").mkdir()
        self.write_table("good\tc\thttps://github.com/devkitPro/good.git\t"
                         "0123456789ab\tgood\tgood/include\tgood.h\n")
        done = self.check()
        self.assertEqual(done.returncode, 1)
        self.assertIn("refused: wrong-commit (good ", done.stderr)
        self.assertIn("want 0123456789ab)", done.stderr)

    def test_the_include_column_is_read(self):
        head = self.clone("good")
        self.write_table(f"good\tc\thttps://github.com/devkitPro/good.git\t"
                         f"{head}\tgood\tgood/headers\tgood.h\n")
        done = self.check()
        self.assertEqual(done.returncode, 1)
        self.assertIn("refused: include-missing "
                      "(references/good/headers)", done.stderr)

    def test_an_uncloned_row_is_named(self):
        # The row's name comes from the table, not from the script.
        self.write_table("fake-pin\tc\thttps://github.com/devkitPro/fake.git\t"
                         "0123456789ab\tfake-pin\tfake-pin/include\t"
                         "fake.h\n")
        done = self.check()
        self.assertEqual(done.returncode, 1)
        self.assertIn("refused: not-cloned (fake-pin; run without --check)",
                      done.stderr)

    def test_a_malformed_row_is_refused(self):
        self.write_table("only-name\n")
        done = self.check()
        self.assertEqual(done.returncode, 2)
        self.assertIn("refused: pins-table-columns", done.stderr)

    def test_a_missing_table_is_refused(self):
        done = self.check()
        self.assertEqual(done.returncode, 2)
        self.assertIn("refused: pins-table-missing", done.stderr)


if __name__ == "__main__":
    unittest.main()
