# Rendering integration: from a staged file to the game's own draw data

Status: **defined, first proof landed** (CTR-267). Nothing here claims the whole
path exists.

## What runs today

`src/ctr/model_view.c` reads one file from the SD card
(`sdmc:/3ds/dqix3ds/model.nsbmd`), parses it with the host-verified NSBMD reader,
decodes its shapes with the host-verified display-list decoder, uploads one
`GPU_RGBA8` texture per material from the model's own `TEX0` chunk, and submits
the model's own draw list through citro3d. The bytes come from the owner's dump,
but the *stage* is a file the owner copied; the game does not do that.

## What the game does instead

DQ9's ARM9 builds a render command list in RAM per frame and calls its own
draw operations with:
- a command list at a RAM address (bind material, draw mesh, matrix stack),
- mesh vertex data already in RAM,
- texture and palette handles resolved through the model's `MAT0` lists.

The port's decoder already consumes exactly those structures
(`dq_nsbmd_draw_commands`, `dq_nsbmd_decode_shape_ex`, `dq_nsbmd_material_pairings`),
so the missing piece is not the format: it is the **source of the bytes**.

## Integration point

One function, one contract:

```c
uint8_t *dq_render_guest_copy(dq_bus *bus, uint32_t addr,
                              const uint8_t *bytes, size_t size,
                              dq_render_source_result *result);
```

It writes the bytes into guest memory through the modeled bus and reads them
back through the same bus, verifying the read-back byte for byte. The renderer
then decodes the returned buffer exactly as it decodes the file today. A bus that
drops a write, or a decode that reads somewhere else, fails at this boundary
rather than drawing the wrong geometry.

Landed this turn (`include/dqix3ds/render_source.h`, `src/core/render_source.c`,
`tests/test_render_source.c`): 19 host checks, including one that changes guest
memory after the copy and confirms a re-read through the bus sees the change, so
the copy provably comes from guest state.

## Path to the real thing (ordered, each step testable)

1. **Source switch** — model view takes its bytes from `dq_render_guest_copy`
   over the runtime bus instead of `fopen` when the guest has staged a model.
2. **Guest-side stage** — a banked function copies the model the guest loaded
   into the scratch region; the port no longer reads the file at all.
3. **Command list from the guest** — call `dq_nsbmd_draw_commands` on the list
   the guest built, not the one in the file, and draw per command.
4. **Matrices from the guest** — the matrix stack that the bind/draw commands
   carry replaces the view's fixed camera transform.
5. **Textures from the guest** — `TEX0`-style texture handles resolved from guest
   RAM, with palette state as the guest set it.

Each step has the same proof shape: the note file records where the bytes came
from, and the committed digest table catches a wrong decode.

## What is not claimed

No guest-side render call runs yet; the model still originates from a file the
owner staged. Steps 2-5 are unimplemented.
