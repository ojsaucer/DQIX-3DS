# Provenance

## Data policy

| Artifact | Where it may exist | May it be committed? | May it enter public CI? |
|---|---|---|---|
| Owner ROM dump | local filesystem outside the repo | **never** | never |
| BIOS / firmware / `dspfirm.cdc` | console/SD only | never | never |
| Extracted assets | git-ignored `assets/` | never | never |
| Generated guest code | git-ignored `generated/` | never | never |
| Saves | local only | never | never |
| `.dqx3` packages | git-ignored | never | never |
| Benchmark reports | SD card, then this repo only if reviewed | JSON is ROM-free and personal-data-free | synthetic results only |
| Screenshots of the game | local | never | never |

`*.nds`, `*.sav`, `assets/`, `generated/`, `*.dqx3` and report JSON are in
`.gitignore`; the ignore list is a safety net, not permission.

## Code provenance

- Everything in `src/`, `include/`, `tools/` and `tests/` is written for this
  project. Where an idiom comes from a reference, REUSE_MATRIX.md says so.
- GPL sources (dqix-enhanced, melonDS-linked runners) were read for behaviour
  only. No verbatim or mechanically translated code was copied.
- The `.dqx3` Python writer and C reader are two independent implementations of
  one documented layout; they are cross-tested, which also proves neither was
  copied from a single source.

## ROM identity

The tool records, never embeds, identity:

| Region | Game code | SHA-1 (from DQ9Recompiled `game.toml`) |
|---|---|---|
| Europe | `YDQP` | `ff761d349709f329c8ac4bd0023fdce21861e8a1` |
| USA | `YDQE` | `c7c3014c237900c8281289b8bc76a781969b6278` |
| Japan | `YDQJ` | `4b219246c06343ad56cedfb183ea3bd737776eda` |

`tools/dqixrom.py --expect-sha1 <hash>` fails on mismatch. A package carries
the ROM SHA-1 so it cannot be used with the wrong dump. These hashes are
identifiers, not game data.

## Attribution

- Dragon Quest IX is © Square Enix / Level-5 / Armor Project / Bird Studio /
  Koichi Sugiyama. This project is unaffiliated.
- libctru, citro3d, citro2d, picasso, 3ds-examples: devkitPro and contributors.
- DQIX function names: the public-domain `dqix-decomp` project.
- DS behaviour research: melonDS, gbatek/3dbrew, and the DQIX recompilation
  projects (see REFERENCES.md).

## Repository visibility

The repository is local and unpublished. Visibility is not a licence: private
availability would not make ROM or asset uploads permissible. Public release
will contain source, tools and synthetic fixtures only.
