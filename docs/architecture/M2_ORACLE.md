# M2 oracle: melonDS reference, loopback protocol, first divergence

Status: **oracle frontend built and booted on host** (2026-12-05,
M2-113). The separate `nds_oracle` binary links the pinned melonDS 1.1
core, exposes the loopback JSON protocol and boots the USA ROM to one
event count. **No differential has run**: our native runtime has no host
build that speaks the protocol, so oracle state hashes are reference
state, not a comparison. Nothing here is hardware, gameplay or
performance evidence.

Owner decision: melonDS 1.1 is the differential oracle (ADR-013), pinned
as `build/tmp/melonds/melonDS-1.1-windows-x86_64.zip`, 19,484,283 B,
SHA-256 `9f3f8a24…53d4f8c8`. GPL-3.0: **never linked** into our binary
and never a build dependency.

## Why an event count, not a frame number

A raw frame number is not a synchronisation point across two
implementations: one may present a frame while the other is still in a
VBlank handler. The oracle and the native runtime are therefore both
driven to the same **hardware event** count — `vblank9`, `vblank7`,
`ipcsync_w`, `fifo9to7`, `fifo7to9`, `spi_w`, `irq9`, `irq7`,
`soundbias_w` — and state is compared there.

## Protocol

Line-delimited JSON on loopback (`127.0.0.1`), one reply per request:

| Request | Reply |
|---|---|
| `{"cmd":"reset"}` | `{"ok":true}` |
| `{"cmd":"run_to_event","event":"vblank9","count":1100}` | `{"reached":true,"terminal":false}` |
| `{"cmd":"event_counts"}` | `{"counts":{"vblank9":1100, …}}` |
| `{"cmd":"identity"}` | `{"backend":"melonds","build":"<sha256>"}` |
| `{"cmd":"read_mem","region":"mainram","addr":33554432,"length":4096}` | `{"bytes":"<hex>"}` |
| `{"cmd":"framebuffer","engine":"a"}` | `{"bytes":"<hex>"}` |
| `{"cmd":"touch","x":128,"y":96,"down":true}` | `{"ok":true}` |
| `{"cmd":"keys","buttons":"a,start","down":true}` | `{"ok":true}` |
| `{"cmd":"close"}` | `{"ok":true}` |

Regions: `mainram`, `vram`, `pal`, `oam`, `itcm`, `dtcm`. Every refusal is
named (`unknown event`, `unknown region`, `read outside …`, …).

Files: `tools/m2/oracle_protocol.py` (client + parsing + first
divergence), `tools/m2/oracle_server.py` (loopback server, backends),
`tools/m2/oracle_compare.py` (the comparison CLI),
`tools/tests/test_m2_oracle.py`.

## Comparison

`oracle_compare.py` asks both ends to `identity` first. If both report the
**same real binary** it refuses by name: `identity-not-a-differential
(both ends are melonds/<build>)`, exit 2. Otherwise it prints
`provenance: native=<backend>/<build12> oracle=<backend>/<build12>`, resets
both ends, runs both to the same event count, compares **all** event
counters, then every requested region and engine framebuffer, and reports
the first differing byte with its offset and address. Verdicts: `equal`,
`divergent (n field(s))`, `refused: …`. A run involving the fake backend
says `(synthetic fixture, not a differential)` in the verdict line.
Exit codes: 0 equal, 1 divergent, 2 refused/unreachable.

`--selfcheck` is the negative control: it perturbs a copy of one side and
refuses if that perturbation compares equal, so an `equal` verdict is
never vacuous.

## Backends

- `fake`: a deterministic synthetic guest used by the host tests. Same
  commands produce the same bytes; a different seed produces different
  bytes. It is **never** presented as melonDS or hardware evidence.
