# Project state

Updated: 2026-12-02. Branch: `freebuff/710e3da86c73d0f2ad8b4a7a`.
Repository is local only; nothing has been published or pushed.

## Environment verified this session

| Item | Value |
|---|---|
| Host | Ubuntu 24.04.5, x86_64, 2 cores, 8 GB free disk |
| Host compiler | gcc 13.3.0 |
| Python | 3.12.3 |
| ARM compiler (audit) | xpack arm-none-eabi-gcc 15.2.1, sha256 `da6a49ad…1ff6` |
| devkitARM / libctru / 3ds-tools | **not available** (`pkg.devkitpro.org`, `downloads.devkitpro.org`, `ghcr.io` return 403) |
| Docker / Podman / crane | not installed |
| Network | github.com reachable; devkitPro hosts blocked |

## Verified results

```
$ make -f Makefile.host test
192336 checks, 0 failures

$ python3 -m unittest discover -s tools/tests
Ran 6 tests ... OK

$ ./scripts/check_arm.sh
core: 12 objects; Tag_CPU_arch v6K; Tag_FP_arch VFPv2; VFP args
forbidden instruction scan: clean
ctr: 5 objects compiled against pinned libctru headers (not linked)
```

Not verified: linked `.3dsx`, emulator run, hardware boot, framebuffer
orientation on a real panel, NDSP playback, SD write.

## What exists

- `src/core/` (12 modules) — host-tested, ARMv6K-clean.
- `src/ctr/` — boot, display, input, NDSP bootstrap, environment probe, report
  writer. Compiles against pinned libctru headers; unlinked.
- `tools/` — ROM identity, `.dqx3` pack/verify/list.
- `tests/` — 192k assertions, synthetic fixtures only.
- CI definition, toolchain scripts, mandatory records.

## Blockers

1. **No devkitARM** in this environment → cannot link or produce a `.3dsx`.
   Impact: CTR-012/013 blocked. Mitigation: ARM compile/audit via xpack; CI
   job defined for the official container.
2. **No owner ROM** → no extraction, no recompiler output, no oracle. Impact:
   M2 blocked. Mitigation: synthetic fixtures, format tooling, platform layer.
3. **No console** → no hardware evidence. Impact: M1 gate incomplete.

## Exact next commands

```bash
# after installing devkitARM (OA-002)
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
./scripts/build_target.sh

# regression baseline
make -f Makefile.host check
./scripts/check_arm.sh
```

## Next action

CTR-016 (recompiler retarget spike) is the highest-value task that does not
require a console, but it requires the owner dump (OA-001). Until then:
- CTR-014/CTR-020 preparation: document an oracle protocol that does not need
  game data in the repository.
- CTR-025 CI pinning.
