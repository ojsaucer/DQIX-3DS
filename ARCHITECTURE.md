# Architecture

## Target shape

```
owner ROM (local)
   │  host extractor + recompiler (build time, local)
   ▼
packed assets (.dqx3) + generated ARM32 C + overlay metadata
   │
   ▼
DQIX-3DS CTR runtime (single ARM11 application)
 ├─ CPU      guest ARM9/ARM7 state, dispatch, timers, IRQ/event model
 ├─ Memory   guest address space, fast RAM path, MMIO/VRAM slow path
 ├─ GPU      DS 2D/3D -> PICA200 passes (faithful path first)
 ├─ Assets   bounded arenas, cache, SD streaming, validation
 ├─ Audio    NDSP mixer, SDAT sequences and samples
 └─ Platform APT lifecycle, HID, FS/SDMC, reports, (later) SOC/UDS
   │
   ▼
libctru / citro3d / citro2d / PICA200
```

No SDL, no OpenGL translation, no desktop window server, no AArch64/deko3d
code. The Switch project is a separate repository; only research and host-side
tooling may be exchanged.

## CPU model

The baseline recompiles guest ARM code to C ahead of time (ndsrecomp family).
That output is plain C with computed-goto-style dispatch, which is why it is
retargetable: it is compiled by devkitARM for ARMv6K, not interpreted on a host
CPU.

Implemented today: the host-tested scaffolding (frame clock, timing,
diagnostics), a bounded guest memory bus (`src/core/memory.c`: one 4 MiB RAM
window plus RAM aliases for the DS mirrors, eight MMIO regions with naturally
aligned accesses, explicit faults) carrying only the registers the reset path
needs (`src/core/ds_mmio.c`: VCOUNT, IME) and palette RAM/OAM
(`src/core/ds_vram.c`), and an
ARM9 register/CPSR state container (`src/core/guest_cpu.c`, no execution). Its
struct is byte-for-byte the generated `ArmCpuState` (45 words, 180 bytes);
`include/dqix3ds/cpu_abi.h` fails the build if that layout ever diverges, so the
bridge can share storage instead of copying registers at dispatch boundaries.
Not implemented: instruction execution, dispatch, overlays, DMA/VRAM timing
and interrupts. Those remain M2 work gated on CTR-016/CTR-015; the proposed
bridge is in [M2_RUNTIME.md](docs/architecture/M2_RUNTIME.md).

Guest facts recorded from DQ9Recompiled's pinned `game.toml` and the
decompilation projects (region Europe `YDQP`):

| Field | Value |
|---|---|
| ARM9 load / entry | `0x02000000` / `0x02000800` |
| ARM9 code on cartridge | `0x4000`, compressed `0x9BD08` -> `0xF4618` |
| ARM7 load / entry / size | `0x02380000` / `0x02380000` / `0x28FC4` |
| Overlays | 35 (ARM9) |
| Save | 64 KiB EEPROM, raw image (`DRAGON QUEST IX` header) |

These are leads to verify against the owner's dump, not accepted constants.

## Memory

- Guest address space is not aliased to the host address space. `dq_bus` is a
  bounded RAM window plus a fixed MMIO table; accesses outside the mapped
  regions are faults, never host-pointer dereferences. MMIO, VRAM, DMA and
  guest alignment semantics still need their recorded slow paths (M4).
- Host allocations are bounded: a scene/frame arena with a measured high-water
  mark, a linear-heap budget for DMA/GPU-visible data, and a VRAM budget for
  textures and render targets. See [MEMORY_BUDGET.md](docs/architecture/MEMORY_BUDGET.md).
- 32-bit `size_t` is assumed and tested where it matters; no host-only 64-bit
  assumptions in runtime code.

## Presentation

Two native framebuffers, 400x240 logical top and 320x240 bottom. The physical
buffers are portrait (240 wide) and scanned rotated 90° CCW; the mapping
`x*240 + (239-y)` is derived from libctru's documented layout and unit-tested
as a bijection.

M1 presents the bottom screen from an RGB565 surface and keeps the top screen
on libctru's console. The DS image is 4:3, identical to the native bottom
aspect (320x240), so DS-faithful mode fills it exactly with nearest-neighbour
scaling. The top screen's 5:3 aspect is handled in M2/M9 (pillarbox first,
extended view only after culling/camera verification).

## Audio

NDSP stereo PCM16 output with cache-coherent linear buffers, refilled from a
bounded ring. M1 streams silence to prove the path and count underruns. SDAT
sequence playback arrives in M8; missing DSP firmware degrades to
`audio unavailable` and never crashes.

## Services and HLE

Original ARM7 services are replaced incrementally only after contract tests
(HLE_CONTRACTS.md). The original runtime remains the oracle until a service's
normal and error paths are equivalent.

## Build pipeline

- Host: `Makefile.host` builds `src/core` plus tests, with synthetic fixtures.
- ARM audit: `scripts/check_arm.sh` compiles core (freestanding) and platform
  sources against pinned libctru headers for ARMv6K and rejects non-ARMv6K
  instructions. It cannot link.
- Target: `Makefile` with `$(DEVKITARM)/3ds_rules` produces `.elf` + `.3dsx`;
  gated on devkitARM.