- `melonds`: **implemented** (2026-12-05). `scripts/m2_oracle.sh build`
  links `tools/m2/nds_oracle.cpp` against the pinned core in
  `build/tmp/melonds-src` (local patch: `src/oracle_counters.h`, an
  increment in `NDS::SetIRQ` and VBlank counters in `GPU.cpp`) and
  produces `build/tmp/nds_oracle.exe`. The C++ side speaks a small
  **line protocol** on stdin/stdout; this Python process owns the
  loopback JSON server and translates. All nine events are hooked now:
  `vblank9`/`vblank7` in
  `GPU.cpp`, `irq9`/`irq7` in `NDS::SetIRQ`, `ipcsync_w` in both CPUs'
  0x04000180 write handlers (and the 32-bit handler delegates to the
  16-bit one), `fifo9to7`/`fifo7to9` after the FIFO accepts a word (a
  refused write is not a transfer), `spi_w` in `SPIHost::WriteCnt` and
  `WriteData`, `soundbias_w` in both the 16- and 32-bit SOUNDBIAS write
  paths. The server identifies itself with the SHA-256 of the executable,
  and the compare refuses two runs of the same binary as identity.

  Two traps found while building it, both recorded because they are
  silent-wrong-answer risks: the frontend must be compiled with the
  core's own definitions (`-DJIT_ENABLED -DNOMINMAX -DWIN32_LEAN_AND_MEAN
  -D_WIN32_WINNT=_WIN32_WINNT_WIN8`), or `NDSArgs`/`NDS` layouts differ
  and the constructor reads garbage (it crashed in `strncpy` from
  `ARMJIT::ARMJIT`); and `Running` is set by `NDS::Start()`, not by
  `Reset()`, so without it `RunFrame()` does nothing and the event count
  never advances. The script also points `TMP`/`TEMP` at an in-tree
  scratch directory: with MSYS's `/tmp`, GCC's response-file temp lands
  in `C:\WINDOWS` and the link fails with `Cannot create temporary file
  in C:\WINDOWS`.

## Boot evidence (2026-12-05, oracle only)

Run through the loopback server with the real binary on the owner's USA
ROM (`Dragon Quest IX - Sentinels of the Starry Skies (USA)
(En,Fr,Es).nds`, 268,435,456 B) and the owner's `roms/bios7.bin`; no
`bios9.bin` or firmware dump, so the pinned FreeBIOS/default firmware
supply those. melonDS logs `Game is now booting`; no ROM or BIOS bytes
are printed or stored, only hashes.

`run_to_event vblank9 1` → `reached 1 terminal 0`; counts
`vblank9=1 vblank7=1 ipcsync_w=0 fifo9to7=0 fifo7to9=0 spi_w=0 irq9=0 irq7=0
soundbias_w=0`.

| State | SHA-256 |
|---|---|
| main RAM 4 MiB at `0x02000000`, vblank9:1 | `ad59c1753e770aeb1d1b2c64091e2928e4c2530886e9c19a406acf8e70141aa4` |
| engine A framebuffer, RGB565 LE, 256×192, vblank9:1 | `1bffa7ef9c11319de313a60f5ae2cbcc486e5e40ebb3e25f31b550ca8aa916b0` |
| main RAM 4 MiB, vblank9:600 | `1f6be82e4f17a1fc980ffec52d5e52348e572995e28d558ca244fd47be25b568` |
| main RAM 4 MiB, vblank9:3600 | `1f4405f1164cbaa8caaabd65fe78a64b43f7cf52950fa8786516bd558a1b05b5` |

Counters on the USA ROM (`run_to_event`, then `counts`):

| vblank9 | ipcsync_w | fifo9to7 | fifo7to9 | spi_w | irq9 | irq7 | soundbias_w |
|---|---|---|---|---|---|---|---|
| 600 | 7819 | 152 | 535 | 2850 | 5217 | 5560 | 0 |
| 3600 | 7819 | 192 | 3457 | 17285 | 54421 | 34420 | 0 |
| 30000 | 7819 | 693 | 29397 | 144805 | 1458440 | 288766 | 0 |

`ipcsync_w` is flat from 10 s on: the boot handshake is the only IPC
sync traffic this ROM makes. `soundbias_w` is **0 at every count tried
(10 s / 60 s / 500 s)** and no dropped 8-bit SOUNDBIAS write was logged,
so in this window the ROM simply makes no SOUNDBIAS write: the hook is
wired but has no positive observation, and that is reported as such
rather than as "zero matches". A 100,000-frame run was started and did
not finish inside the command timeout, so nothing beyond 500 s is claimed.

A direct run of 30,000 frames took no measured wall time here (it was
part of a longer command); the 100,000-frame attempt exceeded a 295 s
limit, which is why the table stops at 500 s of emulated time.

Two full oracle runs were byte-identical (main RAM and framebuffer):
that is **oracle determinism**, not a differential. Our native runtime
has no host build (it is the 3DS app), so a native-vs-oracle verdict is
still impossible and is not claimed. The melonDS `u32` frame is BGRA in
memory; the frontend converts it to RGB565 little-endian, which is what
the protocol and the future native runtime will compare.

## Two-server loopback cycle (2026-12-05)

Two `oracle_server.py --backend melonds` instances (ports 19852 and 19853)
were driven by `oracle_compare.py --event vblank9:1 --region
mainram:0x02000000:0x1000`. Before the identity handshake existed, this
cycle ran three times with two melonDS servers and printed `equal (5
fields)` plus `skipped: ipcsync_w, fifo9to7, fifo7to9, spi_w,
soundbias_w`, with `--selfcheck` detecting a perturbed 4 KiB read.

After the identity handshake the same two-server run is **refused**:

    provenance: native=melonds/898576fe6d53 oracle=melonds/898576fe6d53
    refused: identity-not-a-differential (both ends are melonds/898576fe6d53)

exit 2, and both servers were then stopped (0 listeners, 0 `nds_oracle`).
That is the point: two runs of one binary are identity, and the tool now
says so instead of printing `equal` as if it were a differential. The
compare's `equal` path is still exercised by the host tests with the
`fake` backend, whose verdict line says `(synthetic fixture, not a
differential)`.

## Seeded comparison target (`vblank9:60000`)

One real run sampled at 30000, 45000 and 60000 frames (wall 180 s; every
`run` printed `reached 1 terminal 0`):

| vblank9 | ipcsync_w | fifo9to7 | fifo7to9 | spi_w | irq9 | irq7 | soundbias_w |
|---|---|---|---|---|---|---|---|
| 30000 | 7819 | 693 | 29397 | 144805 | 1458440 | 288766 | 0 |
| 45000 | 7819 | 1112 | 44043 | 216215 | 2290021 | 433176 | 0 |
| 60000 | 7819 | 1383 | 58791 | 288775 | 3024908 | 577760 | 0 |

Deltas over each 15,000-frame window:

| window | ipcsync_w | fifo9to7 | fifo7to9 | spi_w | irq9 | irq7 | soundbias_w |
|---|---|---|---|---|---|---|---|
| 30000 → 45000 | 0 | +419 | +14646 | +71410 | +831581 | +144410 | 0 |
| 45000 → 60000 | 0 | +271 | +14748 | +72560 | +734887 | +144584 | 0 |

**`soundbias_w` never becomes non-zero**: 0 at `vblank9` 1, 600, 3600,
30000, 45000 and 60000 — up to 1,000 s of emulated time — with no
dropped 8-bit SOUNDBIAS write logged. The hook is wired in both the 16-
and 32-bit write paths but this ROM makes no SOUNDBIAS write in that
window, so it stays **unobserved**, not "proven zero".

**Live at `vblank9:60000`**: `vblank9`/`vblank7` (+15000 each window,
strictly), `fifo9to7`, `fifo7to9`, `spi_w`, `irq9`, `irq7`. **Frozen**:
`ipcsync_w` is flat at 7819 from boot (the boot handshake is the only
IPC-sync traffic) and `soundbias_w` is flat at 0.

Two cautions. The rates are not constant: `fifo9to7` fell from +419 to
+271 and `irq9` from +831581 to +734887 between the two windows, so a
future run must compare **exact counts at the same event count**, never a
per-frame rate. And the 4 MiB main RAM at 60000 hashes to
`9c72be771f86b96459e520e9cf4fbbf17a8b8c2b445d0e82d1e03d874526e406`,
identical to a run whose binary had a stale core, so the counters do not
perturb emulation.

`oracle_compare.py` now uses this count by default: `SEEDED_EVENT =
"vblank9:60000"` is the `--event` default, and the table above is the
oracle's expected values there. It is a seeded target for a future
**native** run, not a differential: the native side does not exist yet.

A build trap this exposed: `scripts/m2_oracle.sh` used to link an
existing `libcore.a` without rebuilding it, so after the counter patch
was added it produced a binary where `irq9`/`irq7`/`vblank9` looked
right and `ipcsync_w`, `fifo9to7`, `fifo7to9`, `spi_w`, `soundbias_w`
all read 0. The script now always builds the core first; a run with that
stale signature is a stale core, not a ROM that stopped doing IPC/SPI.

## Limits

- One boot to one event count on the oracle. No input beyond reset, no
gameplay progress and no native side: this is not a differential verdict.
- A verdict compares state the protocol exposes; it is not a gameplay
  judgement and not a performance measurement.
- No emulator stays running; the fake server is in-process and exits with
  its test, and the melonDS process is stopped with `quit`.

## IPC registration transition, measured (2026-12-09, CTR-280)

The native runtime stops in `func_020ce270`, which waits on
`IsIPCCommandHandlerRegistered(8, 1)`: it tests bit 8 of the ARM9 DTCM word at
`0x027FFF88`. The oracle was asked what the real machine does there, on the
owner's USA ROM with melonDS 1.1 (`build/tmp/nds_oracle.exe`, identity
`a84c8663dbe2`). One `reset`, then `run_to_event vblank9` at each count:

| vblank9 | main RAM `0x021117EC` | fifo9to7 | fifo7to9 | ipcsync_w | irq9 |
|---|---|---|---|---|---|
| 1 | 0000 | 0 | 0 | 0 | 0 |
| 3 | 0000 | 0 | 0 | 0 | 0 |
| 6 | 0000 | 0 | 0 | 0 | 0 |
| 9 | 0000 | 0 | 0 | 1799 | 0 |
| 12 | 0000 | 0 | 0 | 3841 | 0 |
| 18 | 0100 | 1 | 1 | 7536 | 1 |
| 30 | 0100 | 8 | 12 | 7536 | 319 |
| 60 | 0100 | 25 | 58 | 7536 | 1223 |

Read this as the order of the handshake, not as a per-frame rate:

- the ARM9 starts writing IPCSYNC (`0x04000180`) between vblank 6 and 9
  (`ipcsync_w` 0 -> 1799) and its own guard word `0x021117EC` stays 0;
- the first FIFO transfer each way, the first ARM9 IRQ and the guard's low
  byte all appear at vblank 18, in the same stop;
- `ipcsync_w` is already at its final 7536 by vblank 18, so the sync traffic
  is the boot handshake, not a per-frame exchange.

**Earliest consequential divergence:** our guest reaches the same wait with
`ime 0`, no write to IPCSYNC and no FIFO transfer, because the model has no
ARM7 peer. The real machine answers within the first 18 vblanks; the model
never does, so the ARM9 stays in `0x020CE278`-`0x020CE2D4`.

Reproduce with `tools/m2/oracle_ipc_probe.py --port 19871` against a running
`tools/m2/oracle_server.py --backend melonds`; the probe refuses any other
backend so a synthetic fixture is never read as this evidence. The probe reads
main RAM and counters only; a DTCM read through the protocol timed out and was
left out rather than guessed at.
