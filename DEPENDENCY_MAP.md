# Dependency map

## Runtime (in the shipped binary)

```
dqix3ds.elf
 ├─ src/core        (no external deps; newlib string/stdio only)
 ├─ src/ctr         libctru: APT, HID, GFX/GSP, NDSP, FS/SDMC, OS, CFGU
 ├─ libctru         (zlib; license file missing at pinned commit)
 ├─ citro3d         (M3+; zlib-style)
 ├─ citro2d         (optional, M9)
 └─ libm / newlib   (devkitARM)
```

No SDL, no OpenGL, no libslirp, no melonDS, no third-party JSON/allocator
library. Clock, pacing, JSON, hashing and containers are implemented here so
their behaviour is fixed and measurable.

## Build time (host)

| Dependency | Needed for | Pinned |
|---|---|---|
| devkitARM + 3ds-dev | linking, 3dsxtool, smdhtool | yes, version pending install |
| picasso | shader assembly (M3) | commit `d522455ea59c` |
| tex3ds | texture conversion (M6) | devkitPro `3ds-dev` |
| Python 3.12 | packer, ROM identity, fixtures | distribution |
| xpack ARM EABI GCC | ARMv6K audit only | 15.2.1-1.1 + sha256 |

## Local-only (never in this repository or public CI)

| Input | Purpose | Placement |
|---|---|---|
| owner ROM (`.nds`) | extraction, recompilation, oracle | outside the repo |
| extracted assets | `.dqx3` packaging | git-ignored `assets/` |
| generated guest code | build input | git-ignored `generated/` |
| saves | save-format tests | local only, never uploaded |
| reports/screenshots | hardware evidence | local; share only the JSON |

## Module dependency rules

- `src/core` must not include `<3ds.h>`; it is host-testable and ARM-audited.
- `src/ctr` may include both; it never includes `references/`.
- `tools/` must not import runtime code; the `.dqx3` contract is duplicated
  deliberately and cross-tested.
- Tests may include anything in `src/core` and `tools/`; never game data.

## CI dependency policy

- Actions pinned by tag today; commit-SHA pinning is CTR-025.
- Public CI builds only source and synthetic fixtures. No job may require a
  ROM, extracted asset or generated game code.
- The target job uses a devkitPro container; its digest is not yet pinned
  because the registry is unreachable from this environment.
