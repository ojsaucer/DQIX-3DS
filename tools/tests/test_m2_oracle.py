#!/usr/bin/env python3
"""Tests for the oracle protocol, fake backend and first-divergence compare.

Host only: the `fake` backend is a synthetic state machine, never melonDS.
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "m2"))

import oracle_compare  # noqa: E402
import oracle_protocol  # noqa: E402
import oracle_server  # noqa: E402
from oracle_protocol import (  # noqa: E402
    EVENTS,
    OracleClient,
    OracleError,
    first_divergence,
    parse_event,
)


class ParseEventTests(unittest.TestCase):
    def test_name_and_count(self):
        self.assertEqual(parse_event("vblank9:30"), ("vblank9", 30))

    def test_missing_count_is_zero(self):
        self.assertEqual(parse_event("vblank9"), ("vblank9", 0))

    def test_unknown_event_is_named(self):
        with self.assertRaisesRegex(OracleError, "unknown event"):
            parse_event("nope:1")

    def test_non_number_is_named(self):
        with self.assertRaisesRegex(OracleError, "not a number"):
            parse_event("vblank9:abc")

    def test_negative_is_refused(self):
        with self.assertRaisesRegex(OracleError, "negative"):
            parse_event("vblank9:-1")


class FirstDivergenceTests(unittest.TestCase):
    def test_equal_is_none(self):
        self.assertIsNone(first_divergence(b"\x01\x02", b"\x01\x02"))

    def test_first_byte_wins(self):
        self.assertEqual(first_divergence(b"\x01\x03", b"\x01\x04"), (1, 3, 4))

    def test_truncation_is_not_equal(self):
        self.assertEqual(first_divergence(b"\x01", b"\x01\x00"), (1, None, 0))

    def test_describe_names_the_address(self):
        text = oracle_protocol.describe_divergence(4, 0x11, 0x22, base=0x02000000)
        self.assertIn("0x02000004", text)
        self.assertIn("left 0x11", text)
        self.assertIn("right 0x22", text)


class FakeOracleTests(unittest.TestCase):
    def setUp(self):
        self.backend = oracle_server.FakeBackend()
        self.server, self.port, self.thread = oracle_server.serve(self.backend)
        self.client = OracleClient(port=self.port, timeout=5.0)

    def tearDown(self):
        self.client.close()
        self.server.shutdown()
        self.server.server_close()

    def test_reset_and_reach(self):
        self.assertTrue(self.client.cmd("reset")["ok"])
        reply = self.client.cmd("run_to_event", event="vblank9", count=10)
        self.assertTrue(reply["reached"])
        counts = self.client.cmd("event_counts")["counts"]
        self.assertEqual(counts["vblank9"], 10)
        self.assertEqual(sorted(counts), sorted(EVENTS))

    def test_deterministic_reads(self):
        first = self.client.cmd("read_mem", region="mainram", addr=0x100,
                                length=32)["bytes"]
        second = self.client.cmd("read_mem", region="mainram", addr=0x100,
                                 length=32)["bytes"]
        self.assertEqual(first, second)

    def test_seeds_differ(self):
        other = oracle_server.FakeBackend(seed=0x11)
        a = self.backend.read_mem("mainram", 0, 16)["bytes"]
        b = other.read_mem("mainram", 0, 16)["bytes"]
        self.assertNotEqual(a, b)

    def test_reads_are_bounded(self):
        with self.assertRaisesRegex(OracleError, "outside"):
            self.client.cmd("read_mem", region="mainram", addr=4 * 1024 * 1024,
                            length=4)

    def test_identity_is_synthetic(self):
        self.assertEqual(self.backend.identity(),
                         {"backend": "fake", "build": "synthetic"})

    def test_unknown_command_is_named(self):
        with self.assertRaisesRegex(OracleError, "unknown command"):
            self.client.cmd("nope")

    def test_fake_is_not_melonds(self):
        helptext = oracle_server.__doc__ or ""
        self.assertIn("fake", helptext)
        self.assertIn("never", helptext)

    def test_melonds_backend_refuses(self):
        self.assertEqual(oracle_server.main(["--backend", "melonds"]), 2)


class CompareTests(unittest.TestCase):
    def setUp(self):
        self.servers = []
        ports = []
        for _ in range(2):
            server, port, _thread = oracle_server.serve(
                oracle_server.FakeBackend())
            self.servers.append(server)
            ports.append(port)
        self.ports = ports

    def tearDown(self):
        for server in self.servers:
            server.shutdown()
            server.server_close()

    def test_equal_pair(self):
        code = oracle_compare.main([
            "--native-port", str(self.ports[0]),
            "--oracle-port", str(self.ports[1]),
            "--event", "vblank9:50",
            "--region", "mainram:0x02000000:0x40",
            "--framebuffer", "a",
            "--selfcheck",
        ])
        self.assertEqual(code, 0)

    def test_divergent_pair(self):
        server, port, _thread = oracle_server.serve(
            oracle_server.FakeBackend(seed=0x77))
        self.servers.append(server)
        code = oracle_compare.main([
            "--native-port", str(self.ports[0]),
            "--oracle-port", str(port),
            "--event", "vblank9:50",
            "--region", "mainram:0x02000000:0x40",
        ])
        self.assertEqual(code, 1)

    def test_unreachable_refuses(self):
        code = oracle_compare.main([
            "--native-port", "9",
            "--oracle-port", "9",
            "--event", "vblank9:1",
        ])
        self.assertEqual(code, 2)


class SeededTargetTests(unittest.TestCase):
    def test_default_event_is_the_seeded_target(self):
        self.assertEqual(oracle_compare.SEEDED_EVENT, "vblank9:60000")


class CompareIdentityTests(unittest.TestCase):
    """Two equal real binaries are identity, so the compare refuses them."""

    def test_identical_real_binaries_refused(self):
        import tempfile

        tmp = tempfile.TemporaryDirectory()
        stub = Path(tmp.name) / "stub.py"
        stub.write_text(
            "import sys\n"
            "for line in sys.stdin:\n"
            "    print('ok', flush=True)\n",
            encoding="utf-8")
        servers = []
        try:
            ports = []
            for _ in range(2):
                backend = oracle_server.MelondsBackend(
                    [sys.executable, "-u", str(stub)], "unused.nds")
                server, port, _thread = oracle_server.serve(backend)
                servers.append(server)
                ports.append(port)
            code = oracle_compare.main([
                "--native-port", str(ports[0]),
                "--oracle-port", str(ports[1]),
                "--event", "vblank9:1",
            ])
            self.assertEqual(code, 2)
        finally:
            for server in servers:
                server.shutdown()
                server.server_close()
            tmp.cleanup()


class MelondsAdapterTests(unittest.TestCase):
    """The JSON-to-line adapter, tested against a stub line process."""

    def setUp(self):
        import tempfile

        self.tmp = tempfile.TemporaryDirectory()
        self.log = Path(self.tmp.name) / "commands.log"
        self.stub = Path(self.tmp.name) / "stub.py"
        self.stub.write_text(
            "import sys\n"
            f"log = open({str(self.log)!r}, 'a', encoding='utf-8')\n"
            "for line in sys.stdin:\n"
            "    log.write(line)\n"
            "    log.flush()\n"
            "    cmd = line.split()[0]\n"
            "    if cmd == 'quit':\n"
            "        break\n"
            "    if cmd == 'run':\n"
            "        print('reached 1 terminal 0', flush=True)\n"
            "    elif cmd == 'counts':\n"
            "        print('vblank9=1 vblank7=0 irq9=2 irq7=3', flush=True)\n"
            "    elif cmd in ('mem', 'fb'):\n"
            "        print('hex 00112233', flush=True)\n"
            "    else:\n"
            "        print('ok', flush=True)\n",
            encoding="utf-8")
        self.backend = oracle_server.MelondsBackend(
            [sys.executable, "-u", str(self.stub)], "unused.nds",
            "unused.bin")

    def tearDown(self):
        self.backend.close()
        self.tmp.cleanup()

    def test_identity_is_the_launcher(self):
        self.assertEqual(self.backend.identity(),
                         {"backend": "melonds", "build": "launcher"})

    def test_commands_and_replies(self):
        self.assertEqual(self.backend.reset(), {"ok": True})
        self.assertEqual(self.backend.run_to_event("vblank9", 1),
                         {"reached": True, "terminal": False})
        self.assertEqual(self.backend.event_counts(),
                         {"counts": {"vblank9": 1, "vblank7": 0,
                                     "irq9": 2, "irq7": 3}})
        self.assertEqual(self.backend.read_mem("mainram", 0x02000000, 16),
                         {"bytes": "00112233"})
        self.assertEqual(self.backend.framebuffer("a"),
                         {"bytes": "00112233"})
        self.assertEqual(self.backend.touch(10, 20, True), {"ok": True})
        self.assertEqual(self.backend.keys("a,start", True), {"ok": True})
        lines = self.log.read_text(encoding="utf-8").splitlines()
        self.assertIn("mem mainram 33554432 16", lines)
        self.assertIn("fb a", lines)
        self.assertIn("touch 10 20 1", lines)
        # a=0, start=3 -> mask 0x9.
        self.assertIn("keys 0x9", lines)


if __name__ == "__main__":
    unittest.main()
