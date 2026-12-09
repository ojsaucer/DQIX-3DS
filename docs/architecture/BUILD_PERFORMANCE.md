# Build turnaround: what changed and what it measured

The bank build was the slowest step in the loop: one 19 MB generated C file,
compiled on one core, and every commit recompiled it because each object
depended on the build-id stamp. Three separate causes, three fixes.

## 1. The body is sharded (CTR-265)

The recompiler already had the option — `--shards N --stable-address-shards`
(`build/tools/ndsrecomp-src/recompiler/src/main.cpp`). `scripts/emit_target_bank.sh`
now passes `--shards 8` for the ARM9 body, so `arm9_block_00.c … _07.c` are
emitted with a shared header and one dispatch table. Stable address bands mean a
shard index does not move when functions are added, so a shard's contents change
only when work lands in that band. The Makefile globs
`$(EXTRA_SOURCES)/*.c`, so no file list was needed.

Measured sizes: 4,717,609 / 1,546,407 / 654,121 / 769,981 / 1,364,792 / 1,173,691 /
5,796,503 / 2,689,594 B. The split is uneven (address bands, not equal chunks), so
the largest shard bounds the parallel build.

## 2. Parallelism now reaches the sub-make (CTR-265)

`make -j8` used to start **one** sub-make job: the top-level rule ran
`$(HOST_MAKE) ...` without `-j`, and the jobserver flag is not inherited by a
make that is invoked by path. Every build before this ran the whole bank on one
core. The rule now passes `-j$(JOBS)` (`JOBS ?= nproc`). Observed: six `cc1`
processes at once with `JOBS=6`; with one shard left, one `cc1`.

`JOBS` is kept below the core count on purpose: each `cc1` on these files peaks
near 2 GB.

## 3. Unchanged generated code is no longer recompiled (CTR-266)

- `Makefile`: `$(OFILES_SOURCES) : $(HFILES) $(BUILD_ID_STAMP) $(SHADER_H)` made
  every object depend on the build-id stamp, so a commit recompiled the bank.
  Only `BUILD_ID_USERS` (`report.o main.o model_view.o spr_view.o update.o`) needs
  the stamp now.
- `tools/ctr016/keep_mtimes.py`: the emitter rewrites every shard each run, so a
  byte-identical shard still looked new. The emit script snapshots digests and
  times **before** deleting anything, then puts the old time back on files whose
  bytes did not change. The snapshot has to come before the delete; the first
  version recorded after it and reported all 18 files changed.

The emitter's output is deterministic across runs: two emits into different
directories differ only in the `emit_*.log` files (verified with `diff -rq`).

## Measured (same machine, 12 cores, cold bank objects)

| Case | Wall time | Compiled |
|---|---|---|
| Single 19 MB body, one core (earlier run, previous turn's log) | about 32 min | 1 file |
| 8 shards, `JOBS=6`, bank objects deleted | **563 s (9.4 min)** | 8 shards + ITCM bank |
| No change at all | 10 s | 0 |
| Re-emit, unchanged sources, then make | **6 s** | 0 |
| Commit only (build-id stamp changes) | **10 s** | 5 objects |

The 563 s figure is a measured wall clock (`date +%s` around the make), not an
estimate. It is the same workload: the ARM9 body and the ITCM bank, then the
link, `.3dsx` and CIA.

## Regenerate the figures

```sh
python3 tools/ctr016/build_stats.py --bank build/bank/reset-both \
    --seconds 563 --out build/BUILD_STATS.md
```

That reads the emitted `manifest.txt`, counts the shards and objects, runs the
coverage tool, and writes `build/BUILD_STATS.md`. Generated, so not tracked:
`build/` is ignored, which also keeps ROM-derived figures out of the public tree.
