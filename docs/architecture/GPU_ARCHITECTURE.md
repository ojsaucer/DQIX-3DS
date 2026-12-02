# GPU architecture

Status: design only. M1 uses the CPU framebuffer path for the bottom screen.
No PICA200 code, shader or render target exists yet.

## What the DS GPU does that DQIX uses

DQIX is a 3D RPG with 2D UI on both screens. The DS pipeline features that
matter:

- fixed-point 4x4 matrices, viewport transform, polygon IDs;
- W-buffer depth (not a standard Z-buffer), per-polygon depth test;
- toon/highlight tables (LUTs), vertex lighting;
- shadow polygons, edge marking, fog;
- alpha test, alpha blending, translucent polygon ordering;
- texture formats incl. paletted (4/16/256), 2D tilemaps and OAM sprites;
- display capture (the 3D layer captured into a 2D background), screen swap.

## Mapping to PICA200

| DS feature | PICA200 approach | Risk |
|---|---|---|
| Vertex transform | vertex shader, integer/fixed-point friendly | numeric fidelity of fixed-point rounding |
| Vertex lighting | vertex shader or CPU prelight per material | per-vertex cost vs shader limits |
| Toon/highlight LUT | lighting LUT (hardware) where semantics match | table indexing differences |
| Fog | hardware fog with LUT | density curve differences |
| Alpha test / blend | TEV alpha test, blend states | ordering with translucent polygons |
| Texture formats | converted tiled formats; palettes pre-expanded or shader-indexed | palette animation must stay dynamic |
| W-buffer depth | depth buffer + per-polygon bias / multipass | genuinely different depth model |
| Edge marking | multipass outline or geometry expansion | cost on Old 3DS |
| Shadow polygons | stencil/TEV polygon offset | artifacts at intersections |
| Display capture | render target texture or direct composition | readback cost; avoid per-frame capture if possible |

No programmable fragment stage: all fragment behaviour must be expressed with
TEV stages, combiners, constants and texture units. No compute skinning.

## Presentation

- Top and bottom are separate render targets: 400x240 and 320x240, RGB565 or
  RGBA8 depending on measured bandwidth.
- DS 4:3 content maps exactly to the bottom; the top uses pillarbox first.
- UI is composed at native resolution, not upscaled from 256x192, once M9
  provides the glyph atlas and layout.
- Stereo is optional and never a dependency; 2DS is mono.

## Batching and resource rules

- Preassembled SHBIN only (Picasso at build time); no runtime shader compiler.
- Batch by material/state within ordering constraints; never sort translucent
  polygons unsafely.
- Preallocate aligned vertex/index buffers; reuse command packets.
- Flush only dirty cache ranges with correct in-flight lifetime; never flush
  the whole linear heap per draw.
- Track command-buffer capacity and GPU queue depth; a stall is a measurement,
  not a mystery.

## Fallbacks

A faithful CPU rasterizer remains available as the correctness oracle and as a
bounded fallback for effects that cannot be mapped. It is not the shipping
path; it is not hidden.

## M3 gates

1. Synthetic DS fixtures (textured quad, alpha test, fog, toon, depth order)
   render correctly and are compared as images.
2. A representative DQIX scene has no unexplained missing effect.
3. Command/linear/VRAM use is bounded and reported.
4. No per-frame readback or full-cache flush without a recorded justification.
5. Measured frame time improves over the faithful path on both tiers, or the
   change is rejected.
