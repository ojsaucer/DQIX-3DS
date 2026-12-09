# GPU laboratory: corrective addendum (CTR-368)

Jay's 2026-12-09 addendum, worked in order. The laboratory is unchanged as a
tool: same executable, same stages, same SD-card result log. This page records
what is done, the evidence for it, and what still needs a console.

No build was uploaded to the card and no photo was requested. Items 1 to 6 are
done and the lab now logs the bound program, its uniforms and the output map for
every stage, so the next hardware run can separate output mapping, uniform
configuration and shader execution.

## The hardware-free finding (item 3)

`tools/dump_shbin.py` parses the compiled SHBIN (DVLB/DVLP/DVLE), prints the real
constant, uniform and output tables, and compares every configured output mask
with the components the `.pica` source writes. The layout is the documented one
(DVLE offsets 0x18/0x1C constant, 0x28/0x2C output, 0x30/0x34 uniform,
0x38/0x3C symbol; entry `u16 type, u16 regID, u8 mask, u8 unk[3]`), checked
against libctru's public `3ds/gpu/shbin.h` and the decoded table values.

```
$ python tools/dump_shbin.py build/gpulab/model.shbin \
      --pica src/ctr/shaders/model.v.pica
  out[0] position reg=0 mask=0x0F (xyzw)
  out[1] texcoord0 reg=1 mask=0x0F (xyzw)
check: position mask 0x0F = xyzw, source writes each once -> ok
check: texcoord0 mask 0x0F wants xyzw, source writes xx1, yx1 -> MISMATCH
result: FAIL mismatches=1
```

So the project shader leaves two of the four components that its own compiled
output table configures for `texcoord0` unwritten. `single.shbin` has the same
mismatch; `example.shbin` and the new `textured.shbin` pass. This is a mismatch
between the compiled table and the program, it is visible without a console, and
it fits the failure the lab already saw (the project shader stalls, the
reference shader does not). It is a finding, not yet a proven cause: the next
hardware run with the textured stage tests it.

## Item status

| # | Item | Status | Evidence |
|---|---|---|---|
| 1 | Fix the double program bind at `gpulab_main.c` 174-205 | **done** | The `matrix=single` branch bound `g_sprog` and wrote its uniforms, then `g_bind_prog` re-bound the other program before the draw. That path is gone; `run_stage` binds `lp->prog` once, then writes only `lp->proj/mv/uv`. Build is warning-free. |
| 2 | One program per draw, uniforms only from it | **done** | Each program is a `lab_program {name, prog, dvle, proj, mv, uv}`. `run_stage` takes one of them. The log line `stage=<name> begin program=<name> outs=...` and `uniforms=...` names the program and its uniform set. |
| 3 | Inspect the compiled output table; every configured component written once | **done** | `tools/dump_shbin.py` dumps the real tables and checks the masks. `model`/`single` **MISMATCH** on `texcoord0` (mask `0x0F`, source writes `.xy`); `example`/`textured` ok. |
| 4 | Variant with a full texture-coordinate write and constant white colour | **done** | `src/gpulab/shaders/textured.v.pica`: `mov outtc0, intex` (all four components) and `mov outclr, white` with `.constf white(1.0, 1.0, 1.0, 1.0)`. Compiled table: `position reg0/0x0F`, `color reg1/0x0F`, `texcoord0 reg2/0x0F`; constants `(0,1,-1,0)` and white `(1,1,1,1)`. |
| 5 | Reference shader plus one modification per test | **done for this set** | `textured` differs from `example` in the texcoord write and the colour source (the staged buffer has no colour attribute, so the colour must be a constant). Matrix count, `uvScale` absent and the uniform set stay the reference's. `model.v.pica` and `single.v.pica` were not changed this turn. |
| 6 | Morton-order framebuffer readback inside tiles | **done** | `morton8()` interleaves x/y bits; the tile is `(fy/8)*tiles_per_row + x/8`; the framebuffer is bottom-up (`fy = height-1-y`), matching Lime3DS `sw_framebuffer.cpp` (`GetMortonOffset(x,y,bpp) + coarse_y*width*bpp`). A selftest with a hand table (`(1,0)=1`, `(0,1)=2`, `(7,7)=63`, ...) logs `morton8 selftest=PASS/FAIL` at start. Not yet run on a console. |
| 7 | Asymmetric checkerboard, known UVs, several expected points | **done** | The pattern is `R=x*32, G=y*32, B=200/40 for (x^y) odd/even`, so every texel is identifiable. The textured stage samples texel centres (4,4), (1,6) and (6,2) at screen (132,220), (60,300), (180,140), logs `got` and `want` and `tex: result=PASS|MISMATCH`. The project texture stage now logs `claim=none` because its program writes `texcoord0.xy` against mask `0x0F`. |
| 8 | No framebuffer read after a timeout | **done** | `run_stage` returns at `probes >= LAB_MAX_TRIES` with `result=stalled queue=full pixel=not-read`; the pixel read is after that branch. |
| 9 | No global framebuffer swaps while citro3d owns the top screen | **verified in source** | `grep gfxSwapBuffers src/gpulab/gpulab_main.c` finds exactly one call, before `C3D_Init`, and the log says so. `C3D_FrameEnd` does not swap. Nothing swaps between submitted frames. |
| 10 | Review the empty-frame release probe | **done** | `c3d/renderqueue.h`: `C3D_FRAME_NONBLOCK` returns false instead of waiting when the GPU is busy; `C3D_FRAME_SYNCDRAW` syncs first; `C3D_FrameBegin(0)` can wait without a bound. The probe is therefore a bounded busy test, not a GPU-idle test, and is now labelled `queue=accepted`; every stage begins its frame with the same bounded retry, so the probe's queued empty frame cannot turn into a false `refused`. |
| 11 | All stages selectable, log program/uniforms/output map/build/result | **done** | One executable. `stage=clear,reference,triangle,indexed,texture,textured,mesh` in `lab-cfg.txt` selects stages; `-DLAB_BUILD_ID=<commit>` is logged at start; each stage logs its program, uniforms and compiled output map, and its GPU result. |

