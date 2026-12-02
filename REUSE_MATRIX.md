# Reuse matrix

| Source | Artifact | Used how | License / obligation | Status |
|---|---|---|---|---|
| ndsrecomp | Recompiler concept and C output format | Build-time code generator for the owner's ROM (M2) | MIT for core; GPL-3.0 for parts linking vendored melonDS. We use the recompiler, not the melonDS-linked runner. | Planned; CTR-016 spike |
| DQ9Recompiled | ROM layout facts, build orchestration knowledge | Documentation / configuration reference | MIT source; its runner is GPL-3.0. No code copied. | Reference only |
| dqix-decomp | Function names, boundaries, config | Naming/symbol map, research | Public domain (Unlicense) | Reference; may be reused freely with attribution |
| dqix-decomp `GPC.h` / `GPC.cpp` | GPC2 header, entry layout, per-entry block facts | Format documentation for `tools/dqixgpc.py` and `tools/l5compress.py`; independent Python implementation | Public domain (Unlicense) | Implemented from spec; no code copied |
| DQ9Recompiled `scripts/l5_archive.py` | GPC2/NARC/compression behaviour; cross-check of offsets and block methods | Behavioural cross-check only | MIT | Reference only; no code copied |
| dqix-enhanced | DS hardware behaviour, verified feature list | Documentation, test-case ideas | GPL-3.0 (incl. translated melonDS) | **No code reuse** |
| libctru | Platform API | Linked runtime library | Zlib (SPDX: `Zlib`); exact notice is in upstream `README.md` at pinned commit `0347d0da6891`; no standalone LICENSE file | Dependency; ship the full notice in distribution credits (CTR-026) |
| citro3d | GPU API | Linked runtime library (M3) | zlib-style | Planned dependency |
| citro2d | Sprite/text API | Possible UI dependency (M9) | zlib-style | Candidate |
| picasso | Shader assembler | Build-time tool (M3) | MIT-style | Planned build dependency |
| tex3ds | Texture conversion | Build-time tool (M6) | part of devkitPro `3ds-dev` | Planned |
| sm64ds-3ds | CTR packaging/memory-mode patterns | Documentation only | MIT | Reference only |
| 3ds-examples | Build template, API usage | Adapted Makefile structure and idioms | no top-level license; verify per file | Adapted, attribution noted |
| Steveice10/buildtools (homebrew RSF template) | makerom RSF structure | `packaging/dqix3ds.rsf`, values replaced, header credits origin | MIT (template header states MIT, © Steveice10) | Adapted; attribution kept |
| 3DSGuy/Project_CTR (makerom) | CIA packaging | Build-time tool only; binary not distributed here | GitHub reports no license metadata; verify before redistributing the tool | Build dependency, not shipped |
| melonDS | GPU/DS behaviour | Oracle only (running the original ROM) | GPL-3.0 | Not linked; no code reuse |
| Freely available DS format docs (gbatek, ndspy docs) | Format understanding | Extractor design | documentation | Reference |

## Project license

Undecided; the owner has not chosen one. All files in this repository are
original work except where a header states otherwise. Do not copy GPL or
reciprocal code into this tree before that decision and a license review.

## Rules

1. No code enters `src/` without a row here naming its origin and license.
2. GPL code is never copied into the runtime. Reading GPL code for behaviour
   and writing an independent implementation is acceptable; verbatim
   translation is not.
3. Game-derived data (ROM, extracted assets, generated code) never enters the
   repository, regardless of repository visibility.
4. A dependency upgrade is a task with a re-benchmark, not a drive-by change.