## What is not claimed

- No stage has run on a console with this build. "Submitted", "queue=accepted"
  and the checker sample results are produced by the code above; they were not
  observed on hardware here.
- The `textured` shader compiles and its tables are correct, but that does not
  prove the PICA200 will rasterise it. That is the next hardware test.
- The Morton readback and the bottom-up origin come from the documented layout
  and Lime3DS's software framebuffer, not from a comparison with a
  hardware-rendered image on this console yet. The textured stage's three
  samples are the check that will show it.
- Nothing here resumes NSBMD decoder work; the decoder is untouched.

## How to run

```
export DEVKITPRO=/c/devkitPro DEVKITARM=/c/devkitPro/devkitARM \
       PATH=/c/devkitPro/tools/bin:/c/devkitPro/devkitARM/bin:/c/devkitPro/tools/3ds:$PATH
make -f Makefile.gpulab
python tools/dump_shbin.py build/gpulab/textured.shbin \
       --pica src/gpulab/shaders/textured.v.pica
```

`dist/dqix3ds-gpulab.3dsx` (152,168 B, sha256 `96f64fac…6509eb2c`) is built on
this host and not uploaded.

## CTR-369: the two project shaders are fixed, and the table is a build gate

`model.v.pica` and `single.v.pica` now write the texture-coordinate register
once, in full:

```
mov r2, uvScale
mov r3, intex        ; all four components, zw keep the attribute defaults (0, 1)
mul r3.xy, r3, r2
mov outtc0, r3
```

Nothing else changed: `model` still reads `projection`, `modelView` and
`uvScale` from registers `0x10..0x13`, `0x14..0x17`, `0x18`; `single` still
reads `projection` and `uvScale` from `0x10..0x13`, `0x14`. Both still output
`position` (reg 0) and `texcoord0` (reg 1), both mask `0x0F`. The only change in
the tables is the code size: 13 -> 15 words for `model`, 9 -> 11 for `single`.

All four compiled tables now pass:

```
model    position reg0/0x0F ok   texcoord0 reg1/0x0F ok
example  position reg0/0x0F ok   color     reg1/0x0F ok
single   position reg0/0x0F ok   texcoord0 reg1/0x0F ok
textured position reg0/0x0F ok   color     reg1/0x0F ok   texcoord0 reg2/0x0F ok
shader-check: result=PASS shaders=4
```

`scripts/check_shaders.sh` runs from `make -f Makefile.gpulab` as the
`check-shaders` target, before the C objects are linked. It failed on the old
shaders (`shader-check: result=FAIL shaders=4`, make exit 1) and passes on the
new ones, so the fault that stalled the draw cannot return silently.

Build: `dist/dqix3ds-gpulab.3dsx` 152,184 B, sha256
`e21aec090918d40f377458239363fff8ec8d8f6bb316793abf953d678ea7e093`.
The upload to `ftp://10.0.0.194:5021/3ds/dqix3ds/gpulab.3dsx` timed out twice
(`code=000`, curl exit 28), so the card was not updated from this host. The
photo test and the hash to check are in `GPU_LAB_PHOTO_TEST.md`.
